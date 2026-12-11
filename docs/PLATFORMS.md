# Platforms

| System | Recompile | Run | Notes |
| --- | --- | --- | --- |
| Windows 10/11 x64 | yes | yes | OpenGL 4.3+, in-game Esc menu, SDL3 pads (PlayStation, Xbox, Switch Pro) |
| Linux x86_64 | yes | WSLg hardware reached board and minigame on one RTX 3060, below 60 FPS | X11 backend (works under Wayland through XWayland), OpenGL 4.3+, in-game Esc menu, SDL2 pads |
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

### WSL2: distinguish a hardware adapter from software OpenGL

For the graphical Linux executable, from the installation directory:

```sh
GALLIUM_DRIVER=d3d12 MESA_D3D12_DEFAULT_ADAPTER_NAME=NVIDIA SWR_WSL_REQUIRE_GPU=1 ./games/SuperMarioPartyJamboree
```

Use a substring of **your adapter's name** instead of `NVIDIA` (or omit the adapter-name variable to accept any recognized
Mesa D3D12 hardware adapter). These variables apply to this launch only. The guard checks the running GL context and an
already-open WSL GPU bridge in the same process. Once that check runs, it exits with status 2 if it finds software rendering, cannot verify the
hardware path, or finds a different adapter. A missing/unknown renderer is not proof of software rendering. This is an
opt-in check for the Mesa D3D12 OpenGL path on recognized WSL2 kernels, not a Vulkan/headless or generic Linux GPU detector.
Omit `SWR_WSL_REQUIRE_GPU` or set it to 0 to keep normal behavior. No system settings change.

WSLg gets the vendor display driver from Windows. Do not install a Linux NVIDIA display driver in the guest for this game.
See [Microsoft's WSLg GPU selection](https://github.com/microsoft/wslg/wiki/GPU-selection-in-WSLg) and the
[NVIDIA WSL guide](https://docs.nvidia.com/cuda/wsl-user-guide/index.html#step-1-install-nvidia-driver-for-gpu-support).
On one WSLg/Mesa D3D12 RTX 3060, the game identified the hardware and played, but active board/minigame samples still
measured about 11–14 native FPS. A positive check is not a speed improvement.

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
