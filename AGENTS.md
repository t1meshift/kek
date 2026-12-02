# Working on kek

kek is a software renderer and engine in C99: a 320×200 frame of palette
indices, no dynamic allocation, aimed at a Pentium and able to run on a 486DX.
The library in `kek/` is the product; the template/demo, the editor,
the tests and the benchmark consume it. [README.md](README.md) has the
overview, [BACKLOG.md](BACKLOG.md) what is missing and the decisions already
made, [docs/formats.md](docs/formats.md) the file formats.

Making a game rather than changing the engine? Start from
[template/](template/) and its [AGENTS.md](template/AGENTS.md), which explains
the engine from the user's side.

## Layout

| Path | What |
| --- | --- |
| `kek/` | The library. Public headers in `kek/include/`, internals in `kek/kek_internal.h`. Rendering in `kek_2d`/`kek_3d`, models and textures in `kek_model`/`kek_texture`/`kek_pool`, clip playback in `kek_anim`, level geometry and collision in `kek_brush`/`kek_collide`, rooms, portals and visibility in `kek_level`, the entity pass in `kek_entity`, sprites in the world in `kek_sprite` (state, clips, drawing) with `.ksf` read by `kek_file_sprite`, mouse state in `kek_mouse` (beside the keyboard in `KEK_engine`; platforms feed it, the game polls it and asks for capture; the `[input]` settings live in `kek_settings`), audio mixing and settings in `kek_audio` with `.ksb` sound banks read by `kek_file_sound`, the tracker player inside the mixer in `kek_music` with `.kmu` songs read by `kek_file_music`, files in `kek_file_model`/`kek_file_image`/`kek_file_level` (KMF, KIF, and `.klf` read and written), the profiler's counters and stage times in `kek_profile` (compiled in under `-DKEK_PROFILE=ON`) |
| `template/` | The starter game a new game is copied from, and the project's live demo (SDL3 desktop/browser, DOS with Sound Blaster, headless). A project of its own over `kek::kek` |
| `tests/` | Unity suites, one executable each, run by CTest |
| `bench/` | `kek_bench_raster`: rasteriser timings and per-scene frame checksums (`--assets bench/assets`); `kek_bench_mix`: the audio mixer's cost per output format (`--assets template/assets`), with output checksums |
| `tools/kek_editor/` | Dear ImGui editor, C++20. Scene and model tools are stubs |
| `scripts/` | Asset converters (Python 3, Pillow): OBJ→KMF, BMP→KIF, BDF font→C. Models from Blender go through `blender_to_kmf.py` (KMF v2, animated or static; run headless Blender with a clean `PATH`); textures from turnaround sheets through `blender_turnaround.py`; the template's `kek-models` skill is the pipeline. `sprite_to_ksf.py` cuts PNG frames into a `.ksf` and its atlas; `make_sky.py` writes a sky's six faces; `wav_to_ksb.py` (stdlib-only) packs WAVs and procedural `sfxr` presets into a `.ksb` sound bank; `mod_to_kmu.py` (stdlib-only) converts a ProTracker `.mod` into a `.kmu` song. `scripts/dos/` holds the 86Box HDD/VM runner scripts (`make_vm.sh`, `make_hdd.sh`, `make_boot_floppy.sh`, `run_vm.sh`, `mbr_chainload.S`, `ami471.nvr.hdd`) |

## Build, test, look

```sh
cmake -B build -DKEK_WERROR=ON
cmake --build build -j
ctest --test-dir build --output-on-failure
```

That builds the library, tests, bench, template/demo and editor. The first
configure fetches SDL3, Dear ImGui and Unity unless they are installed.

To see a frame without a window, the template has a
headless runner: fixed steps, scripted keys, PNG out, a CRC-32 per frame.

```sh
cd build/template/Debug
./game_headless --frames 60 --hold w:0-59 --shot 0:a.png --shot b.png --scale 2
```

Keys and options are documented at the top of
`template/platform/main_headless.c`. A rendering change gets a shot
before and after; an intended no-op shows the same CRC. The bench's
checksums (`kek_bench_raster --assets bench/assets`) cover more scenes.

