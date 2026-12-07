# Recomp Launcher catalog submission (draft)

Form: https://recomplauncher.com/submit?platform=pc. Sign in with the GitHub account that owns the repo (Fulixts);
a free developer account (https://recomplauncher.com/dev) makes the review faster.

## Before submitting

- Upstream (ZabianGaming/OpenJamboree, formerly drewkellar) has been listed since 2026-12-02 as "OpenJamboree" (id
  `openjamboree`): base game 1.1.0, Windows only, and its page says online is not implemented. The catalog shows several
  recomps of one game together (Versions), so this fork goes in as another version of Super Mario Party Jamboree. It
  needs a name of its own (suggestion: "OpenJamboree Online"), and its page should say it is a fork and what it adds.
- The fork stays on update 2.3.0 (owner's decision, 2026-12-03). Upstream's issue #24 says 2.4.0 is the only update a
  Switch can still download, so only players who kept a 2.3.0 dump can build it. Say so on the page.
- Online between two real PCs works: on 2026-12-06 a Windows host and a friend on Linux played a whole party over
  ZeroTier (the friend dropped twice and rejoined, bug 44). The page can promise online play; say drops can still happen.
- 2026-12-07 attempt: "Look It Up" finds v0.3.11 with the three builds. Sending needs the owner signed in with GitHub
  (Fulixts) and an Email field filled by the owner. Screenshots: `catalog_1..4` (board dice roll, night gates, fish
  cage minigame, ice/cloud minigame).

## Step 1: your project

| Field | Value |
| --- | --- |
| Repo | https://github.com/Fulixts/OpenJamboree |
| Kind | Game port |
| Name | OpenJamboree Online (suggested; upstream already uses "OpenJamboree") |
| Made by | Fulixts (fork of ZabianGaming/OpenJamboree, formerly drewkellar; built on SwitchRecomp by MZ Labs) |
| Original console | Nintendo Switch |
| Copy players need | Super Mario Party Jamboree base game (.nsp, 0100965017338000) + update 2.3.0 (.nsp, v458752) + prod.keys, all dumped from their own Switch |
| Windows build | `OpenJamboree-v*-Windows-x64.zip` |
| Linux build | `OpenJamboree-v*-Linux-x64.tar.xz` (builds on the player's PC: needs gcc, g++, make, cmake, git, X11 and OpenGL headers) |
| macOS build | `OpenJamboree-v*-macOS-arm64.tar.xz` (builds; not played yet) |

One-line summary: Super Mario Party Jamboree 2.3.0 recompiled for PC, with online play between friends' PCs, built
from your own Switch dump.

## Step 2: Easy Setup

- Quick install: "It needs to be built or set up first". Steps:
  1. Pick your base game .nsp, the 2.3.0 update .nsp and your prod.keys.
  2. Easy Setup checks the copy, unpacks it and recompiles the game on your PC (20 to 40 minutes the first time).
  3. Play. Keep both .nsp files: new releases build again from them.
- Settings in the launcher: yes, Online play (Off, I host, Join the host on my network) through `config`/`settings` in
  `recomplauncher.json`. Everything else is in the in-game menu (Esc on Windows).
- "Check my repo" should find `recomplauncher.json` in the latest release.

## Step 3: details

Tags: Online, Multiplayer, Controller.

Features: online play between PCs over ZeroTier, Hamachi, Radmin VPN, Tailscale or the same home network, with one
player's game as the server (no outside server); joining by itself or by the host's IP, a connection test and a
Windows firewall fix in the menu; in-game settings menu (Esc / Share+Options); 1080p TV mode and internal resolution
up to 400%; skip the 3 minute opening; native PlayStation / Xbox / Switch Pro controllers (SDL3); game volume;
Brazilian Portuguese menu; 60 FPS lock; texture cache for shorter loads; Linux and macOS packages.

Page text: OpenJamboree Online is a fork of OpenJamboree, a static recompilation of Super Mario Party Jamboree: the
game's ARM64 code is translated to C and compiled into a native program on your own PC, and a runtime provides the
Switch services, the GPU (OpenGL), audio and video. This fork targets update 2.3.0 and adds online play: one player's
game stands in for the online servers and the friends join it over a virtual LAN (ZeroTier, Hamachi, Radmin VPN,
Tailscale) or the same home network. No game files, keys or firmware are included or downloaded: Easy Setup builds
everything from the copy you dumped from your own Switch.

AI: Yes, Code (the online play, launcher integration, in-game menu, controller support, setup and CI were written with
AI help).

Credits: SwitchRecomp by MZ Labs (AGPL v3); OpenJamboree by ZabianGaming (formerly drewkellar); Dear ImGui; SDL3;
LibHac; OpenH264; Opus; Mbed TLS; nghttp2.

## Pictures

- Icon: `docs/art/icon-512.png` and `docs/art/icon-1024.png` (our own art, not Nintendo's).
- Screenshots: 1 to 4 of the game running in the recomp, in a match (not a menu). Four were taken on 2026-11-28
  (local only, not in the repo: they show the game). F7 in game saves a full-resolution one to `captures/`.
- Backdrop 16:9 and logo: optional, the store can find art.
