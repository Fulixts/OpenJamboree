# Super Mario Party Jamboree (Switch 1, v1.1.0, title 0100965017338000): PC port notes

Working log and spec for the static recompilation of Jamboree with Switch2Recomp 0.4.1 (MZ Labs).
The runtime source in `runtime/` is patched here; every change is in git (`git log` in this folder).

## 1. Status

Last updated 2026-12-14. Keep this table current with every change (see `AGENTS.md`).

| Area | State |
| --- | --- |
| Boot, loading screen | Windows gets to the opening artwork sooner with a populated shader cache (bug 67); brief white transitions are still visible |
| Recompiled CPU: pairwise float add and word interleaves | FADDP .2S uses the hardware instruction on Apple Silicon and a static helper elsewhere. ZIP1/2 .2S/.4S retain their static templates on every host. The [regression procedure](../REGRESSION.md#static-faddpzip-vector-lanes) distinguishes a measured board-HUD gain from a sustained gameplay floor. |
| Graphics cards | tested on NVIDIA. AMD: upstream 1.0.5's crash fixes taken (bug 42), but recent AMD cards still crash inside the driver about 3 s in (bug 54: large draw batches now retain their source buffers until readback just like small ones; the crash signature still occurs on v0.4.15 and needs AMD validation; logs can name known queued OpenGL operations from the running build, not the cause). First AMD player report (RX 6600, 2026-12-07): runs, with low FPS and some textures wrong; no log yet. AMD on Windows now uses driver exclusive mode like Intel (bug 61: an RX 6800 XT hung at the title). Laptops with two GPUs ask the driver for the dedicated one (bug 59) |
| Widescreen | 16:10, 21:9, 32:9 or the window's shape from the Esc menu (Graphics), applied live, HUD kept at its shape (bug 47), on Windows and Linux. OpenGL only: with renderer=vulkan or eden the picture stays 16:9 (bug 50). Not yet played by the owner |
| Setup from the Recomp Launcher | an unpacking failure now says why (keys, disk full, damaged .nsp, permission) instead of `exit 3762504530` (bug 48). The Windows zip has no exe of its own: `README.txt` opens with how to start it, and packaging fails without the files the launcher runs (bug 53). The setup step writes `games/setup.log`, so a failed setup's report carries a log (bug 55). While checking inputs, setup.log identifies which package the reader is checking (bug 71). |
| Problem reports | a fatal error or crash asks to open a prefilled GitHub issue (log excerpt scrubbed of user name, home folder and nickname), a failed setup prints the link. Graphics-driver reports include a known queued operation and can identify its automatic post-call check if sampled there; no raw queue data. Posting needs the player's own Submit (bug 62). Checked on Windows in background runs and via the print-only CLI on Linux; browser Submit not tested. Normal empty nonblocking UDP receives no longer crowd the log (bug 70). |
| On-screen text | some sentences drawn with letters missing now and then (bug 43, open) |
| White screen freeze after the loading screen | **fixed** (bug 1) |
| Freeze after alt-tabbing from fullscreen | **recovery added** (bug 58), owner check M19: after 6 s with no image and no GPU submits, the mutex heal also hands over mutexes whose owner is blocked in a wait, breaking the stuck nn::async worker cycle from the 2026-12-08 logs |
| Intro movie (bq_op.mp4, H.264 via NVDEC → OpenH264) | 60 FPS source, ~3 min 16 s, unskippable on first boot (same as console). See bug 24 for measured playback. |
| Title screen ("Press L+R") | renders, music plays (SM_BGM_TITLE) |
| Title screen load | **fixed** (bug 3): no stall, balloon characters no longer black |
| Pressing L+R at the title | **fixed** (bug 4): save is created, player-count screen, Party Plaza hub |
| Saves | `bqSaveData`, `bqSaveData2` written to `<name>_data/save/user/`; intro skippable (+) once a save exists |
| Menus | player count, character select (3D preview), Party Plaza hub (walk, talk, Toad's tutorial), balloon tour and mode list (`menu01.nro`), party rules, opponent/board setup |
| Boards | all seven load and play their first turn (section 9). Mega Wiggler's Tree Party (`bd01.nro`) plays further: intro, dice/items/board menu, HUD, CPU turns, minigame and back, autosave, 55-60 FPS. Full 10-turn parties not played through yet |
| CPU estimate in rebuilt game code | The 384-entry reciprocal-square-root table gave a small gain at a fixed Windows board camera. Moving turns still dipped below 60 FPS; see the December 10 playtest below. |
| Minigames | **107 of 112** played from practice to the results in Minigame Bay (section 10); the other 5 are locked on the test save. Sandwiched also played inside a party, back to the board |
| Fast-forward | The owner confirmed fast-forward works on the updated OpenGL runtime. Heavy scenes in the opening fell short of the targets |
| Motion minigames (25) | **fixed** (bug 19): play as one Joy-Con with F9; right stick tilts, O shakes. Feel still to be checked by the owner (M10) |
| New party | works: party rules tutorial (scroll with the D-pad), board and settings, turn order, first turn, autosave |
| Pause menu on the board | works (Resume, exit to the balloon or plaza with its confirmation) |
| Pre-game shader cache | optional, local, for the current OpenGL driver. Setup can repair missing seed inputs without rebuilding. Windows and Linux/llvmpipe passed a synthetic driver cold/warm test; the tested WSLg D3D12 driver had no program binary formats and skipped it (bug 52) |
| Load hitches | OpenGL texture preparation is faster (bug 26). On NVIDIA, cold shader compiles no longer hold up the GL thread (bug 32). A new install now gets the game's ~12,000 shader programs from the player's own dump at setup and precompiles them in the background while playing; with them compiled, a cold board route skips 98% fewer draws (the black assets) and has 3x fewer slow frames (bug 52). The full background precompile takes ~25 min of play on an RTX 3060. Multi-second gaps with no shader pending remain on first board entry (texture and asset loading, section 9) |
| Party Plaza paving and fountain | **fixed** upstream and taken into the fork (bug 30): continuous paving, softer fountain highlights |
| Save dates | **fixed** (bug 6): parties were dated 12/31/1969 |
| Mode list backdrop | not reproduced: the gray panel seen there is the game's own Offline Data dialog |
| Reading the user's dump in place | works (`game_dump=`), nothing copied |
| Building the native runtime | Setup and the Windows playtest updater compile runtime sources in parallel, bounded at eight workers; the installed executable is unchanged on build failure. This is build time only (see the [build notes](../DEVELOPER_GUIDE.md#building-the-native-runtime)). |
| Windows Easy Setup compiler | both builds use the installed GCC rather than a similarly named driver from PATH (bug 68); an HTTP 451 during compiler download stops setup with the status, without retry (bug 69) |
| Setup after moving or losing game data | on a setup retry, a current build can recover its data or relink a verified local dump without recompiling; not a scan on every Play (bug 66) |
| Dialog boxes, text bubbles, dice counters | **fixed** (bug 7): they were clipped away. Coin change popups ("-5" when buying at the shop) show too |
| Characters missing (Mario in character select and on the board) | **fixed** with bug 7: all previews render |
| Title movie / attract cutscene choppy | **fixed** (bug 8): the video texture now updates every decoded picture |
| Board spaces | **fixed** (bugs 9 and 10): the spaces along the paths show, near and far |
| Results star graph | **fixed** (bug 17) |
| Minigame Bay sea | **fixed** (bug 18): no more black stripes |
| Input | Windows picks the active Xbox, PlayStation or Switch Pro Controller through SDL3, with XInput fallback. A confirms Dice Block, X opens Look Around, and Y opens Board. `pad_buttons=1` forces Switch positions. Every controller button can be rebound in the Esc menu (`[Controller]` `pad_*=`, Windows and Linux; bug 39). F9 switches every player to one Joy-Con. Local multiplayer on Windows and Linux: one controller per player, in connection order (bugs 46 and 49; `multi_controller=0` for the old behaviour); in motion minigames every player holds one Joy-Con (bug 51) |
| Button prompts | Windows OpenGL follows the active controller for the shared face-button glyphs and balloon destination icons (bugs 11 and 22) |
| Minigame select background | worked around (bug 12): the board shows behind the list instead of black; the real cause is open |
| Esc | no longer quits on a tap: hold it 1.5 s (the title bar says so). The Esc menu (English, bigger, redesigned on 2026-12-05) is driven like a console settings screen by keyboard, mouse or controller, and shows the mouse arrow in fullscreen too (bugs 36, 39). Since 2026-12-07 it also has everything upstream's F1 panel had: texture filtering, FPS limit 30/60/90/120/unlimited, FPS counter, frame generation off/up to 60/120 (bug 57), 25-400% resolution with the size it renders at, smooth audio slowdown, mouse on the right stick (Windows) and rebindable shortcut keys. F1 does nothing (the old Windows controls window and the Linux/macOS F1 help are gone) |
| Keyboard keys and controller buttons | the Esc menu's Controls tab is a table: each Switch button, its keyboard keys and its controller button, drawn for the controller in use (Xbox, PlayStation 4/5, Switch). Select a row and press the new key or controller button. Saved as `key_*=` in `[Keyboard]` and `pad_*=` in `[Controller]`; Windows and Linux (Linux only compiled) |
| Audio | audren mixer runs (DSP-ADPCM voices, BFSTM streams); a stalled output device no longer freezes the game (bug 20). Not checked by ear |
| Background test evidence | Explicit milestone screenshots, bounded automatic captures, and cleanup for finished replays (bug 23) |
| Local Windows playtest builds | `_work/playtest-build.ps1` installs a successful build when the game is closed and stages it while the game is running |
| macOS (Apple Silicon) | CI builds the SDL and headless runtimes. The arm64 helper test (494 instructions bit-exact), page test and GL provider test pass. The launcher recognizes the optional shader CLI in the installed arm64 runtime (bug 52). **Not played**: no dump on the dev Mac. `docs/MACOS.md` |
| Linux (X11) | played through on a real Linux PC with an NVIDIA GPU (RTX 3060, driver 620) inside a Wolf/Docker streaming container: boot, title, menus and an online party over ZeroTier with a Windows host, at 60 FPS, on a local build with bug 37's fix (the black-screen freeze and the lobby). Main only got that fix for Linux on 2026-12-06: v0.3.6 to v0.3.9 had it in the Windows code by mistake. the release package sets the game up again (bug 33: 15 min on 16 threads in WSL2). The Esc menu now builds and runs on Linux too (keyboard, mouse, Back+Start on a pad; Esc no longer quits there), SDL2 comes from the package's `lib/` when the system has none, and `SWR_BACKGROUND=1` shows no window. In the old WSL2 software case it stopped before its first image (bug 34). WSLg on one verified RTX 3060 reached board/minigame at ~11–14 native FPS; an opt-in hardware check is available |
| Nextendo Network | [Integration research](NEXTENDO.md), not implemented. Existing private LAN/VPN play does not use Nextendo accounts. |
| Multiplayer between PCs | **First party between two real PCs** (2026-12-04, owner on Windows, friend on Linux in Docker, ZeroTier): matched through Mario Party > Todo o mundo (random search, two CPUs filled the room), then the friend dropped at the turn-order dice roll (bug 38, cause not found; the log was lost). On 2026-12-05, after the Linux thread-stack fix (bug 37), the same kind of party with a Linux friend in a Wolf/Docker container played through. `online_host=auto` now picks the host by itself (bug 38 section). Earlier: online (host's game as the server) plays full parties with two copies on one PC over ZeroTier. Adapter detection now covers Hamachi, Radmin VPN, Tailscale and WireGuard, networks without broadcast and the Linux socket options (bug 27). A friend can join without the host's IP (`online_host=auto`), the friend's game tests that the host answers, the host's game checks the Windows firewall and can fix it (bug 28), and each install is its own online account (bug 29). 2026-12-06: a whole party between the owner (Windows host) and a friend on Linux over ZeroTier; the friend dropped twice and rejoined, and the party went on (bug 44). Not tested with any VPN other than ZeroTier, nor on macOS. Local wireless (ldn) is implemented but has never been seen in use by this game version. Plaza PC groups (2026-12-05, bug 40): the friend sees the host's group, joins and stays in it, and the party starts from the group and plays round 1 (two copies on one PC); a two-PC run is not checked yet. Minijogos dinâmicos needs Joy-Con motion, so leave it off. 2026-12-08: a friend's game left open idle in the plaza blocked the auto election (bug 56); an undecided peer idle over a minute no longer counts in the vote |
| Owner checks | M1-M10, M12 and M13 pending. The owner confirmed M11 on the updated runtime (section 7) |

Fastest path to a board with a save (keys): + skips the intro, Q+E at the title, A through the plaza, then in the
balloon pick Mario Party; ~2.5 min from launch. With `_work/run.ps1`: `-Keys` = `12:0x0D@500,22:0x51+0x45@500,
26:0x51+0x45@500`, then `0x20` (A) every 3 s from 34 to 100 s, `104:0x28,108:0x5A,114:0x5A`, then A every 4 s.
With a party in progress the menus are shorter: A every 3 s from 34 s resumes it (board at ~70 s) and keeps playing
turns and minigames. Don't send + (Enter) on the board: it opens the pause menu. The path depends on the save, so
check screenshots rather than trusting a fixed schedule.

Keyboard (runtime defaults, changeable in the Esc menu's Controls tab or `[Keyboard]` in the .ini): arrows = D-pad,
WASD = left stick, X/Space = A, Z = B, C = X, V = Y, Q = L, E = R, 1 = ZL, 3 = ZR, Enter = +, Backspace = -. The title
needs L+R = **Q+E together**. Test scripts assume these defaults.

## 2. Bugs

### Bug 1: white screen after the loading screen (fixed)
- Symptom: loading screen, then white window forever. Log: `6 s without a new image`, GL thread stuck in
  `glCompressedTexSubImage*`, compile thread stuck "loading a cached shader".
- Evidence: an external stack dump (`_work/stackdump.c`) showed one NVIDIA driver thread deep in recursion (its GLSL
  compiler) while every other GL thread waited on the driver's global SRW lock. Compiling each dumped shader alone
  (`_work/glcompile.c`) found two fragment shaders (`5e9b4b7872bf24a6`, `dccc83b42d9056a8`) that never finish (> 20 s).
- Cause: they use an indirect branch (`BRX`, a switch jump table). The translator finds the table through the `LDC`
  that loads it, but looked only 8 instructions back. Jamboree loads it ~30 instructions earlier, so the translator
  made every instruction a `case` of a `while(true){switch(pc)}` loop (1211 cases), which NVIDIA can't structure.
- Fix (`runtime/shader.c`, `brx_targets2`): search up to 64 instructions back, stop at another write of the
  register or at control flow. 1211 → 23 cases, compiles in ms, the intro plays.

### Bug 2: dropped bindless texture fetch in the board vertex shader `e79ac5262cbfd67d` (fixed)
- `TEX.B (untracked handle)`: the handle comes from `IADD r19 = RZ + c[11][0x140]`; the tracker only followed RZ.
- Fix (`runtime/shader.c`, `track_src`): `IADD`/`LOP` (cbuf form) with RZ and no negate/invert is the cbuf value.
  Untranslated instruction count in the log went from 2 to 0.

### Bug 3: ~70 s freeze when the title screen loads, shader `1f72046c692943ee` (fixed)
- Same shape as bug 1 (1163 switch cases; NVIDIA works ~70 s then fails with "too many instructions", so that
  effect is also missing). Its three `BRX` all have their `LDC` close by.
- First cause found: the "another write of the register" check read bits 0-7 as a destination on every opcode. On
  `ISETP/FSETP` those bits are two predicates (P1 + PT reads as r15, the table register). Fixed.
- Second cause (from the new `shader: BRX at N: ...` log line): a predicated `BRA` between the `LDC` and the `BRX`
  stopped the search. The switch's `LDC` dominates its `BRX`, so only another write of the register stops it now.
- Result: no stall, no compile failure, and the title's balloon characters (drawn with that shader, black before)
  render correctly.

### Bug 4: pressing L+R at the title aborts the game (fixed)
- Log: `svcBreak` from `nn::diag::detail::AbortImpl(Result)` called by
  `bq::flag::GameFlagModule::On(GameFlag, bool, PlayerID)` at `0x81e0ccc`, because
  `bq::save::SaveDataMgr::FindPreselectedUserSaveData()` returned null (slot flag at `+0xE6C0` unset): the game never
  mounted a save (no `EnsureSaveData`, no fsp-srv 51).
- Chain, found with the new `SWR_TRACE_DYN` (below): `boot.nro` calls `bq::AccountMgrModule::EntryAppBootAccount`,
  which takes the uid stored at `nn::bezel::AccountModule` impl `+0` and asks the save manager to load it
  (`0x8245e90`). That needs `AccountModule::IsAccountValid(uid)`; the stored uid was **zero**, so it failed, the slot
  flag was cleared and nothing was mounted.
- Why zero: `AccountModule` init (`0x878e3e0`) first calls `nn::account::PopOpenUsers` (acc:u0 131
  `ListOpenContextStoredUsers`). Only if that returns nobody does it call `OpenPreselectedUser` and store that uid.
  The runtime answered 131 with the user, which on a console only happens when another application stored an open
  user before jumping to this one. The game took the "relaunched" path and never stored a boot account.
- Fix (`runtime/svc_core.c`): cmd 131 returns an all-zero list, as on a normal launch. `SWR_OPEN_CONTEXT_USER=1`
  brings the old answer back in case another game needs it.
- Result: `EnsureSaveData` + `OpenSaveDataFileSystem` at boot, `bqSaveData`/`bqSaveData2` written to
  `<name>_data/save/user/`. L+R loads `menu00.nro`: "How many people will play on this system?", then the Party
  Plaza hub with Mario walking. With a save, the intro shows "−/+ Skip" and + skips it.

### Bug 5: ~40 s freeze when boarding the Party Plaza balloon (fixed)
- `menu01.nro` loads, then no new image for ~40 s; GL thread inside the driver, compile thread on one shader.
- Log: `shader: BRX at 389: no LDC of r12 found before it` and `BRX at 328: no LDC of r9 ...`. With
  `SWR_BRX_DUMP=1` (lists the 64 instructions before such a BRX) neither register is written in those 64: the table
  loads are even further back than on the boards.
- Fix (`runtime/shader.c`): the search runs back to the start of the program (it still stops at another write of the
  register or at BRX/CAL/RET/JMP). No BRX warnings left, no freeze; the balloon tour plays straight through.

### Bug 6: saved parties dated 12/31/1969 (fixed)
- The party list (Mario Party, Offline Data) showed `12/31/1969` for a party saved that day: Unix time 0 shown in a
  US time zone.
- `SWR_TRACE_TIME=1`: the game never asks the time service for the clock; it maps the time shared memory (`time:u`
  cmd 20) and the SDK reads clocks from it. `SWR_TRACE_FN=a6bd2d0` (`GetStandardUserSystemClockCurrentTimespec`, called
  by libc `time()`) returned success with a zero timespec.
- `SharedMemoryClient::CalculateSystemClockCurrentTimespec` reads the 17.0+ `ContinuousAdjustmentTimePoint` at
  shared memory 0xD0: `{u32 counter; pad; 2 x 0x38}`, each `{clock_offset, multiplier, shift, SystemClockContext}`,
  and fails with 52340 unless the context's steady clock id (+0x28) matches the user clock's. The runtime wrote the
  entries 0x48 apart with the id at +0x20, so the check always failed and `time()` gave 0.
- Fix (`runtime/svc_core.c`, `time_shm_update`): 0x38 entries, id at +0x28, the rest zero (no adjustment). `time()`
  now returns the PC's time. Checked: a party started after the fix is listed as 11/24/2026 (its save called
  `StandardUserSystemClock::GetCurrentTime`, which returned the PC time). The game stamps the date when a party is
  created, so parties started before the fix keep 12/31/1969.

### Bug 7: dialog boxes, text, dice counters and some characters invisible (fixed)
- Reported from a playthrough: no text when Toad talks in the plaza or at a shop, no remaining-spaces number while
  walking, no coin change popup, Mario invisible in character select and on the board.
- F5 trace of the plaza with Toad talking: the dialog's draws are all there (window, 50-glyph text draw, choices),
  each with `result rt0: (no change)`. No scissor, no stencil, depth test off, alpha 1. Their vertices come out at
  clip z -0.003 (layout projection `cb3 d[2].w = -0.003024`), with the depth mode zero-to-one.
- `SET_VIEWPORT_CLIP_CONTROL` (method 0x1138, register 0x44E) was ignored. Its `GEOMETRY_CLIP` field decides
  near/far clipping: only PASSTHRU, FRUSTUM_XYZ_CLIP and FRUSTUM_Z_CLIP clip in z; the reset value 0 (WZERO_CLIP),
  which Jamboree leaves set, clamps depth. GL clipped the whole UI layer at z < 0.
- Fix (`runtime/gpu_gl.c`, `apply_state`): `GL_DEPTH_CLAMP` unless GEOMETRY_CLIP is 1, 3 or 5 (yuzu's
  `depth_clamp_disabled`), with the register in the state signature. `SWR_NO_DEPTH_CLAMP=1` turns it off.
- Checked: Toad's plaza dialog ("Climb aboard the Hot-Air Balloon...") and choices, the Item Shop bubble, Toad's
  "not enough coins" message, dice counters over the players, and Mario, Luigi, Daisy, Waluigi, Toadette and Toad in
  character select all render. Title, menus and the board are unchanged otherwise.

### Bug 8: title movie and attract cutscene at ~10-20 FPS (fixed)
- The movie decodes at 60 pictures a second (`video: N NVDEC jobs`), but the VIC writes each picture into guest
  memory on the CPU, and the texture over it was only re-checked on the texture cache's schedule (every 4-20 frames).
- Fix (`runtime/host1x.c`, `runtime/gpu_gl.c`): the VIC reports each output picture (`gpu_note_ext_write`); a texture
  over it is checked again on its next use. A 7 s recording of the cutscene went from 224 to 288 distinct frames,
  and the gaps of 3-4 frames between pictures are gone.

### Bug 9: board spaces missing, part 1 (target-less draws)
- Each board frame starts with two draws that have no color or depth target and no fragment shader: vertex shaders
  (`9fe02e952fb8622e`, 62 vertices; `3247054149f32e6f`, 3 vertices) that write storage buffers (an `atomicAdd`
  counter, then 0xB4 bytes of arguments the next GPFIFO entry feeds to a draw macro). The runtime dropped every
  target-less draw (`DRAW SKIPPED: no target`).
- Fixes: such draws now run with `GL_RASTERIZER_DISCARD` (`SWR_NO_SIDE_DRAWS=1` drops them like before), and a draw
  held back for instance merging is flushed before a GPFIFO entry is read, so reading the entry waits for the draw's
  storage writes (`SWR_NO_ENTRY_FLUSH=1` turns that off).
- Result: the space under the current player and some nearby ones render; most of the path's spaces still don't.
  Ruled out: depth bias (no draw uses it), EQUAL-after-prepass depth mismatch (forcing LEQUAL changed nothing), the
  buffer caches (`SWR_VB_FULLCHECK=1`, `SWR_NO_SSBO_CACHE=1`), zero-length vertex streams, occlusion queries (the
  runtime always reports visible). The rest was bug 10.

### Bug 10: most board spaces missing (flow instructions ignored their condition codes)
- Evidence: the target-less pass `9fe02e952fb8622e` is GPU culling, one vertex per board object (80 byte records):
  frustum test, then a distance bucket 0..2, an `atomicAdd` on that bucket's counter (`532b7d100`, 3 words) and the
  record copied into a per-bucket instance list (`53351b700`, 128 slots per bucket). `3247054149f32e6f` then copies
  the counters into 9 indirect draw commands at `532b7d200` (3 meshes x 3 buckets, `count, instances, first, base
  vertex, base instance`); the draw macro reads them and the space shaders (e.g. `b5973422978f2692`) take their
  matrix from slot `gl_InstanceID + base instance` (NVN keeps the base instance in `c0[0x644]`). In a trace the
  counters were `(0, 2, 42)` but every bucket 2 command had 0 instances: most spaces were in bucket 2.
- Cause: the copy loop ends with `ISET.CC RZ, R0 >= N` then `@!P0 EXIT CC.NE` (exit only when all N are done). The
  translator ignored the condition code test of flow instructions and the `.CC` of `ISET`, so the EXIT always ran and
  the last bucket's count was never written. Found with `_work/sdis.py` (a listing from the translator's opcode table).
- Fix (`shader.c`): BRA/EXIT/BRK/CONT/SYNC/KIL/RET test their condition code (`cc_test_expr`, the same flow-test
  table yuzu uses, overflow taken as clear); a flow instruction with a test no longer counts as unconditional (stack
  resolution, dead code, structured if/else); `ISET.CC` and `FSET.CC` set the Z and S flags. Translated shaders are
  cached by their GLSL, so the old ones are rebuilt by themselves.
- Result: the spaces along the paths render, near and far, at 60 FPS.

### Bug 11: button prompts showed the Switch positions with an Xbox pad
- Symptom (playtest): with `pad_buttons=0` (Xbox A = A) the "View Board" and dice prompts showed the four-dot icon
  with the Switch position lit, so they pointed at the wrong Xbox button.
- Evidence: the prompts are characters of the picture fonts `Parts.lyt/Font/bqfont_{small,middle,large}_extension.ffnt`
  (in `romfs/Archive/font~font.nx.bea`, zstd). Each has one BC7 sheet (512x1024, 512x1024, 1024x1024 x2 layers) with
  cells (cw+1)x(ch+1) apart from (1,1), rows stored bottom-up. Glyphs 6-9 are the A/B/X/Y letter buttons, glyphs 2-5
  the diamond with the right (A), left (Y), top (X), bottom (B) button lit; the same order in all three sizes. The
  playtest screenshot's "View Board" icon has the left dot lit (Switch Y).
- Fix (`gpu_gl.c`, `k_icon_sheets`): the three sheets are recognised at texture creation by a sampled hash of their
  guest memory, uploaded decoded (BC7 -> RGBA8 on the CPU, as the BCn fallback already does) and, while the pad is
  mapped by label, cells 2<->5 and 3<->4 are swapped (right<->bottom, left<->top), which is where Xbox A/B/X/Y sit.
  The letter icons already match by label. `pad_buttons=1` keeps the original sheet; a change re-uploads it. Nothing
  of the game's art is added or shipped, the cells are only moved. `SWR_NO_ICON_SWAP=1` turns it off.
- Initial result: the graphics followed the original Switch button assignments. Bug 22 updates the board
  assignments and handles the balloon selector's separate confirm icon. Approach credit:
  mkw-recomp / SavageWindRecomp redraw their games' icon sheets on upload (MIT); this port only moves cells.

### Bug 12: minigame select background black (workaround)
- Symptom (playtest): the "4-Player Minigame" roulette showed on black instead of the blurred board, most of the time.
- Evidence: `SWR_TRACE_ON_FILE=SM_BGM_BD00_MGSEL_ROLL@1200` traced the screen. The background is draw
  `vs bc44ac40d42fc49d / fs 58ee2bd91d125591` sampling a 960x540 R11G11B10F snapshot RT, which held black.
  `SWR_PROBE_FS=974265260d1f959e` showed the copy of the board view (`513010000`, 1152x648) into the snapshot was
  correct (99% non-black). `SWR_WATCH_RT=960x540` then showed the sequence for the new snapshot RT in one frame, all
  on channel 20: created, cleared, copied, **cleared again** (full surface, colour 0, render enable override on).
  Earlier snapshots for other menus get one clear before the copy and are fine.
- Cause: not found yet. The second clear is what the command stream says; why the console keeps the copy (or does
  the copy later) is open. Candidates: CPU-side capture logic that depends on GPU fence/semaphore timing.
- Workaround (`gpu_gl.c`, clear path): a colour clear of an RT whose last write in the same frame was the snapshot
  copy shader is skipped (`SWR_KEEP_DRAWN_FS=<fs>` picks the shader, `0` turns it off). With it the board shows
  behind "Bonus Minigame!", the roulette list and the result banner.

### Bug 13: the background test runner could close a live game (fixed)
- The runner stopped every process named `Recomp` before launch, including an existing play session. It also
  stopped its own process forcibly at the time limit, bypassing runtime shutdown.
- The runner now refuses to start if Recomp is active. It requests a normal exit at the end and force-stops only
  its test instance if the request fails or the instance is still running after five seconds. `-GameDir` lets
  repeat tests use a separate save and configuration while reading the dump in place.
- During the round 3 replay, a second invocation was rejected and the first test kept running. At the time limit,
  the test process handled the close request and exited with code 0.

### Bug 14: Waluigi's initial character preview can distort (fixed)
- With Waluigi already highlighted on entry, large triangles obscure the preview across multiple frames. It
  also occurs with a warmed shader cache and with `SWR_VB_FULLCHECK=1`. Moving right to Yoshi and back to Waluigi
  restored the preview in the traced run.
- The F5 captures show the distortion in the 1232x440 preview render target, before compositing. It is visible
  after draw 31 and grows after draw 33. Both frames use vertex shader `c97c90f30af7f047`, fragment shader
  `f21a173c54461431` and the same vertex attribute formats.
- Reproduced on initial selection with `SWR_CS_SYNC=1`, `SWR_NO_UBO_RING=1` and `SWR_NO_GLQ=1` in separate
  background runs. Reselecting Waluigi restored the preview in each run.
- Paired mesh captures had identical index data for draws 31 through 33. The only differing vertex stream was
  draw 33 slot 13, a 44-byte-stride buffer at `5bef3e600`. On initial selection, 288 of the 369 referenced
  vertices had a finite position component with magnitude over one million, and 5 had a non-finite position
  component. After reselection, all referenced positions were finite and their component magnitudes were below 3.
- The GPU write log recorded three writes to that range on reselection through `cs_apply`, the shared GPU
  buffer readback path. It recorded no overlapping writes before the distorted draw. The three writes came
  from draws using vertex shaders `9d08ac149b01f6cc` and `3ef66eed5c63a8a4` with the empty fragment shader.
- With `SWR_SYNC_SHADERS=1`, all three writes ran on first entry and the preview rendered correctly. While
  shaders were pending on the default asynchronous path, those one-time draws could be skipped. The renderer
  now uses its existing bounded shader wait for draws that write storage buffers, even when they have render targets.
- Verified correct first-entry Waluigi previews in background tests with an empty runtime shader cache and a
  warmed cache. Three shader compiler threads were active in both runs. The rebuilt runtime also resumed a
  Roll 'em Raceway save and reached the turn 1 dice menu in a background replay.

### Bug 15: cached shader jobs looked unfinished in compile traces (fixed)
- Board-load triage needs to distinguish driver time spent loading a binary from time spent compiling source.
  `SWR_CMP_LOG=1` labeled all cache attempts as binary work and omitted the completion line on cache hits.
- The shader worker now identifies cache attempts and logs completion times for successful binary loads and
  source compiles. This fixes the diagnostic output used to correlate worker jobs with presentation gaps.
- The rebuilt runtime reported both completion types during the background board tests.

### Bug 16: first-visit character switching can freeze on NVIDIA OpenGL (fixed on the tested Windows driver)
- The original roster replay recorded a 1.33 s frame gap as three source shader jobs completed. Clearing only
  the runtime shader cache did not reproduce it. Appending a diagnostic comment to those three GLSL sources
  forced a driver cache miss and reproduced a 1.23 s gap with no required-draw wait over 20 ms in that window.
- One in-process worker still produced a 1.09 s gap. Its trace put 756 ms into linking the fragment shader
  (`c47f8e986c9e72e5`); the two vertex links took about 260 and 211 ms. The render context was held up during
  compilation in another context of the same process.
- The existing helper process isolated the compilation from rendering, but routing every job to it caused
  multi-second pauses before the roster. Windows NVIDIA auto mode now queues separable shaders of 48 KiB
  or more for the helper when their draws can be skipped while compiling. The first compiler worker stays
  available for the regular queue. Explicit `shader_process=0` or `1` still selects in-process or full helper mode.
- In a forced-cache-miss background replay, all three shaders compiled in the helper. The same switching
  sequence stayed below 50 ms per frame gap even while the fragment shader took 856 ms. Waluigi's initial
  preview rendered correctly and the title-to-roster replay peaked at 166 ms.
- A clean build with an empty runtime shader cache rendered the initial Waluigi preview and resumed a
  Roll 'em Raceway save through active turn 1 play.

**Windows helper outcome follow-up.** A first-visit session logged the same shader as a driver crash
three times about 20.3 s apart. The old helper used one error code for its 20 s reply deadline,
a broken pipe, invalid response and an actual child exception. The original log alone cannot tell
which happened; it cannot establish that these events caused the temporary black bridge in a
minigame. No previously marked program was retried to test this change.

When an in-flight request fails, the parent now inspects the worker *before* ending it. Only the
child's reserved unhandled-exception status qualifies for the existing simpler-shader retries,
the crash circuit breaker and a permanent marker after three confirmed faults. A timeout, bad
response, unexpected process exit or local allocation failure skips the job without blaming the
driver, disabling all helpers or writing a crash marker. Separate warm-up/live jobs for the same
key are deferred for the current process using a bounded in-memory set. Existing markers stay in
place. The real 20 s compile and 10 s response-body deadlines, process isolation, initial adapter
checks and normal shader rejection remain unchanged.

### Esc quit the game on a stray press
- Esc now has to be held 1.5 s (the window title shows "Hold Esc to quit" while it is down). Closing the window and
  Alt+F4 work as before.

### Recompiling with the hints file: slower, not adopted
- Rebuilding `Recomp_code.dll` with `Recomp.hints` (109 addresses) took the board from 60 to ~42 FPS with the GPU
  thread ~25% busy (CPU bound), and fixed nothing visible. The previous DLL stays.

### Controller: Xbox A acted as Switch B
- The XInput mapping was by position (Xbox B = Switch A), so the confirm button was on the right and Xbox A went back.
  New `[Controls] pad_buttons`: 0 (default) maps by label (Xbox A = A confirms), 1 restores the Switch positions.
  Jamboree's four-dot prompts are position glyphs; with `pad_buttons=0` they are swapped to the Xbox positions (bug 11).

### Bug 17: the results star graph had no lines (fixed)
- Owner-confirmed in the 2026-11-26 Roll 'em Raceway playthrough: the Star Graph (finale and results) showed axes
  and grid but no line for any player. Reproduced every time from a turn-10 save (`raceway-finale` in the local save
  library), about 7 minutes of background play to the results.
- F5 trace: four draws, one per player, `vs=c3378efdaffd03aa fs=df003795311b14d2`, 14 vertices, topology 11 (line
  strip with adjacency), and `result rt0: (no change)`. The vertex data was right (one point per turn). The fragment
  shader draws an anti-aliased stroke from flat segment ends and a per-pixel position, which only a geometry shader
  supplies, and stage 4 (geometry, `cfg=41`) was enabled.
- The geometry shader (`6fc84d3a1da6997a`, lines adjacency in, triangle strip out) had three untranslated
  instructions: `VMAD`, `VSETP`, `ISBERD`. They turn the input vertex number 0..3 into a vertex handle. Once they
  were translated, the attribute loads still read vertex 0: `ALD Rd, a[Ra + off], Rv` takes the vertex in `Rv`
  (bits 39-46), and the translator took `Ra` (bits 8-15, RZ here). Every vertex of every segment was vertex 0, so the
  strokes had no area.
- Fix (`shader.c`): `VMAD` and `VSETP` (byte/half selects, signedness, the `.shr7`/`.shr15` scale; fields from
  envytools `gm107.c`), `ISBERD` default mode passes its source through, and a geometry shader `ALD` uses `Rv` as the
  vertex (falls back to `Ra` when `Rv` is RZ, the old behaviour). The shader cache is keyed by the translated source,
  so stale programs aren't reused.
- Result: the graph draws its four lines (flat at 0 stars, then the bonus star step at turn 10). No other
  untranslated instruction was left among the 709 shaders that run used.
- A first guess (the provoking vertex, register `0x5A1`) was ruled out: the game sets it to "last", GL's default.

### Bug 18: black horizontal stripes across the sea at Minigame Bay (fixed)
- Found in the 2026-11-26 minigame review: on the Free Play pier and the minigame list, the open sea behind the pier
  was banded with black rows, denser towards the horizon. The beach view of the same visit was clean.
- F5 trace: the bands appear at draw `vs=01f78bc6b3571c2b fs=5c4e5aab06012d80` (the sea surface) on the 1152x648
  scene target. Its slot 0 is the bound depth buffer (`501400000`) read through TIC format `0x0e` (G24R8) with the R
  component UINT and the swizzle taking R: the stencil, as an integer. The shader does `texelFetch`, tests
  `value & 0x80` and discards where it's set (stencil bit 7 masks the pier and characters out of the water).
- Cause: GL returns the depth from a depth-stencil texture unless `DEPTH_STENCIL_TEXTURE_MODE` is `STENCIL_INDEX`,
  and the translator declared a float sampler. The shader tested bit 7 of the depth's float bits, which flips with
  distance: black rows wherever the bit was set.
- Fix (`gpu_gl.c`): a depth-stencil texture read through a TIC whose first swizzle source is a UINT component is a
  stencil read. The fragment shader key marks that slot as an integer texture (`usampler2D`), and the bind uses a
  texture view of the depth texture with `DEPTH_STENCIL_TEXTURE_MODE = STENCIL_INDEX` (kept per texture, nearest
  filtering). `SWR_NO_STENCIL_VIEW=1` turns it off.
- Result: the sea renders clean on the pier and behind the minigame list. The log notes the first stencil views
  (`gpu: depth-stencil ... read as stencil`).

### Bug 19: motion minigames could not be started (fixed)
- Found in the 2026-11-26 Minigame Bay sweep: Tilt-a-Golf, Night Lights, Hammer It Home, Twist and Sort, Shuttle
  Scuttle, Tiny Triathlon and Pickax Dash (the second row of the "All" list) answer Play with "Use one Joy-Con to play
  motion minigames. Change controller settings?". Yes and No both returned to the minigame card.
- Evidence: the runtime reported controller 1 as a Pro Controller only, with a six-axis sensor fixed at rest, and
  answered the controller applet with "1 player, controller 1" without changing anything. The game calls
  `ShowControllerSupport` from one place (`87f4e94`) with the same arguments (1..1 players, single mode and dual both
  allowed) at boot, on menu changes and on Yes, so the call can't tell that a motion minigame wants a Joy-Con.
  `SWR_TRACE_FN` on the `nn::hid` six-axis functions showed the game takes handles for Handheld and JoyRight at boot
  and reads both every frame through `GetSixAxisSensorStates`.
- Fix (`svc_hid.c`, `kernel.c`, `backend_win32.c`): a single Joy-Con mode for controller 1. It reports style JoyRight,
  device type right Joy-Con, single assignment, the right-connected attribute, its own button LIFO and six-axis LIFO,
  and `IsSixAxisSensorAtRest` false. The six-axis state follows the right stick (orientation matrix, gravity,
  angular velocity and angle, 1/60 s steps), and the right stick button adds a shake. The handheld sensor gets the
  same motion. Turned on by F9 or `single_joycon=1`, by `SWR_SINGLE_JOYCON=1`, by `SetNpadJoyAssignmentModeSingle`
  on controller 1, or when the game allows only single Joy-Con styles; `SetNpadJoyAssignmentModeDual` and F9 turn
  it off. `SWR_NO_SINGLE_JOYCON=1` disables it.
- Two things the first try got wrong, kept here: switching on every applet call that allowed single mode left the
  title screen waiting for L+R (a right Joy-Con has none: SL/SR now stand in). Pushing the handheld sensor twice per
  sample (at rest, then moving, same sampling number) froze the game at boot; it gets one entry per sample now.
- Result: after switching to one Joy-Con, Tilt-a-Golf starts without the prompt. A drops the ball, the right stick tilts the board and the
  ball rolls. Menus and an ordinary minigame (Lumber Tumble) work in this mode with the normal keys.

### Bug 20: the game froze when the audio device stopped taking sound (fixed)
- Found in the 2026-11-26 minigame sweep: during Blame It on the Crane, about 86 minutes into the session, the frame
  rate fell from 60 to 17 and 8 FPS and then stopped. The log's hang report: "the GPU finished everything sent to
  it (the stop is on the CPU side)"; the main thread waited on a light event that thread 86 signals, and thread 86
  waited on the sound system. A native stack dump (`_work/stackdump.exe` + `resolve.py`) of the frozen process showed
  the game's audio thread in `swr_audio_submit_at` (from `audren_update`), sleeping until the output queue had room,
  and the output worker in `host_write`, waiting for the waveOut device to hand back a buffer.
- Cause: the Windows audio device stopped consuming buffers (the likely trigger is the audio endpoint going away
  with no one at the PC, such as a monitor with HDMI/DP audio going to sleep). Both waits had no limit, so the
  device's stall stopped the audio thread and with it the whole game.
- Fix (`audio.c`): a buffer the device holds 250 ms gets `waveOutReset`; still held 500 ms in, or 200 ms of write
  errors, closes the device and opens the default one again. With no device, audio is dropped and a new one is tried
  every 2 s. The game's side waits at most 100 ms without progress, then drops the rest of that packet. Each step
  logs an `audio:` warning.
- Result: `SWR_AUDIO_STALL_AT=50` (pauses the device after 50 s, a stand-in for a dead endpoint) logs "stopped
  taking buffers, reset" 0.3 s later and the game stays at 60 FPS. The old code waits forever at that point.

### Bug 21. The installed runtime still used the old hotkeys (resolved)

- The owner reported that fast-forward did not engage and heard lower-pitched audio after trying the keys.
  The log identified a November 25 build, recorded screenshots from F8, and showed smooth recording starting
  during the session. No speed changes were logged.
- The branch had the new shortcuts, but the prior background tests used rebuilt executables in isolated replay
  folders. The installed game still launched the older runtime. Its F7 shortcut could start smooth recording,
  which can slow the game clock and live audio when the host falls behind.
- Rebuilt and installed the branch runtime with a rollback copy. Verified the installed executable in an isolated
  background replay. F8 logged 2x, 4x and 1x in order, and F7 saved two full-resolution captures.

### Build fixes (the source as shipped didn't build with the bundled GCC 16)
- `plat.c`: missing `#include <math.h>`; `svc_core.c`: `ipc_warn_once` used before its declaration.
- `plat.c`: prebuilt `vp9/win/libvpx.a` calls `_setjmp`, which the UCRT import library no longer exports; a jump shim
  to `__intrinsic_setjmp`.
- The GCC from `Install.bat` has no C++ compiler (the runtime needs it for `bcn/*.cpp`): `_work/get_gxx.py` adds
  conda-forge `gxx_impl_win-64 16.2.0` (sha256-checked) to `gcc/`. This belongs in `tool/get_deps.py`.
- The rebuilt runtime is ~5 MB; the shipped one was ~20 MB because it also had the optional `renderer=vulkan/eden`
  libraries, whose prebuilt archives aren't in this package. `renderer=opengl` (default) is what's used.

### Bug 22: Xbox board shortcuts and balloon destination prompts

- The owner's board turn menu highlighted X for Dice Block and B for Look Around. A and X both opened the
  dice. The balloon destination highlighted the right button even though Xbox A confirmed the selection.
- The board turn menu registers an X shortcut for Dice Block in addition to the usual A selection.
  It registers B for Look Around and Y for Board. Dice Block and Look Around use localized text with inline
  face-button glyphs. The balloon selector uses standalone 64×64 BC4 and BC5 masks for its normal and
  highlighted confirm icons.
- The Windows runtime removes the extra dice shortcut and registers guest X for Look Around for either layout.
  It patches the leading glyph in a copy of each resolved label, preserving the localized text. The hooks
  target the v1.1.0 main and shared board module build IDs. OpenGL rotates the identified balloon masks on
  upload so the bottom dot is filled in both states for Xbox. The Nintendo layout uses the stock texture
  positions. Keeping the guest shortcuts and glyph codes consistent lets the prompt positions update
  during a turn when switching controllers. `pad_buttons=1` forces Switch positions.
- The Windows backend uses SDL3 gamepad types and recent button or deliberate stick activity to select
  the active pad. A board replay and native SDL3 startup are separate from a physical USB/Bluetooth test.
  If an input remapper exposes a Switch pad only as a virtual Xbox controller, the game sees the Xbox layout.

### Bug 23: completed test runs accumulated too much evidence

- The owner found 7,064 images in one Minigame Bay replay. That sweep captured a frame roughly every
  1.3 seconds. The original captures stayed on disk even after evidence was collected. Replay folders
  also kept shader caches and full copies of the locally built code DLL.
- The runner takes screenshots only at requested milestones. Automatic screenshot schedules share a
  per-launch budget. Background frame traces keep draw data and omit images by default.
- Use `_work/finish-replay.ps1` to review and clear captures, caches and optional binary copies from
  a completed replay. The original checkpoints, run saves and logs stay available.
- The save-library replay helper supports sharing binaries from one immutable build snapshot. Each
  replay still gets its own working save, configuration and hints.
- A background validation run wrote one draw trace with zero images. A three-image automated budget
  held with both schedulers enabled, and an explicit F7 request still produced a separate screenshot.
  Opting in to F5 images restored the trace previews.

### Bug 24: uneven playback during Kamek's opening island flyover

- The reported forest scene is in the opening 1920×1080, 60 FPS H.264 movie. The isolated background
  replay reached the same scene. It presented below 60 FPS even with a warm shader cache.
- The CPU emulates VIC by converting each decoded NV12 picture to RGBA before upload. On x86-64,
  the converter now handles eight pixels at a time with SSE2. A byte comparison against the scalar
  path passed for both channel orders and widths from 1 to 1920.
- Across six five-second samples ending about 27–52 seconds after launch, background OpenGL playback
  averaged 53.9 FPS before the change and 58.5 FPS afterward on the same machine with a warm cache.

### Bug 25: intermittent freeze entering Look Around

- The owner's image shows Look Around active on Mega Wiggler's Tree Party, turn 2. The available
  foreground log ended normally and did not contain a matching crash, so the cause is open.
- An isolated Windows OpenGL replay on the same turn opened Look Around, moved the cursor and
  returned to the turn menu repeatedly. The game closed normally. The intermittent stall remains open.

### Bug 26: texture preparation during board entry

- A cold-cache replay of the Rainbow Galleria checkpoint reached its board archive and recorded a 668 ms
  gap between frames. The GPU thread spent 297 ms on texture work in that frame. That timing includes
  more than untile work, so the full frame is tracked separately from the CPU routine.
- The OpenGL runtime now checks the bounds of a complete GOB row segment run once and copies four
  fixed-size segments per group. Partial groups and truncated sources still use the per-segment checks.
  Tightly packed 2D levels now use one CPU staging allocation and avoid a second copy before upload.
- A standalone comparison matched the previous untile routine byte for byte in 4,000 cases covering
  both GOB layouts, depth slices, odd widths and truncated sources. On the test PC, the median of five
  trials of 500 repeats on one 2 MiB level dropped from 87.7 ms to 49.5 ms.
- In one matched cold-cache pair, the longest frame gap in the 20 seconds after the board archive
  opened fell from 668 ms to 622 ms. Both runs had six gaps over 50 ms. Texture work in the slowest
  frame was 297 ms before and 316 ms after, so the pair does not isolate a board-wide speedup.

### Online room follow-up: a member retry was rejected as "full"

The direct private-PC online server counted the already-joined caller as an extra seat on a retried
`JoinGameSession`. The same user now gets their existing seat; this does not reset the room's Gamesync data.
New entrants, multi-user requests and password checks keep the normal rules. Verified with the same locally
issued identity on the real service over TLS/HTTP2: host and peer discovered each other, joined, disconnected
their RPC transport and retried using auto or explicit host. A third player could not join the full room.
This was a controlled two-address loopback test, not a new two-PC ZeroTier, VPN or full gameplay test.
### Online adapter follow-up: a known peer selected the wrong interface

Subnet or adapter preference could select the wrong local source for a configured peer with a /32
route or overlapping interfaces. Automatic selection now checks the OS route to the known host or
friend before falling back; manual selection still wins. See [local route checks](LAN_ROUTE_VALIDATION.md).

### Bug 27: multiplayer only found the friends over ZeroTier

Found by reading the code (five parallel audits of `runtime/lan.c`, `online.c`, `npln.c`, `svc_core.c`), not in play:
there is no dump on the dev Mac. Nothing here has run with the game yet.

- **Adapter.** Only ZeroTier was recognized (Windows: "ZeroTier" in the name; elsewhere: a `zt*` name, which macOS
  ZeroTier doesn't use: it is `feth*`). With Hamachi, Radmin VPN, Tailscale or WireGuard the runtime took the home
  network, so the game announced an address the friends can't reach. Now `lan_kind.h` classifies each adapter by
  name, description and address range (Radmin 26/8, Hamachi 25/8; 100.64/10 counts as Tailscale only on a `utun`
  interface, since phone hotspots use it too). A manual adapter wins. Automatic checks the OS route's local
  source for each known host or friend, with a subnet match as fallback. Without a match it retains the
  previous preferred-adapter and default-route rules. The adapter-kind and [route fixtures](LAN_ROUTE_VALIDATION.md)
  check this selection without sending packets.
- **No broadcast.** Tailscale and WireGuard carry only unicast and often report a /32 mask, which made the "subnet
  broadcast" this PC's own address: room scans and lobby announcements went nowhere and a reply from a friend who was
  not in `lan_peers` was dropped. Such adapters (and any `IFF_POINTOPOINT` / no `IFF_BROADCAST` interface) are marked:
  the mask gets a real subnet, broadcasts are only sent as unicast to the peers, packets from any address are
  accepted, and whoever reaches this PC is added to the peers, so one side listing the other is enough.
- **ldn rooms** (`lan.c`): the state event had a single reference, so the game closing its handle freed it under the
  network thread (now `kobj_ref`). A friend who vanished never left the room and a full send buffer froze every ldn
  call: room sockets now have keepalive (~10 s) and a 2 s send timeout, and a failed send drops that station. SIGPIPE
  could kill the game on Linux/macOS (now ignored). The scan sends three times instead of once, the scan filter is
  zeroed, and joins use the address the room really answered from (scan reply source, `getpeername`), not the one
  each PC reports.
- **Sockets** (`bsd:u`): the game's SOL_SOCKET option numbers are FreeBSD's; Linux uses others (FreeBSD SO_BROADCAST
  0x20 is Linux SO_SNDBUFFORCE), and failures were hidden. `host_sockopt` maps them on Linux. UDP sockets get
  SO_BROADCAST when created (not only on bind). SO_REUSEPORT still becomes SO_REUSEADDR on every OS, as tested.
- **No server outside the players' PCs.** Names other than Nintendo's (which go to the host) used to be looked up in
  the PC's own DNS; now only numeric addresses and `localhost` resolve, and the refusal is logged. The nifm network
  profile named 8.8.8.8 as DNS; it names the host now. The TURN entry in the ICE set points at the host too (it only
  answers STUN Binding; no relay is needed on a flat virtual LAN).
- The Esc menu's Rede tab no longer shows a certificate line or mentions Nintendo's servers (owner's request,
  2026-11-29): the player only picks host or join. The built-in server and the automatic certificates stay; they
  are what lets the game's online mode run between PCs, since this game version has no local wireless mode.
- `launcher/prepare.py` `BUILD_VERSION` 3, so existing installs rebuild with the online server and these fixes.

### Bug 28: the Windows firewall can keep friends out (found by reading, not yet seen between two PCs)

- **Evidence.** ZeroTier is a Public network on Windows (`Get-NetConnectionProfile` on the dev PC: "ZeroTier One
  [<network id>]" Public). Windows' first-run prompt for a program that listens ticks private networks only unless
  the player ticks public too, and then adds a block rule for public networks. On the dev PC the only rules for the
  game are for the two dev copies (allowed on Private and Public, ticked by hand); a Recomp Launcher install at another
  path had none. The one-PC test can't show this: traffic to the PC's own address never crosses the firewall.
- **Cause.** The host's server (TCP 47443), STUN (UDP 3478), Pia's NAT check (UDP 10025/10125) and the lobby
  (UDP 47450) all need traffic coming in on the virtual network.
- **Fix.** When online starts, `lan.c` reads the firewall (`INetFwPolicy2`, read only) and logs whether this program may
  receive both TCP and UDP on public networks (`online: the Windows firewall lets this game receive on public
  networks`, or `... blocks this game ...`). An allow rule for one protocol only, or limited to some ports, counts as
  blocked, since the server is TCP and the lobby, STUN, NAT check and Pia are UDP. The Rede tab shows it to the host and, when it is blocked, offers "Liberar o jogo no firewall":
  Windows asks for permission (UAC), then PowerShell (script passed base64-encoded, so no path needs quoting) removes
  this program's inbound rules and adds "OpenJamboree (online)", allowing every network type. Rules for every program
  or for ports are not read. `launcher/prepare.py` `BUILD_VERSION` 4, so existing installs rebuild with this runtime
  (an install kept on the old runtime would read `online_host=auto` as an invalid address).
- **Checked** (2026-12-03, two copies on one PC): both dev copies, which have allow rules for both profiles, logged
  that the firewall lets them in, within 20 ms of the start. The button itself has not been pressed (it raises the UAC
  prompt). The command it runs was decoded from the exact string the runtime builds and run with `-WhatIf` against a
  dev copy's path: it picks that program's two inbound rules (Windows' own "TCP/UDP Query User" pair) and would add
  the new one.

### Bug 29: two PCs with the same name were one online player

- **Evidence.** `online_account_id` (`svc_core.c`) hashed the computer's name. Problem 5 in
  `.agents/docs/online-network.md` shows what two players with one account id get: the server can't tell them apart
  and matchmaking fails. Every Steam Deck is called `steamdeck` unless renamed, and many Linux installs keep the
  distro's default name.
- **Fix.** `online_user=` still wins; otherwise a random id is made once and kept in `<exe>_online/user`.
- **Checked:** builds on Windows and passes a Linux compile check. Not yet run with the game: the two-copy run on
  2026-12-03 never reached the online menu (both copies ran at 0.2-0.6 FPS while the PC's GPU was busy with another
  game), and the id is only made when the game asks for its account there.

### Bug 30: blocky paving and bright fountain reflections in the Party Plaza flyover (fixed upstream, taken)

Upstream's bug 27 (its PR #15), cherry-picked on 2026-12-03 (`a843b0f`, `e68d562`); the full investigation is in
upstream's `docs/JAMBOREE_PORT.md`. It is the noisy paving this fork had listed as an open next step.
- **Cause.** The game builds the plaza lighting atlas's lower mip levels with corner-origin bilinear 2D blits and
  passes `(1,1)` as the first sample of each 2:1 copy; OpenGL takes rectangle edges, so each level was shifted one
  texel and the shift added up down the chain. Separately, the shader translator read `TEX.B`'s LOD and offset fields
  at `TEX`'s bit positions, so the water's bindless samples lost their explicit levels.
- **Fix.** `gpu_engines.c` turns the corner-origin position into integer rectangle edges; `shader.c` decodes `TEX.B`'s
  own fields. Upstream's check (Windows OpenGL, RTX 4060 Ti): regular brick courses around the fountain, ripples kept,
  less glare. Not yet looked at in the fork's own build (owner check).

### Bug 31: character preview blank on the first hover (improved upstream, driver-limited, taken)

Upstream's bug 28. With empty shader caches, each character's preview needs two programs and an NVIDIA cold compile
takes 0.3-0.9 s. Upstream measured Boo's first preview at 1.36 s; with bug 32's change the programs compile in
parallel helpers and it fell to 0.97 s. What remains is the driver's own compile time; later launches load the
programs from the runtime cache.

### Bug 33: no Linux release package could set the game up (fixed)

- **Evidence** (2026-12-03, WSL2 with Ubuntu 26.04, building from the v0.3.2 Linux package the way a Linux player
  does): `launcher/prepare.py` stopped at its first step with `tools/nsp_extract is missing: use a release package, or
  install the .NET 10 SDK to build it`. The package did carry the extractor, at `tools/nsp_extract/nsp_extract`.
- **Cause.** `launcher/make_release.sh` copied the binary onto `tools/nsp_extract`, which is the extractor's source
  folder, so it landed inside it; `prepare.py` looks for `tools/nsp_extract` as a file, then
  `tools/nsp_extract/out/nsp_extract`. The macOS script already used `out/`; Windows names it `nsp_extract.exe`. Every
  Linux package (v0.1.0 to v0.3.3) failed this way, which most likely is the owner's friend's failed build.
- **Fix.** The Linux package puts it in `tools/nsp_extract/out/` like macOS; `prepare.nsp_extract_path()` is the lookup
  alone, and CI unpacks the Linux and macOS packages and checks that it finds the extractor and that it runs.
- **Checked:** with the binary moved there, the same package set the game up from the base and 2.3.0 `.nsp` files in
  896 s on 16 threads (pinned sources built, game unpacked, runtime and 554 game units compiled).
- Also found there: the runtime looked for SDL2 (audio and pads) only on the system; the package ships one in `lib/`
  (from `setup.py`), and both `audio.c` and `backend_x11.c` now fall back to `<game>/../lib/libSDL2-2.0.so.0`.

### Bug 34: in WSL2 (software OpenGL) the game stops before its first image (probably bug 37, recheck)

- **Evidence** (2026-12-03): the build from bug 33 boots in background mode (`OpenGL: Mesa / llvmpipe ... 4.5 Core`,
  the driver checks pass, services start, `_ResidentAudio.nx.bea` loads), makes one GPU submit, releases one report
  semaphore at about 3.5 s and then waits: `warning: 6 s without a new image (frames=0, GPU submits=1)`, GPU, GL and
  compile threads idle, every game thread asleep (0% CPU), and no new image in 120 s. The same with the pbuffer off
  (`SWR_X11_NO_PBUFFER=1`), with `SWR_NO_GLQ=1` and `SWR_NO_GLTHREAD=1`, and with SDL2 loaded (no audio device in that
  WSL either way). WSLg's GLX here is llvmpipe, not the GPU.
- **Not known yet:** whether a Linux PC with a GPU driver gets past this (the Linux build has never been played
  through, see section 1). Next: the owner's friend's run on a real Linux PC, and in WSL a trace of what the game
  thread in `svc` waits for.
- **2026-12-05:** a real Linux PC showed the same picture (one submit, one semaphore, every game thread asleep) and
  its cause was bug 37 (the audio clock thread dying of a 64 KB stack). Recheck WSL2 with that fix before digging further.

- **WSLg hardware follow-up (2026-12-11):** the same Ubuntu GLX setup can select llvmpipe by default and the
  physical RTX 3060 when the process selects Mesa D3D12. In real play the latter opened the WSL GPU bridge and
  reached the board and Lumber Tumble, but stayed below 60 FPS. This does not establish a fix for the software freeze.
  The optional startup guard (section 4) checks the renderer actually selected, not just adapter enumeration.

### Bug 35: online turned on in the Esc menu never connected ("Connect" looped back) (fixed)

- **Evidence** (2026-12-04, owner, a fresh build from the Recomp Launcher): Mario Party > Todo o mundo > Conectar
  went back to the "who do you play with" question every time. The log had `lan: adapter ZeroTier One ...` and the
  firewall fix (the Rede tab was used at 1244 s), but never `online: nifm reports a connection` nor `online: hosting on
  port`: `online=1` had been switched on in the Esc menu while the game ran, and the tab said it only applied on restart.
- **Cause.** `online_on()` (`svc_core.c`) read `online=` once, at the game's first nifm call at boot, and kept "off"
  for the whole session. A second, smaller one: `IsAnyInternetRequestAccepted` says no for `online_delay` (60) seconds
  counted from its own first call, which for a game that started offline is the first Conectar, so online turned on
  late still looped for a minute.
- **Fix.** `online_on()` reads the setting again until it is on (turning it off still needs a restart); the Rede tab
  calls it when the box is ticked, so the lobby and the host's server start at once; the 60 s now count from when the
  game opened nifm at boot. The tab says "Ligar vale na hora".
- **Checked** (2026-12-04, background copy of the owner's build, `_work/online_probe.ps1` with `online=0` at start and
  `online=1` written into the .ini when the plaza map loaded): with only the first fix, `nifm reports a connection` and
  `hosting on port 47443` came 18 s after the switch and the game went on to `auth CreateUser`, `IssueToken` and
  `ugcstore`, but Conectar still looped six times (65 s) before `internet request accepted`. With the 60 s counted from
  boot, the first Conectar after the switch was accepted (`internet request accepted` 0.2 s after `nifm reports a
  connection`). A boot with `online=1` from the start still reached the title at 60 FPS.

### Bug 42: AMD cards crashed in the video driver on the first compute readback (fixed upstream, taken)

- **Evidence** (upstream issue #32 and its bug 34, 2026-12-03..06): AMD RX 9070 / RX 7800 XT on Adrenalin 26.11.2
  crashed about 3 s in, inside the driver, reading address `0x1001b`, first in `glGetBufferSubData` and, after the
  first workaround, in `glMapBufferRange`.
- **Cause** (upstream's finding): the driver crashes on the read of a staging buffer the GPU copied compute results
  into; a draw with no vertex or index buffer behind an offset reads the same kind of bad address.
- **Fix** (upstream 1.0.4 and 1.0.5, `runtime/gpu_gl.c`): outside NVIDIA the compute staging buffers are mapped once
  when made (persistent, coherent) and read with `memcpy` after their fence; other readbacks map instead of
  `glGetBufferSubData`; draws check their vertex and index buffers for the first 20000 checks and skip a draw that has
  none. The crash report now names the program file it happened in, the OpenGL thread's state and the driver's last
  message, and says when the crash was inside the graphics driver.
- **Checked** (2026-12-06, NVIDIA RTX, this PC): the game runs at 60 FPS with the AMD paths forced
  (`SWR_CS_READBACK=persistent SWR_GL_READBACK=map SWR_VA_CHECK=1`). Not checked: a real AMD card (none here).

**Native Windows desktop RTX 3060 follow-up.** The proprietary Windows GL driver previously performed
about four synchronous compute buffer reads per frame during Mega Wiggler’s Tree Party. Reuse the
existing coherent persistent-map path on this desktop model with GL 4.4+ and the required storage,
mapping and fence functions. GPU copies, barriers and fence waits are unchanged. If the actual map
fails, the immutable buffer is discarded, a new mutable one is allocated, and further reads use the
old driver path. `SWR_CS_READBACK=call` overrides the default. Other NVIDIA devices (including Ti and
laptop variants), Linux/Wine/proton and other vendors retain their previous policies.

At full internal resolution with frame generation, frame skipping and vsync disabled, the same
Windows/OpenGL turn-one Dice Block camera measured 51.62 native FPS (p95 20.49 ms; p99 21.46 ms)
with ordinary readback and 57.69 (18.32; 19.44 ms) with the mapped route. A rebuilt Windows
runtime with automatic selection and no override independently repeated 57.63 (18.63; 19.57 ms)
on the same prompt. The GPU, characters and turn were checked visually; a different post-roll
event on this replay is not an identical camera. Each completed guest
present corresponded to one window swap; this is not compositor scanout. In a 16 s sample starting
5 s after rolling, it measured 49.10 vs. 52.36 FPS (p95 25.71 vs. 22.68 ms). Dice/camera movement
can vary; the held player's turn supplies the controlled comparison. Native 60 FPS on the board is
not established. Lowering resolution alone from 100% to 75%/50% in six same-camera intervals
yielded 51.62/52.04/51.80 FPS, so no resolution default was changed.

In separate real Lumber Tumble rounds with three CPU players, the active Windows minigame measured
59.90 FPS (p95 18.17; p99 19.26 ms) before and 59.97 FPS (18.44; 20.25 ms) with automatic selection.
These different rounds do not establish a guaranteed 60 FPS floor or a minigame speedup. The
three bots, player movement and bridge were checked in live gameplay. On first practice entry the
bridge still appeared black briefly; warming those shaders is a separate issue.

### Bug 43: text drawn with letters missing (open)

- **Evidence**: the owner's screenshot of 2026-12-06 (online party, Recomp Launcher build): "alface est    isuali  ando
  o tabuleiro." for "alface está visualizando o tabuleiro." (`á`, ` v` and `z` missing, their space kept). The same was
  seen in the plaza PC group list on 2026-12-05 ("A  i riao", right on the next draw) and on the finale
  ("n rat ations!", check M6). Upstream lists the finale case too, open.
- **Cause**: not found. The gaps keep their width, so the text layout is right and the glyphs themselves are not drawn;
  it looks like glyphs that only reach the font sheet the frame they are first used (a dynamic font cache) are drawn
  before their texture update is seen.
- **Next**: an F5 trace while a new sentence appears, and compare the font sheet texture's uploads with the draw.

### Bug 52: black assets and stalls on every first visit with a new install (shader cache empty; improved)

Players' reviews in the Recomp Launcher (2026-12-07) named this first: a black screen or a freeze of a few seconds the
first time they enter each scene, smooth the second time.
- **Evidence.** A background route from launch to a resumed party on Mega Wiggler's Tree Party (230 s, `script=`
  input, `SWR_SLOW_FRAME_MS=50`) with every cache empty: the runtime's `shader_cache/`, the texture cache and the
  NVIDIA driver's own GLSL cache (pointed at an empty folder with `__GL_SHADER_DISK_CACHE_PATH`; without that the
  driver's cache from earlier play makes "cold" compiles warm). On the RTX 3060 one cold program takes 0.4-1.5 s on
  average and up to 2.9 s, and while it compiles its draws are skipped: ~140,000 skipped draws in the run.
- **Cause.** The runtime only precompiles shaders seen in an earlier session (`shader_inputs_v1.bin`, bug 32). A new
  install has none, and the pack can't ship because it is made from the game.
- **The game's shaders are in the dump.** `romfs/Archive/*.bea` are SCNE archives of `ASST` entries (zstd);
  `_SHARC` (BFSHA), `_SHARCPK`, `_VFX2SH`, `_LYTSH` and untyped entries hold BNSH files. A BNSH `ShaderCode` entry
  points at the NVN control section and the code area (a 0x30-byte header, then the SPH and the instructions); the
  control section's +0x700/+0x704 bound the shader's c1 constants, which are exactly the constant reads the
  translator records (indirect branch tables). 11,963 distinct programs (10,217 fragment, 1,057 vertex, a few
  tessellation). Of the 162 shaders recorded in the owner's play, 142 are in it byte for byte with the same c1 words.
  The only non-default draw state seen in play is vertex attribute 1 as an unsigned integer (35 vertex shaders), so
  every vertex shader is also translated that way; where it doesn't read attribute 1 the GLSL is the same and is
  compiled once.
- **Optional preparation before playing.** From the installation folder run
  `python launcher/prepare.py --precompile-shaders`. It reads the local seed without booting the game.
  Each previously cached binary must link on the current driver; each newly compiled one must survive a disk
  write and driver reload before replacing the cache entry. The launcher stops waiting after 300 s. Missing
  inputs, unsupported drivers or incomplete preparation never prevent play. Tested through the launcher with
  a synthetic shader on Windows and Linux/llvmpipe; the tested WSLg D3D12 driver returned
  `skipped/no_program_binaries`. These are cache-correctness checks, not gameplay FPS measurements.
- **macOS launcher follow-up.** The Apple Silicon package installs its SDL runtime under the game's name.
  The previous launcher allowed PE/ELF only, so even the current macOS helper was reported as
  `unsupported_runtime`. Setup now checks for the complete protocol string in the C-string section of
  the native macOS arm64 executable, without starting unrecognized binaries. The package smoke test
  expects a clean `skipped/no_gl_context` on a dummy video driver. It does not test real game shaders or FPS.
- **Fix.** `tools/shader_seed.py`, run by the launcher's setup step on the player's own dump, appends those programs
  to `games/shader_cache/shader_inputs_v1.bin` once (13,068 records, ~1 min; `seeded_v1` marks it). The runtime
  already translates that file at start and compiles what isn't cached in the background, in file order, so the
  archives a player meets first go first (opening and title, menus, plaza, effects, characters, boards; minigames
  later; `_SystemBuiltin*`'s ~2,000 variants, of which play used one, last). The runtime now translates at most 64
  ahead of the compilers, so the queued GLSL stays small. Nothing from the game is in the repo or the release.
- **Missing seed on existing installations.** An empty synthetic archive used to leave a zero count; a lone
  `seeded_v1` also suppressed collection after the inputs file was removed. Neither the already-built setup nor
  standalone preparation retried. Both now reconstruct missing inputs from the configured local dump before the
  optional driver pass. A completed collection needs positive, structurally complete records; an interrupted retry
  does not duplicate intact records. An unrecognized nonempty file is left alone, not replaced. This was reproduced
  and tested on synthetic Windows and WSL installations, not attributed to a player's log or measured as an FPS gain.
- **Measured** (same route, same build, empty caches; "slow" = a frame over 50 ms):

  | Run | slow frames | over 250 ms | over 1 s | longest | time in slow frames | draws skipped while compiling |
  | --- | --- | --- | --- | --- | --- | --- |
| 2026-12-08 | Recomp Launcher reviews 14-15 and the RTX 5060 Laptop one (hub logs) | RTX 5060 Laptop: 4-8 FPS, the log shows the Intel iGPU and dynamic resolution rising to 255%. RX 6800 XT: v0.4.4 hangs at the title with RAM filling up (v0.4.0 ran). RTX 5060 desktop: "closes by itself after picking a character"; the log has 12 min at 60 FPS at 300% resolution and ends "closed by the user or the system", no crash recorded | iGPU: bug 59. Resolution: bug 60. AMD hang: bug 61. RTX 5060 close: no cause yet |
| 2026-12-08 | Recomp Launcher reviews (13 in all, 49/100 on v0.4.4) and their logs in the developer hub | "Stuck at 45%" (v0.4.4, RTX 4060) and the unpack exit 3762504530 came with `CHANGELOG.txt` as their log. 2.4.0 update request. Fedora, Radeon 890M: some textures wrong and 16:10 not perfect (its log is a 9 s session, nothing shown). RX 9070 XT log: the bug 54 crash at `atio6axx.dll +714047`. RTX 2060 SUPER at 50 FPS and first-visit compiles: v0.4.0, before bug 52 | setup logs: bug 55 fixed. 45%: next step 31. Textures on the 890M: no log of it yet. 2.4.0: the owner stays on 2.3.0 |
  | before (no seed) | 290 | 52 | 9 | 3.3 s | 58 s | 139,724 |
  | seed, first launch (background still compiling) | 196 | 38 | 4 | 2.4 s | 37 s | 97,172 |
  | seed, after the background precompile finished | 90 | 22 | 7 | 3.2 s | 26 s | 2,177 |

  The first launch gains less because ~12,900 programs at ~8 a second (six helper processes) take 24.5 minutes
  (`SWR_PRECOMPILE_EXIT=1` run, 841 MB of binaries); the work carries over between sessions. Once compiled, the
  board route compiled 102 programs live instead of 558 (the ~12% of played shaders not found in the archives). The
  long gaps left (3.2 s at 103 s, 2.3 s at board entry) had no shader queued: asset and texture loading (section 9).
  In the first 60 s of the first launch the background compiles cost a little: 93 slow frames instead of 72, the
  longest 0.8 s instead of 1.3 s.

- **Extended effect controls (PR #45).** Some first-visit effects were missing from local shader seeds because the extractor rejected valid NVN control sections at or above 4 KiB.
  It now checks the declared ranges against the full local asset instead. Existing valid seeds are not automatically rescanned; see [evidence and limits](EXTENDED_SHADER_CONTROLS.md).

### Bug 45: a Recomp Launcher update kept playing the old build (fixed)

- **Evidence** (owner, 2026-12-07): after updating in the Recomp Launcher, the game still showed the old Esc menu; only
  uninstalling, installing again and rebuilding brought the new one. The launcher's own log (`launcher-trail.log`)
  shows every update (v0.3.4 to v0.3.11) going straight from "Install ...: done" to "Play ...": the setup step never
  ran after an update.
- **Cause.** The launcher treats a game as set up while every `prepare.done` file exists. Ours was only
  `games/openjamboree_build.json`, which an update never removes, so `launcher/prepare.py` (and bug 41's runtime
  check) only ran on the first install. The runtime and the game stayed as first built.
- **Fix.** `recomplauncher.json` passes `--release=0.0.0-dev` and lists `games/release-0.0.0-dev.txt` as a second
  `done` file; `make_release.ps1/.sh` and `make_release_macos.sh` write the package's version there. A new release
  names a file that isn't there yet, so the launcher runs the setup step again; `prepare.py` rebuilds only what
  changed (bug 41's hash; "Already built" in seconds when nothing did), writes `release-<v>.txt` and removes the old
  one. The marker also keeps `release`, so the log header shows the version instead of "OpenJamboree ?".
- **Checked**: `mark_release` leaves only the new file; the stamped manifest names `release-0.4.0.txt`. Not checked
  yet: a real launcher update from v0.3.11 to v0.4.0 (whether the launcher asks for the .nsp files again or reuses the
  ones picked before).

### Bug 44: the Linux friend dropped twice in a long online party, and the party went on (open, cause not found)

- **Evidence** (2026-12-06 night, owner hosting on Windows, friend "alface" on Linux, ZeroTier, one
  `SuperMarioPartyJamboree.log` of 3.4 M lines for the whole evening): the friend joined room `00000101`, then twice
  the host's game wrote `gamesync delete docs/__pgn/All/__pus/01` (the friend's player document gone from the room).
  Each time both games went back, opened a new room (`00000102`, then `00000103`), the friend logged in again
  (`auth IssueToken` for its user) and `joins group ... -> joined`, and the party went on where it stopped.
- **What the host's log rules out**: the friend's game did not close or crash (its TLS connections to the host stayed
  up through each drop and only closed after it re-joined); the host had no socket error (only `errno 11`, nothing
  to read) and ran at 45-60 FPS; no `dns ... refused`. So the direct player-to-player link (Pia over UDP) timed out,
  and the game removed the player.
- **Cause: not found.** Candidates: a long stall on the friend's PC (shader compile or texture load on Linux) longer
  than Pia's timeout, or ZeroTier switching the friend's path between direct and relayed. The friend's log is needed:
  next time, keep his `SuperMarioPartyJamboree.log` and `.prev.log`, and run both games with `SWR_ONLINE_UDP=1` to see
  the Pia traffic around the drop. Related: bug 38 (one drop at the first dice roll, 2026-12-04).

### Bug 41: an update that only changed the runtime kept the old runtime, so v0.3.10 still froze on Linux (fixed)

- **Evidence** (2026-12-06, v0.3.10 from the Recomp Launcher on Linux, Wolf container): the same black screen as bug 37
  (`frames=0, GPU submits=1`, thread 89 `looping on SleepThread`). `runtime/plat.c` in the install had #19's fix, but
  `bin/runtime_linux_x11` and `games/SuperMarioPartyJamboree` (same md5) were from 18:30 / 18:46, before the update
  landed at 19:15. The Linux package ships the runtime sources, not the binary; `games/openjamboree_build.json` had
  `"build": 4`.
- **Cause.** `launcher/prepare.py` returns "Already built" when the NSPs and `BUILD_VERSION` are unchanged, and #19
  changed the runtime without a bump, so the launcher never rebuilt it. Any release that forgets the bump does the same
  on every OS.
- **Fix.** The marker also keeps `runtime`, a hash of the runtime's C/C++ sources (`.c .h .cpp .hpp .inc`; the `.a`
  libraries `setup.py` builds into `runtime/` are left out, they appear after the check). A different hash runs the
  build again: `--build-runtime` and the game link, whose objects are reused when the game code did not change.
  Installs with an older marker (no `runtime`) rebuild once.
- **Checked** (2026-12-06): the hash is the same on a git checkout and on the installed v0.3.10 package on Linux, and
  differs from v0.3.9's. The owner's runtime was rebuilt by hand from the v0.3.10 sources. Not checked: a full launcher
  update run.

### Bug 40: a group made at the plaza PC never showed for a friend, and the joiner left it right away (fixed)

- **Evidence** (2026-12-05, two copies on one PC, A hosting with `online_host=` empty, B with `online_host=` this PC's
  ZeroTier IP, driven by a local script; game log with `SWR_TRACE_DYN=a8061e0-a8061e4,8100000-8600000`,
  `SWR_TRACE_DYN_STR=1`, `SWR_POKE_LOGLEVEL=9a8c7e0,3`). Partida online > Entrar em um grupo on B said "Nenhum grupo
  encontrado": `grpc /nn.npln.friends.v1.Friends/ActivateUser` UNIMPLEMENTED. With Friends answered, the game logged
  `SearchNplnSession config=BqGameSessionSearchConfigs IsFriendOnly=true`, the host as an NPLN friend, then
  `Session List Updated!(Friend List Empty)`: it crosses NPLN friends with the console's friend list (`nn::friends`
  IFriendService 10100, empty). With that answered, `QueryGameSessions` came back with 0 groups (the query's
  `gameMode` is 0x104ff, the room's 0x4ff); then grey list slots with `bex::NetworkModuleImpl ... result=5`; then the
  host aborted (`svcBreak`, `nn::diag::detail::Abort(Result)` in an npln executor) right after its own
  `CreateGameSessionShortAlias`. On "Sim" the guest asked `GetGameSessionShortAlias` for
  `.../GameSessionShortAliases/00000100` (the room id) and got NOT_FOUND.
- **Cause.** The host's server had no `friends.v1.Friends` service and no room list or join calls; the console friend
  list was always empty; the search's `gameMode` is a bit mask, not a value to match; the short alias was missing,
  then named with `gameSessionShortAliases` (the game parses `GameSessionShortAliases`, capital G, and aborts on the
  lowercase name), then numbered from a hash while the joiner looks it up by the room's own id; and each
  `UserSession` came back without the player's attributes (`_Bex_PlayerNames`, `_Bex_PlayerNsaIds`, ...), which the
  list needs to draw a group.
- **Fix.** `npln.c`: Friends (`ActivateUser`, `ListFriendUsers`, `ListBlockingUsers`, `SubscribeFriendUsers` stream),
  `QueryGameSessions` (open groups of other players, newest per creator, integer search values as masks),
  `JoinGameSession`, `BatchGetGameSessions`, short aliases for plaza groups (`BqP4`) named after the room id, and
  `UserSession.attributes` from each player's `UserDefinition`. `online.c` + `svc_core.c`: `GetFriendListIds` (10100)
  asks the host over UDP 3478 (`OJFRIEND` + own NSA id) for the NSA ids of every other player on it. Now the guest's
  list shows the host's group (name and character), "Sim" makes the host log `joins group ... -> joined`, both games
  see each other's station and the group shows 2/4.
- **Still open.** About 0.5 s after `Join End` the guest's game leaves on its own (`LeaveSession Start`, host:
  `StationLeft`), back to the list; the owner saw "não foi possível". Every RPC in between answered status 0. Found
  (2026-12-05, guest stack with `SWR_BEX_BT=SetSessionEventListener` + `SWR_BEX_BT_SKIP=2`): the leave comes from
  `menu00.nro`, `menu00::JoinSessionFiber::Update`. Once the join result is 4 it sets the session listener and asks
   `bex::NetworkModule::IsHost()`, then checks whether the session admits entry. Ruled out before:
   the shared account Uid, the console friend list on the host, the joiner's
  own short alias. The earlier note that `SWR_TRACE_FN=8142938` (`LeaveSession`) never fired was wrong as evidence:
  the address is right, but `SWR_TRACE_FN` only sees calls made through the dispatch table, and `menu00` calls it
  directly. Next step in section 8.
- **Corrected diagnosis:** on the guest, Pia retained distinct local and host station IDs after `Join End`.
  Tracing the menu's actual calls found `IsHost()` returned false, followed by `IsSessionEntry()` returning
  false and a call to `LeaveSessionSilently` from the session-entry rejection branch. The earlier listener stack
  identified the right fiber but did not identify its exit path. The remaining question is why the entry state
  is false after the join.
- **Cause of the leave (2026-12-05).** `IsSessionEntry()` reads `impl+0x2a4`, which the session listener sets to 1
  only when both bytes `impl+0x1083` (can participate, `cp`) and `impl+0x1084` (public, `GetIsPublic`) are set; else 2.
  Both come from the room's Gamesync `docs/__gs/s`. Our server published `ip` (is public) as 0, so on both games
  `entry=2` and flags `00 00 00 01 00`; the guest's `JoinSessionFiber` took that as "the group does not admit entry".
  The worldwide search never asks, which is why it worked.
- **Fix.** `npln.c` `gs_room_docs`: `ip` is 1. Checked with the two-copy loopback replay (`SWR_PLAZA_ROLE_PROBE`,
  a local probe not committed): both games log `entry=1` and flags `00 00 00 01 01`, the guest passes `Join End`
  without `LeaveSession Start`, and both screens show "Preparando a festa... 2/4" with Anfitriao and Amigo 25 s later.
- **Party start froze (2026-12-05).** With the guest in the group, the host chose Mario Party > Amigos, the rules and
  the board, and pressed Começar: both games froze on the "Open End" step and never left the menu. The owner's game
  writes `docs/__gs/m` (`cp` false, `ip` false, `prp`) as the party starts, and the others read the room's state in
  `docs/__gs/s`; our server stored `m` but never changed `s`, so the guest kept waiting for the room to close. Ruled
  out on the way: an empty `appconfig.v1.Appconfig/FindApplicationConfig` answer and delayed UDP sends.
- **Fix.** `npln.c`: a `WriteDocuments` to `docs/__gs/m` is also merged into `docs/__gs/s` (new `gd_merge`, the same
  field merge the handler already did), so the change reaches every watcher of the room state. Checked with the
  two-copy loopback replay: both games went through Amigos, rules, board choice, Começar and the Floresta do Mega
  Wiggler intro, then played round 1 (CPU and human dice turns, both screens matching) up to the four-player
  minigame roulette. Not checked yet: a run between two PCs.
- **Not a network fault:** with Minijogos dinâmicos = Sim the game refuses to start ("algum controle não foi
  sincronizado"): those minigames need Joy-Con motion, which the emulated controller does not report. With it off
  the party starts.
- **Diagnostic exit:** the game was reported to close just after `SWR_BEX_BT` printed the stack. The diagnostic
  treated an in-range `x28` as a readable guest pointer and could also read across frame boundaries or into code
  mapping gaps. The stack walk and optional result-field read now check guest mappings and read permissions.
  A replay using the adapter IP printed the backtrace twice and stayed up through the normal end of the run.
- **Same-PC loopback:** `online_host=127.0.0.1` failed on a same-PC pair. A standalone Winsock test reproduced
  error 10049 when a TCP socket bound to a non-loopback adapter connected to `127.0.0.1`; the same listener accepted
  connections from loopback sources. `lan.c` now lets the OS select the source for loopback destinations when the
  chosen adapter is outside loopback, while keeping explicit loopback adapter binds for two-copy tests.
  A two-copy Windows replay confirmed that the guest connects to `127.0.0.1`, lists the group, and the server
  accepts `JoinGameSession`. The game still logs `Join Fail` roughly nine seconds after `Join Start`, without
  reaching `Join End`. The server exchanged Gamesync station messages; admission and establishing the game
  session are separate milestones.
  With separate loopback adapters (`127.0.0.1` on the host, `127.0.0.2` on the guest, and
  `online_host=127.0.0.1` on the guest), both stations joined and the guest reached `Join End`. It still
  called `LeaveSession Start` 0.50 s later. The exit therefore also occurs with distinct station IPs.
- **Gamesync republishing experiment:** a local build preserved existing `docs/__us/*` and `docs/__gs/f`
  and skipped identical writes to `docs/__gs/s` during join. Both stations joined, but the guest still left
  0.40 s after `Join End`. The experiment was discarded.
- **Worldwide comparison:** on the same Windows pair and PR build, Mario Party > Todo o mundo matched both
  players in one room. Both logged `SessionConnected` and saw both stations, with no automatic leave before
  the replay stopped. This check did not start the board.
- **First draw:** some letters were missing on the first draw of the join list. The rendering cause is unconfirmed.
- **Found on the way: the host's online server broke after two connections at once.** Evidence: in three scripted
  runs the host's "Partida online" did nothing; its log had `TLS handshake with ... failed: RSA - The private key
  operation failed` for every connection from the first pair that arrived in the same millisecond. Cause: every
  connection thread shares one RSA key and one random generator, and mbedtls is built without threading, so two
  handshakes at once corrupt the key's blinding values for the rest of the session. Fix: `online.c` runs one handshake
  at a time (with a 10 s receive timeout so a stalled peer gives the lock back) and locks the random generator.
  Checked: the next two-copy run opened the room and no handshake failed.

### Bug 38: the friend dropped at the first dice roll of an online party (not reproduced, cause not found)

- **Evidence** (2026-12-04, owner hosting on Windows, friend on Linux inside a Docker container, ZeroTier): with
  `online_host=` set to the owner's ZeroTier IP the friend reached the server, both searched in Todo o mundo and were
  matched (two CPUs filled the room), the party intro played, and at the turn-order dice roll the friend's game lost
  the connection while the owner's went on. The owner's log of that session was overwritten when the game was opened
  again: the 02:50 log only has a solo session (the friend's game made a connection test and never went online).
  Earlier in the same evening the friend's `online_host=auto` found no host (`no host for ... yet`).
- **Cause: not found.** The first guess was the container's own Docker network (172.17.x.x): a game on it would give
  the others an address they cannot reach, and Pia drops it (`.agents/docs/online-network.md` problem 19). Bug 37's
  capture rules that out for this friend: the ZeroTier adapter is inside the container, and `auto` not finding the
  host was the lobby thread dying of a 64 KB stack. After that fix an online party with the friend played through,
  so the drop may have had the same root (a runtime thread dying), but nothing shows it.
- **Fix.** None for the drop itself. So the next one can be read: the last session's log is kept as
  `<name>.prev.log` (`plat.c`). When a configured host is outside the selected broadcast LAN's subnet, the log
  and the Rede tab warn to check whether the host can reach the advertised address **if joining fails**. This
  is not proof of a dropped match; the subnet warning does not apply to no-broadcast adapters
  (`lan_off_host_net`, `lan.c`).
- **Automatic host** (asked by the owner in the same playtest): `online_host=auto` no longer only joins. A game that
  hosts sets the lobby hello's host byte, an undecided `auto` game sets one extra byte after its nickname; an `auto` game joins the host with the lowest
  lobby id, and if nobody hosts, 3 s after its lobby started the undecided `auto` game with the lowest id hosts and
  starts the server. A game that hosts keeps hosting until it closes. The game's DNS lookup waits up to 6 s for the
  vote. The Rede tab has "Automático" first ("Entro pelo IP" and "Eu hospedo" stay), and the Recomp Launcher's
  Online play has "Automatic (join whoever hosts, or host)". Older builds read only the host byte, so they never take an
  undecided game for a host, never take part in a vote, and an old `auto` game still joins a new host.
  Fixed 2026-12-05 (review of PR #17): a vote winner switched to "Join by IP" kept announcing it hosts, so other
  `auto` games could join a server its own player had left; it announces only while it is on Automatic. The Network
  tab shows an undecided `auto` game as "deciding (Automatic)" without a Join row (it listed it as hosting).
- **Checked** (2026-12-05, two background copies on this PC, both `auto`, ZeroTier address): A opened 20 s before B:
  A hosted 3 s after its online started and B joined it 2 s after its own; both opened together: exactly one hosted
  (the lower id) and the other joined. Then A idle and B walked to Todo o mundo > Conectar: B resolved the
  Nintendo names to A and A served B's `IssueToken`, `ugcstore` and `IssuePrearrangedUserToken`. A party between two
  `auto` copies was not run.

### Bug 39: the Esc menu was hard to use with a controller, and the owner's build lacked the last menu fixes (fixed)

- **Evidence** (2026-12-05, owner, Recomp Launcher build): no mouse arrow in the Esc menu and no button icons in
  Controles, the look was poor, the window small, the text in Portuguese, and a controller moved a Tab-like focus box
  through each widget and needed X to pick, instead of up/down choosing a row and left/right changing it.
- **Cause.** Two separate things. The launcher's runtime was older than the fix: `SuperMarioPartyJamboree.exe` in the
  launcher's game folder was built 2026-12-04 12:39, before #14 (bug 36 and the Controles icons) was merged at 17:08,
  and the strings of the new Controles tab were not in it. The controller problem was the menu itself: it used ImGui's
  own gamepad navigation, which walks every widget in turn.
- **Fix.** `menu.cpp` was redone with its own navigation. Every setting is a row (switch, choice, slider, button or
  text box): up/down or the left stick moves, left/right changes the value, A or Enter activates, LB/RB or Q/E change
  tabs, B or Esc closes, and the mouse hovers and clicks. The footer shows the focused row's description (no hover
  tooltips) and the buttons that drive the menu, drawn for the input last used. Panel 68% x 80% of the window (at
  least 1000 x 660 at 720p scale), Segoe UI Semibold headings, English text. Quit has a Cancel/Quit question.
  `backend_win32.c` now refreshes the cursor (and the mouse clip) whenever the menu opens or closes, also by the pad,
  Resume or B, not only on Esc; a background test window no longer calls `ClipCursor`, which is system-wide.
- **Controller bindings.** `[Controller]` has `pad_a` ... `pad_rstick_click` (16 lines, the sticks stay sticks),
  each one controller button by its Xbox name (A, B, X, Y, LB, RB, LT, RT, Back, Start, Up, Down, Left, Right, LS, RS),
  empty = the default from `pad_buttons`. `padbind_bits` (`main.c`) turns the controller state into Switch buttons
  for `backend_win32.c` and `backend_x11.c`. Binding a button another line had swaps the two, so no Switch button is
  left without one. Changing "Face button layout" resets the controller buttons. The table names the controller in use
  from SDL's pad type: Xbox letters in color, PlayStation shapes (Cross, Circle, Square, Triangle, L1/R1, L2/R2,
  Share or Create, Options, L3/R3), Switch letters. A key change waits 6 s (every controller button can be the answer,
  so B can't cancel it); Esc or a second click cancels.
- **Linux change.** The Linux pad default used Switch positions (the right button was A); it now follows
  `pad_buttons` like Windows (default by label: the bottom button is A).
- **Checked** (2026-12-05, Windows, background copy): `SWR_MENU_TEST` captures of every tab, the Controls table with
  `SWR_MENU_PAD=1` (Xbox) and `3` (PlayStation 5), a focused row scrolled into view. A self-check of the binding code
  (defaults by label and by position, a swap, case, an unknown name, reset, no two lines sharing a default) passed.
  Not checked: a real pad driving the menu, the arrow on a visible window, Linux (owner checks M13, M14).

### Bug 36: the mouse arrow was hidden in the Esc menu in fullscreen (fixed)

- **Evidence** (2026-12-04, owner): in fullscreen, Esc opened the menu with no mouse arrow, so there was no way to see
  where to click.
- **Cause.** `set_fullscreen` (`backend_win32.c`) called `ShowCursor(FALSE)`, which hides the cursor whatever
  `WM_SETCURSOR` sets, menu open or not.
- **Fix.** No `ShowCursor`: `WM_SETCURSOR` already hides the cursor over the game in fullscreen and mouse mode and shows
  the arrow while the menu is open. Esc also moves the cursor onto its own spot, so the arrow appears (or hides) at
  once instead of after the next mouse move. Linux already showed it (`backend_x11.c`). Not checked on a visible
  window (tests run off-screen): owner check M13.

### Bug 37: Linux froze before the first image, and online_host=auto never found the host (fixed)

- **Evidence** (2026-12-05, v0.3.5 from the Recomp Launcher on a Linux PC, RTX 3060 / NVIDIA 620, Wolf container):
  after `_ResidentAudio.nx.bea` loaded the game made one GPU submit and stopped: `warning: 6 s without a new image
  (frames=0, GPU submits=1)` every 15 s, `performance: 0.0 FPS`, thread 89 `looping on SleepThread` and thread 91
  waiting on `audio renderer with timeout`. Later, with the game running, `online_host=auto` logged
  `no host for ... yet` while a packet capture on the ZeroTier adapter showed the host's `OJLOBBY2` broadcasts to
  UDP 47450 arriving every 2 s; `/proc/<pid>/net/udp` had no socket on 47450 and the log never had
  `lan: lobby port 47450 is busy`.
- **Cause.** `plat_thread` (`plat.c`, POSIX) passed the callers' stack size to `pthread_attr_setstacksize` as is.
  `audio_clock` asked for 64 KB and `lobby_thread`, `reach_thread`, `fw_thread`, `fw_fix_thread` and the process
  reaper for `1<<16`: enough on Windows, but on glibc libc and SDL calls overflow it and the thread dies silently, so
  the game waits forever for the audio clock, and the lobby never listens.
- **Fix.** `plat_thread` on POSIX gives every thread at least 1 MB (`PLAT_MIN_STACK`), once for all callers. Windows is
  unchanged.
- **Checked** (2026-12-05, same PC): the game boots to the title and plays at 60 FPS; with `online_host=auto` the log
  has `online: the host's server at 10.244.86.213:47443 answers` and an online party with a Windows host over ZeroTier
  played through.
- **The merged fix was in the wrong function (2026-12-06).** PR #15 put the 1 MB minimum in the Windows
  `plat_thread` (`_beginthreadex`), inside `#if defined(_WIN32)`, not in the POSIX one, so every Linux build from main
  (v0.3.6 to v0.3.9) still gave 64 KB threads, and a Linux friend who rebuilt the game from main got the same black
  screen. The check above was on a local build. Now the minimum is in the POSIX `plat_thread` and Windows is as before
  #15. Checked with a small test linked against `plat.c` on Linux (WSL, glibc): a thread that asks for 64 KB gets
  1048576 bytes; the same test on main's `plat.c` fails. Not yet run in the game on Linux.

### Bug 32: assets black for a moment and multi-second freezes on first board entry (NVIDIA, fixed upstream, taken)

Upstream's bug 29 (its PR #17), cherry-picked on 2026-12-03 (`d3f96ad`, `dec96d1`, and `612fff7` for the upload trace).
- **Cause.** On NVIDIA, a shader compile in a worker context holds up driver calls on the GL thread (as in bug 16), so
  texture uploads queued behind cold compiles: upstream's Roll 'em Raceway entry with empty caches had a 4.2 s freeze
  and the track, tires and crowd black for about 0.5 s.
- **Fix.** NVIDIA auto mode sends every source compile for a draw that can be skipped to helper processes (2 to 6 by
  hardware threads), full-screen passes get a priority queue, and a required draw waiting on a queued program gets a
  second compile at the front of the in-game queue. Upstream's result on that route: longest gap 0.56-0.57 s, 0-2 slow
  uploads. Each helper uses about 130 MB.
- **Shaders after a runtime update.** The runtime also saves each shader's translation inputs in
  `shader_cache/shader_inputs_v1.bin` and, at start, translates and precompiles them again with the current runtime.
  This matters here: every merge into this fork's main publishes a new runtime, which used to start with a cold cache.
- **Checked in the fork** (2026-12-03): the five commits apply on the fork's runtime without code conflicts and the
  Windows runtime builds; CI builds Linux and macOS. A 90 s background boot of the dev copy reached the title at 60 FPS
  with the helpers on (`programs for skippable draws compile in helper processes`, four required-draw rescues, 2,132
  pack shaders precompiling in the background) and no crash. Boards not played yet in the fork's build.

### Bug 46: several controllers all played as player 1 (fixed, from upstream 1.0.6)

- **Evidence** (upstream's report, 2026-12-06): with two or more pads paired, every pad moved player 1 and the game's
  controller screen counted one player. The fork had the same limit: `sdl_read` opened only the first SDL pad.
- **Cause**: the Windows backend merged every pad into one, and `svc_hid.c` only ever connected npad No1.
- **Fix**: upstream's `svc_hid.c` and `kernel.c` changes taken as they are (players 2-8 are npads No2-No8, the controller
  applet answers with the number of players with a controller). Upstream reads pads in `pad_win32.c`, which the fork
  doesn't build, so the per-player reading was written again in the fork's SDL3 path (`backend_win32.c`): each new SDL
  pad takes the first free slot and keeps it while connected, slot i is player i+1, and every player's buttons go through
  `[Controller]` (`padbind_bits`), so rebinding applies to all players. Without SDL pads, XInput user i is player i+1.
  The Esc menu follows the lowest player with a controller; while it is open every player's input is held.
  `multi_controller=0` keeps one player. Linux since bug 49; macOS still has one player. While the game takes only single
  Joy-Cons, players 2-8 first stayed disconnected (Codex review on PR 24: they were offered as Pro Controllers, a style
  the game refuses); since bug 51 they are single Joy-Cons.
- **Checked**: Windows build; not yet with two real controllers (owner check M15).

### Bug 47: upstream's widescreen sites were for game 1.1.0 (ported to 2.3.0)

- **Evidence**: upstream 1.0.6 widens the picture by translating the 16:9 constant (0x3FE38E39) at 15 places in
  `main` into a live value. Loaded against the fork's 2.3.0 `main` (build id D70CE172...), none of its offsets matched.
- **Cause**: 2.3.0's code is the same code moved: by 0x7F0 below module offset 0x400000 and by 0x880 above. Every
  site's original word matches after that shift, the HUD camera setter call lands on 2.3.0's setter, and the
  perspective setter (1.1.0 0x884CDD4) is 0x884D654 with 10 callers.
- **Fix**: `nxloader.py` builds the site table for both builds from one list (`_smpj_sites`), so the setter's name in the
  generated C follows the build. 2.3.0 has one extra movk of the ratio (0x849404) that the mod doesn't list; left alone.
  The aspect ratio and widescreen HUD are rows of the Esc menu's Graphics tab (upstream puts them in its F1 panel).
  The picture is stretched to the shape only by the OpenGL renderer (as upstream): with renderer=vulkan or eden a wide
  ratio shows squeezed.
  The recompiled code's ABI is now 2 and `BUILD_VERSION` 5, so every install recompiles once.
- **Checked**: all 15 sites resolve on 2.3.0 (`nxloader.tune_sites`). Not yet played (owner check M16).

### Bug 48: a failed unpack in the Recomp Launcher said only `exit 3762504530`

- **Evidence** (player review, 2026-12-07, Windows 11, Ryzen 7 9800X3D): "Unpacking the game failed (exit
  3762504530)". 3762504530 is 0xE0434352, the code Windows gives a .NET program that ends on an unhandled exception.
- **Cause**: `tools/nsp_extract` caught key errors only in `--info`; the unpack itself had no handler, so any failure
  (damaged .nsp, missing key, full disk) ended in a .NET stack trace and that number. The player had passed the version
  check, so the keys opened the content meta; likely causes are a damaged dump, a full disk or a key for the game data.
- **Fix**: an unhandled-exception handler in `nsp_extract` prints the reason and exits 3 (keys), 5 (disk full),
  6 (damaged .nsp), 7 (no permission) or 1; `launcher/prepare.py` turns each into advice for the player.
- **Checked**: a random 300 KB file as the .nsp exits 6 with "the .nsp looks damaged or incomplete
  (ResultFsPartitionSignatureVerificationFailed)". Missing keys and a full disk not reproduced.

### Bug 49: Linux had one player only

- **Evidence**: after bug 46 the Linux X11 backend (`backend_x11.c`) still opened only the first SDL2 game controller
  and never set `g_pad_players`, so on Linux every controller after the first did nothing.
- **Fix**: the same design as Windows, on SDL2: a new pad takes the first free slot (told apart by SDL's joystick instance
  ids) and keeps it while connected; slot i is player i+1, every player's buttons go through `[Controller]`, the Esc menu
  follows the lowest player with a pad and holds everyone's input while open. `multi_controller=0` and `SWR_VIRTUAL_PADS`
  work as on Windows. An SDL2 without the instance-id calls opens one pad, as before. macOS (`backend_sdl.c`) still has one.
- **Checked**: compiles in WSL (Ubuntu, GCC 15); Linux CI. Not run with real pads on Linux.

### Bug 50: a wide aspect ratio showed squeezed with renderer=vulkan or eden

- **Cause**: the wide camera (bug 47) applies on every renderer, but only OpenGL's present stretches the picture to the
  chosen shape (upstream has the same limit).
- **Fix**: `swr_aspect_frame` keeps 16:9 when the renderer is not OpenGL, and runs again once the renderer is known (the
  .ini can set `renderer` after `aspect_ratio`).

### Bug 51: in local multiplayer only player 1 could hold one Joy-Con

- **Evidence**: motion minigames ask every player for one Joy-Con. The single Joy-Con state (style, its own button
  LIFO, the motion that follows the right stick) existed for npad No1 only; players 2-8 stayed Pro Controllers or
  dual Joy-Cons, which those games refuse.
- **Fix** (`svc_hid.c`): the style, the single button LIFO and the motion state are per npad (`np_apply`,
  `single_push`, `motion_push`). `SetNpadJoyAssignmentModeSingle`/`Dual` now apply to the npad they name (before: No1
  only); the controller applet's single mode, F9 and `single_joycon=` switch every player. Each player tilts their Joy-Con
  with their own right stick and shakes it with their right stick button.
- **Checked**: background run with `SWR_SINGLE_JOYCON=1` and two virtual pads (see the playtest log). Not yet in a
  motion minigame with several real controllers (owner check M15).

### Bug 53: the Windows release zip "has no launcher exe" (issue #23; fixed in the docs, checked at packaging)

- **Evidence**: issue #23 (v0.4.0): a player unzipped `OpenJamboree-v0.4.0-Windows-x64.zip`, found no `.exe` and
  could not follow the instructions. The v0.4.0 and v0.4.3 zips list no `.exe` at the top: source, `python/`,
  `tools/nsp_extract.exe`, `recomplauncher.json` and `README.txt`.
- **Cause**: the zip never had an exe of its own. It is a Recomp Launcher package: the launcher runs
  `launcher/prepare.py` with the bundled Python, and the game exe is built on the player's PC. Upstream's
  `OpenJamboree.exe` start screen (and its smaller zip, 65 MB to 36 MB) was never taken (see the upstream comparisons
  below), so nothing was dropped. But neither the release notes nor the zip said a separate app was needed, and the
  first file a player reads, `README.txt`, starts with SwitchRecomp's "Open SwitchRecomp.exe", which this package
  does not ship.
- **Fix**: `README.txt` opens with HOW TO START (Recomp Launcher with its link, or the one `prepare.py` command by
  hand); `README.md` Setup and the release notes in `build.yml` say the zip has no exe to double-click.
  `launcher/make_release.ps1` now fails when the package lacks `recomplauncher.json`, `README.txt` (or its HOW TO
  START section), `python/python.exe`, `launcher/prepare.py` or `tools/nsp_extract.exe`.
- **Not done**: a double-click setup without the Recomp Launcher (upstream's start screen, or a small picker) is the
  owner's call; see next steps.

### Bug 54: AMD cards still crash inside the driver about 3 s in (a suspect changed, a self-check added; not confirmed on AMD)

- **Evidence**: four logs from upstream issue #32 (RX 9070 on upstream 1.0.4 and 1.0.5, RX 7800 XT on 1.0.3 and
  1.0.4, Adrenalin 26.11.2) crash at the same place: `atio6axx.dll +714047`, reading address `0x1001b`, about 3.3 s
  in, right after the first readback of GPU-written buffers starts (`gpu: compute results are read back ...`). Bug
  42's two fixes (mapping, then persistent mapping) moved the crash from `glGetBufferSubData` to `glMapBufferRange`
  to `glClientWaitSync`, always the first call that waits on the driver. A Recomp Launcher review (2026-12-08, v0.4.0,
  RX 9070 XT, driver 32.0.32029.2010) closed with an access violation after 8 s, most likely the same crash.
  Lossless Scaling frame generation is not the cause: two of the logs crash without it.
- **What the logs show**: the OpenGL thread's "call at runtime+add80" in upstream 1.0.5 is `q_sync_ex`, the wrapper
  of a synchronous call; the GPU thread waits on it without a name, which only `glClientWaitSync` does (the readback
  fence wait in `cs_complete`). So the driver fails while it flushes the commands queued before that wait, not in
  the wait itself. Which one is not known: the driver defers its work, and no AMD card is available here.
  Suspects: the draw write-back path (`gbuf_writeback`: copies from buffers a draw wrote, then deletes them at once;
  the first readback at 3.09 s comes from there, the log counts no compute dispatch), and the copies into the
  staging buffer.
- **Added** (`glq.c`, `main.c`): when the game crashes inside a graphics driver, it leaves `<game>.gl_check` next to
  the exe. The next start removes it and, for its first 40 s, follows each queued OpenGL call with `glFinish`.
  The report records the queue callback, not necessarily the instruction or cause of a driver failure.
  `tools/glq_call_name.py <runtime exe> <offset>` turns the offset into the GL function name. `SWR_GL_CHECK=<seconds>`
  forces it. The player only has to start the game a second time and send that log.
- **Suspect 1 changed** (`gpu_gl.c`, `gbuf_writeback`): the buffers a draw wrote are no longer deleted right after
  the copy out of them is queued. They wait in a list until the readback fence that covers that copy signals (or
  the sync path waited on it), then they are deleted. On NVIDIA nothing changes; if the AMD crash was this, it is
  gone. `SWR_GW_DELETE_NOW=1` deletes at once as before.
- **Checked** (2026-12-08, NVIDIA RTX, this PC, background runs of 60 s on a full build of this branch): a normal
  start runs (2589 frames by 57 s); `SWR_GL_CHECK=40` runs slower while it checks (1650 frames by 57 s) and keeps
  going; with a `game.gl_check` file and the AMD paths forced (`SWR_CS_READBACK=persistent SWR_GL_READBACK=map
  SWR_VA_CHECK=1`) the start logs the 40 s check, deletes the file and runs (1468 frames). `tools/glq_call_name.py`
  names `glBindBuffer`, `glCopyBufferSubData` and `glDrawElementsInstancedBaseVertexBaseInstance` from their
  wrappers' offsets in that build's exe (checked against its symbol table). Not checked on AMD.

- **2026-12-11 follow-up (fork issues #49, #50, #52)**: the crash signature recurs on AMD. A runtime
  compiled on another PC can have different wrapper offsets even when the release version matches.
  The stall/crash report now looks up the *recorded replay function* in this process's fixed name table.
  A known operation is named alongside its existing relative offset; an unrecognized record or generic
  synchronous trampoline is not guessed from the thread waiting behind it. No lookup is performed in
  the draw/dispatch path and no packet arguments are added to the log. The GPU may execute work later:
  this snapshot, even with per-call checking active, does not identify the driver fault by itself.
  Real queued draw and bind records with fake driver callbacks passed without hardware. No AMD retest.

- **2026-12-12, retention on large batches**: the deferred-deletion workaround covered only the
  first 64 draw sources even though 256 copies fit in a staging batch. The 65th live source was
  deleted by the caller before any fence. Early deletion is legal OpenGL; the defect was that the
  workaround promised not to do it by default. The bound now follows the staging capacity, plus up
  to 23 sources belonging to a draw spanning two batches. The explicit immediate-delete control
  and the driver's existing timeout handling are unchanged. This does not identify the crash's
  cause: the reports do not show whether any of their batches exceeded 64 live draw sources.

- **2026-12-14, check phase (diagnostics only).** The Windows CI runtime on tag v0.4.18 and the
  independent Windows build of PR #69 have byte-identical text sections. In those executables
  `runtime+b9290` is the indexed instanced draw replay callback, not a compute-readback wrapper.
  The same number appears in #68/#71/#72/#74/#76, but a game is built locally: no matching
  player executable or original named queue line is supplied there, and identical offsets alone
  cannot attribute a call to any of those users. In the unmodified diagnostic, a fake driver
  sampled during the draw and during its automatic post-call `glFinish` produced identical
  queue lines. The record now stays named as before, with a separate fixed phase only when the
  worker was sampled in the automatic check. A fake-driver replay through the real crash
  formatter and print-only issue helper distinguished these two phases without copying the
  producer's unrelated wait. No GL order or driver setting changed. No Radeon test or crash fix.

### Bug 55: a failed setup's Recomp Launcher report carried `CHANGELOG.txt` instead of a log (fixed)

- **Evidence** (developer hub, 2026-12-08): two "Won't run" reports from a failed setup had a log attached, and both
  were this fork's `CHANGELOG.txt`: "Won't install. Gets stuck at 45%" (v0.4.4, i5-13400F, RTX 4060) and
  "Unpacking the game failed (exit 3762504530)" (v0.4.0, Ryzen 7 9800X3D, RTX 5080). Neither could be diagnosed.
- **Cause**: `recomplauncher.json` gives `{install}/games` as the logs folder, but the setup step (`launcher/prepare.py`)
  wrote no file there: its tools printed only to the launcher's console. With no game log yet, the launcher picked
  another text file of the install.
- **Fix**: `prepare.py` copies everything it prints, and its tools' output (the compiler, the recompiler,
  `nsp_extract` with its exception and stack), to `games/setup.log`, which starts with the date, OS, Python, free disk
  space and the picked files. A Python error's traceback goes there too. A failed unpack names the log.
- **Checked** (2026-12-08, Windows, a scratch copy of the setup step with random bytes as the .nsp files): the setup
  stops at the copy check and `setup.log` holds the header and `nsp_extract`'s
  `LibHac ... ResultFsPartitionSignatureVerificationFailed` with its stack; a tool's lines, its stderr and a failed
  step's message reach the log. Exit `3762504530` is `0xE0434352`, an unhandled .NET exception in `nsp_extract`: the
  same exit as the 9800X3D report, so its cause will now be in the log. Not checked: a full setup through the
  Recomp Launcher, and whether the launcher attaches `setup.log` when the game's own log exists too.

### Bug 56: a game left open in the plaza blocks the auto host election (fixed; owner check pending)

- Symptom (2026-12-08, v0.4.4): entering Online never connects. The log cycles `online: no host found on the network
  (online_host=auto)` and `no host for ...lp1.t.npln.srv.nintendo.net yet`, with the DNS answer `-`. It had worked on
  v0.4.0 (the 2026-12-06/07 parties).
- Evidence: the bypass itself was fine (ZeroTier adapter picked, firewall allowed, `internet request accepted`,
  `id token requested`); only the host election never resolved. Listening on UDP 47450 showed the friend's game still
  running from the previous session (a hello every 2 s, host byte 0, undecided 1), sitting in the plaza: he had not
  opened it that day, he had never closed it.
- Cause: `auto_host` (`lan.c`, unchanged from v0.4.0 to v0.4.4, so not a v0.4.4 code change) elects the lowest-id
  undecided game. A game that never enters online mode runs the vote only in its first 10 s reach check, but keeps
  advertising "undecided" forever; with a lower id than the new game's, it blocks the election indefinitely and the
  npln name has no host to point at.
- Fix (`lan.c`): a lobby peer records when it was first seen; an undecided peer seen for over a minute without hosting
  stops counting in the vote, so the next undecided game hosts. Works against old builds too (their hellos are still
  read). Workaround on old builds: close the idle game, or set `online_host` to an explicit IP (or empty: this PC hosts).
- Checked: the runtime builds with the change. In play: owner check M17 (alone, with the friend's idle game still
  open, online should resolve after about a minute; and a normal two-PC party still elects in seconds).

### Bug 57: frame generation had no menu control and `lsfg=0` did not stop it live (fixed)

- Evidence: LSFG frame generation existed only as `.ini` keys (`lsfg`, `lsfg_target`, `lsfg_multiplier`, the shortcut
  `fps_target=120`). `lsfg_ini("lsfg","0")` cleared `g_lsfg_opt`, but `lsfg_frame` only checked `lsfg_ready()`, so a
  mid-run switch-off did nothing until the next start; and the Esc menu had no row for it at all.
- Fix (`gpu_gl.c`, `menu.cpp`): `lsfg_frame` now forces standby when `lsfg=0` or when online play is on (`online=1`),
  flushing any queued generated frames. Graphics > Smoothness > Frame generation writes the same keys (Off / Up to 60 /
  120 x2). Generation only ever inserts displayed images between two real frames: the game's 60 Hz update, its clock
  and every input are untouched, online included (and still generation stands by while online, so it cannot cost the
  host or a guest a real frame there either).
- Checked (2026-12-08, Windows, background, this branch): the runtime builds; captures of the Graphics tab
  (`SWR_MENU_TEST=graphics:9`) show the row and read an `lsfg_target=120` ini as "120 (x2, smoother)"; a 75 s
  background run boots and plays (2,925 frames by 72 s, no failed shaders) and logs `lsfg: no Lossless.dll...`, so
  generation itself was not exercised on this PC (no Lossless Scaling installed here): owner check M18. Linux/macOS:
  CI.

### Bug 58: freeze after alt-tabbing away from the fullscreen game (recovery added)

- Evidence (2026-12-08, owner, Recomp Launcher build v0.4.4): twice in one evening the game froze with
  stuttering sound after another window had been put in front of the fullscreen game for a while; on
  returning, the image never moved again. The evening session's log (55 min in, frame 211248) shows FPS
  decaying 70 -> 30 over ~2.5 min, then 0.0 FPS with an idle GPU ("the GPU finished everything sent to
  it") for over 10 minutes until the window was closed; no audio device warnings (not bug 20). Its thread
  dump: main waits on the event thread 86 signals; 86 waits on a condvar; nn::async QueuingExecutor
  workers 96/98 are blocked in GroupWait waiting for a task group (96 holding the scheduler mutex) and 97
  blocks on that mutex in DequeueAndCall, so the queued group tasks can never run. The other session's
  log ends with a normal close and no dump, so only one occurrence is confirmed in a log.
- Cause: a guest-side worker cycle, not a lost wakeup of ours (`svc_wait_sync` rechecks the objects under
  the kernel lock before sleeping). Whether the alt-tab triggers it or only coincides (the FPS decay
  starts minutes before the freeze) the log cannot prove.
- Fix (`kernel.c`, `main.c`): the mutex heal already handed a mutex to its waiter when the owner was gone
  or wedged on the mutex itself. While the no-image watchdog reports a freeze, it now also hands over
  when the owner is blocked in WaitSynchronization, letting the waiter run the queued tasks that signal
  the owner's group. The watchdog counts GPU submits as well as frames, so a long load (which keeps
  submitting) never arms it; repairs log as `mutex ... repaired (frozen owner)`.
- Checked (2026-12-08, Windows, background): the runtime builds; a 35 s background run boots and plays
  at 60 FPS and exits clean, with no repairs logged (the heal never arms while frames flow). The freeze
  is not reproducible on demand: owner check M19.

### Bug 59: laptops ran the game on the Intel iGPU at 4-8 FPS (fixed; not checked on a laptop)

- **Evidence** (Recomp Launcher report, 2026-12-08, v0.4.4): "my FPS very low like 4-8-6 fps" on a Core i7-14700HX with
  an RTX 5060 Laptop GPU. Its log: `OpenGL: Intel / Intel(R) RaptorLake-S Mobile Graphics Controller`, 3-9 FPS for
  10 minutes. Upstream issue #57 is the same ("forces use of integrated graphics").
- **Cause**: on hybrid laptops the NVIDIA (Optimus) and AMD (PowerXpress) drivers give a program the dedicated GPU
  only when a profile or the program asks for it. The exe exported neither `NvOptimusEnablement` nor
  `AmdPowerXpressRequestHighPerformance`, so Windows kept it on the iGPU.
- **Fix** (`runtime/entry.c`, Windows only): the exe exports both, set to 1. `objdump -p` lists them in the build.
  Linux is unchanged (PRIME offload is picked by environment variables there).

### Bug 60: dynamic resolution went up while the game ran at 5 FPS (fixed)

- **Evidence**: the same laptop log (bug 59): `gpu: internal resolution 225% -> 235%`, then 245% and 255%, while
  `performance:` read 4.5-6.3 FPS with the GPU thread 22-39% busy.
- **Cause**: `res_dyn_step` (`gpu_gl.c`) raised the scale whenever the GPU thread had headroom (little time in swap,
  under 65% busy), without looking at the frame rate. On an iGPU the time goes into the driver on another thread, so
  a slow game looked idle and kept getting a higher resolution.
- **Fix**: headroom also needs at least 28.5 FPS, the same line below which the scale is lowered.

### Bug 61: an RX 6800 XT hung at the title screen on v0.4.4 while memory filled 32 GB (fix untested on AMD)

- **Evidence** (Recomp Launcher report, 2026-12-08): ran on v0.4.0, after the update to v0.4.4 "stuck on the start
  screen, RAM use reaches my 32 GB" (Ryzen 5 5500, RX 6800 XT, Adrenalin 26.11.2, frame generation on). Its log
  stops drawing at 5.5 s: `6 s without a new image`, the GL thread "in a batch" inside a sync call, and the compile
  thread "in the driver for 6115 ms" at the same moment; 15 s and 30 s later nothing has moved.
- **Cause (likely)**: two threads inside AMD's OpenGL driver at once, a draw batch with a sync call and a shader
  compile. v0.4.4 compiles many more programs in the background (bug 52), so the two meet early. Intel's driver
  does the same and gets driver exclusive mode (`glq_excl`: compiling and drawing take turns inside the driver);
  AMD did not.
- **Fix** (`gpu_gl.c`, `worker_start`): on Windows, driver exclusive mode turns on for AMD (`GL_VENDOR` "ATI" or
  "AMD") as well as Intel. `driver_exclusive=0` in the `.ini` or `SWR_DRV_EXCL=0` turns it off, `=1` forces it.
  The log line no longer says only Intel. Bug 54's AMD crash also happens in a sync call; this may help it too.
- **Checked** (2026-12-08, RTX 3060, background run of 60 s of this build next to the v0.4.4 game code): starts
  and runs at 61-68 FPS; NVIDIA does not use exclusive mode, so nothing changes there. Not checked on AMD.

### Bug 62: player reports reached us without a usable log or error (feature: GitHub issue link)

- **Evidence**: Recomp Launcher hub reports arrive with no log or a wrong one (bug 55), and a crash's box only said
  "See the .log", so most players never sent it.
- **Change**: `launcher/report_issue.py` builds a prefilled
  `https://github.com/Fulixts/OpenJamboree/issues/new?labels=bug&title=...&body=...` link from a log: the header lines
  (runtime/setup version, OS, CPU, GPU, disk), the error (`FATAL:` line or the setup's failure) and the last 60 lines,
  dropping the oldest lines until the link fits 7,000 characters (GitHub refuses about 8 KB). Before encoding it
  replaces `C:\Users\<name>`, `/home/<name>`, `/Users/<name>` and `/root`, the user name as a whole word anywhere (each log line is scrubbed whole before its 300-character cut),
  the `nickname=` from the `.ini` next to the log (not the default `Player`), and any run of 32+ hex digits
  (`prod.keys` values) with placeholders. There is no token and no API call: the player's browser opens the form and
  only their Submit posts it, with their own GitHub login. The log's folder opens next to the page.
  The graphics form asks for no log attachment; other reports retain their existing attachment prompt.
  RecompLauncher 0.95.0-beta.2 shows a short log tail, which can omit the crash context even if the native
  form kept it. The player-facing checklist uses only details already recorded for the same session.
  - Setup (`prepare.py`): a failure prints the link as its last lines (the launcher shows the last 10). Run by hand
    from a console, it asks `[y/N]` before opening the browser.
  - Game (`plat.c` `fatal()`, where the crash handler's "The game crashed..." also ends): the error box becomes a
    Yes/No question (Windows `MessageBox`; Linux `zenity --question` or `kdialog --yesno`, nothing without them or
    without a display). Yes runs the helper with `--open` (found from `games/`, a source checkout or `games/branches/<branch>/`; the release's `python/python.exe` on Windows, `python3`
    elsewhere) and waits up to 30 s before exiting. Background test runs (`SWR_BACKGROUND=1`) keep the plain box.
- **Driver-crash reporting follow-up (2026-12-11):** A long queue dump displaced the exception and the
  current wrapper from the 60-line tail. For a recognized graphics-driver fatal, the form now uses only
  the last crash's numeric signal, recognized driver basename and relative offset, queue state, optional
  runtime-relative wrapper, and whether per-call checking was active at that instant. It does not copy
  the raw diagnostic block, absolute addresses or payloads. Other failure types keep their usual
  scrubbed tail. This changes reporting, not AMD rendering or the driver.
- **Queue label in the issue form (2026-12-12):** On v0.4.18 a synthetic driver fatal with a named replay
  kept the runtime offset but lost the name in `--log ... --print`. The form now includes only an exact,
  known replay label on a complete batch line. A wait is not a replay; a missing or unknown name leaves
  the existing summary unchanged. This does not explain the RX 7900 XTX crash in #68, or establish
  that the original log contained a label. No game, driver or player data was used to test the form.
- **Checked:** see the playtest log (section 7) and `python launcher/report_issue.py --selftest` in CI:
  synthetic logs exercise the actual `--log ... --print` path, privacy, repeated sessions and the link cap.

### Bug 63: repeated shader warm-up slices on the render submission thread (bounded)

The playtest reports describe cold-scene shader hitches across multiple GPUs. The seed introduced in bug 52 is useful, but the nominal 2 ms translation slice ran on
*every GPU queue iteration*, even multiple times without a new frame. Now it is admitted at most once per
fresh frame and at most 60 times a second, with one slice every 100 ms if frames stop. The 64-entry source
backlog cap is checked inside the slice too. Offline precompilation is not paced. Pending/new shaders also
reset the dynamic-resolution upshift streak, so precompile-era samples cannot immediately trigger a reallocation.
A single translation/driver compile can take longer than its budget. No claim that all hitches or black textures are fixed.

**Drivers without program binaries (WSLg test).** A valid program-binary function pointer does not mean the
driver exposes any formats. Mesa D3D12 26.0.3 on an RTX 3060 reported zero; llvmpipe on the same system reported
one. The warm-up workers discard their live GL program after the job. With zero formats, the app cannot save or
later reuse its own linked binary. Normal play now skips this speculative seed/pack replay and leaves both files
untouched. Actual draws still compile their shaders. A driver's own cache is separate, and explicit offline runs
are not reclassified as portable binaries. In two 75 s title-flow runs with native scale, no frame generation
and no frame skipping, the sampled compiler count fell from 1,738 to 125. The median sampled swap rate was
11.9 vs. 12.1/s; this is not a 60 FPS result or proof of less visual stutter. Title animation timing differed.
A 30 s positive-control run of the same patched runtime on llvmpipe kept the seed replay and wrote 387 driver binaries.

### Bug 71: an early Easy Setup wait did not identify the active package reader step

When setup displayed 1%, it waited for the metadata reader to return before printing which file it
had checked. It now records three fixed log markers before each potentially slow step: preparing
the package reader, reading base metadata, and reading update metadata. The new markers contain no
paths, filenames or keys. These are log messages, not progress estimates, retries or timeouts.
A v0.4.8 report described a 30-minute wait at 1% with no setup log. The cause of that wait remains unknown.
For a repeat, the package version and the last stage marker (or last completed `--info` on older
versions) plus the wait duration are enough to narrow the stage; omit paths, keys and game files.

### Bug 64: installation can look stuck at 45% during recompilation

The 45% installation report attached a changelog, not the installer's output (see bug 55). At 45% the launcher analyzes
and generates game code, compiles hundreds of files, and links. It now labels analysis, counts generated chunks
across 45-50%, counts compiled files up to 90%, and announces linking at 92%. It never invents progress for
a hung tool. Nonzero exit status and the setup log/issue workflow are preserved. This addresses missing progress,
not proof of the original install failure. The extractor error also had no usable tool log.

**Triage of the other feedback:** Windows hybrid GPU selection and the low-FPS resolution guard were
already addressed in bugs 59-60; check the actual OpenGL adapter, not the laptop's spec sheet. The AMD
startup stall with both GL and compilation blocked is tracked in bug 61; its hardware fix is unconfirmed.
A separate driver exception has the second-start diagnostics in bug 54. A character-selection crash did
not include a crashing session; Linux aspect/texture issues lack the affected scene or screenshot.
The Linux hybrid log covers the working adapter, not the stalled one. Intermittent board stutter needs
a scene and timestamp even if a session's median FPS is good. Online host/join already exists in the
launcher (same LAN/VPN). Game update 2.4.0 remains a separate port request, not an installer fix.

### Bug 65: full-extent depth copies overran the texture by one texel (fixed)

In a visible Linux WSLg/Mesa D3D12 replay the island map issued depth copies through the 2D engine,
followed by repeated GL_INVALID_VALUE messages about source X or width. The copy path used the texture
*allocation* dimension helper for its origins as well as extents: a zero origin became one even at 1x.
A full-width copy then exceeded the last column; smaller copies could be displaced without a driver error.

Depth copies now clip to both guest surfaces before scaling, preserve texel zero and separately round
the beginning and end on both sides. A collapsed subpixel region issues no GL copy. No other renderer
path changes. Regression tests cover full extents, clipped edges, fractional scales, one-texel targets
and empty intervals. A local replay reached the same island menu, exercised the actual depth copy
and did not report the previous GL copy error. This is a correctness fix, not a frame-rate claim.

### Bug 66: setup returned Already built without the game data (fixed in the setup retry path)

A synthetic installation with matching build metadata, program, code library and `exefs/main` but no RomFS
was reported ready. The fast path and the decision to reuse an extraction tested only for `main`. A moved
library could also leave the old `game_dump` active. This is an independent setup reproduction, not evidence
that a particular player report or a long loading screen had this cause.

When setup runs, it checks the supported main hash and the runtime's Jamboree data landmarks. An already-
built game can use its nonempty raw image; a build needs the unpacked tree to discover NRO modules. An empty
raw image shadows the directory and is not usable. A complete, matching custom dump is kept. If the link is
stale, only its effective INI value is changed. If data is missing, current binaries can be reused after a
validated extraction from the supplied local packages. Displaced managed files are backed up under the setup
data directory; saves, unrelated files and other settings are not moved. A failed repair is not ready.
Windows and WSL: synthetic setup runs with valid, moved, absent, partial and wrong-version data
states. This verifies launcher decisions, not every asset, loading time, or gameplay FPS.

### Bug 67: an optional Windows shader pack scan postponed the opening image

Before starting the guest, Play walked the recorded shader pack and opened every matching binary
for reading just to close it without reading. On Windows, hundreds of first data opens on an
already-populated cache could take seconds. The scan now uses file metadata as an optional scheduling
hint for ordinary, plausibly sized files. Missing paths still queue the shader; unusual paths and
other platforms keep the previous probe. A hint is not a validated hit: the actual demand loader
reopens the file, reads its contents, and checks the driver's link result. Shader formats, cache
writes, preparation and timeout/recovery policies are unchanged. No cache or settings reset is needed.

### Bug 68: Windows Easy Setup can link its GNU C++ archive with the wrong compiler

Issues #32 and #37 report unresolved `std::__cxx11::basic_string` symbols from the bundled SPIRV-Cross
archive, with clang/LLD in the runtime link. After installing its private GCC/G++ toolchain, Easy Setup
did not pass its path to either build: the recompiler's automatic search could choose a target-prefixed
compiler on PATH first (or TCC). The launcher now passes the installed GCC explicitly for both the runtime
and game module. Manual compiler selection in the developer CLI and existing ready installations are unchanged.
The selection failure is reproduced with a conflicting PATH; the original players' setups were not retested.

### Bug 70: empty UDP receive polls drowned out the online game log

In one attached Windows v0.4.15 log excerpt, 50,350 of 50,992 lines were the same guest
`RecvFrom` result: -1, errno 11. The excerpt ends with a normal window close and does not reproduce
the reported host exit or identify the cause of the stutters.
The runtime now omits only that result line when the descriptor or the individual call requested
nonblocking mode. It leaves all guest replies unchanged, keeps the separate bounded request trace,
and still records other commands, errors, successful/zero-byte packets and blocking receive timeouts.

### Bug 69: Easy Setup retried an HTTP 451 as a connection failure

The Windows compiler download used four attempts on every HTTP error, including 451 (Unavailable For
Legal Reasons). With an explicit 451, Setup now stops the request and shows the code and standard
reason. The response body, custom reason, headers and redirect URL are not needed or shown. There is
no alternate source or change to package verification. Ordinary 403 responses are not labeled as
country restrictions.

The offline regression runs the launcher's manifest command and both Windows dependency paths (GCC
and G++) with a simulated 451. This does not show that a particular provider denied the player in
issue #37: their attached output documents the later runtime link, not a failed HTTP request.

### macOS CI follow-up: Apple Silicon pairwise-add equivalence

The [macOS job on #58](https://github.com/Fulixts/OpenJamboree/actions/runs/48867429362/job/150274732313)
compiled both runtimes, then failed synthetic lane case 350 (two subnormal operands, negative
zero and infinity). In contrast, an [earlier job](https://github.com/Fulixts/OpenJamboree/actions/runs/48830886323/job/150144865912)
did not acquire a runner and ran no steps. Do not count an unassigned job as a code failure or a pass.
The native check found identical result bits but a spurious invalid-operation flag in the
decoder (case 350, round-to-nearest). Both Apple Silicon paths now use hardware FADDP .2S. ZIP and the
non-Apple path are unchanged. The test retains the complete result and exception comparisons and
checks the incident's four input bit patterns against an actual ARM instruction on arm64.
This is not a Mac gameplay or frame-rate measurement.

## 3. Features added

- GitHub issue link on errors, 2026-12-08 (bug 62): a crash or fatal error asks "Open a GitHub issue with this
  error?" and a failed setup prints the link; the report is prefilled from the log, scrubbed of the user name, home
  folder, nickname and key-like hex, and only the player's own Submit sends it.
- Frame generation in the Esc menu, 2026-12-08 (bug 57): Graphics > Smoothness > Frame generation (`lsfg=`,
  `lsfg_target=`, `lsfg_multiplier=`) — Off, Up to 60 (fills dips to 60 like the console's rate), or 120 (x2, smoother
  motion) with the player's own Lossless.dll. The game itself still updates at 60 a second at any of these; generation
  pauses by itself while `online=1`.
- Shader seed, 2026-12-08 (bug 52): the launcher's setup step lists the game's shader programs from the player's own
  dump (`tools/shader_seed.py`) for the runtime to precompile in the background, so a new install doesn't compile
  every shader on its first visit to each scene.
- Esc menu, 2026-12-07 (upstream's F1 panel folded in; the owner wants nothing on F1): Graphics gets Texture filtering
  (`anisotropic_filtering`), FPS limit 60/30/90/120/Unlimited (`fps_limit`), FPS counter (`show_fps`), resolution
  25-400% with "Rendering the 3D scene at W x H"; Audio gets Smooth audio slowdown (`audio_slowdown`); Controls gets
  Mouse (Windows: `mouse_right_stick`, `mouse_invert`, `mouse_sensitivity`) and Shortcuts: each shortcut key can be
  changed (F1-F12, Insert, Delete, Home, End, Page Up/Down, Pause, Scroll Lock), saved in a new `[Shortcuts]` section
  as `hotkey_screenshot` (F3), `hotkey_fps_limit` (F4), `hotkey_trace` (F5), `hotkey_record` (F6), `hotkey_capture`
  (F7), `hotkey_fast_forward` (F8), `hotkey_joycon` (F9), `hotkey_normal_speed` (F10, new: back to 1x) and
  `hotkey_fullscreen` (F11). A key another shortcut has moves over to that one's old key. The three backends
  (Windows, X11, SDL/macOS) read the same table (`hotkey_action` in `main.c`). Not `key_*` names like upstream:
  those are our `[Keyboard]` game keys.
- Taken from upstream 1.0.5 (2026-12-06): `.ini` options `show_fps=1` (FPS counter in the window's top-left corner,
  not in captures), `anisotropic_filtering=0/2/4/8/16`, `fps_limit` 90 and 120 (and 60 written instead of the old 1),
  `crash_dump=1` (`[Debug]`, writes `crash_*.dmp` next to the log on a crash, Windows), a video memory guard that
  keeps the resolution scale below what fits, and a log header (system, build, who started it, settings changed from
  the defaults). The Esc menu's 60 FPS switch now writes 60.
- Keyboard rebinding: `[Keyboard]` in the game's `.ini` has `key_a` ... `key_rstick_click` (24 keys), each a comma list
  of key names (A-Z, 0-9, Space, Enter, Backspace, Tab, Up, Down, Left, Right, Shift, Ctrl, Alt); the defaults are the
  old fixed keys (A = `X,Space`). `main.c` (`keybind_bits`) maps a key to buttons on every press, so a change applies at
  once; Windows and Linux use the same table (`backend_x11.c` turns X11 letters and digits into the same codes). The Esc
  menu's Controls tab is a table: a Switch button icon drawn by the menu, its keys, and its controller button; a
  selected row waits for the next key (that key leaves any other button) or controller button (bug 39), plus "Reset
  keys and controller buttons". U/O (stick clicks) now
  work on Linux too. Not on macOS (SDL backend, no Esc menu). A self-check of the parsing (`keybind_set` moving a key,
  spaces and case in the .ini, F-keys refused, reset) passed on 2026-12-04.

- Esc menu redesign and controller rebinding (2026-12-05, bug 39): console-style rows driven by keyboard, mouse or
  controller, English text, a bigger panel, and `[Controller]` `pad_*=` lines that rebind every controller button
  (Windows and Linux).

- Joining without the host's IP: `online_host=auto` joins the game that announces it hosts in the lobby (with the port
  it announces). Esc menu > Rede: "Entro no host da rede"; Recomp Launcher: the game's page, Online play (Off, I host,
  Join the host on my network), through `config`/`settings` in `recomplauncher.json`. Linux and macOS have no Esc menu,
  so this is their way in without editing the .ini. A joining game checks once, when online starts, that the host's
  server answers (a TCP connect to its port, 3 s) and logs `online: the host's server at <ip>:<port> answers` or `no
  answer ...`; the Rede tab shows the result and "Testar conexão com o host" checks again. Checked 2026-12-03 with two
  copies on one PC: the joining copy found the host 2 s after it started and its check said the server answers; the
  host logged the check as `reached the server and closed (a connection test)`. Matchmaking through `auto` was not
  reached in that run (see bug 29).

- `_work/playtest-build.ps1` builds the current Windows OpenGL checkout and updates `games/Recomp.exe` only
  after a successful compile. It stages the executable if the game is in use and keeps one rollback copy.
  Use `-ApplyPending` after closing the game. The developer guide describes the separate bundled launcher update.
- Online from a fresh build: `online_certs_ensure` (`online.c`) makes the same CA and server certificate on every
  build from a fixed seed, and a lobby (`lan.c`, UDP 47450) lets the Esc menu's Rede tab list the players on the
  network and join a host with one click. Details and the accepted risk: `.agents/docs/online-network.md`.
- `volume=` (0..100, default 100): scales the final mix in `audio.c` before it goes to the sound device; the Esc
  menu's Audio tab has a slider that applies it at once. The game's own mix stays untouched.
- `game_dump=` (new `[Game]` section in the game's `.ini`): exefs and romfs are read from the user's own extracted
  dump where it is. Saves, `sdmc` and fonts stay in `<name>_data/`. If neither `game_dump` nor `<name>_data/` has
  `exefs/main`, a folder picker asks for the dump (3 tries, then a clear error). The dump's `main.npdm` program id
  must match the recompiled code's title id.
- `switchrecomp.py --link`: recompile without copying exefs/romfs (5.4 GB), writes `game_dump=` into the `.ini`.
- Motion minigames (bug 19): **F9** switches controller 1 between a Pro Controller and one Joy-Con (R) held on its
  own, saved as `single_joycon=0/1` in the `.ini`. As one Joy-Con, the right stick (IJKL keys, or the mouse in mouse
  mode) tilts the controller up to about 60 degrees and the right stick button (**O** on the keyboard) shakes it.
  L/R press the Joy-Con's SL/SR, and the d-pad (arrow keys) moves its stick. When the game holds it sideways (menus,
  most minigames) the face buttons are mapped to where they sit on a sideways Joy-Con, so A stays A. F1 lists F9 and
  the new **U/O** stick-click keys.

- **F8** cycles the OpenGL fast-forward target between 1x, 2x and 4x. The window title shows the target. The runtime starts at 1x
  by default. The setting lasts for the session. F6 returns to 1x and locks the speed until recording ends.
  Faster speeds increase the live audio pitch. Guest rendering still runs on every game frame, while OpenGL
  window updates are paced at about 60 per second during fast-forward. Heavy scenes can run below the target.

- macOS arm64 (`feat/macos`, `docs/MACOS.md`): `setup.py` / `switchrecomp.py` build `bin/runtime_macos_sdl` and
  `runtime_macos_headless` with Apple clang; the game's C links to `<Game>_code.dylib`; SDL3 backend
  (`runtime/backend_sdl.c`); OpenGL 4.3+ from Mesa over EGL surfaceless (zink on KosmicKrisp, llvmpipe fallback);
  4 KB guest pages on 16 KB host pages (`runtime/plat.c`); real acquire/release atomics and native helpers on arm64
  hosts (`a64.py`, `runtime/cpu.h`, `cpu_helpers.c`). The game's C is compiled with `-ffp-contract=off` on
  macOS; `cpu.h` changed, so existing builds on every platform recompile once in full. Not on macOS: Esc menu, F6 recording, `renderer=vulkan`,
  folder picker.

- Local multiplayer (2026-12-07, from upstream 1.0.6, bug 46): one controller per player on Windows; `multi_controller`
  in `[Input]` (1 default, 0 = every controller is player 1).
- Widescreen (2026-12-07, from upstream 1.0.6, bug 47): Esc menu > Graphics > Aspect ratio (`aspect_ratio=` 16:9,
  16:10, 21:9, 32:9 or window) and Widescreen HUD (`wide_hud=`, 1 default), applied live.

## 4. Diagnostic switches added

- `SWR_ASYNC_TEXTURE_CACHE=1` (OpenGL, experimental; unset for the original synchronous writer):
  copies already converted BC3 blocks to a FIFO worker, at most 256 entries / 32 MiB including the
  entry being written. Pending reads use a copy of those bytes. A full queue or failed worker
  falls back to a synchronous write. A complete temporary is renamed into place; interruption can
  leave an ignored temporary and an unpersisted entry is rebuilt on demand. Normal exit gives the
  optional cache a bounded drain. It does not precompute textures or shaders and does not change saves.

| Env var | Effect |
| --- | --- |
| `SWR_REPORT_ISSUE=print` | a fatal error skips its dialog and prints the GitHub issue link `launcher/report_issue.py` builds from the log (tests of bug 62) |
| `SWR_PRECOMPILE_EXIT=1` | legacy gameplay diagnostic: tries the background queues and then exits. Not the dedicated setup command and not proof of a persisted cache (bug 52) |
| `SWR_CS_READBACK=persistent` / `=call` | how compute results are read back: persistently mapped buffers (default outside NVIDIA, and on native Windows desktop RTX 3060 with GL 4.4+; bug 42) or a driver call |
| `SWR_GL_READBACK=map` / `=get` | other GPU buffer readbacks: `glMapBufferRange` (default outside NVIDIA) or `glGetBufferSubData` |
| `SWR_VIRTUAL_PADS=N` | players 2..N+1 get a controller that presses nothing, also in background mode (tests of the player count screens) |
| `SWR_NO_TUNE_SITES=1` | at recompile time, leave the widescreen sites (bug 47) as the game's constants |
| `SWR_GL_CHECK=<seconds>` | end every queued OpenGL call with `glFinish` for the first seconds, so a driver crash names its call (bug 54); on by itself for 40 s after a crash inside the graphics driver |
| `SWR_GW_DELETE_NOW=1` | delete the buffers a draw wrote right after queuing their readback copy, as before bug 54 (by default they wait for the readback) |
| `SWR_VA_CHECK=1` / `=0` | check the bound vertex and index buffers before every draw (default: the first 20000 outside NVIDIA) |
| `SWR_GL_DEBUG=0` | turns off logging the video driver's own error and warning messages (on by default; the crash report shows the last one) |
| `SWR_CRASH_TEST=driver` | crashes inside the video driver on purpose, to check the crash report names it |
| `SWR_TEST_VRAM_FREE_MB=<MB>` | tests: pretend the graphics card reports this many MB of free video memory (needs `NVX_gpu_memory_info` or `ATI_meminfo`), so the video memory guard caps `resolution=` above 1 to what would fit; checked once a second |
| `SWR_TEST_FPS_DUMP=1` | with `show_fps=1`, writes the window's top-left corner to `captures/fps_overlay.ppm` |
| `SWR_DRAW_SYNC=1` (with `SWR_NO_GLQ=1`) | `glFinish` after every draw, logs each draw and the slow ones |
| `SWR_CMP_LOG=1` | logs shader worker jobs. `try binary` is a cache attempt. Completion labels distinguish binary loads from source compiles |
| `SWR_IPC_LOG=1` | logs every IPC call and result except hid/audio/nvdrv |
| `SWR_MENU_TEST=<tab>[:row]` | opens the Esc menu on that tab (`game`, `graphics`, `audio`, `controls`, `network`, `about`) with that row focused and, 60 frames later, saves what the window shows to `captures/menu_<tab>.ppm`; works in background mode, where nothing is on screen |
| `SWR_MENU_PAD=<kind>` | with `SWR_MENU_TEST`: draws the menu as if a controller of that kind were in use (1 Xbox, 2 PlayStation 4, 3 PlayStation 5, 4 Switch), since background runs ignore real pads |
| `SWR_BACKGROUND=1` on Linux | the X11 backend shows no window: the game draws into an offscreen GLX pbuffer and the real keyboard and pads are ignored (`SWR_X11_NO_PBUFFER=1` draws into the unmapped window instead) |
| `SWR_GL_UPLOAD_MS=N` | logs queued `glCompressedTexSubImage2D` calls that take at least N ms (from upstream, bug 32). Use with `SWR_SLOW_FRAME_MS` for board-entry stalls |
| `SWR_TRACE_DYN=lo-hi,clo-chi` (hex) | logs each function in `[lo,hi)` the first time it's called through the dispatch table from a return address in `[clo,chi)` (calls between modules, e.g. `boot.nro` → main, main → sdk) |
| `SWR_OPEN_CONTEXT_USER=1` | acc:u0 131 answers with the user again (pre-bug-4 behaviour) |
| `SWR_BRX_DUMP=1` | with `no LDC found`, lists the 64 instructions before the BRX |
| (always) `shader: BRX at ...` | why a jump table couldn't be resolved |
| (always) `pause: N s without a new image` | every gap over 1.5 s between frames (loads, stalls), with its length |
| `SWR_SLOW_FRAME_MS=50` | report frame gaps over 50 ms in `performance.txt`, with time since launch, frame number, GPU-thread work and shader queue depth. Default is 120 ms, up to 300 reports per run |
| `SWR_TRACE_TIME=1` | logs every time service call (clock, time zone, shared memory) |
| `SWR_TRACE_FN=addr,...` | (existing) now also shows the 16 bytes at the first argument after the call, for out pointers |
| `SWR_INPUT_UNFOCUSED=1` | keys posted to the window count while it isn't in front (`run.ps1` sets it) |
| `SWR_NO_DEPTH_CLAMP=1` | ignore the viewport clip control and clip in z (pre-bug-7 behaviour) |
| `SWR_NO_SIDE_DRAWS=1` | drop draws without targets even when they write storage buffers (pre-bug-9) |
| `SWR_NO_ENTRY_FLUSH=1` | don't flush a held-back draw before reading a GPFIFO entry (pre-bug-9) |
| `SWR_VB_FULLCHECK=1` | hash every cached vertex/index/storage buffer on every use (finds stale buffer bugs) |
| `SWR_ZALWAYS_FS=<hash>` | draws with that fragment shader skip the depth test (tells a draw lost to depth from one with no pixels) |
| `SWR_TRACE_ON_FILE=<romfs path part>[@ms]` | F5 trace that long after a romfs file is first read (screens that are hard to time, e.g. a music file) |
| `SWR_TRACE_TEX=1` | F5 traces also save a thumbnail of every sampled RT at each draw (`dNNNN_texK.ppm`) |
| `SWR_PROBE_FS=<fs>[,<rt addr>]` | after each draw with that fragment shader, log the average colour of its target (and of the given RT) |
| `SWR_WATCH_RT=<w>x<h>` | log what happens to RTs of that size: created, parked, revived, cleared (with the clear's registers), dropped, freed; `SWR_WATCH_RT_TRACE=1` traces the frame after a second clear in one frame |
| `SWR_NO_ICON_SWAP=1` | disable position transforms for the button icon sheets and balloon confirm mask (bugs 11 and 22) |
| `SWR_BACKGROUND=1` | background test mode: the window sits past the right edge of all monitors, is never activated, has no taskbar or Alt+Tab entry; sound is silenced (still sent to the device so audio timing is unchanged); the real pad, mouse and keyboard are ignored, only posted keys count. F7 captures and logs work as usual. `run.ps1` sets it unless `-Foreground` |
| `SWR_GL_PROVIDER=auto/native/mesa/zink/llvmpipe` (or `gl_provider=` in the `.ini`) | SDL backend (macOS, also Linux): where the OpenGL 4.3 context comes from. `auto` is `mesa` on macOS; `mesa` tries zink, then llvmpipe |
| `SWR_WSL_REQUIRE_GPU=1` | Graphical WSL2 OpenGL Play: require a recognized Mesa D3D12 hardware adapter and the open GPU bridge. If set, the active name must match `MESA_D3D12_DEFAULT_ADAPTER_NAME`. Software/unverified/mismatch exits 2; unset/0 keeps normal behavior. [Usage](PLATFORMS.md#linux). |
| `SWR_MESA_DIR=<prefix>` | SDL backend: use the Mesa under that prefix instead of Homebrew's |
| `SWR_SPEED=1`, `SWR_SPEED=2` or `SWR_SPEED=4` | startup fast-forward target on OpenGL, for scripted tests. Invalid values use 1x |
| `SWR_MUTE=1` | silence only, everything else as normal |
| `SWR_SHOT8_EVERY=N[@s[,max]]` | an F7 capture every N presented frames, optionally from s seconds after the first frame and up to max captures (default 40, also subject to the shared screenshot budget) |
| `SWR_SHOT8_FLAG=N` | while `burst.flag` exists in the game folder, an F7 capture every N presents within the shared screenshot budget |
| `SWR_TEST_SHOT_LIMIT=N` | total automated F7 captures per launch (default 12, 0 to disable, maximum 3,000). Manual F7 and runner milestones still work |
| `SWR_TRACE_EVERY=N[@s[,max]]` | an F5 trace every N presents from s seconds, up to max (default one trace) |
| `SWR_TRACE_IMAGES=0/1` | omit or enable F5 image dumps. Background tests omit them by default. Draw logs, shaders and constant buffers are retained |
| (F5 trace) | line draws also list the line widths, the shader stage registers and the first 16 vertices' float attributes; every draw lists the provoking vertex |
| `SWR_AUDIO_STALL_AT=<s>` | test: pause the Windows audio device once after s seconds, to check that a stalled device doesn't freeze the game (bug 20) |
| `SWR_SINGLE_JOYCON=1` / `SWR_NO_SINGLE_JOYCON=1` | start controller 1 as one Joy-Con / never switch to it (bug 19) |
| `SWR_TRACE_FN_EVERY=N` | with `SWR_TRACE_FN`, also log every Nth call with the 0x60 bytes its first argument points to (sensor states). `SWR_TRACE_FN` now also logs each new return address after the first 8 calls |
| (log) `hid:` | controller applet calls with their arguments and caller chain, single Joy-Con mode on/off, Joy-Con hold type |
| `SWR_NO_STENCIL_VIEW=1` | read depth-stencil textures as depth even when the TIC asks for the stencil (pre-bug-18) |
| `SWR_KEEP_DRAWN_FS=<fs>` / `0` | which copy shader protects its RT from a clear later in the frame (bug 12); 0 = off |
| `_work/sdis.py <sh_*.bin>` | rough listing of a dumped shader (word index = `case N` in the GLSL, guards, CC tests) |
| (F5 trace) | each draw also lists scissor, clip control, depth bias, stencil function, vertex attribute formats; a skipped target-less draw lists its targets, stream-out state and storage writes and dumps its vertex shader |

Tools in `_work/`: `run.ps1` launches in the background unless `-Foreground` is given. It posts keys to the game
window with `Q+E` chords and `vk@ms` holds, uses the runtime's F7 capture for screenshots, and requests a normal exit
when time is up. It refuses to start while Recomp is running. Use `-GameDir` for a separate test install that links
the dump in place and uses its own save directory. Other tools include `fn.sh` (print the generated C of one function), `dynsym.py`
(symbolize `SWR_TRACE_DYN` output), `build.py`
(rebuild the runtime, ~30 s), `stackdump.c` + `resolve.py` (every host thread's stack, symbolized), `glcompile.c`
(compile one GLSL file on the real driver and time it), `syms.py` (search the dump's symbol tables), `thr.py`
(symbolize `threads.txt`), `get_gxx.py`.

## 5. What the finished product is

A Windows build that plays Jamboree from the user's own dump, without shipping anything of Nintendo's.

What the user does:
1. Dumps their own copy of the game and the 1.1.0 update on their own Switch, extracts `exefs/` and `romfs/` with
   their own keys (hactool), as in `README.txt`.
2. Runs the package's tool once: it recompiles `exefs/` into `<Game>_code.dll` on their PC (GCC, a few minutes) and
   links their dump folder (`--link`, nothing copied).
3. Starts the game. Settings in `<Game>.ini`; saves in `<Game>_data/save/`.

What the distributed package contains (no game data, no game code):

| Ship | Why |
| --- | --- |
| `SwitchRecomp.exe` (tool), `switchrecomp.py`, `a64.py`, `codegen.py`, `nxloader.py`, `brt.py`, `tools_sym.py` | the recompiler that turns the user's own exefs into a DLL locally |
| `bin/runtime_win64_win32.exe` | the runtime (OS services, GPU → OpenGL, audio, video) with the fixes above |
| `runtime/` source, `LICENSE.txt`, `NOTICE.txt`, `README*`, `CHANGELOG.txt` | AGPL v3 requires the source; NOTICE requires the MZ Labs credit and startup screen |
| `Install.bat`, `tool/get_deps.py` | downloads Python and GCC (+ g++) on the user's PC, hash-checked |
| `tcc/` | small compiler fallback (LGPL) |
| `docs/JAMBOREE_PORT.md` | this file |

Never shipped (each one is Nintendo's work or derived from it):

| Do not ship | What it is |
| --- | --- |
| `Recomp/exefs/`, `Recomp/romfs/`, `Recomp/control*` | the dump itself (code, 5.4 GB of assets, icon) |
| `games/Recomp_data/` | a copy of the dump, plus the user's saves |
| `games/Recomp_code.dll`, `games/Recomp_build/` | the game's code translated to C and compiled: a derivative of the game's code |
| `games/shader_cache/`, `games/captures/`, `games/*.log`, `threads.txt`, dumped `shader_*.glsl` | the game's shaders, frame dumps, logs |
| `games/Recomp.hints` | addresses inside the game's code (generated per user) |
| Nintendo fonts, keys, firmware | never needed: the runtime has its own font fallback |

Rule: everything the game needs is read from the user's own dump at build or run time. A release must pass a check
that no file in it came out of the dump (`.gitignore` here already excludes `games/`, `gcc/`, `python/`).

## 6. Files needed at run time (per user install)

```
<Game>.exe                 runtime (copy of bin/runtime_win64_win32.exe)
<Game>_code.dll            built locally from the user's exefs
<Game>.ini                 options; [Game] game_dump= points at the user's dump
<dump>/exefs/main, main.npdm, rtld, sdk, subsdk0           user's dump (read in place)
<dump>/romfs/...           user's dump: Archive/, movie/, nro/ (boards + minigames), stream/, boot.nbinit, ac.nx.archiveconfig
<Game>_data/control.nacp, icon_AmericanEnglish.dat         title and icon for the tool (copied, user-local)
<Game>_data/save/          created by the game
```

Note: the minigames and boards are NROs in `romfs/nro/NX_Release/`. The recompiler compiles them too
(`nxloader.romfs_nros`), so the romfs NROs are part of the code build input as well.

## 7. Playtest log (found, not all fixed yet)

2026-12-12, bug 70: the Linux loopback BSD service regression logged 50,000 result lines for
50,000 empty nonblocking receives before the change and none after. The same fixture checks
data, source address, guest return/errno and the diagnostic for a real blocking timeout.
No online game crash, gameplay stutter or cross-machine play was reproduced by this socket test.

2026-12-12, bug 54: no-driver regression, not a playtest. On main the 65th draw source was deleted
before any fence. With the fix, 795 synthetic copies (562 draw sources) through the real staging
code used five fences, preserved every word and released no source early. No AMD GPU, driver or
game assets were used.

2026-12-11, private-peer adapter: six local selector fixtures passed with simulated routes and
interfaces, with and without UBSan. No packets were sent or routes changed; this was not a live VPN match.

2026-12-12, bug 71: Windows and Linux/WSL setup entry points were run against a local synthetic
reader held first on the base and then on the update. Its matching stage was already the last log
line before each read returned, while the only progress event remained 1%. Both runs still rejected
the synthetic unsupported update with exit 1. No real player installation was reproduced.

2026-12-11, bug 67: four isolated, visible and muted Windows OpenGL launches on an RTX 3060.
With the same populated application cache copied to two new paths, the window appeared at +0.51 s in
both; the interval from the saved-input summary to the first guest service call fell from 2.46 to
0.07 s. The opening artwork was first captured by +6.68 s (control) and +4.58 s (candidate);
on the same paths in reversed order it was captured by +5.28 s and +3.89 s. These are sampled
upper bounds, not the exact first present. White transitions followed the artwork on both binaries.
All four runs closed normally. This does not establish a fix for a later hang or a gameplay FPS gain.

Everything seen in manual and scripted play goes here first, fixed or not, so nothing gets lost.

| Date | Where | What | State |
| --- | --- | --- | --- |
| 2026-12-11 | Windows, Lumber Tumble first visit | In the first 4.5 s, the corrected local archive preparation reduced source compiles from 36 to 1; the bridge was textured at the first sampled frame (+2.14 s). | Bounded playtest; entry hitches remained. Not a 60 FPS or loading-time guarantee. [Details](EXTENDED_SHADER_CONTROLS.md). |
| 2026-12-10 | Mega Wiggler, fixed board camera; native Windows, Ryzen 9 5900XT, RTX 3060, 100% scale, no generated frames | The same process switched between the original reciprocal-square-root helper and the table. Mean native FPS rose 1.7% in A/B/B/A order and 2.5% in B/A/A/B order. | Fixed camera only. A separate table run averaged 59.045 FPS at the HUD. Rolls and movement still fell below 60. |
| 2026-12-10 | Lumber Tumble with moving bots, same PC and visited cache | Original: 59.999 native FPS; table: 59.995. The bridge and match rendered normally. | No measured minigame FPS or tail-latency improvement. No macOS gameplay test. |
| 2026-12-11 | Easy Setup, synthetic Windows selection | Two compiler candidates; both build commands now point to the release-local GCC | regression reproduced before the fix; native archive link smoke runs in Windows CI, not a player retest |
| 2026-12-11 | Native Windows OpenGL, RTX 3060, first board visit with an isolated cache | Same 156 texture uploads / 233 misses: largest cold frame ~999 -> 626 ms, or ~1,003 -> 604 ms in reverse order. In the first pair 705/705 cache files were byte-identical; reopening the same cache took ~483 vs ~466 ms. The observed white transition did not shorten. | Clean distribution runtime and ordinary guest module reached the board, closed normally, wrote 705/705 byte-identical entries without failures or leftovers. Opt-in for the first-write hitch only. |
| 2026-12-11 | Lumber Tumble with bots, visible/muted native Windows, FPS overlay on in both arms | Verified active play: 59.999 FPS synchronous vs 59.990 FPS queued over 12.5 s each, p95 18.48/18.39 ms, one swap per measured frame. Separate board-motion samples ended at the shop with different characters and dice (53.86 vs 52.48); not a controlled difference. | No measured gain in this minigame; 60 FPS sustained on every board is unverified. |
| 2026-12-11 | Offline graphics diagnostic (no game or GPU) | Queued indexed draw and buffer bind correctly distinguished from a separate producer wait; unknown records stay unnamed | evidence for future reports, not a fix or retest of the AMD crash (bug 54) |
| 2026-12-11 | WSLg, standalone Linux X11 runtime | With the opt-in guard: RTX/D3D12 accepted, llvmpipe rejected before play, alternate backend reported unverified. Unset used the normal hardware runtime path. | Selection checked, not a 60 FPS result. |
| 2026-12-08 | GitHub issue link, scratch `games/` of this branch (runtime and game code built from it), background | Failed setup (`prepare.py` with a missing `prod.keys` under the home folder): the last lines are the reason and a 1,224-character link titled `Setup failed: The prod.keys file is missing: C:\Users\<user>/...`. Forced crash (`SWR_CRASH_TEST=driver`, `SWR_REPORT_ISSUE=print`): crash handler, `FATAL: The game crashed inside the graphics driver (nvoglv64.dll)`, then a 5,191-character link with the runtime, system, OpenGL lines and the last 48 log lines; neither link holds the Windows user name or the test nickname. An older code DLL's `fatal()` gave a correct link too | works (bug 62); the Yes/No box and the browser opening not clicked here, Linux dialogs not run |
| 2026-12-08 | Owner, Recomp Launcher build v0.4.4, fullscreen | Twice in one evening: another window put in front of the game for a while; on returning, the image was frozen and the music stuttered, and only closing the window got out. The session log shows FPS decaying 70 -> 30 over ~2.5 min, then frame 211248 stuck at 0.0 FPS (GPU idle) for over 10 min; its thread dump has the nn::async workers in the cycle of bug 58 | recovery added (bug 58); owner check M19 |
| 2026-12-08 | Owner, Recomp Launcher build v0.4.4, online alone over ZeroTier (the friend's game left open from the previous session) | Entering Online never connected: `no host found on the network (online_host=auto)`, the npln DNS answer `-` on every retry. Adapter, firewall and id token all fine. A UDP 47450 sniff showed the friend's idle game helloing undecided every 2 s | bug 56 (the election is blocked by the idle game); fix built, owner check M17 |
| 2026-12-08 | Recomp Launcher review: v0.4.0 on an RX 9070 XT (driver 32.0.32029.2010, Ryzen AI Z2 Extreme) closed with an access violation after 8 s. Another: Linux hybrid laptop (Radeon 780M + RTX 4050, NVIDIA 615.71.09), smooth on the Radeon, slow and stuck on the first loading screen on the NVIDIA | AMD: bug 54 (the same crash as upstream issue #32). Linux NVIDIA offload: no log yet, next step 24 |
| 2026-12-08 | Background cold-cache route to Mega Wiggler's Tree Party, before and after the shader seed | Before: 290 frames over 50 ms, 9 over 1 s, ~140,000 draws skipped while compiling (missing/black models). With the seed compiled: 90 slow frames, 2,177 skipped draws; 2-3 s gaps without a shader pending remain on board entry. | improved (bug 52); loading gaps open |
| 2026-12-08 | Windows background run, 90 s, two virtual pads, every player one Joy-Con, 21:9 | Players 2 and 3 connected, the hold type and the controller applet answered, HUD camera widened 1920 to 2520, no crash; about 35 FPS with another build running on the PC | bugs 49-51 run; real pads and a motion minigame still to check (M15) |
| 2026-12-08 | Frame generation in the Esc menu (background, this branch; isolated folder from the local dump) | Graphics capture (`SWR_MENU_TEST=graphics:9`) shows "Frame generation: 120 (x2, smoother)" from an `lsfg_target=120` ini; a 75 s run plays normally (2,925 frames by 72 s, no failed shaders) and logs `lsfg: no Lossless.dll`, as this PC has no Lossless Scaling | menu verified; generation itself is owner check M18; the online standby is code-reviewed, not run (bug 57) |
| 2026-12-07 | Recomp Launcher player reviews (6, 33% positive) | Unpack failure `exit 3762504530` (Ryzen 7 9800X3D, RTX 5080). Black screen for a few seconds on the first visit to each scene, fine on the next (i5-13420H, RTX 4060 Laptop); "low FPS and no shader preloading" (RTX 2060 SUPER); hitches while textures load (9800X3D). Low FPS, some textures wrong and slow loads, better in an emulator (Ryzen 5 4600G, RX 6600). A request for online play from inside the launcher | unpack: bug 48 fixed. First-visit stalls: known (load hitches, bugs 16, 26, 31), next step 27. AMD: no log yet, next step 24. Online from the launcher: next step 28 |
| 2026-12-06 | Owner, online party with the friend on Linux, evening | The friend dropped twice in the middle of the party; both times he came back and the party continued where it stopped. "No fim foi bem legal." Host log: the friend's game stayed connected, the player-to-player link timed out. | open (bug 44) |
| 2026-12-06 | Owner, online party with a friend (two PCs) | Online works through a whole party: "100% playable". Sometimes text shows with letters missing ("alface est    isuali  ando o tabuleiro."). | online confirmed; letters open (bug 43) |
| 2026-12-05 | Two copies on one PC (visible, scripted), plaza PC groups | B's "Entrar em um grupo" now lists A's group with name and character (the first draw had letters missing from the name, "A  i riao"; the next one was right). "Sim" joins (host log `joins group ... -> joined`, 2/4 on both), then B leaves on its own 0.5 s later and shows the list again; the owner saw "não foi possível". Later runs: B's stack shows `menu00::JoinSessionFiber` leaving because `IsHost()` is true on B; three runs where A's "Partida online" did nothing were the TLS race (two handshakes at once broke the host's RSA key). | list fixed; TLS race fixed; join still drops (bug 40) |
| 2026-12-05 | Two background copies on Windows, guest on `127.0.0.1`, plaza PC groups | The guest reached the server and the list showed the full host name. The server accepted the join; the guest logged `Join Fail` about nine seconds later without `Join End`. | loopback reaches the server; game session still fails (bug 40) |
| 2026-12-05 | Same Windows pair, guest on the host adapter IP, plaza PC groups | The guest logged `Join End`, then `LeaveSession Start` 0.22 s later. `SWR_BEX_BT` printed on two listener calls; the game remained running until the replay stopped it. | reproduced the post-join exit; backtrace survived (bug 40) |
| 2026-12-05 | Same Windows pair, separate loopback addresses, plaza PC groups | Host on `127.0.0.1`, guest on `127.0.0.2`. Both stations joined, then the guest went from `Join End` to `LeaveSession Start` in 0.50 s. | distinct station IPs do not prevent the exit (bug 40) |
| 2026-12-05 | Same Windows pair, plaza PC group, party started from the group, focus allowed | Before the fix both games froze after "Open End" when the host pressed Começar. With `docs/__gs/m` merged into `docs/__gs/s` both went through Amigos, rules, Floresta do Mega Wiggler, the intro and round 1 (Espigão, Goomba, Anfitriao, Amigo dice turns) to the minigame roulette, screens matching. Minijogos dinâmicos = Sim stops at "algum controle não foi sincronizado" (Joy-Con motion). | fixed (bug 40); two-PC run still to check |
| 2026-12-05 | Same Windows pair, separate loopback addresses, plaza PC groups, `ip` published as 1 | The guest joined and stayed: no `LeaveSession Start`; both screens showed "Preparando a festa... 2/4" with Anfitriao and Amigo. Party start not tried yet. | fixed (bug 40); party start and two-PC run still to check |
| 2026-12-05 | Owner, Recomp Launcher build, Esc menu | No mouse arrow and no button icons in Controles (the launcher's runtime predated #14), a poor look, a small window, Portuguese text, and a controller that walked a Tab-like focus box through the menu. Asked for English, a bigger window, console-style controller use (up/down rows, left/right values, LB/RB tabs) and a Controls table of Switch buttons with their keyboard key and controller button (Xbox, PS4, PS5) that a click rebinds. | redesigned (bug 39); background captures checked, real pad and arrow are owner checks M13, M14 |
| 2026-12-04 | Owner (Windows) and a friend (Linux in Docker), ZeroTier | With the owner's IP typed in, the friend joined: both searched in Mario Party > Todo o mundo, were matched with two CPUs, the intro played, and the friend dropped at the turn-order dice roll (bug 38). A room the owner made at the plaza PC never showed for the friend: the host serves only the random search (no room list, join or friends yet). | drop not reproduced after bug 37's fix (bug 38); plaza PC rooms open (next steps) |
| 2026-12-04 | Owner, Recomp Launcher build, online | Online switched on in the Esc menu while playing: Conectar looped back to the "who do you play with" question (bug 35). In fullscreen the Esc menu had no mouse arrow (bug 36). The Controles tab only had text, with no button icons and no way to change keys. | fixed; online and Controles picture checked in background, mouse arrow is owner check M13 |
| 2026-12-03 | Linux in WSL2 (Ubuntu 26.04, background, no window) | The v0.3.2 Linux package failed setup at once (bug 33); with its extractor moved, setup built the game in 896 s. The branch's runtime ran with no window and no X errors, but stopped before the first image with llvmpipe (bug 34). | packaging fixed; Linux play still unverified |
| 2026-12-03 | Esc menu after the Linux port (Windows, background) | `SWR_MENU_TEST=rede` saved the menu as drawn: same look as before, Segoe UI, the three host/join choices. The tab's content ran under the \"Sair do jogo\" row; it scrolls above it now. | works on Windows; Linux only compiled |
| 2026-12-03 | Boot to the title (background, upstream's shader changes) | The dev copy with the five cherry-picked upstream commits booted to the title at 60 FPS; the shader helpers and the required-draw rescue were active and the pack precompiled in the background. | boot smoke check passed; the plaza and a cold board entry still to look at (bugs 30, 32) |
| 2026-12-03 | Online, two copies on one PC (background) | The joining copy, with `online_host=auto`, found the host 2 s after start and its connection test said the host's server answers; both copies logged that the Windows firewall lets them in. Both then ran at 0.2-0.6 FPS (the PC's GPU was busy with another game) and never reached the title in 180 s, so matchmaking and the new account id were not reached. Separately, certificates made by the same code on Linux (GCC 15.2) and Windows (GCC 16.2) were byte-identical (SHA-256 `af66c2d4...`), so a Linux friend trusts a Windows host. | auto join, connection test and firewall check work at start; matchmaking to rerun on a free PC (bugs 28, 29) |
| 2026-11-28 | Rainbow Galleria, cold board entry | Baseline and updated background replays opened the board; the longest frame gap fell in this pair, with six gaps over 50 ms in both. | exact untile output and faster CPU routine verified; repeat board timing before attributing a change (bug 26) |
| 2026-11-28 | Kamek's opening flyover | Matched background runs averaged 53.9 and 58.5 FPS over the sampled opening segment before and after the conversion change. | improvement measured (bug 24) |
| 2026-11-28 | Hot-Air Balloon | The open destination prompt moved its confirm dot between bottom and right after a layout change. Mock pads exercised SDL3 layout selection, drift, the Switch override and detach/reattach. | background OpenGL and automated input checks passed. Physical controller handoff pending (bug 22) |
| 2026-11-28 | Mega Wiggler's Tree Party, turn 2 | Repeatedly opened and exited Look Around from Mario's turn menu and moved the cursor between spaces. | no freeze reproduced (bug 25) |
| 2026-11-27 | Hot-Air Balloon | Mario Party and Minigame Bay showed the bottom dot with the Xbox layout. A opened Mario Party. On return from the board, the highlighted confirm dot moved between bottom and right as the layout changed. | Passed in background OpenGL (bug 22). |
| 2026-11-27 | Mega Wiggler's Tree Party, turn 2 | Background input opened Dice Block with A, Look Around with X, and Board with Y. B left the turn menu open and backed out of Look Around. A still confirmed the Items row. Captures showed the bottom, left, and top dots on the turn menu. | Passed with scripted guest input (bug 22). Physical Xbox check pending (M12). |
| 2026-11-27 | Owner fast-forward trial | F8 saved screenshots and smooth recording started on the November 25 executable. | old runtime replaced (bug 21). The owner confirmed fast-forward worked after launching the updated executable |
| 2026-11-27 | Windows/OpenGL hotkeys | The remapped keys saved an F5 trace, an F6 recording and two F7 PNGs. F6 returned the game to 1x. F8 cycled the speed before and after recording. F9 switched controller 1 to one Joy-Con and back. | background smoke check passed |
| 2026-11-27 | Windows/OpenGL opening, isolated Minigame Bay save | Background 1x, 2x and 4x runs completed and full-resolution captures showed some progression gains at the faster settings. Heavy sections stayed around 42-50 guest presents/s across all three targets. A scripted run cycled the speed through all three speeds, captured an F5 trace at 4x, and saved a video recording with 0 dropped frames and 0 lost audio packets. | controls and diagnostics verified. Full target progression and audible transitions remain open |
| 2026-11-27 | Raceway, turn 2 | A 4x-target background replay resumed the board, advanced the Jamboree Buddy tutorial and completed CPU actions without a stall report. Before board entry, a lighter scene reached 107 guest presents/s with 60 window swaps/s. | board CPU turn smoke check passed. Exact turn speed still needs matched runs |
| 2026-11-27 | Cold Front, inside the Raceway party | The 4x-target replay started the minigame from practice, awarded coins and returned to turn 3. The speed cycled back through all three speeds during the next board turn. | minigame and return to board smoke check passed. Mid-minigame speed changes remain to test |
| 2026-11-25 | board prompts | four-dot icons showed Switch positions with an Xbox pad | fixed (bug 11) |
| 2026-11-25 | minigame select | black background instead of the board | worked around (bug 12), cause open |
| 2026-11-25 | anywhere | a stray Esc closed the game | changed: hold 1.5 s |
| 2026-11-26 | character select | rapid switching hit a 1.33 s frame gap alongside three roughly 1.29 s shader compiles. The same input schedule on a warmed cache had no reported gap over 50 ms during switching. Waluigi's preview distorted on entry in both runs. | preview distortion and the reproduced NVIDIA hitch are fixed (bugs 14 and 16) |
| 2026-11-26 | board load and general play | first board load had a 449 ms frame on the installed runtime and a 468 ms frame on the rebuilt runtime. The latter included 141 ms of texture work and 47 ms of shader work on the GPU thread. | load hitch reproduced. The rest of the frame and the reported spikes during ordinary play are still open |
| 2026-11-26 | resume screen | the existing turn-2 party shows 12/31/1969 on the rebuilt runtime | matches the legacy save behavior in bug 6. The stored date belongs to party creation and is retained on resume |
| 2026-11-25 | resuming a party | a few white frames (~2 s) between "Continue?" and the board | to check against the console (probably the load fade) |
| 2026-11-26 | Granite Getaway | on the practice screen, a 1.6 s scripted Plus and Minus chord started the actual minigame. The replay reached the outdoor bridge section. | scripted start verified. Return to the board and physical controller input still need a check |
| 2026-11-26 | board | a waiting player on a far space looked see-through in an earlier playtest. Mario rendered opaque in the sampled turn-2 view across the mushroom platforms. | exact camera and position from the report still need a reproduction |
| 2026-11-26 | results (Raceway, owner-reviewed) | Star Graph empty: no player lines, in the finale and on the results screen | fixed (bug 17) |
| 2026-11-26 | board turn start (owner-reviewed) | big see-through character (Waluigi, Peach) over the board, see-through karts | frame by frame (capture every 2nd frame): a crossfade from the previous player's shot to the next player's, 20 frames (0.33 s), ending clean. Looks like the game's own transition caught mid-way; owner to compare with the console |
| 2026-11-26 | turn banner (owner-reviewed) | "Your turn" bars show without their text; a highlighted Bowser-space row ("Lose 15 coins") lost its text | frame by frame: the bars slide in for ~10 frames, then the text types in over ~6 frames. Caught mid-animation; owner to compare. The Bowser-space row is not checked yet |
| 2026-11-26 | finale (owner-reviewed) | "Congratulations!" drawn with letters missing ("n rat ations!") | open: a burst over the finale is still to be taken (letters may pop in one by one) |
| 2026-11-26 | Boo steal (owner-reviewed) | Boo see-through with Waluigi in a bubble during the steal; should be solid | probably the same crossfade (the frame also shows the board doubled); not captured frame by frame yet |
| 2026-11-26 | transitions (owner-reviewed) | fully white frames before minigames and after a duel | frame by frame: before a minigame an iris closes to white, the screen stays white ~1.1 s while the minigame loads, then fades in; after practice a 0.4 s fade through white. Load time may make the white hold longer than on the console |

### Owner manual checks (open)

The owner is checking these by hand. Results go back into the table above.
Review images are in `_work/save-library/review-2026-11-26` (local only, not committed).

| # | Check | What to compare | Owner result |
| --- | --- | --- | --- |
| M1 | Star Graph (finale and results) | player lines draw on both screens after bug 17 | pending |
| M2 | Turn change | the console blends the old player's shot into the next player's for about 1/3 s (see-through characters and karts), rather than cutting | pending |
| M3 | Boo steal | Boo and the bubbled character stay solid; the see-through look is only a short blend | pending |
| M4 | Turn banner | bars slide in empty first, then the text types in | pending |
| M5 | Bowser Space menu | the highlighted row ("Lose 15 coins") keeps its text | pending |
| M6 | Finale | "Congratulations!" shows all letters once its animation ends | pending |
| M7 | Minigame transitions | the iris closes to white and stays white about 1.1 s while the minigame loads; after practice a 0.4 s fade through white | pending |
| M8 | Jr.'s Jauntlet | the arena floor has horizontal scanlines over its pictures (screen effect?) | pending |
| M9 | Rewards screen | the area below the header is plain black | pending |
| M10 | Motion minigames | with F9 (one Joy-Con) the right stick tilts and O shakes; do the 25 motion games feel playable? | pending |
| M11 | Fast-forward audio | Check pitch and continuity at 1x, 2x and 4x during play and when switching back to 1x. | Owner confirmed fast-forward worked after launching the updated executable (bug 21) |
| M13 | Esc menu in fullscreen, and Controls | The mouse arrow shows as soon as Esc (or View + Menu) opens the menu and hides when it closes (Esc, B, Resume). In Controls, pick a row, press a key, and check it in game; "Reset keys and controller buttons" | pending |
| M15 | Local multiplayer (bugs 46, 49, 51) | Two or more controllers, on Windows and on Linux: each moves its own player in the plaza and on the board, the player count screen offers that many players, a controller unplugged and plugged back keeps its player. In a motion minigame every player tilts with their right stick and shakes with the right stick button. With `multi_controller=0` every controller is player 1 again | pending |
| M16 | Widescreen (bug 47) | Esc menu > Graphics > Aspect ratio 21:9 and Window's shape: the scene widens at once without stretching, the HUD keeps its shape centred (Widescreen HUD on) or stretches (off); back to 16:9 looks as before | pending |
| M14 | Esc menu with a controller (Xbox and PlayStation) | Up/down and the left stick move between rows, left/right change a value, A selects, LB/RB change tabs, B closes. The Controls table names the controller and draws its buttons. Rebind a Switch button to another controller button, check it in game, and check the button that had it took the old one | pending |
| M12 | Xbox and Switch board and balloon buttons | Switch between physical Xbox and Switch Pro pads while each menu is open. Check A for Dice Block or the balloon destination, X for Look Around, and Y for Board. | pending |
| M17 | Online=auto with an idle game open (bug 56) | Leave the friend's game open in the plaza (do not enter online mode there), then enter online on yours alone: after about a minute the log says yours hosts (or joins a host) and Online opens. Then a normal two-PC party still elects in seconds | pending |
| M18 | Frame generation (bug 57) | With Lossless Scaling installed (your Lossless.dll found automatically): Esc > Graphics > Frame generation = 120. The title/log shows `lsfg: ON` and the FPS counter reads about double the real rate while the game plays normally; pick Off and it stands by at once. Then turn online on: generation pauses (`lsfg: standby (off, or online play is on)`) and the party plays as before | pending |
| M19 | Alt-tab freeze (bug 58) | Put another window in front of the fullscreen game for a while, then come back, a few times. If it ever freezes again instead of resuming, leave it open a minute and send `SuperMarioPartyJamboree.log` (look for `mutex ... repaired (frozen owner)`) | pending |

## 8. Next steps
For issue #37's separate country-message report, identify the setup stage, package/launcher version and
exact short error or HTTP status before assigning a cause. No keys, game files, URLs or full log needed.
Retest cold-scene pacing on the reporting GPUs, the 45% installation with a fresh authorized dump, and the
AMD title-screen hang with the bug 61 build. A failed character-selection session needs its own log (bugs 63-64).
Do not attribute a later white transition or a recorded no-frame menu stall to bug 67. Correlate
window responsiveness, presents, and the game image on any subsequent run that shows the stall.
Recheck the intermittent Mega Wiggler Look Around freeze if a subsequent session produces a matching stall log.
Bug 58's alt-tab freeze has a recovery but no confirmed cure yet: if it recurs, read the log for `frozen owner`
mutex repairs and whether play resumed (owner check M19).
1. Record the results of owner checks M1-M10 and M12 in the playtest log (section 7).
2. First-entry board stalls (2.7-7.2 s, section 9) and small lag spikes during play: use `SWR_SLOW_FRAME_MS=50` and
   match frame timestamps to asset loads. For the reproducible board load hitch, investigate the time outside the
   GPU-thread categories before tuning texture work.
3. Full 10-turn parties through the results screen, and board-specific events on all seven boards.
4. Bug 12's real cause (why the console keeps the snapshot copy), then drop the workaround.
5. Board: a waiting player (Mario, on a space further down the path) looked see-through. Check whether that's the
   game's own fade or a rendering bug.
6. Party Plaza (bug 30, taken from upstream): look at the paving around the fountain in the first-visit overview and
   at the balloon departure in the fork's build.
7. Hold-to-start ("-/+ Start!" in minigame practice) and other hold inputs with a real pad.
8. Esc menu: translations (it is English only; the game's own language is separate) and the right stick or triggers
   for faster menu scrolling, if the owner wants them after M14.
9. Why the hints rebuild is slower (see above) before using it; audio by ear, performance on long sessions.
10. Packaging: fold `get_gxx.py` into `tool/get_deps.py`, make `--link` the tool's default, and a release check that
   no file in the package came from the dump. `CHANGELOG.txt` has an OpenJamboree section, kept current per change.
11. macOS: owner playtest on an Apple Silicon Mac with a dump (nothing has run the game there yet): boot, shaders on
    zink + KosmicKrisp, frame rate, audio, pads.
12. macOS: share an IOSurface between Mesa and the Metal renderer instead of the full-frame readback (about 30 MB per
    frame at 3456x2234).
13. macOS: features KosmicKrisp lacks (`VK_EXT_custom_border_color`; geometry and tessellation if the game uses them)
    make zink report GL 2.1, so GL 4.6 is forced with `MESA_GL_VERSION_OVERRIDE`. Check for wrong rendering.
14. macOS: the Esc menu on the SDL backend (the menu is Win32 + OpenGL), then F6 recording.
15. Identify the work limiting fast-forward in heavy scenes and measure same-landmark progression on a CPU board
    turn and in an active minigame. See `docs/handoff/fast-forward.md`.
16. Plaza PC groups (bug 40): joining and starting the party work with two copies on one PC (round 1 played).
     Next: the same between two PCs (owner and friend), with Minijogos dinâmicos off.
     If a party between PCs drops again, read both `.prev.log` files (bug 38).
17. Multiplayer on two real PCs (bugs 27-29): the owner (Windows, hosting) and a friend on Linux over ZeroTier, both on
    2.3.0 builds from this branch or later. Host log: `online: the Windows firewall lets this game receive ...`; friend
    log: `online: online_host=auto joins the host at ...` and `online: the host's server at ... answers`. Then
    Hamachi/Radmin (broadcast) and Tailscale (no
    broadcast, `lan_peers` on one side). Look for `lan: adapter ... (<kind>)` and, with `SWR_ONLINE_UDP=1`, Pia
    traffic between the two VPN addresses; grep both logs for `StationLeft`, `Disconnection Start` and
    `dns ... refused` (a name the game needs that the host doesn't answer). Also whether Pia ever sends a TURN
    Allocate (`STUN/TURN in` with a type other than Binding).
18. Whether this game version uses local wireless (ldn:u) at all: browse every multiplayer menu and look for
    `lan: ldn state` in the log.
19. The owner's friend could not build on Linux (2026-11-29): most likely bug 33 (every Linux package missed its NSP
    extractor). Have him try the next release; if it still fails, get the terminal output or `SuperMarioPartyJamboree.log`
    and his distro.
20. Recomp Launcher listing of this fork (`docs/CATALOG_SUBMISSION.md`). Upstream (ZabianGaming/OpenJamboree, formerly
    drewkellar) is listed since 2026-12-02: base game 1.1.0, Windows only, no online. The fork stays on update 2.3.0
    (owner's decision, 2026-12-03); upstream's issue #24 says 2.4.0 is the only update a Switch can still download, so
    only players who kept a 2.3.0 dump can build the fork.
21. Bug 34: recheck the older software-renderer hang separately. WSLg Mesa D3D12 on a verified RTX reaches
    gameplay; investigate slow board movement, minigame frames and loading separately from adapter selection.
22. Also from upstream, not taken yet (see section 11): the launcher's settings rows, the FPS counter, texture
    filtering and 90/120 FPS in the Esc menu (they are `.ini` options now), remappable hotkeys, `.xci` input, a
    smaller release zip.
23. Bug 43: letters missing from text (see the bug for the next trace).
24. Bugs 42 and 54: the early driver crash signature has recurred on v0.4.15; this is distinct from the
    RX 6800 XT title hang. A relative wrapper offset needs the **same locally built runtime** to name it;
    the CI build of the same release is not a reliable symbol match. The cause and a fix still need
    verification on the affected AMD hardware. For a normal play session on a new build, record the
    exact build ID, GPU/driver and whether it reached the title; if it stopped naturally, only the
    sanitized operation line is needed, not a dump. Do not assume the batch-retention fix cured it.
    Also wanted: the RX 6600 player's log (low FPS, wrong
    textures, 2026-12-07) and the Linux hybrid laptop's log with the NVIDIA card (stuck on the first loading screen).
25. Bug 44: the friend's log (and `SWR_ONLINE_UDP=1` on both) from the next party with a drop.
26. Bug 45: update v0.3.11 to v0.4.0 in the Recomp Launcher and see the setup step run (and whether it asks for the
    files again).
27. Bug 52: the dedicated pre-game pass can now warm the local seed on supported drivers.
    Measure first visits on AMD/Intel and representative game scenes; a synthetic cache hit does not prove smoother
    gameplay. Investigate variants not in the archives and board-entry gaps with no shader pending (asset loading).
28. Online play from the Recomp Launcher (player request): today it needs ZeroTier installed and set up by hand.
29. Bug 48: if a player reports unpack exit 3, 5, 6 or 7, check the advice fits; exit 1 needs their log.
30. Issue #23 (bug 53): decide whether Windows players get a double-click setup without the Recomp Launcher
    (upstream's `OpenJamboree.exe` start screen, or a small file picker around `launcher/prepare.py`).
31. Bug 55: read `setup.log` from the next "stuck at 45%" or unpack report (developer hub > Reports > Download Log).
    45% is the recompile step's progress bar (0.45), so that player's setup most likely stopped in the recompiler.
32. Bug 56: owner check M17 (an idle game open in the plaza). Until the fix is in a release, tell players to close a
    game nobody is playing: an idle `online_host=auto` game blocks the election for higher-id games.
33. Upstream's native Vulkan renderer (PR #52, `feat/vulkan-nvn`, still open on 2026-12-08): not taken. A test merge
    into this fork's `main` conflicted in 28 files (`runtime/main.c`, `gpu_gl.c`, `rt.h`, the backends, `svc_hid.c`,
    `svc_fs.c`), the branch sits on upstream 1.0.6 (before widescreen), it renames this fork's `_work/` layout away,
    and its own notes still list bring-up gaps (Raceway entry pauses, briefly black assets). Revisit when upstream
    merges it; take it then as a whole, on top of whatever `main` has by then, and verify on all three platforms
    before it can replace any OpenGL path.
34. Bugs 59-61: from the next release, a laptop report should show the dedicated GPU in its `OpenGL:` line, and an AMD
    report `driver exclusive mode`. If AMD gets slower with it, compare against `driver_exclusive=0`.
35. Bug 62: once a release has the issue link, check the first reports it brings (scrubbing held, log dragged in) and
    whether the Recomp Launcher's 10-line view shows the long link whole; if it is cut, also write it to a file in
    `games/`. Not checked yet: the Linux zenity/kdialog question on a real desktop, and a real Yes click end to end.

## 9. Board coverage

Background Party Rules smoke tests on Switch 1 v1.1.0 with an isolated save. The first pass checked board entry,
intro dialogue, the turn HUD, spaces and movement. Full parties and later board events remain open.
The game has seven boards. Western Land, Mario's Rainbow Castle and King Bowser's Keep require Silver, Gold and
Diamond Player Rank, respectively. [Nintendo's board guide](https://www.nintendo.com/au/games/nintendo-switch/super-mario-party-jamboree/)
The locked-board run used a local test build that exposed the three boards on the isolated save and ran the
reveal scenes. This covers the board paths after availability checks. Normal achievement progression remains untested.

| Board | Confirmed path | Findings |
| --- | --- | --- |
| Mega Wiggler's Tree Party | Resume, turn 1 and exit to the balloon | Existing coverage includes autosave and a minigame return |
| Rainbow Galleria | New party, turn 1 dice and walking, exit, new save slot dated correctly | Up to 7.2 s without a new frame during first entry. A later run with warmed shader caches had no gap over 1.5 s on entry |
| Goomba Lagoon | New party, turn 1 CPU dice and walking, exit, new save slot dated correctly | Up to 4.6 s without a new frame during board entry |
| Roll 'em Raceway | New party, opening, turn 1 CPU kart movement and coin result | Up to 4.8 s without a new frame during board entry |
| Western Land | Reveal, new party, first CPU movement and Lucky Space roulette | Up to 2.7 s without a new frame during board entry. The slowest source shader job in that window took 1.83 s |
| Mario's Rainbow Castle | Reveal, new party, autosave, turn 1 player dice and walking, exit | Up to 4.6 s without a new frame during board entry |
| King Bowser's Keep | Reveal, new party, Impostor Bowser introduction, turn 1 CPU dice and walking, Creepy Dice Block result | Up to 4.2 s without a new frame during board entry |

On Rainbow Galleria, the stall sample caught the host GL thread in `glCompressedTexSubImage2D` with about
32 MB of queued calls and 14 guest fence writes held behind a compute readback. The timeout released the
held writes. Roll 'em Raceway also logged the compute readback timeout. Both boards resumed rendering.
This identifies where the load stalled in those samples. The cause of the slow driver call is still open.

A follow-up Rainbow Galleria resume used identical save copies and empty runtime shader caches. During the first
20 seconds after opening the board archive, the longest frame gaps were 522 ms with the default configuration
and 498 ms with `SWR_DRV_EXCL=1`. Each run recorded six gaps over 50 ms and none over 1.5 s. This resume test
did not reproduce the multi-second pause from new-party entry. The default driver configuration stays in use.

Later runs started a new Rainbow Galleria party with an empty runtime shader cache, both directly and after
resuming and exiting Mega Wiggler's Tree Party in the same process. The largest recorded frame gaps during
entry were 545 ms and 573 ms, respectively. Texture work on the GPU thread accounted for 267 ms and 298 ms of
those frames. The transition replay ran for about 41 seconds after opening the Galleria archive and logged no
pause over 1.5 s. The original 7.2 s stall remains open.

## 10. Minigame coverage

Minigame Bay, Free Play, "All" list, 2026-11-26/27, background mode with CPU opponents on Easy and the test
player pressing A only when the screen waits. The sweep captured a frame about every 1.3 s. The local evidence
at `_work/save-library/evidence/mg/NNN` now keeps representative frames for each tested game and the full
sequences for Hot Cross Blocks (6), Luigi Rescue Operation (64) and Jr.'s Jauntlet (72).
Index = position in the 14 x 8 list.

- **Played to the results: 107 of 112.** The other 5 (indices 73-77) are still locked ("?") on the test save.
- **Pro Controller, 82 games:** every one reached its results menu (or, for 1-player challenges, its score screen)
  with nothing missing or broken in the captures. Luigi Rescue Operation (64) hit the script's 5.5 minute limit:
  it's a room-by-room puzzle the idle test player never solves, and it rendered normally throughout.
- **Motion minigames, 25 games, played as one Joy-Con (bug 19):** Tilt-a-Golf, Night Lights, Hammer It Home,
  Twist and Sort, Shuttle Scuttle, Tiny Triathlon, Pickax Dash, Arch Rivals, Income Stream, Dorrie Pedal-Paddle,
  Robo Arm Wrestle, Coin Corral, Fast Fishing, Roll with It, Rosalina's Radical Race, and the ten cooking games
  (Soup Troupe, Parfait the Course, Whisk Cream, Spread 'n Butter, Short-Stack Chef, Burger Builders, Footlong
  Frenzy, Copycat Curry, En Barb!, On the Beet). All started, ran and finished. Their motion input (the right
  stick) was checked by hand only in Tilt-a-Golf.
- Bugs found and fixed on the way: the sea at Minigame Bay (bug 18), motion minigames (bug 19), and a game-wide
  freeze when the audio device stalled, hit about 86 minutes into the session (bug 20).

For the owner to compare with the console (not known to be wrong):
- Jr.'s Jauntlet (72): the arena floor shows horizontal scanlines over its pictures. It reads like a screen effect.
- Hot Cross Blocks (6): with four CPUs one round lasted 5+ minutes.
- The Rewards / achievement screen: plain black below its header.

## 11. Fork notes: merging upstream (drewkellar/OpenJamboree)

This fork (Fulixts/OpenJamboree) merges upstream's `main` from time to time. Where both changed the same thing, the
fork's version stays. Merge of 2026-11-28 (upstream up to PR #16):
- Taken from upstream: fast-forward (F8, OpenGL), the shortcut remap (F6 record, F7 full-resolution PNG, F8 speed,
  F9 one Joy-Con), single Joy-Con mode for motion minigames, IJKL/UO keys, balloon prompt icons for Xbox layout,
  less CPU work preparing textures (packed 2D levels skip a copy), stencil views, the NVIDIA shader helper process,
  the audio stall fix, shader and capture fixes, the test tools, and docs.
- Kept from the fork: Esc opens the in-game menu (upstream: hold Esc 1.5 s to quit), pads read through the fork's
  SDL3 path (upstream's `pad_win32.c` stays in the tree but is not built), the on-disk texture cache combined with
  upstream's texture upload change.
- Fork test scripts (`online_probe.ps1`, `run_any.ps1`) now capture with F7, since F8 changes the speed.

Comparison of 2026-12-03 (upstream, now ZabianGaming/OpenJamboree, 43 commits past its PR #16, up to its 1.0.2):
- Cherry-picked (`-x`, the code as is, the docs rewritten here): the Party Plaza fix (bug 30), NVIDIA cold compiles in
  helpers and shader preloading after runtime updates (bugs 31, 32), and the slow upload trace (`SWR_GL_UPLOAD_MS`).
  The five commits applied without code conflicts.
- Worth porting later (next step 20): its Recomp Launcher settings rows; from its F1 panel, texture filtering, the FPS
  counter, the video memory guard, 90/120 FPS and remappable hotkeys with F10 back to 1x (the panel itself conflicts
  with the fork's Esc menu and SDL3 pads in `backend_win32.c`); `.xci` and folder input for the base game; the smaller
  release zip.
- Not taken: the OpenJamboree.exe start screen with its Update button and setup window (Windows only, what the Recomp
  Launcher already does), the folder reorganisation (`recompiler/`, `launcher/app/`, `tools/dev/`, `deps/`), README.txt
  merged into README.md and the changelog moved, and its base game 1.1.0 target. `runtime/` keeps the same path in
  both, so runtime commits still cherry-pick.

Comparison of 2026-12-06 (upstream at its 1.0.5, 61 commits past its PR #16 with no shared history since):
- Taken (code applied from upstream's `runtime/`, docs rewritten here): the AMD crash fixes (bug 42), the vertex and
  index buffer guard, the video driver message log and the crash report's driver line, the optional crash dump, the
  log header, the "game data is incomplete" message instead of a bare `svcBreak`, and from its F1 panel the FPS
  counter, texture filtering, the video memory guard and 90/120 FPS as `.ini` options. Its F1 panel itself
  (`settings_ui.c`) and its `[Hotkeys]` table were left out: the Esc menu and `[Keyboard]` use the same keys.
  `recomplauncher.json` asks for `prod.keys` as a file (Recomp Launcher 0.95 dropped shared keys).
- Not taken: its setup for 1.0.0 copies with the 1.1.0 update and `title.keys` (its game version, not the fork's
  2.3.0), the start screen and Update button, and the folder reorganisation.

Comparison of 2026-12-07 (upstream at its 1.0.6, PR #59 and the widescreen PR #55):
- Taken: local multiplayer (bug 46; `svc_hid.c`, `kernel.c` as they are, the pad reading rewritten in the fork's SDL3
  path), widescreen (bug 47; `nxloader.py`, `codegen.py`, `main.c`, `gpu_gl.c`, `cpu.h` as they are, sites mapped to
  2.3.0, the rows in the Esc menu), and "button prompts follow the player who pressed last" in `pad_win32.c` only
  (not built by the fork: its prompts follow `pad_buttons`, as before).
- Not taken: the start screen's multi-controller switch (the `.ini` has it), upstream's port notes renumbering.

Comparison of 2026-12-08 (upstream at its 1.0.7, PR #61; fork at PR #31):
- Already had: 1.0.6's local multiplayer (taken 2026-12-07) and 1.0.7's widescreen (its commit already came with the
  1.0.6 take; here it is in the Esc menu instead of F1, bug 47).
- Taken: PR #56's one-playtest-folder-per-branch rule, adapted to this fork's layout (`games/` is `main` only,
  `games/branches/<branch>/` for branches; see `AGENTS.md`).
- Not taken: PR #52's native Vulkan renderer (open, bring-up; see next step 33). Nothing else on upstream `main` was
  missing here: 1.0.7's own commits after widescreen are release and notes only.
