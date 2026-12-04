# Platforms

| System | Recompile | Run | Notes |
| --- | --- | --- | --- |
| Windows 10/11 x64 | yes | yes | OpenGL 4.3+, in-game Esc menu, SDL3 pads (PlayStation, Xbox, Switch Pro) |
| Linux x86_64 | yes | built, not yet played through (in WSL2 it stops before the first image, bug 34) | X11 backend (works under Wayland through XWayland), OpenGL 4.3+, in-game Esc menu, SDL2 pads |
| macOS (Apple Silicon) | builds | not played | SDL3 backend, OpenGL 4.6 from Mesa (zink on KosmicKrisp, needs macOS 26) or llvmpipe, SDL3 pads; no Esc menu, no `renderer=vulkan`; see below |

## Windows

```
python setup.py
python launcher/prepare.py --keys prod.keys --base base.nsp --update update-2.3.0.nsp
```

`setup.py` downloads GCC 16.2 (mingw-w64, conda-forge, sha256-checked) into `gcc/`. Any Python 3.9+ runs it; the
release package carries an embedded Python 3.14 for the Recomp Launcher (`setup.py --python`).

## Linux

```
sudo apt install build-essential cmake git nasm libx11-dev libgl-dev     # or your distro's equivalents
python3 setup.py
python3 launcher/prepare.py --keys prod.keys --base base.nsp --update update-2.3.0.nsp
```

`setup.py` uses the system's GCC, builds OpenH264 2.4.1 and Opus 1.5.2 from their pinned sources
(`tools/build_linux_libs.sh`) and gets SDL2 from PyPI's `pysdl2-dll` into `lib/`. To build the NSP extractor from
source it needs the .NET 10 SDK; the release package already has `tools/nsp_extract`.

The in-game Esc menu works on Linux too (keyboard, mouse, Back+Start on a pad). SDL2 (pads and audio) comes from the
system, or from the package's `lib/`. Not on Linux yet: SDL3 pads (SDL2 also covers DualSense) and F6 recording.
Tests: `SWR_BACKGROUND=1` shows no window (the game draws into an offscreen pbuffer).

## macOS (Apple Silicon)

```
brew install sdl3 cmake pkg-config mesa python3
python3 setup.py
python3 launcher/prepare.py --keys prod.keys --base base.nsp --update update-2.3.0.nsp
```

Status: the runtime and the game's C build, and the component tests pass (`tools/ci/test_arm64_helpers.py`,
`test_mac_pages.c`, `test_gl_provider.c`). The game itself has not been played on a Mac yet. Details: [`MACOS.md`](MACOS.md).

How the three old obstacles are handled:

1. **OpenGL 4.1.** The GL renderer needs 4.3 core. It runs on Mesa (Homebrew `mesa`) through EGL surfaceless: zink on
   KosmicKrisp (Vulkan on Metal, GL 4.6 on the GPU, macOS 26 or newer), llvmpipe (CPU, slow) as the fallback. MoltenVK
   doesn't work with zink. Frames are read back and shown through the SDL3 Metal renderer. `SWR_GL_PROVIDER` /
   `gl_provider=` picks the provider (`auto`, `native`, `mesa`, `zink`, `llvmpipe`).
2. **16 KB pages.** `runtime/plat.c` tracks the guest's 4 KB pages inside 16 KB host pages.
3. **arm64 host.** The generated C and the runtime use real acquire/release atomics (LDAR/STLR/LDAPR, DMB ld), no
   floating-point contraction (`-ffp-contract=off` on macOS) and native arm64 helpers
   (fmin/fmax/frecps/frsqrts, CRC32, 128-bit CAS).

Not on macOS: the in-game Esc menu, F6 recording, `renderer=vulkan` (the guest address range can't be reserved) and the
folder picker. Keyboard, SDL3 pads, audio (SDL3) and F11/Alt+Enter fullscreen work like on Linux and Windows.
Game builds made before this change recompile once in full on every platform, because `runtime/cpu.h` changed.
