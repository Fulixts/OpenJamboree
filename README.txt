Switch2Recomp 0.4.1
See CHANGELOG.txt for how to install and the music settings.

--------------------------------------------------------------------------------
OPENJAMBOREE: HOW TO START (read this first)
--------------------------------------------------------------------------------
  This download has no .exe to double-click: the game itself is built on your PC
  from your own dump, and that is what makes games\SuperMarioPartyJamboree.exe.
  You need your base game .nsp, its 2.3.0 update .nsp and your prod.keys.

  Easy way: the Recomp Launcher (https://recomplauncher.com). It installs this
  release, asks for those three files, builds the game (20 to 40 minutes the
  first time) and starts it. After 45%, the launcher counts generated chunks and compiled files;
  linking starts at 92%. For a real error, keep games\setup.log.

  HTTP 451 at Getting the compiler means the download request was declined for
  legal reasons. Setup stops. The status alone does not identify a country.

  If you moved the library or lost extracted data, rerun setup with your
  original packages. It can repair the data link or recover data without rebuilding
  current code. Old extracted files, if replaced, stay in a dump-before-repair
  backup under the setup data folder. Saves stay in the game folder.

  WSL2: to require a verified hardware OpenGL adapter on startup, see docs/PLATFORMS.md
  (Linux). It is optional; the check is off by default and does not change your drivers.

  Optional after setup: prepare shaders from your own dump before playing.
  In this folder, run python launcher/prepare.py --precompile-shaders (on Windows
  with the bundled Python: python\python.exe launcher\prepare.py --precompile-shaders).
  Missing shader inputs can be recovered from your local dump without rebuilding
  the game. The driver step lasts up to five minutes. A partial or skipped result does not stop
  you playing; shaders still compile in-game when needed.

  On Windows laptops, the game requests the high-performance GPU. If it is still
  slow, check the OpenGL line in the game log. If it names your integrated GPU,
  set Windows Settings > System > Display > Graphics to High performance for
  games\SuperMarioPartyJamboree.exe (not the launcher) and restart the game.

  By hand (Windows), in a terminal opened in this folder:
     python\python.exe launcher\prepare.py --keys prod.keys --base <base game>.nsp --update <update 2.3.0>.nsp
  then start games\SuperMarioPartyJamboree.exe.

  The SwitchRecomp.exe frontend described below is not part of OpenJamboree's
  packages.

SwitchRecomp - static recompiler for Nintendo Switch games (ARM64 -> C -> native)
================================================================================

Same idea as GBRecomp / PSXRecomp: the game CODE (exefs) is translated to C once
and compiled to a native Windows program. The game DATA (romfs: models, textures,
music) is not compiled: the game reads it as is from the GAME_data\romfs folder.

Use only your own copy of the game. No games, keys or firmware are included.

License: GNU AGPL v3 (LICENSE.txt) with the additional terms in NOTICE.txt.
Free to use, modify and share. Any copy, fork or derived work has to stay
under the same license, publish its source, credit "SwitchRecomp by MZ Labs",
keep NOTICE.txt and keep the SwitchRECOMP startup screen (logo and copyright
notice) that the recompiler and every recompiled game show when they start.

--------------------------------------------------------------------------------
1) RECOMPILE A GAME
--------------------------------------------------------------------------------
  First double-click setup.py once (needs internet, no admin rights): it downloads Python
  (python\) and GCC (gcc\) into this folder. TCC comes in the package. If you forget, the
  recompiler opens setup.py by itself the first time you recompile.

  a) Dump the game from your own console and extract it with hactool and your
     own keys:
        hactool -k prod.keys --exefsdir=exefs --romfsdir=romfs  game.nca
     With an update, extract the combined romfs:
        hactool -k prod.keys --basenca=base.nca --exefsdir=exefs --romfsdir=romfs  update.nca
     You end up with a folder that has exefs\ and romfs\ inside.

  b) Open SwitchRecomp.exe. It looks like the Switch HOME menu and works with
     the mouse (also keyboard: arrows + Enter / Esc, or a controller).
     - The first tile, "Recompile a game": pick the game folder (the one with
       exefs\ and romfs\). The game is written to the games\ folder and shows
       up in the row with its icon.
     - Click a game to start it. Right click (or the "-/+ Options" hint) opens
       its options: start, update its runtime, recompile its code, open its
       folder, its icon (pick any picture, or go back to the game's own), and
       the game settings (TV mode, resolution, shadows...).
     - Games are found in the games folder and its subfolders (one folder per
       game is fine). Settings > Games folder changes where that is.
     - Games without an icon get the one from their _data folder or from the
       dump (icon_AmericanEnglish.dat in control\) automatically.
     - Round buttons:  Update all games  puts the runtime of this package in
                                         every game already made (only the
                                         .exe changes; saves, options and the
                                         game code stay). A number on it says
                                         how many games have an older runtime.
                       Games folder      Settings (compiler, theme)   Close
     - Compiler (Settings):  GCC  takes longer to compile, the game runs faster
                             TCC  compiles in seconds, the game runs slower
       GCC comes from setup.py (gcc\ folder). Without it TCC is used.

  Command line:
     python\python.exe switchrecomp.py C:\path\to\game -o MyGame
     python\python.exe switchrecomp.py homebrew.nro
     Options: --native (optimize for your CPU)  -O 3  --jobs N  --cc tcc

  A big game takes several minutes with GCC the first time. Only once: if the
  code did not change, the next run reuses what was already compiled.

  Output:
     MyGame.exe          the runtime (kernel, services, GPU -> OpenGL, video)
     MyGame_code.dll     the game code translated to x86-64
     MyGame_data\        exefs\ + romfs\ + save data
     MyGame.ini          options

  The exe and the dll must come from the same game version. If you update the
  game, recompile.

--------------------------------------------------------------------------------
2) PLAY
--------------------------------------------------------------------------------
  Requirements: Windows 10/11 64-bit, GPU with OpenGL 4.3 or newer (keep the
  driver up to date). Linux and the Steam Deck work through Proton.
  Apple Silicon Mac (builds, not played yet): brew install sdl3 cmake pkg-config mesa python3,
  then python3 setup.py. OpenGL 4.6 comes from Mesa (macOS 26 for the GPU; otherwise the CPU,
  slow); gl_provider= in the .ini picks it. No Esc menu, F6 recording or renderer=vulkan.
  See docs/MACOS.md.

  Controls
    Xbox / Nintendo Switch Pro Controller: prompts follow the active pad on OpenGL.
              A confirms the selected Dice Block or balloon destination,
              X opens Look Around, and Y opens Board. OpenGL shows the matching
              positions. pad_buttons=1 forces Switch positions on any pad.
              Install.bat supplies SDL3 for native controller detection.
              Windows and Linux: each controller is its own player, in the order
              they connect (player 1 also has the keyboard).
              multi_controller=0 makes every controller player 1.
    Keyboard: Arrows = D-Pad, WASD = left stick, IJKL = right stick,
              X/Space = A, Z = B, C = X, V = Y, Q = L, E = R, 1 = ZL, 3 = ZR,
              Enter = +, Backspace = -, U / O = left / right stick click
              C opens Look Around and V opens Board.
              Change any key or controller button in the Esc menu's Controls
              tab (pick a row, press the new key or button), or in
              [Keyboard] key_a= ... and [Controller] pad_a= ... of the .ini
              (pad_*= takes A B X Y LB RB LT RT Back Start Up Down Left Right
              LS RS, Xbox names; PlayStation A = Cross, B = Circle).
    Esc menu: keyboard, mouse or controller. Up/down picks a row, left/right
              changes it, A/Enter selects, LB/RB or Q/E change tabs, B/Esc
              closes. On a controller View + Menu (Share + Options) opens it.
    Shortcuts (change them in the Esc menu > Controls > Shortcuts, or
    [Shortcuts] hotkey_*= in the .ini; F1 does nothing by default):
    F3 screenshot   F4 FPS limit on / off   F5 diagnostic trace
    F6 record .mp4 video (Windows)   F7 full-resolution PNG   F8 fast-forward (OpenGL)
    F9 every player: Pro Controller / one Joy-Con (motion minigames: right stick
       tilts, O shakes; saved as single_joycon= in the .ini)
    F10 back to normal speed (1x)
    F11 or Alt+Enter fullscreen   Esc opens the in-game menu (Windows and Linux); quitting is a button there

  F8 cycles 1x, 2x and 4x. The title shows the target speed. Actual speed
  depends on the scene and hardware. Higher speeds raise the live audio pitch.
  The game starts at 1x by default. F6 returns to 1x and locks the speed during recording.

  Options (MyGame.ini, rewritten on every start with all the available keys):
    docked=1               TV mode (1080p) instead of handheld (720p)
    volume=100             game volume, 0 .. 100 (also a slider in the Esc menu)
    online=0               1 = online play over ZeroTier, Hamachi, Radmin VPN, Tailscale or the home network
                           (Mario Party > Todo o mundo); takes effect on restart. No server: one PC hosts
    online_host=           auto = join the game that hosts on this network, or host if none does (the
                           Network tab's "Automatic"); empty = this PC hosts; else the host's
                           IP on that network. The Esc menu's Network tab lists the players on the network and fills
                           this with "Join" next to a host. If friends can't connect, the Network tab says whether the
                           host answers and has a button that lets the game through the Windows firewall
    nickname=Player        the name the other players see
    lan_interface=         the adapter's IP; empty = found by itself (the network that reaches the host)
    lan_peers=             friends' private IPv4s, comma separated: seed discovery without broadcast (Tailscale/WireGuard); restart after editing
    resolution=1           internal resolution scale (0.25 .. 4)
    fps_limit=60           60 FPS like the console; 30, 90, 120, or 0 = unlimited
    show_fps=0             1 = FPS counter in the top-left corner
    anisotropic_filtering=0  2 / 4 / 8 / 16 = sharper textures at an angle
    aspect_ratio=16:9      16:10, 21:9, 32:9 or window (wider shows more at the sides)
    wide_hud=1             0 = stretch the HUD with a wide aspect_ratio
    multi_controller=1     0 = every controller plays as player 1
    crash_dump=0           1 = write crash_*.dmp next to the log when the game crashes (bug reports)
    shadows=1              0 skips shadow maps (faster on weak GPUs)
    lsfg=1                 frame generation with YOUR OWN copy of Lossless
                           Scaling (its Lossless.dll is read at run time, it is
                           never included or copied); also in the Esc menu
                           (Graphics > Frame generation: off / up to 60 / 120).
                           The game still updates at 60 FPS, generation pauses
                           in online play
    log=2                  log everything (for bug reports)
    renderer=opengl        opengl (default), vulkan, or eden (Eden's Vulkan GPU)

  renderer=vulkan translates the game's shaders while it runs. It needs
  Python 3 (setup.py downloads it) and the .NET 10 runtime
  (https://dotnet.microsoft.com/download/dotnet/10.0). The first time a
  shader is used it appears about a second and a half later; after that it
  comes from <game>_nvn\cache. On Linux it also needs, once:
      sudo sysctl vm.mmap_min_addr=0

  If something goes wrong: MyGame.log is next to the exe; the session before
  it is MyGame.prev.log. The F5 trace
  goes to the captures\ folder. performance.txt summarizes slow frames.
  When the game stops with an error it asks "Open a GitHub issue with this
  error?". Yes opens your browser on a prefilled report (your user name, home
  folder and online nickname removed) and the log's folder. For a graphics crash,
  use that session's report preview if still available, or check its existing log
  locally. Share only the driver version, driver module +offset and worker phase
  if recorded. Leave missing fields unknown. Do not attach a full log or dump or
  repeat the run. Add details to an existing issue rather than filing another.
  Review before posting. Nothing is sent before you press Submit, and you
  need a GitHub account. Graphics reports can distinguish the automatic check after
  a queued call; this does not identify what caused a driver crash.
  A failed setup ends with the same link instead
  (games\setup.log).

--------------------------------------------------------------------------------
Thanks
--------------------------------------------------------------------------------
  Includes fixes from the SwitchRecomp fork by Mythrax-ZS (contributed under
  Apache 2.0, those parts keep that notice): GPU
  memory mapping and nvdrv limits, atomic loads/stores with real acquire/release
  ordering, IPC and file system bounds checks, save data types and SIMD
  rounding fixes.

--------------------------------------------------------------------------------
Third-party components
--------------------------------------------------------------------------------
  OpenH264 (Cisco, BSD 2-clause)        game videos   runtime\oh264\LICENSE
  Opus (Xiph.Org, BSD 3-clause)         game audio    runtime\opus\LICENSE
  Hind, Barlow Semi Condensed (OFL)    tool text     tool\fonts\OFL-*.txt
  SDL2, SDL2_ttf, SDL2_image (zlib)    tool          (linked into SwitchRecomp.exe,
    with FreeType, libpng, libjpeg-turbo and zlib under their own licenses)
  SPIRV-Cross (Khronos, Apache 2.0)     LSFG shaders  runtime\spvc\LICENSE-SPIRV-Cross.txt
  texture2ddecoder (MIT)                BCn textures  runtime\bcn\LICENSE_texture2ddecoder.txt
  TCC (LGPL)                            tcc\COPYING.txt
  Python (PSF license)                  downloaded by setup.py, python\LICENSE.txt
  GCC / MinGW-w64 (GPL with the GCC runtime library exception), downloaded from conda-forge
    by setup.py (tool\get_deps.py)

  The AGPL v3 in LICENSE.txt covers the SwitchRecomp code. Each component
  above keeps its own license.

