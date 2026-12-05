# OpenJamboree

> **This fork** ([Fulixts/OpenJamboree](https://github.com/Fulixts/OpenJamboree), based on
> [drewkellar/OpenJamboree](https://github.com/drewkellar/OpenJamboree)) targets the **2.3.0 update** and adds:
>
> - **Recomp Launcher support** ([`recomplauncher.json`](recomplauncher.json)): pick your base game `.nsp`, the 2.3.0
>   update `.nsp` and your `prod.keys`, and the launcher's Easy Setup unpacks, checks and builds the game
>   ([`launcher/prepare.py`](launcher/prepare.py), [`tools/nsp_extract`](tools/nsp_extract)).
> - **In-game menu on Esc** (Share + Options / View + Menu on a pad): picture quality (TV 1080p / handheld 720p,
>   internal resolution up to 400%), dynamic resolution, shadows, 60 FPS lock, V-Sync, language (Português do Brasil
>   included), fullscreen, quit ([`runtime/menu.cpp`](runtime/menu.cpp), Dear ImGui).
> - **Skip the 3 minute opening**: a 1 second cut of your own movie, through a LayeredFS-style romfs layer
>   ([`launcher/trim_intro.py`](launcher/trim_intro.py), `runtime/svc_fs.c`).
> - **PlayStation, Xbox and Switch Pro pads natively** through SDL3 (DualSense tested).
> - **Texture cache on disk**: ASTC textures converted for the PC are kept, so loads are much shorter from the second time.
>
> - **Online between PCs over ZeroTier, Hamachi, Radmin VPN, Tailscale or the home network**, no server: one player's game hosts (Mario Party > Todo o mundo). The Esc
>   menu's Network tab turns it on, lists the players on the network and joins a host with "Join" or by itself
>   ("Automatic"); it also says whether the host answers and whether the Windows firewall lets the game in, with a
>   button that allows it. In the Recomp Launcher: the game's page, Online play
>   ([`.agents/docs/online-network.md`](.agents/docs/online-network.md)).
>
> Next: **mods** (romfs layers).
> Development happens on `main`, built by CI on Windows and Linux ([`build.yml`](.github/workflows/build.yml)).

An unofficial native PC port of **Super Mario Party Jamboree** (Nintendo Switch, v1.1.0) made by static
recompilation. The game's ARM64 code is translated to C and compiled into a Windows module on your own PC; a runtime
provides the Switch OS services, the GPU (as OpenGL), audio and video.

**You need your own dump of the game.** This repository contains no game code, assets, keys or firmware, and it never
downloads any. Everything the game needs is read from your dump at build time and run time, and the dump is never
copied into or merged with the project.

Built on **SwitchRecomp by MZ Labs** (AGPL v3), with fixes for this game. See [`NOTICE.txt`](NOTICE.txt).

## Status

| Area | State |
| --- | --- |
| Boot, intro movie, title screen | works |
| Saves | created and loaded; intro skippable once a save exists |
| Menus, Party Plaza hub, tutorial, balloon tour, mode list | works |
| Boards | all seven load and play their first turn; Mega Wiggler's Tree Party plays further (minigame and back, autosave), 55-60 FPS. Full 10-turn parties not played through yet |
| Minigames | 107 of 112 played to the results in Minigame Bay (the other 5 are locked on the test save) |
| Online (ZeroTier, Hamachi, Radmin, Tailscale, LAN) | "Automatic" in the Esc menu's Network tab picks the host by itself. Mario Party > Todo o mundo matched two real PCs, Windows and Linux (bugs 37 and 38); the plaza PC's rooms don't work online yet. Two copies on one PC play full online parties; not yet tried between two real PCs, on Linux or on macOS. The adapter is picked by itself; Tailscale/WireGuard need one friend's IP in `lan_peers=`. The Esc menu (Windows and Linux) lists players, joins a host and tests the connection, and on Windows fixes the firewall; on macOS use the Recomp Launcher's Online play setting, or online=1 and online_host=auto (or the host's IP) in the .ini |
| Fast-forward | F8 cycles 1x, 2x and 4x on OpenGL. Actual speed depends on the scene and hardware |
| Motion minigames | play as one Joy-Con: press F9, then the right stick (IJKL) tilts and O shakes |
| Dialogs, text, dice counters, character previews | render (they were clipped away before) |
| Party Plaza flyover | continuous paving and softer fountain highlights on Windows OpenGL |
| Board spaces | render along the paths |
| Minigame select | roulette over the board (bonus, 1 vs 3, 2 vs 2 and 4-player rounds seen) |
| Button prompts | Follow the active Xbox or Nintendo Switch Pro Controller on Windows OpenGL, including the board turn menu and balloon destination selector |
| macOS (Apple Silicon) | builds, component tests pass; not played with the game (no dump on the dev Mac) |
| Known issues | first entry to some boards stalls for a few seconds; occasional small lag spikes; full parties and board events still to test (see the playtest log in the port notes) |

Full notes, every bug with its cause and fix, and the plan: [`docs/JAMBOREE_PORT.md`](docs/JAMBOREE_PORT.md).

## What you need

- Windows 10/11 x64 or Linux x86_64, a GPU with OpenGL 4.3+ (tested on NVIDIA RTX 4060 Ti and RTX 3060).
- Or an Apple Silicon Mac (macOS 26 for the GPU path; builds, not played yet): see [`docs/MACOS.md`](docs/MACOS.md).
- Your own Super Mario Party Jamboree with the 1.1.0 update, dumped from your own Switch, with `exefs/` and `romfs/`
  extracted using your own keys.

## Setup

The easy way: the **Recomp Launcher** (download a release, Easy Setup asks for the files below).

By hand, on Windows or Linux (Python 3.9+; Linux also needs its build packages, see [`docs/PLATFORMS.md`](docs/PLATFORMS.md)):

```
python setup.py
python launcher/prepare.py --keys prod.keys --base <base game>.nsp --update <update 2.3.0>.nsp
```

1. `setup.py` gets the compiler and libraries for your system and builds the runtime. Nothing goes on the system.
2. `prepare.py` unpacks your NSPs with your keys into `data/dump`, checks that it is the 2.3.0 code, recompiles it
   (10 to 30 minutes the first time) and makes the 1 second opening for "skip intro".
3. Start `games/SuperMarioPartyJamboree.exe` (Linux: `games/SuperMarioPartyJamboree`).

Already have `exefs/` and `romfs/` extracted? `python switchrecomp.py <that folder> --link` recompiles it directly.
macOS (Apple Silicon): `brew install sdl3 cmake pkg-config mesa python3`, then the same two commands; the game is
`games/SuperMarioPartyJamboree`. It builds but has not been played yet, and it has no Esc menu or F6 recording yet:
[`docs/MACOS.md`](docs/MACOS.md).

Saves go to `games/<Game>_data/save/`. Controls and options: [`README.txt`](README.txt) (F1 in game shows the keys).
Keyboard: arrows = D-pad, WASD = left stick, IJKL = right stick, U/O = stick clicks, X/Space = A, Z = B, C = X, V = Y,
Q = L, E = R, Enter = +, Backspace = -. Change any of them, and any controller button (Xbox, PlayStation, Switch), in the Esc menu's Controls tab (or
`[Keyboard]` and `[Controller]` in the .ini). The Esc menu works with a controller too: up/down rows, left/right values,
A selects, LB/RB tabs, B closes; View + Menu (Share + Options) opens it. F9 switches player 1 between a Pro Controller and one Joy-Con (motion games).
A confirms the selected Dice Block or balloon destination, X opens Look Around, and Y opens Board.
`pad_buttons=1` forces Switch positions on any controller.
F3 saves a screenshot, F5 traces a frame, F6 records video, F7 captures a full-resolution PNG, and F8 changes play
speed on OpenGL (the window title shows the speed target; starting a recording returns it to 1x).
Esc opens the in-game menu; quitting is a button there.

If F1 lists F8 as a screenshot shortcut, the game is launching an older runtime. Update the game executable
with the rebuilt runtime as described in the [developer guide](DEVELOPER_GUIDE.md#2-building).

## Never commit or share

The `.gitignore` blocks these, but check `git status` before every push:

- the dump (`exefs/`, `romfs/`, `control.nacp`, any `.nsp/.xci/.nca/.nso/.nro`), keys, firmware
- anything under `games/`: the built game, `*_code.dll`, `*_build/` (the game's code as C), `*_data/`, saves
- shader caches, captures, screenshots, logs, `threads.txt`, `.hints`, the `_work/` symbol caches
- tokens or credentials of any kind

## Credits and licence

- SwitchRecomp by MZ Labs: recompiler, runtime and tools, AGPL v3 with the additional terms in `NOTICE.txt`. The
  SwitchRECOMP startup screen and notice stay as they are.
- Third-party components keep their own licences (listed in `README.txt` and next to each component).
- Upstream SwitchRecomp readme: [`docs/SWITCH2RECOMP_README.md`](docs/SWITCH2RECOMP_README.md).

Not affiliated with or endorsed by Nintendo. Super Mario Party Jamboree and all related names are trademarks of
Nintendo. This project contains none of Nintendo's code or assets.
