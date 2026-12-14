# SwitchRecomp regression checks

Every runtime change goes through these checks before it reaches users. They run in order. A level that fails stops
the release until it is fixed or explained. Report the results with the template at the end.

For shader-pack probes (bug 67), run `python tools/ci/test_warm_cache_probe.py` (or pass `--cc PATH`).
The temporary-file test checks data-open counts, unusual paths and file removal. The separate runtime
`tools/ci/test_shader_precompile.py` smoke must still reject a truncated binary and rebuild it.

Easy Setup's early metadata diagnostics are covered by the same `python tools/ci/test_prepare_progress.py`
command below. It builds a tiny native test reader (`CC` can name the C compiler). The actual setup CLI
must flush the base/update stage to `games/setup.log` while the reader is still waiting, keep the 1%
progress event unchanged, and reject an unsupported update. The fixtures never begin downloading or building.

For the December player-report fixes, run `python tools/ci/test_prepare_progress.py` and build/run
`gcc -Wall -Werror -Iruntime tools/ci/test_render_budget.c -o test_render_budget`. The former exercises
real subprocess output and errors; the latter checks frame-rate admission and shader-queue pacing without game assets.

For the guest BSD receive path, this Linux loopback fixture checks 50,000 nonblocking polls, a blocking
timeout, another command, an invalid descriptor and both nonempty and empty datagrams. It needs no game data:
```sh
gcc -std=gnu17 -O1 -ffunction-sections -fdata-sections -Iruntime -Iruntime/opus/include \
  tools/ci/test_lan_bsd_log.c runtime/lan.c runtime/plat.c runtime/ipc.c \
  -Wl,--gc-sections,--wrap=logf_,--wrap=ipc_backtrace -o /tmp/oj-bsd-log && /tmp/oj-bsd-log
```

For private-room retries, build and run `cc -std=gnu11 -O1 -Iruntime tools/ci/test_room_rejoin.c -o /tmp/oj-room && /tmp/oj-room`.
It uses the real local service dispatch with synthetic players and checks the original seat, password,
capacity and unchanged Gamesync state. It does not test an installed VPN or a full game's P2P traffic.

Run `python tools/ci/test_setup_download.py` for Windows Easy Setup's dependency-download errors.
The real manifest command, setup and downloader run on invented inputs with a stubbed HTTP response:
GCC and G++ must both stop after one 451, without echoing the response or marking the install ready.
A 403/503 followed by a checksum mismatch and valid response must still retry and verify.
This test does not reproduce the country-message report in issue #37.

