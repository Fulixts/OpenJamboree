# macOS: window, input and OpenGL provider

The macOS build uses `runtime/backend_sdl.c` (SDL3, `brew install sdl3`). It has the same keys, pad layout, test
switches (`seconds`, `frames`, `shot`, `press`, `script`) and screenshots as the X11 backend. Pads come from SDL3's
gamepad API, with buttons mapped by position. Audio goes through an SDL3 audio stream (`runtime/audio.c`,
`SWR_BACKEND_SDL`). The backend also builds on Linux. Not on macOS yet: the in-game Esc menu, F6 recording and
`renderer=vulkan` (the host can't reserve the guest address range, see below).

## Install

Apple Silicon, the Xcode command line tools (`xcode-select --install`) and Homebrew:

```
brew install sdl3 cmake pkg-config mesa python3
python3 setup.py
python3 launcher/prepare.py --keys prod.keys --base <base game>.nsp --update <update 2.3.0>.nsp
```

`setup.py` builds OpenH264, Opus, MbedTLS and nghttp2 for arm64 into `runtime/*/mac` and the runtimes
`bin/runtime_macos_sdl` (default backend `sdl`) and `bin/runtime_macos_headless`. The game's C is linked to
`<Game>_code.dylib`. The release package is `OpenJamboree-v<ver>-macOS-arm64.tar.xz`
(`launcher/make_release_macos.sh`, built by the CI `macos` job).

After installing, `python3 launcher/prepare.py --precompile-shaders` asks the installed arm64 SDL runtime
to prepare your local shader inputs without launching the game. It reports `skipped` when the runtime or
driver lacks support; an incomplete attempt does not block play. The package smoke test uses a dummy
video driver, not a working shader cache or a gameplay frame-rate test.

## Why there is a provider

The GL renderer (`runtime/gpu_gl.c`, `runtime/shader.c`) needs OpenGL 4.3 core: compute shaders and storage buffers.
Apple's OpenGL stops at 4.1. The backend takes a 4.3 context from whichever provider works:

| `SWR_GL_PROVIDER` / `gl_provider=` | What it is |
| --- | --- |
| `auto` (default) | macOS: `mesa`. Linux: `native`, then `mesa` |
| `native` | the SDL window's own GL context; used only when it gives 4.3 core |
| `zink` | Mesa's GL on Vulkan. On macOS the Vulkan driver is Mesa's KosmicKrisp (Vulkan on Metal, GPU) |
| `llvmpipe` | Mesa's GL on the CPU: always works, slow |
| `mesa` | `zink`, then `llvmpipe` |

The Mesa providers run through EGL (`runtime/gl_load.c`, which dlopens libEGL, so the build needs no EGL headers or
libraries). They use Mesa's surfaceless platform with an offscreen pbuffer as framebuffer 0. After every swap, two
PBOs read the frame back with one frame of latency, and the main thread shows it with `SDL_Renderer` (Metal),
flipped upright. The log names the provider and its `GL_VERSION`/`GL_RENDERER`. If no provider gives 4.3, the game
stops with a message that says what to install.

`SWR_MESA_DIR=<prefix>` uses a Mesa from that prefix (`<prefix>/lib/libEGL.1.dylib`, plus the KosmicKrisp ICD in
`<prefix>/share/vulkan/icd.d/`) instead of Homebrew's.

## What Homebrew's Mesa actually ships (mesa 26.3.1, macOS 26, arm64)

`brew install mesa` installs everything needed; there's no need to build Mesa:
- `libEGL.1.dylib` with `EGL_MESA_platform_surfaceless`, `EGL_KHR_surfaceless_context` and `EGL_KHR_create_context`
- gallium `llvmpipe` and `zink` (`-Dgallium-drivers=llvmpipe,zink`)
- Vulkan drivers: KosmicKrisp (`libvulkan_kosmickrisp.dylib`, only on macOS 26+, needs Metal 4) and lavapipe

Measured on an Apple M4 (`tools/ci/test_gl_provider.c`):

| Provider | Result |
| --- | --- |
| zink on KosmicKrisp | `4.6 (Core Profile) Mesa 26.3.1`, `zink Vulkan 1.4(Apple M4 (MESA_KOSMICKRISP))`: compute + SSBO pass, shared worker context passes, readback passes |
| zink on MoltenVK 1.4.2 | fails: "Zink requires the nullDescriptor feature of KHR/EXT robustness2" |
| llvmpipe | `4.6 (Core Profile)`, `llvmpipe (LLVM 23.1.6, 128 bits)`: everything passes (CPU) |
| native (Apple) | 4.1 at most, never used |

Things the provider does on its own, which matter if you reproduce this by hand:
- `MESA_LOADER_DRIVER_OVERRIDE` alone does nothing on macOS, because there is no DRM device and Mesa stays on
  swrast. `GALLIUM_DRIVER=zink` picks zink.
- When `VK_DRIVER_FILES`/`VK_ICD_FILENAMES` aren't set, it points `VK_DRIVER_FILES` at the KosmicKrisp ICD. Without
  that, zink can't load `@rpath/libvulkan.1.dylib` or finds no compatible driver.
- KosmicKrisp lacks `VK_EXT_custom_border_color`, so zink reports only GL 2.1. With `MESA_GL_VERSION_OVERRIDE=4.6`
  and `MESA_GLSL_VERSION_OVERRIDE=460` (set when you haven't set them) it gives a 4.6 core context, and compute and
  SSBOs work. Mesa prints a warning that some rendering may be wrong. Custom border colours and any other features
  KosmicKrisp lacks (geometry and tessellation shaders, if the game uses them) are the risk here.
- When zink can't start, Mesa quietly falls back to llvmpipe. The provider checks `GL_RENDERER` and moves on to
  `llvmpipe` itself, which logs a low-frame-rate warning.

## Test

```
cc -O1 -I runtime -I runtime/khronos tools/ci/test_gl_provider.c runtime/gl_load.c $(pkg-config --cflags --libs sdl3) -o test_gl_provider
./test_gl_provider             # zink, then llvmpipe; or name drivers: ./test_gl_provider llvmpipe
SWR_NO_WINDOW=1 ./test_gl_provider   # no window
```

The test prints `GL_VERSION`, runs a GLSL 430 compute shader that writes an SSBO and checks the result, compiles
on a shared worker context, reads a cleared frame back and shows it for half a second through SDL_Renderer. It
prints `PASS` and exits 0 when everything works.

## Other tests

All need clang, no game data. Run from the repo root.

```
python3 tools/ci/test_arm64_helpers.py
clang -std=gnu17 -w -fno-strict-aliasing -Iruntime tools/ci/test_mac_pages.c runtime/plat.c -o test_mac_pages && ./test_mac_pages
```

`test_arm64_helpers.py` runs 494 instructions natively, through the C `a64.py` emits and through the interpreter, and
requires bit-exact results; it then runs the atomics from several threads. `test_mac_pages.c` checks the 4 KB guest
pages on 16 KB host pages.

## Memory

macOS arm64 has 16 KB host pages; the guest has 4 KB pages. `runtime/plat.c` tracks the guest's 4 KB pages inside
each host page: commit rounds out to the host page, and decommit releases a host page (and zeroes it) only once all
its four 4 KB pages are free. `renderer=vulkan` (identity mapping of the guest range) can't work on macOS: the range is
taken by `__PAGEZERO` and the dyld shared cache.

## Limits and next steps

- The offscreen framebuffer is sized once, to the display the window opens on. A bigger display later gets the image
  scaled up.
- Readback copies each full frame (about 30 MB at 3456x2234). If that turns out to cost frame rate, share an
  IOSurface between the two sides instead (EGL image to Metal texture).
- Missing on macOS: the Esc menu (Win32 + OpenGL; needs an SDL version), F6 recording, `renderer=vulkan`, the dump
  folder picker (use `game_dump=` or `--link`).
- Not tested with the game yet (no dump on the dev Mac). Untested: real game shaders on zink+KosmicKrisp, and frame pacing with vsync on the
  main thread.
