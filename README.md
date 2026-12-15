# OpenJamboree

> **This fork** ([Fulixts/OpenJamboree](https://github.com/Fulixts/OpenJamboree), based on
> [drewkellar/OpenJamboree](https://github.com/drewkellar/OpenJamboree)) targets the **2.3.0 update** and adds:
>
> - **Recomp Launcher support** ([`recomplauncher.json`](recomplauncher.json)): pick your base game `.nsp`, the 2.3.0
>   update `.nsp` and your `prod.keys`, and the launcher's Easy Setup unpacks, checks and builds the game
>   ([`launcher/prepare.py`](launcher/prepare.py), [`tools/nsp_extract`](tools/nsp_extract)). At 45% it analyzes
>   the game, then reports generated chunks, compiled files and linking. For Windows hybrid laptops, the game
>   requests the high-performance GPU; the runtime log's OpenGL line identifies the GPU actually used.
> - **In-game menu on Esc** (Share + Options / View + Menu on a pad): picture quality (TV 1080p / handheld 720p,
>   internal resolution up to 400%), dynamic resolution, shadows, 60 FPS lock, V-Sync, language (Português do Brasil
>   included), fullscreen, quit ([`runtime/menu.cpp`](runtime/menu.cpp), Dear ImGui).
> - **Skip the 3 minute opening**: a 1 second cut of your own movie, through a LayeredFS-style romfs layer
>   ([`launcher/trim_intro.py`](launcher/trim_intro.py), `runtime/svc_fs.c`).
> - **PlayStation, Xbox and Switch Pro pads natively** through SDL3 (DualSense tested).
> - **Texture cache on disk**: ASTC textures converted for the PC are kept, so loads are much shorter from the second time.
> - **Optional shader preparation**: setup collects shader inputs from your own dump. To prepare them before playing,
>   run `python launcher/prepare.py --precompile-shaders` from the installation folder. It can restore missing inputs
>   from your local dump without rebuilding the game. The driver step tries for up to five minutes;
>   unsupported drivers skip this step. You can play without it; the game still compiles missing shaders as needed.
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
| Online (ZeroTier, Hamachi, Radmin, Tailscale, LAN) | "Automatic" in the Esc menu's Network tab picks the host by itself. Mario Party > Todo o mundo matched two real PCs, Windows and Linux (bugs 37 and 38). A whole party was played between a Windows host and a Linux friend (2026-12-06; the friend dropped twice and the party went on, bug 44); not yet tried on macOS. See [Playing online with friends](#playing-online-with-friends). The adapter is picked by itself; Tailscale/WireGuard need one friend's IP in `lan_peers=`. The Esc menu (Windows and Linux) lists players, joins a host and tests the connection, and on Windows fixes the firewall; on macOS use the Recomp Launcher's Online play setting, or online=1 and online_host=auto (or the host's IP) in the .ini |
| Fast-forward | F8 cycles 1x, 2x and 4x on OpenGL. Actual speed depends on the scene and hardware |
| Motion minigames | play as one Joy-Con: press F9, then the right stick (IJKL) tilts and O shakes |
| Dialogs, text, dice counters, character previews | render (they were clipped away before) |
| Party Plaza flyover | continuous paving and softer fountain highlights on Windows OpenGL |
| Board spaces | render along the paths |
| Minigame select | roulette over the board (bonus, 1 vs 3, 2 vs 2 and 4-player rounds seen) |
| Local multiplayer | one controller per player on Windows and Linux (from upstream 1.0.6), one Joy-Con each in motion minigames; not yet checked with real controllers |
| Widescreen | 16:10, 21:9, 32:9 or the window's shape in the Esc menu's Graphics tab, HUD kept at its shape (OpenGL); not yet played |
| Button prompts | Follow the active Xbox or Nintendo Switch Pro Controller on Windows OpenGL, including the board turn menu and balloon destination selector |
| Problem reports | a crash or fatal error asks "Open a GitHub issue with this error?" and a failed setup prints the link: a prefilled issue (your user name, home folder and nickname removed) that only your own Submit sends. A graphics-driver report can show a known queued operation and whether the worker was in the automatic check after it, not arguments or a diagnosis. Checked on Windows; the Linux question (zenity/kdialog) not run yet |
| macOS (Apple Silicon) | builds, component tests pass; not played with the game (no dump on the dev Mac) |
| Known issues | first entry to some boards stalls for a few seconds; occasional small lag spikes; full parties and board events still to test (see the playtest log in the port notes) |

Full notes, every bug with its cause and fix, and the plan: [`docs/JAMBOREE_PORT.md`](docs/JAMBOREE_PORT.md).

## What you need

- Windows 10/11 x64 or Linux x86_64, a GPU with OpenGL 4.3+ (tested on NVIDIA RTX 4060 Ti and RTX 3060).
  On WSL2, see [how to verify the active graphics adapter](docs/PLATFORMS.md#linux) if the game is unusually slow.
- Or an Apple Silicon Mac (macOS 26 for the GPU path; builds, not played yet): see [`docs/MACOS.md`](docs/MACOS.md).
- Your own Super Mario Party Jamboree base game and its 2.3.0 update (.nsp), plus your `prod.keys`, dumped from your own Switch.

## Setup

The easy way: the **[Recomp Launcher](https://recomplauncher.com)** (it installs a release, and Easy Setup asks for
the files below). The release zip has no `.exe` to double-click: the game exe is built on your PC. Without the
launcher, unzip it and run `python\python.exe launcher\prepare.py ...` (the second command below) in that folder.

If **Getting the compiler** stops with **HTTP 451**, the download request was declined for legal reasons.
Setup cannot complete that download. The status alone does not identify the policy, country, or who applied it.

By hand, on Windows or Linux (Python 3.9+; Linux also needs its build packages, see [`docs/PLATFORMS.md`](docs/PLATFORMS.md)):

```
python setup.py
python launcher/prepare.py --keys prod.keys --base <base game>.nsp --update <update 2.3.0>.nsp
```

1. `setup.py` gets the compiler and libraries for your system and builds the runtime. Nothing goes on the system.
2. `prepare.py` unpacks your NSPs with your keys into `data/dump`, checks that it is the 2.3.0 code, recompiles it
   (10 to 30 minutes the first time) and makes the 1 second opening for "skip intro".
3. Start `games/SuperMarioPartyJamboree.exe` (Linux: `games/SuperMarioPartyJamboree`).

After moving the library or losing extracted data, rerun `prepare.py` with the original inputs.
If the binaries are current it can repair the path or restore the data without recompiling.

Already have `exefs/` and `romfs/` extracted? `python switchrecomp.py <that folder> --link` recompiles it directly.
macOS (Apple Silicon): `brew install sdl3 cmake pkg-config mesa python3`, then the same two commands; the game is
`games/SuperMarioPartyJamboree`. It builds but has not been played yet, and it has no Esc menu or F6 recording yet:
[`docs/MACOS.md`](docs/MACOS.md).

Saves go to `games/<Game>_data/save/`. Controls and options: [`README.txt`](README.txt) and the Esc menu (F1 does nothing).
Keyboard: arrows = D-pad, WASD = left stick, IJKL = right stick, U/O = stick clicks, X/Space = A, Z = B, C = X, V = Y,
Q = L, E = R, Enter = +, Backspace = -. Change any of them, and any controller button (Xbox, PlayStation, Switch), in the Esc menu's Controls tab (or
`[Keyboard]` and `[Controller]` in the .ini). The Esc menu works with a controller too: up/down rows, left/right values,
A selects, LB/RB tabs, B closes; View + Menu (Share + Options) opens it. F9 switches every player between a Pro Controller and one Joy-Con (motion games).
A confirms the selected Dice Block or balloon destination, X opens Look Around, and Y opens Board.
`pad_buttons=1` forces Switch positions on any controller. On Windows and Linux each controller is its own player, in the order
they connect (player 1 also has the keyboard); `multi_controller=0` makes every controller player 1.
F3 saves a screenshot, F5 traces a frame, F6 records video, F7 captures a full-resolution PNG, and F8 changes play
speed on OpenGL (the window title shows the speed target; starting a recording returns it to 1x).
Esc opens the in-game menu; quitting is a button there. Every shortcut key can be changed in the Esc menu's Controls
tab (Shortcuts), along with the mouse on the right stick (Windows); the Graphics tab has the aspect ratio (16:9, 16:10,
21:9, 32:9 or the window's shape), texture filtering, the FPS limit (30, 60, 90, 120 or unlimited), an FPS counter and
frame generation (off, up to 60 or 120; needs your own Lossless.dll, pauses in online play, the game itself stays at 60).

Optional OpenGL first-visit test: set `SWR_ASYNC_TEXTURE_CACHE=1` **for the game process** to let a worker
write newly converted BC3 textures to disk. Unset it to restore synchronous writes. This does not change
your saves, precompile shaders, or increase the frame-rate target. [Details and limits](docs/JAMBOREE_PORT.md#4-diagnostic-switches-added).

## Playing online with friends

One player's game is the server; nobody needs a Nintendo account or an outside server. Tested 2026-12-06: a Windows
host and a friend on Linux played a whole party over ZeroTier.

Nextendo is a separate service, not an option in this build. See the [Nextendo integration research](docs/NEXTENDO.md).

1. **Everyone installs the game** (Recomp Launcher or Setup above), from their own dump. Use the same release on every PC.
2. **Put everyone on one network.** Easiest is ZeroTier: one person creates a free network at
   [my.zerotier.com](https://my.zerotier.com), everyone installs ZeroTier and joins its network ID, and the creator ticks
   "Auth" for each member. The game also supports a home LAN, Radmin VPN, Hamachi, Tailscale and WireGuard
   ([details](.agents/docs/online-network.md#which-virtual-lan-no-server-of-ours-anywhere)); this is not a fresh
   end-to-end test of every VPN. If broadcast discovery is unavailable, set **Friends' IPs** to the other PC's
   private overlay IPv4 on both ends, then restart. On recognized non-broadcast Tailscale/WireGuard interfaces
   one end can learn the other. **Join by IP** can target the host directly.
   With a known host/friend, Automatic uses the OS route to choose the adapter. The host connection test below is
   more useful than a ping alone: it checks whether the game's service answers.
3. **Turn online on in every game.** Esc (or Share + Options) > **Network** tab: **Online** on, **Who hosts: Automatic**,
   and type your **Nickname**. Automatic picks a host by itself; the **Players on the network** list shows who is in.
   In the Recomp Launcher you can set the same on the game's page: **Online play > Automatic**. macOS has no Esc menu
   yet: put `online=1` and `online_host=auto` in `games/SuperMarioPartyJamboree.ini`.
4. **Windows firewall (host).** If the Network tab says the firewall blocks the game, press **Allow the game in the
   firewall** and accept Windows' prompt. Linux with `ufw` on: `sudo ufw allow in on zt+`.
5. **Check the link.** The friends press **Test the connection to the host**; it should say the host answers.
6. **Play.** Everyone goes to **Mario Party > Todo o mundo** (online) within 2 minutes of each other. The game puts you
   in one room, fills the empty seats with CPUs and starts the party.
7. **If someone drops**, the party is not lost: go back in the same way and the game offers to continue where you
   stopped.

Problems: send the host `games/SuperMarioPartyJamboree.log` and `SuperMarioPartyJamboree.prev.log` (the run before)
from the PC that had them.

## Reporting a problem

Something wrong with the Recomp Launcher (Easy Setup, update, launch) or the game? Open an issue with the
**[Recomp Launcher problem form](https://github.com/Fulixts/OpenJamboree/issues/new/choose)**. Never attach
`prod.keys`, `.nsp` or game files.

**Windows graphics crashes:** A report forwarded from Recomp Launcher may show only the end of the log.
If there is already an OpenJamboree issue for that session, add missing details there instead of filing a duplicate.
If the game's own report preview for that failed session is still available, use it to check the fields below.
Otherwise, read that session's existing `SuperMarioPartyJamboree.log` locally, if you still have it. Share only:

- The graphics driver version, if listed on the `OpenGL:` line (not just the OpenGL API version).
- The driver DLL name and its `+offset`: the `Driver:` field under **Graphics crash details**, or the name and
  relative offset on the `in …dll +…` line for that graphics-driver crash. Do not copy memory addresses.
- The `OpenGL worker phase:` value only if it was recorded. Older builds may not have this field.

Leave missing fields unknown; an access violation alone does not identify a driver fault. Do not rerun the game
or attach the full log or a crash dump for this report, even if the launcher offers to do so.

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