Run `python tools/ci/test_prepare_dump.py` for the Windows compiler-selection regression (issues #32/#37):
a synthetic Easy Setup build must select the installed GCC for both build steps despite a conflicting PATH.
On native Windows after `setup.py --deps-only`, the same suite links the real LSFG wrapper and bundled
SPIRV-Cross archive with the selected compiler and launches the tiny smoke executable; no game data needed.

For bug 54, on Linux run
`gcc -O2 -ffunction-sections -fdata-sections -Iruntime -Iruntime/khronos tools/ci/test_glq_diagnostics.c runtime/glq_gen.c -Wl,--gc-sections -o /tmp/test_glq_diagnostics && /tmp/test_glq_diagnostics`.
Real queue producers and benign fake GL callbacks check that the snapshot names the queued draw/bind rather than
a different GPU wait; unknown/idle operations are not attributed. With the per-call check enabled
the draw returns before the fake automatic finish observes its phase; explicit, disabled and expired
checks must not produce a false phase. This is not an AMD driver or gameplay test.

Run `python tools/ci/test_prepare_dump.py` for install recovery (bug 66). A still-matching executable/code
library must not be rebuilt just to recover data. Extraction, validation and relinking failures must not
mark the release ready. The tests use invented local files and stub the extractor/build tools.

For shader seed extraction or recovery changes (bug 52), run `python tools/ci/test_shader_seed_repair.py`
with Python 3.14 for the built-in zstd decoder. The suite uses invented local archives and installed-game
fixtures. It checks that valid extended effect controls are included, out-of-bounds or truncated data do
not produce records, and the seed-repair paths preserve existing inputs. Windows, Linux and macOS CI run
this check without a game dump or a GPU. See the [bounded playtest notes](docs/EXTENDED_SHADER_CONTROLS.md).
For native-runtime build changes, run `python tools/ci/test_runtime_build.py --cc <native GCC or Clang>`.
It compiles, links and runs a synthetic C/C++ program in a path with spaces (including two sources with the
same basename), checks one-worker and mixed completion order, per-language flags, platform and optional
library selection, and preservation of the previous executable on compile or link failure. For native
coverage also build the shipped backend with `switchrecomp.py --build-runtime`; a mock platform test is
not a substitute for its actual build. See the [build notes](DEVELOPER_GUIDE.md#building-the-native-runtime).

For changes to generated-object reuse, run `python tools/ci/test_object_cache.py` from the source checkout
with native GCC (the bundled MinGW GCC on Windows) or Clang on macOS. It uses small invented C inputs and
no game data or GPU. A helper body or helper-only header edit should compile only the module; a shared
header or ABI change should rebuild dependent objects. The suite also checks edits with unchanged timestamps,
compiler options/specs, legacy and damaged cache entries, failed compiles, and concurrent publication.
Run the Windows, Linux and macOS CI builds before merging cache changes.

Run `python tools/ci/test_texture_cache_writer.py --cc <native-compiler>` for the optional BC3 writer.
Synthetic payloads exercise ownership, FIFO order, both capacity limits, synchronous fallback, bounded
shutdown, partial file writes and interrupted atomic publication. A timed subprocess holds the optional
write past the 1.5-second drain budget; ordinary log/save streams must still flush and the last complete
cache must survive. No game data or GPU is needed.

For a real first-visit check, keep the executable, shader inputs and save fixture constant; start each arm
with a separate empty texture cache and toggle only `SWR_ASYNC_TEXTURE_CACHE` (unset versus `1`).
Compare the equivalent upload burst in both orders, check final cache bytes, then reopen **the same
physical cache**. A newly copied "warm" cache can exaggerate open costs. Do not count a shorter
writeback stall as a higher board frame rate or a shorter observed white transition.

| Level | What | Who runs it | Time |
| --- | --- | --- | --- |
| 0 | The four runtimes and the tool build, packages are complete | developer | 5 min |
| 1 | Unit tests (audio, recording clock) | developer | 1 min |
| 1m | macOS arm64 component tests (no game data) | developer, Apple Silicon Mac | 5 min |
| 2 | Homebrew GPU test programs, screenshots compared with a baseline | developer, Linux | 5 min |
| 3 | Games, scene by scene | user | 30 min |
| 4 | Intel on Windows | user with an Intel GPU | 15 min |

---

## Level 0: build

From the `SwitchRecomp` folder:

```sh
for t in "linux x11 gcc" "win64 win32 x86_64-w64-mingw32-gcc" "linux headless gcc" "win64 headless x86_64-w64-mingw32-gcc"; do
  set -- $t; python3 switchrecomp.py --build-runtime --target $1 --backend $2 --cc $3 2>&1 | grep -E "error|Done"
done
tool/build_tool.sh SwitchRecomp.exe && tool/build_tool_linux.sh SwitchRecomp.bin
```

Pass when:
- all four print `Done:` and nothing prints `error`;
- the runtime inside each package is the one just built (`md5sum` the package's `bin/` files against `bin/`);
- the Windows zip and the Linux tar.gz are under 20 MB and contain no `gcc/`, `python/`, `games/*/*` or
  `__pycache__`;
- every new source file starts with the MZ Labs header and `CHANGELOG.txt` has a line for the change.

For the Windows playtest updater, use `_work/playtest-build.ps1 -GameDir <isolated game folder>`.
Verify that a successful build replaces a closed game’s executable and saves the previous one in `.playtest`.
With that executable in use, verify that the current file stays in place and the new one is staged. Close it,
run the same command with `-ApplyPending`, and compare the DLL, settings, and save hashes with the originals.

The runtime prints the version `0.4.1` in the first line of every game log. A build that says anything else
(`0.4.1-something`) is not a release build.

## Level 1: unit tests

On Linux, run the WSL classification and actual open-fd test (no GPU needed):
`gcc -std=c11 -Wall -Wextra -Werror -Iruntime tools/ci/test_wsl_gpu_guard.c -o /tmp/test_wsl_gpu_guard && /tmp/test_wsl_gpu_guard`.
With an installed WSL2 game, use the command in [Platforms](docs/PLATFORMS.md#linux) to check a real Mesa
D3D12 context. Confirm that hardware passes, an explicitly selected software renderer exits 2 before gameplay,
an alternate renderer is not certified by its OpenGL presentation context, and unsetting the guard preserves Play.
CI tests the classifier, not a WSL GPU or game performance.

```sh
sh tests/run_audio.sh
```

This builds `tests/test_audio.c` and `tests/test_record_time.c` with AddressSanitizer and UndefinedBehaviorSanitizer
and runs them with SDL's dummy audio device. Pass when every line says `PASS` and the sanitizers report nothing.
`tests/VALIDATION.txt` has the expected output. Run it after any change to `runtime/audio.c`, `audio_*.h`,
`rec_*.c/h` or `rec_audio_time.h`. Otherwise it's optional.

For ARM reciprocal-square-root estimates in `runtime/cpu_helpers.c`, run the same test as the three build jobs.
From the repository root on Linux or macOS:

```sh
cc -std=gnu17 -O2 -fno-strict-aliasing -fwrapv -Iruntime tools/ci/test_rsqrt_est.c -lm -o /tmp/test_rsqrt_est
/tmp/test_rsqrt_est
```

On Windows use MinGW GCC with the same flags and an `.exe` output. The test compares all 384 normalized
buckets to an independent integer reference, checks the F32/F64 and unsigned input boundaries, and
checks special floating-point bit patterns. It needs no game data or GPU. A pass prints
`All 384 integer buckets and their FP/unsigned boundaries match.` and exits 0.

For launcher problem reports, run `python launcher/report_issue.py --selftest`. A long synthetic graphics
crash must preserve this run's driver and queue diagnostics in the printed issue link, omit raw register,
command and private-name data, and fit the 7,000-character URL limit. An ordinary setup failure keeps its
scrubbed tail. Known manual and generated replay labels pass through the print-only CLI; absent, unknown,
malformed, clipped and wait-only fields must not add a name. In a source checkout the same selftest
compares the exact allowlist with both C replay tables. A fixed phase line may follow its own queue
record; orphaned, stale, malformed or unrelated text must not supply it. No browser or submission.

### Level 1m: macOS arm64 (no game data)

```sh
python3 tools/ci/test_arm64_helpers.py     # 494 instructions bit-exact vs native, atomics with threads
clang -std=gnu17 -w -fno-strict-aliasing -Iruntime tools/ci/test_mac_pages.c runtime/plat.c -o test_mac_pages && ./test_mac_pages
cc -O1 -I runtime -I runtime/khronos tools/ci/test_gl_provider.c runtime/gl_load.c $(pkg-config --cflags --libs sdl3) -o test_gl_provider && ./test_gl_provider
```

After a macOS launcher or packaging change, unpack the release into a fresh disposable folder and run
`python3 tools/ci/test_macos_prepare.py bin/runtime_macos_sdl --package <folder>`. The macOS CI job uses
the real helper at the manifest's game path, requires `skipped/no_gl_context` through `prepare.sh`, and runs
the package's extractor with no arguments (usage, exit 2). No dump, display, or gameplay is involved. For
static recognition checks on another OS, pass a macOS CI runtime and `--headers-only` instead.

Any OS, after a change to `runtime/lan_kind.h` or the adapter pick in `runtime/lan.c` (also in CI's check job):

```sh
cc -Wall -Iruntime tools/ci/test_lan_kind.c -o test_lan_kind && ./test_lan_kind   # prints "lan_kind: ok"
gcc -std=gnu11 -O1 -ffunction-sections -fdata-sections -Iruntime tools/ci/test_lan_route.c runtime/lan.c -Wl,--gc-sections,--wrap=getifaddrs,--wrap=freeifaddrs,--wrap=socket,--wrap=connect,--wrap=getsockname,--wrap=close -o /tmp/oj-route && /tmp/oj-route  # synthetic Linux route fixture
```

Pass when each exits 0 (`test_gl_provider` prints `PASS`). Run them after any change to `a64.py`, `runtime/cpu.h`,
`cpu_helpers.c`, `runtime/plat.c` or `runtime/gl_load.c`. `docs/MACOS.md` has the details.

## Level 2: homebrew GPU test programs

Small Switch homebrew programs, each drawing one thing the runtime has broken before, recompiled with SwitchRecomp
and run under Xvfb for 3 seconds. The last frame is saved and compared pixel by pixel with the same program under
the last good runtime.

**The test programs are not in the package.** They were lost and have to be rebuilt (devkitPro with deko3d,
then recompiled with SwitchRecomp). Each one goes in its own folder under `tests/regress/programs/<name>/`, like a
game folder (`<name>_code.so`, `<name>_data/`). The set used for 0.4.0:

| Folder | Covers |
| --- | --- |
| `deko_examples` | deko3d's example programs (triangles, textures, uniforms, depth) |
| `deko_basic` | the simplest clear + triangle |
| `cubeout` | rendering into cubemap faces and sampling the cubemap |
| `mipout`, `mip2out` | mip chains rendered level by level, sampling at a given LOD |
| `vol3out` | 3D textures rendered slice by slice |
| `aliasout` | a render target sampled through a texture at the same address |
| `swzout` | texture swizzles (component reorders, constant 0 and 1) |
| `srgbout` | sRGB render targets and textures |
| `lutout` | small lookup textures (LUTs) |
| `imgout` | image stores from fragment shaders |
| `csout` | compute shaders writing storage buffers and images |
| `cslatout` | compute results read back by the CPU (readback latency, held fences) |
| `ssboout` | global memory (storage buffers) read and written by shaders |
| `zeroout` | constant buffer reads past the bound size (must read 0) |
| `dmaout` | DMA engine copies |
| `chout` | several GPU channels at once |

Rebuilding a set like this is the first thing to do before more GPU changes. Add a program for every new bug class
(for example cubemap mips written by compute, or depth array layers).

### Running it

```sh
# once, with the last runtime known to be good: the baseline
tests/regress/regrun.sh path/to/good/runtime_linux_x11 base
# with the new runtime
tests/regress/regrun.sh bin/runtime_linux_x11 new
python3 tests/regress/cmpreg.py new base
```

Needs `Xvfb` and Mesa (the software renderer is enough). `regrun.sh` prints the frame count and image hash of each
program. `cmpreg.py` prints `same`, `DIFFERENT n pixels` or `NO IMAGE` (crashed or never presented: read
`new.out` in that folder).

Known noise: `dmaout` always differs (it draws timing-dependent data), and `deko_examples` differs on some runs. Run
any other difference twice. If it persists, it's a regression: open both `.ppm` images and the program's log, and
find the change that caused it (section "When something breaks").

Repeat level 2 with `SWR_DRV_EXCL=1` set (the Intel driver-exclusive path) when a change touches `glq.c`, the
compile thread or fences.

## Level 3: games

The user runs these with the new runtime copied over each game's executable. Every scene starts from the game's
own menu, not a save state. For each game: does it reach the scene, does it look like the reference, FPS from
`performance.txt`, and the log.

| Game | GPU used for testing | Scene | Should look like / check |
| --- | --- | --- | --- |
| Super Mario Odyssey | AMD (Linux), Intel Iris Xe and Intel HD (Windows) | title, Cap Kingdom, first 3D minute | no black or blue screen, bloom correct, table artifacts gone, no freeze when 3D starts |
| Sonic Frontiers | AMD (Linux) | Sky Sanctuary start (Cyber Space) | bright green level with sun shadows (reference screenshots from the user), not black or washed out blue |
| Tomodachi Life | Intel HD Gen11 (Windows) | boot, loading screen, 3D island map | no freeze on the loading screen, map loads in a few seconds, Miis render |
| GBA (Nintendo Switch Online) | any | boot | the Game Boy Advance menu shows, not black, not 2 s per frame |
| Celeste, Brawlhalla | any | boot and first level | sound plays (audout) |
| A Xenoblade title | any | boot | no out-of-memory crash (automatic extra memory) |
| Any game | any | F5, F6, F7, Esc | F5 writes a trace, F6 records with sound on Windows, F7 saves a PNG, Esc opens the menu (F1 does nothing) |

Compare against the previous runtime when something looks different: same scene, both screenshots side by side.

### OpenJamboree fast-forward (Windows/OpenGL)

Use an isolated replay of the same save for each run and link the existing dump in place. Run
`_work/run.ps1 -GameDir <replay>` in its default background mode with `SWR_SPEED` set to 1, 2 and 4 in turn.
Compare elapsed time between the same gameplay landmarks to measure the speed gain. In the `performance:`
log line, FPS counts images the game submits for display per real second. Window swaps/s counts updates sent
to the window. Startup and shader loading can affect these measurements.

In a separate run, post F8 (`0x77`) at least three times and check that it returns to 1x. Take F5 and F7
captures at a faster speed. Start F6 recording from fast-forward, press F8 during recording, then stop with F6
and confirm that the game is still at 1x. On Windows, press F9 to switch to one Joy-Con and back. Exercise
CPU board turns and an active minigame at the faster settings. The background runner mutes audio, so check
audible transitions separately.

## Level 4: Intel on Windows

Intel's Windows driver is where most freezes come from (driver exclusive mode, the shader helper process).

- Tomodachi Life and Super Mario Odyssey to their 3D scenes, 2 minutes each.
- After a freeze, wait 10 s and send the log and `threads.txt`. The **GPU progress** lines show the pass and the
  shaders the GPU didn't finish.
- Once with `loop_limit=2048` in the game's `.ini`. If that avoids a freeze, a shader is looping.
- Check that the log says `driver exclusive mode` and that the helper process is off unless the driver crashed
  before (`shader_process`).
- On AMD under Windows the log also says `driver exclusive mode` (bug 61). On a laptop with two GPUs the `OpenGL:`
  line names the dedicated card (bug 59).

---

## Background capture and replay cleanup

Run a replay without `-ShotList`. Confirm that it produces no automatic screenshots with the default
environment. With `SWR_TRACE_EVERY=150@2`, expect one trace containing draw data and no PPMs. To
test a burst, set `SWR_SHOT8_EVERY=2`, `SWR_SHOT8_FLAG=1` with a `burst.flag` file, and
`SWR_TEST_SHOT_LIMIT=3`. The two schedules share the three-image limit. An explicit F7 capture
still works after the budget is exhausted. Run a one-frame trace with `SWR_TRACE_IMAGES=1` when
checking that texture previews are available on request.

Review `_work/finish-replay.ps1 -Replay <name>` before using `-Apply`. On a disposable replay,
check that captures and shader caches are cleared while logs, saves and checkpoints remain.

Prepare a replay with `-ShareBinaries` from an immutable build snapshot on the same NTFS volume.
Check that both binaries are hard links and the save files and optional hints are independent copies.
After cleaning up the replay binaries, verify that the snapshot can still seed another replay.

## Xbox board and balloon controls

Use Windows OpenGL with `pad_buttons=0`. In the balloon, highlight Mario Party and another unlocked destination.
Each destination should show the bottom dot and open when you press A. Return from a board to check
the highlighted confirm icon too. Connect an Xbox and Switch Pro Controller. On the balloon and
turn menu, move a stick on each controller to switch between them. Nintendo A is the right button.
Verify that the prompt changes with the input. Disconnect the active pad and confirm the other pad
works. With `pad_buttons=1`, the right dot should be filled and Xbox B should confirm.

With the Xbox layout on the board turn menu, check the bottom dot on Dice Block, the left dot on Look Around, and the top dot
on Board. Test X and B before rolling. X opens Look Around, B returns from Look Around, and pressing B
from the turn menu leaves it open. Y opens Board. Return to the turn menu, highlight Dice Block, and press
A to bring up the dice. A should also confirm Items when that row is selected. In a background run, post
X/Space, C, V, and Z for the guest A, X, Y, and B inputs.

For the opening movie, leave it playing past the first forest flyover. Compare warm-cache present
rates over the same movie interval with `SWR_SLOW_FRAME_MS=50`. In a board replay, enter and exit
Look Around repeatedly, move the camera across multiple spaces, and check for a freeze or abnormal exit.

## Cold board-entry timing

Start each replay with the same save, controls and configuration, an empty shader cache, and shared
binaries from an immutable build snapshot. For a Rainbow Galleria resume with the local
`galleria-opening` checkpoint, choose the fourth slot in Mario Party's Offline Data menu.
The first slot loads Roll 'em Raceway. Confirm that `/Archive/bd~bd05.nx.bea` opens in
`Recomp.log` before comparing Galleria runs. For a new-party test, select the board by name.
With `SWR_SLOW_FRAME_MS=50`, compare `performance.txt` over the 20 seconds after the archive opens.
Record the longest frame gap, counts above 50 ms, and texture work in the slow frames. To check
whether a queued compressed 2D upload accounts for a gap, set `SWR_GL_UPLOAD_MS=20` and compare
its timestamp and duration in `Recomp.log` with the slow frame and watchdog lines. Keep the timing
logs and clean up generated caches and replay binaries after checking.

## Party Plaza overview and balloon departure

Use a fresh save or a checkpoint from after the opening movie and before the plaza tutorial. At the title,
press L+R, select one player and confirm the character. Advance Toad's dialogue until the first overhead
view. Check that the paving forms continuous brick courses around the fountain, including the far side
by the balloon stairs. The lighting atlas should retain its normal mip selection. Its 2:1 corner-origin
copies should start at source rectangle edge `(0,0)` for a first sample at `(1,1)`. Continue through the
first departure and check the paving from the low and high cameras. Record any changes to the fountain
basin and jets separately. A capture at the overhead dialogue
and one during departure are enough to review this path.

## When something breaks

1. **Find the change.** Most fixes have a switch that turns them off (`grep -n 'getenv("SWR_' runtime/*.c`). Run
   the failing test or game with the switch for each suspect change. The one that makes it pass is the cause.
   Common ones: `SWR_NO_IMG_LEVEL`, `SWR_IMG_LEVEL_2D_ONLY`, `SWR_NO_CUBE_MIPGEN`, `SWR_NO_UBO_RING`, `SWR_NO_GLQ`,
   `SWR_NO_RT_MIPS`, `SWR_NO_RTVOL`, `SWR_NO_TEXVIEW`, `SWR_NO_GPU_WATCH`, `SWR_NO_GPU_PROF`, `SWR_CS_SYNC`,
   `SWR_SYNC_SHADERS`.
2. **Compare F5 traces** of the good and the bad run: the first draw whose `dNNNN.ppm` differs, its inputs, and the
   mip/layer statistics at the end of the trace (`DEVELOPER_GUIDE.md`, section 5).
3. **Fix the cause**, don't hide it behind a game check. Then rerun levels 0 to 2 and the game that broke.
4. A fix that can't be proven yet ships behind a switch that's off by default, with a line in the changelog saying
   how to turn it on.

## Report template

```
Runtime: 0.4.1, built <date>, from <what changed>
Level 0: builds OK / packages OK (zip X MB, tar.gz Y MB)
Level 1: N PASS / failures: ...
Level 1m (Mac): arm64 helpers / mac pages / GL provider: PASS or failures
Level 2: N same, M different: <test>: <pixels>, <cause or "known noise">
Level 3: <game>: <scene> OK / <problem> (log, screenshot)
Level 4: <game>: OK / freeze (GPU progress: pass ..., vs=... fs=...)
Not checked: <anything skipped and why>
```

### Pre-game shader cache preparation (no guest or game assets)

Run `python tools/ci/test_shader_seed_repair.py` to check fresh setup, the already-built path and
standalone preparation. Synthetic archives cover an empty collection, missing inputs with an old marker,
duplicate prevention, corrupt records and concurrent seed writers. A failed repair must leave Play available.

Build the native runtime and run `python tools/ci/test_shader_precompile.py <runtime>`
in a desktop session with a binary-capable OpenGL driver. It checks the actual
`--precompile-shaders` command with one synthetic input, a second cache hit, a
corrupt cache entry and an incomplete seed. On a driver with zero program binary
formats use `--expect no_program_binaries`; with no display use
`--expect no_gl_context`. The dedicated process must not touch the last gameplay
log, consume the crash-recovery marker, rewrite the INI, or create saves. Success
applies only to the local seed and current driver, not every possible live variant.


### Draw writeback lifetime (bug 54 follow-up)

The CI check **Keep draw sources until their staging copy completes** drives the same
`gbuf_writeback`, staging, fence submission and completion routines used by gameplay against
a fake GL implementation. It exercises the 65th draw source, a full 256-copy batch, a draw
spanning batches, overlapping in-flight and pending groups, an unsignaled poll and the explicit
`SWR_GW_DELETE_NOW=1` control. Guest words and source ownership must both survive the rollover.
These synthetic results do not verify the Windows AMD driver or a game launch on those cards.

### Native Windows compute readback (bug 42 follow-up)

Build and run `tools/ci/test_compute_readback.c` with `-Iruntime`. It checks explicit opt-outs,
the Windows-only desktop RTX 3060 match, missing entry points, Linux/Wine and other devices. Its
mock GL driver exercises the actual staging allocator: a mapping failure must discard the
immutable name before allocating mutable storage and must not retry mapping on the next buffer.

On a native Windows RTX 3060, run a copied save/INI/cache at 100% resolution, 60 target/limit,
no frame generation and no frame skipping. Verify the actual GL identification and compute
readback selection. Compare the same turn-one player prompt with and without
`SWR_CS_READBACK=call`, then roll and let the CPUs move. Check the rendered board and minigame
as well as native present intervals, swaps, p95/p99, computed results, fallback and exit status.
Hardware figures apply to that adapter, driver and scene; do not infer universal 60 FPS.

### Windows shader helper outcomes (bug 32 follow-up)

Run `python tools/ci/test_shader_helper_ipc.py` after setup on Windows. It exercises real child
processes and pipes using a synthetic worker with a test-only short timeout: a valid binary,
ordinary shader rejection, a live delayed worker, a prematurely closed pipe, a clean or
unexpected exit, a malformed response, and a simulated exception **exit code**. It does not crash
a driver or feed it game shaders. Check that a fresh helper still succeeds and that only three
confirmed faults qualify for a persistent block; temporary per-session deferrals do not survive
a new session. Optionally supply `--real-gl-id 'vendor|renderer|version'` to compile one benign
fragment shader through the real WGL helper with the normal production deadline.

### Static FADDP/ZIP vector lanes

After setup, run `python tools/ci/test_static_simd_lanes.py --cc cc` (use the packaged
`x86_64-w64-mingw32-gcc` on Windows, or clang on macOS). This generates C from synthetic
instructions and compares it with the generic AdvSIMD decoder. Cover both source/destination
aliases, 64-bit forms' zero upper lanes, IEEE edge values, all four rounding modes, the complete
CPU state and host FP exception flags. On ARM64, the incident's subnormal pair plus negative
zero/infinity are also compared to a native FADDP instruction under all four rounding modes.
On Apple Silicon only, both execution paths use hardware FADDP .2S; ZIP, other hosts and
the module ABI are unchanged. A mismatch prints the opcode, input/result bits and flags.

For a performance regression check, rebuild the game, use the same copied save and visited
shader/texture cache, and compare the same live Mega Wiggler Turn 1 Dice Block HUD plus a real
dice roll and an active Lumber Tumble match with bots. Use 1x native rendering, no frame
generation; count game renders and window swaps separately. Record p95/p99 and action as well
as averages. Do not treat a HUD average or displayed frame rate as a guaranteed floor.

In a Windows RTX 3060 validation with the same reciprocal-estimate baseline on both sides,
two in-process reversed comparisons improved the combined HUD mean by 1.60% and 2.04%. An
ordinary full build (553 generated translation units, 554 fresh objects) produced 59.9
renders/s in each of two 30 s HUD windows, versus 58.8 and 59.0 with the same ordinary host
and unmodified lane handling. A separate per-frame run using that release game module measured
59.798 FPS in the HUD (p95/p99 18.018/19.068 ms) and 53.715 during the roll/movement
(23.749/25.896 ms). A verified active minigame measured 59.910 (18.863/19.638 ms), essentially
unchanged. No inserted/missing swaps in these intervals; tail behavior was mixed. The
reciprocal-estimate change is not part of this patch. No WSL or macOS gameplay gain is claimed.