Where a frame goes: configure a separate tree with `-DKEK_PROFILE=ON`. The
bench prints counters and stage times under each scene, the headless runners
take `--profile -`, the template's F5 is an overlay of them, and the DOS
layers write `PROFILE.TXT` at exit (`kek_profile.h`). Its hooks compile to
nothing without the switch, so a change to them is checked by the default
build's checksums and CRCs staying put.

Sanitizers, as CI runs them:

```sh
cmake -B build-san -DCMAKE_BUILD_TYPE=Debug -DKEK_BUILD_EDITOR=OFF \
  -DKEK_BUILD_BENCH=OFF -DKEK_BUILD_TEMPLATE=OFF -DKEK_WERROR=ON \
  -DCMAKE_C_FLAGS="-fsanitize=address,undefined,float-cast-overflow -fno-sanitize-recover=all -fno-omit-frame-pointer"
cmake --build build-san -j && ctest --test-dir build-san --output-on-failure
```

clang-tidy: `run-clang-tidy -p build '^<repo>/(kek|template|tools|tests|bench)/'`.
CI pins clang-tidy 22 and fails on any finding. A newer local clang-tidy
reports checks 22 does not have (23 flags `bugprone-signed-bitwise` in
existing code); 22 is the bar. CI's compilers are older than a rolling-release desktop's, so
local green is not CI green.

## Rules of the library

- **C99, no OS.** Nothing in `kek/` includes a platform header or does I/O;
  files come through `KEK_AssetProvider`. Platform layers belong to consumers.
  They are not bound by these rules: a platform layer uses whatever its
  platform offers, assembly included where it is the right tool (an interrupt
  handler, DMA and port I/O on DOS). The library stays C99.
- **No allocation.** All memory is the block the application hands `kek_init`:
  frame, depth, tables, and the arena for models and textures. No `malloc`, no
  static buffers that two engines would share.
- **Float for geometry, integers in the span loop.** Settled, with
  measurements, in BACKLOG's Settled decisions. Read those before proposing
  fixed point, custom transcendentals or golden-image tests.
- **On-disk formats are C structs.** Their layout is asserted next to each
  struct and has to match the Python writer in `scripts/`; change both, and
  `docs/formats.md`. `.klf` has no Python writer: its writer is the
  library's own `kek_file_level_write`, over the same structs, and the
  round trips in `tests/test_file_level.c` hold it to the loader.
- **Warnings are errors in CI** on GCC and Clang (`-Wall -Wextra -Wpedantic`).
- **Names.** Public API `kek_*` functions, `KEK_*` types and macros. File-local
  helpers are `static` with a trailing underscore (`kek_apply_scene_switch_`);
  a leading underscore is reserved by the standard and clang-tidy rejects it.
- **Comments say why**: the constraint, the measurement, the trap. Header
  comments are the API documentation, so a contract change updates them.
- A change to how the engine is used also updates `template/` and
  `template/AGENTS.md`, and CI builds the template against the installed
  package to keep them honest.

## Platform layer and engine helpers

`template/platform/` holds the SDL3 (desktop/web), DOS (VGA + Sound Blaster),
and headless platform layers.

Engine helpers relevant to platform and scene rendering: `kek_clear_depth`
clears only the active depth buffer while preserving colour (for 3D viewmodels
and bound targets); `kek_set_display_palette` updates `palette` and bumps
`kek_palette_version` without recomputing `shading_palette`.

## Performance

Speed is judged on the target, not the desktop: DJGPP builds under 86Box
(Pentium 100 and 486DX2-66), driven by `scripts/dos/` (see
`scripts/dos/README.md`; the DJGPP toolchain, FreeDOS boot floppy and base
86Box VM directories live outside this repository).
Emulated Pentium `fdiv` is far cheaper than the real one, so divide-heavy
changes are checked on the 486. BACKLOG's Tier 2 has the numbers so far and
what has already been tried. Compare whole frames, not microbenchmarks: libm
replacements won in isolation and changed nothing in the scene.

## Backlog and commits

BACKLOG.md is ordered by what unblocks what. A finished item leaves its tier
and becomes one row in Done with the commit hash; the reasoning and
measurements go in the commit message, not twice. Work is committed straight
to `master`, one change per commit, with a message whose body says what was
wrong, what changed and how it was verified.
