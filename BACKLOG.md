# Backlog

What is missing, why it matters and in what order to do it. Tiers are priorities,
not schedules: Tier 4 is the current focus, everything below it is ordered by what
unblocks what. Items marked `needs a decision` are waiting on a call, not on work.
Finished items move to [Done](#done) at the bottom, one line each plus the commit
that did it — the reasoning lives in the commit message rather than twice here.

## Settled decisions

These shape several items below, so they are recorded once here.

| Question | Decision |
| --- | --- |
| Licence | All rights reserved. The game lives in its own private repository; this one keeps the engine and a demo |
| Target machine | Pentium as the primary target, able to run on a 486DX. An FPU is required: no 486SX. 3D on FPU-less machines was all-integer engines with cut-down frames or rates (Ultima Underworld, Doom, Descent), and a 486SX-33 would be ~5 fps even so; building every stage without float for that is not worth it. 8 MB of RAM under DOS and an install on a hard disk, as Quake asked of the same machines (Pentium 75 or 486DX4-100, 8 MB, 80 MB of disk): a game need not fit on a floppy. The template's DOS build takes ~1.7 MB with its memory locked (`2e3e0dd`), so a game's asset budget can grow by megabytes |
| Arithmetic | Quake's split: float for geometry and triangle setup, integers in the span loop, `lrintf` at the boundary. Measured on 86Box (Tier 2): 16.16 geometry is slower than float on a Pentium and level with it on a 486DX; only a 486SX, emulating its FPU at ~200,000 cycles a vertex, would need it. Was fixed point throughout, for the 486SX |
| Tests | Unity (ThrowTheSwitch), C99, fetched like SDL3 and Dear ImGui, driven by CTest. The harness has to build for foreign targets too, which rules out anything needing `fork` or a prebuilt library |
| Frame comparison | No golden images shared across toolchains: geometry is float and libm stays (Tier 3), whose accuracy is not specified, and x87 and SSE builds already differ. Within one build, frame CRCs — the bench's checksums, the headless runners' — catch a change that was meant to be invisible |
| Level format | `.klf`, magic `KLVL`, by analogy with `.kmf`/`KMDL` and `.kif`/`KIMG` |
| Level visibility | Rooms and hand-placed portals, walked at run time with a narrowing screen rectangle, as Tomb Raider did. Rooms are brushes plus a volume of boxes and need not be convex: the depth buffer sorts inside one. No PVS, no level compiler (Tier 4) |
| Level light | Baked per vertex when the map is built, by a library function a level tool calls (`kek_level_bake_light`), point lights traced against the level's boxes with soft shadows, no bounce; `.klf` stores the shade bytes and each side's cut, which the loader never decides again. Brush sides cut on a world-aligned grid (4 units by default; 2 tripled the triangles), not adaptively, for fear of T-junction cracks; a side lit evenly stays whole. Models take their room's light: a direction, an ambient and a brightness the bake works out per room. No lightmaps |
| Sky | A cube, drawn after the world into pixels with empty depth, so it costs only the sky that shows. Not a panorama: it cannot pitch (Tier 4) |
| Audio | Own `.ksb` (`KSND`) sound bank format (`PCM8`, `PCM16`, 4-bit `IMA-ADPCM`), pure-C99 integer push-mixer in `kek/` (`kek_audio.h`), `sfxr`-style procedural synthesis in `scripts/wav_to_ksb.py`, and tracker playback over `kek_audio` for music |
| 2D coordinates | Screen pixels. `kek_2d_triangle` overflows `int` past ~46,000 px on both axes and stays that way: no screen-space caller gets near it. Noted in [kek_2d.h](kek/include/kek_2d.h) |
| Library boundary | The library is the product: `kek/` and nothing that needs an OS. Platform layers and asset providers over stdio belong to consumers — the demo has its own, and a game copies them rather than linking against them |
| Memory | The application owns all of it. The library keeps no storage of its own; every buffer it uses is handed to it, so each target decides where memory comes from |
| Distribution | A CMake package: `find_package(kek)`, `kek::kek`. The demo and the editor are separate projects that consume it; the editor ships as binaries through GitHub Releases. DJGPP gets a build file of its own when it comes to that |
| Handle generations | 16 bits per slot, so a stale handle comes back to life after 65,536 reuses of one slot. That is 256 times what San Andreas allowed itself, for far smaller pools; not worth widening |

## Tier 0 — Foundation

Nothing open. Tier 4 is next.

## Tier 1 — The engine as a library

Nothing open. The library builds alone, installs as a package the demo builds against in CI, and
keeps no storage of its own: everything is in the block the application hands `kek_init`.

## Tier 2 — Target machine: Pentium, running on a 486DX

Complete for the current performance target. The demo cat and a 300-triangle room fit the
Pentium 100 budget. Further low-level tuning is exploratory and lives in Tier 7; larger
levels need visibility work in Tier 4 before their render cost is worth tuning.

Budget: fit comfortably into ~4 MB including assets. The worst-case pools are gone (`16ffe9d`) and
depth is 16 bits (`6da6808`): a 320×200 engine is a block of `KEK_MEMORY_SIZE(320, 200)` = 202,527
bytes on a 64-bit build and 199,711 on a 32-bit one, plus whatever the application gives its arena.
Nearly all of it is the frame:

| | Bytes |
| --- | --- |
| Depth buffer, `uint16_t` | 128,000 |
| Framebuffer | 64,000 |
| Handle tables, 64 + 64 slots | 8,192 (64-bit), 5,376 (32-bit) |
| Palette + shading palette | 1,792 |
| Default cube and texture | 528 |

Models are a byte an axis per vertex and share their UVs as the file does (`fb92a44`): the demo's cat
is 11,776 bytes in the arena, not counting its texture.

Speed: 20–30 fps at 320×200 on a Pentium 100 is within reach of plain C, and the target for the pixel
loop is ~40 cycles. Measured on 86Box with a standalone span loop (a full-screen wall, z = 1 to 6,
64×64 texture), cycles per pixel:

| Span loop | Pentium 100 | 486DX2-66 |
| --- | --- | --- |
| Flat fill, 16-bit depth | 11 | 19 |
| Affine texture, u and v in 16.16, 16-bit depth | 28 | 52 |
| Perspective every 16 pixels, 16-bit depth | 34 (+2 for 86Box's cheap `fdiv`) | 77 |
| The same without a depth buffer | 24 | 55 |
| The same with the 4×4 dither | 38 | 84 |
| Every pixel rejected by the depth test | 23 | 51 |
| The engine at `0945961`, the benchmark's full-screen wall (16×16 texture) | ~590 | ~1,290 |
| The engine at `035fd37`, the same wall | ~57 | ~130 |
| The engine now (`f50ba29`), the same wall | ~49 | not measured |
| The engine now, the same wall flat | ~17 | ~34 |

A frame of that loop is ~26 ms of painted pixels on the Pentium, ~7 ms more for 1.5× overdraw that the
depth test rejects, 2 ms of clear, 1–2 ms to copy to VGA over PCI: ~25 fps with ~5 ms left for geometry
and the game, ~30 with no overdraw. The 486 lands at 7–10 fps, as Quake did there. The loop is an ideal
case — long spans, one texture in cache, no triangle setup — so the real budget is a few hundred
visible triangles, not thousands. The source is kept outside the repository for now; the DOS build
itself that runs it is `cba7a07`, in [Done](#done).

The demo's own frame, measured: the bench draws its cat and overlay (`cc11002`, `--assets demo/assets`)
and the demo shows its frame rate (`ffdbd4a`). On the emulated Pentium 100, default view, not paced
(`KEK_TARGET_FPS=1000`), it runs at 39.8 fps, ~25 ms a frame:

| | ms |
| --- | --- |
| The cat, as the bench draws it | ~22 |
| Its vertices and faces alone, drawn behind the camera | ~3.6 |
| Its pixels, ~6,700 through the loop for 4,900 painted, at the loop's ~40 cycles | ~2.5 |
| Copying the frame to VGA, S3 Trio64 on PCI | 2.4 |
| The clear | 1.9 |
| The 2D overlay | ~0.5 |

The parts come to ~27 ms against the demo's ~25: the bench turns its cat by frame, the demo by time,
so they do not draw quite the same views. The copy was 62 ms with the VM's first card, an IBM VGA on 8-bit ISA; a VLB Trio64 on the 486 is 2.4
too. With the camera moved up so that the cat fills most of the frame, the paced build reads 20 fps.

- **Small triangles cost their rows, not their pixels.** Counted, the cat is 168 triangles in 1,614
  rows of about four pixels, nearly all one span, and a row costs ~850 cycles on the Pentium: the
  perspective divide at each end of the span, the planes evaluated where it starts, the conversions
  and compares around them, for four pixels of ~40. Quake drew its models affine, with every
  attribute stepped down the edges in fixed point and no float or divide in a row at all
  (`d_polyse.c`), because on a model's small triangles the perspective error does not show. The same
  here, chosen per triangle by its width, took the cat from 25.8 to 21.6 ms (`62981cb`), not the
  ~8–10 the estimate said: the row's divides were a small part of it. Large or deep triangles,
  walls and floors, keep the perspective path. What was measured, on the emulated Pentium 100 with
  the change in and parts of the frame cut out in turn (bench, `--assets`, 50 frames), the cat's
  21.6 ms:

  | Part of the cat's frame | ms |
  | --- | --- |
  | The clear | 1.9 |
  | Vertices: transform, projection, fog (316 of them) | 2.0 |
  | Faces: on-screen test, normal, back-face cull (608) | 2.1 |
  | Faces: light and UVs | 1.0 |
  | Faces: the vertices handed to the rasteriser | 0.4 |
  | Triangle setup, and the walk over the rows with nothing done in them | 5.4 |
  | A row's start: depth, shade, texture ends, steps | 5.8 |
  | The pixel loops | 3.1 |

  The first try, a row's ends from int64 planes, saved 0.8%: 64-bit multiplies are a libgcc call on
  DJGPP, as costly as the divides they replaced. In 32 bits, modulo 2^32 for REPEAT and read signed
  for CLAMP, it was 2.8 ms, and depth and shade as fixed-point planes instead of `kek_3d_row` 1.4
  more. In the demo itself on the Pentium, uncapped: 31–40 fps before, 39–50 after. Frames differ
  from the perspective ones by 5–12 pixels of 64,000. Width 16 rather than 48 costs 0.9 ms. What
  is left is mostly the rasteriser's cost per triangle and per row, not the pixels: 11 ms of the 21.6
  against 3 for the pixel loops.

  Close enough to fill the frame (`cat, close up` in the bench, 20,600 pixels), the demo's worst
  case: 46.3 ms without the affine path, 40.0 at width 48, 36.9 at any width. That is pixel-bound
  at ~130 cycles a pixel where the loop is put at ~40; why is not known yet, overdraw and short
  spans being the candidates.

  A room to stand in, the way a level's first room would be drawn with nothing to skip yet (bench,
  the inside of a 12 × 5 × 16 box, the camera at its centre turning, every wall a grid of quads
  textured with the default texture), on the Pentium 100 at width 48:

  | | ms | fps |
  | --- | --- | --- |
  | 300 triangles | 49.9 | 20 |
  | 2,700 triangles | 90.1 | 11 |
  | 300, and a copy of the room behind the far wall | 60.1 | 17 |

  Every scene fills the frame, so what the 2,400 extra triangles cost, 40 ms, is not fill. Of the
  2,700 only ~640 are drawn at any view; the rest are transformed, culled and dropped, and that
  model side costs ~11 µs a submitted face (vertices, projection, culling, light): about 30 of the
  94 ms. With no visibility test a level costs what all of it costs, not what is seen, which the
  copy behind the wall shows too: nothing visible, 10 ms, a fifth more. The rest, taken apart on
  the 2,700 room with the stages cut out in turn: a drawn triangle's setup ~1,700 cycles (three
  divides for its UVs 210, `kek_3d_setup` 210, the u and v planes 390, `kek_3d_common` 490, the
  fixed-point depth and shade 370), the walk ~100 cycles a row, then ~47 ms of row starts and
  pixels, ~66 cycles a pixel against the ~50 of the ideal loop above. So the setup is ~10% of
  such a frame and the fill half of it. Width at any value takes the 300-triangle room to 42.8
  ms, but on a wall that is a texture swimming, so the perspective path stays past 48.

  The fill taken apart on the textured quad, 64,000 pixels in 33.5 ms on the Pentium: the clear 1.9,
  the setup and walk 0.2, the pixel loop 20.9 (33 cycles a pixel, 54 with a shade that varies), and
  10.5 for the spans' own setup, ~260 cycles for each of 4,000 spans, a third of the surface. It is
  not the 64-bit conversions: taking them to 32 bits (`6eb5175`) saved 2–4%. The guess was the
  chain of dependent x87 operations the loop cannot start before, the divide, three multiplies, the
  magic-number rounding stored and read back, which Quake hid by starting the next divide before the
  current pixels. The emulated Pentium prices a dependent `fdiv` at ~4 cycles instead of 39, so this
  was measured on the 486DX2-66, where the divide is honest: a 32-pixel span's setup is ~860 cycles
  there, 26 of the quad's 89 ms, and the divide is 73 of them. Hiding it would save 2–3% at most,
  which is not worth assembler. Taking the setup apart there, the quad's 26 ms: the three float adds
  that move a span's 1/z, u/z and v/z along ~280 cycles, `kek_3d_perspective` ~200, the two
  conversions ~185, the two steps ~30, the sum ~700 of 860: it is float work end to end, and the
  parts overlap rather than add. The pixel loop is 61 cycles a pixel there, ~35 instructions a
  pixel with about ten of them stack spills, since x86-32 has six registers for the loop's dozen
  values. Unrolling it by four, the shading row for each pixel picked once, took 3.5% off a long
  span and put 3.4% on the cat's short ones: not taken. Compiler flags, on the 486: `-fomit-frame-pointer`
  2%, `-funroll-loops` 5% on the quad and 3% on the room, `-O3` nothing on those and 9% on the cat.
  On that machine the 300-triangle room is 151 ms (6.6 fps), 55 of them span setups and 46 the pixel
  loop. What does work is fewer spans: `KEK_3D_SPAN`, the pixels between divides, 32 by
  default (16 was Quake's), which makes the quad 15% faster than 16, the 300-triangle room 9%; 64
  makes them 22% and 13%. The pictures differ at 32 by 4,600 pixels of the quad and 700 of the
  room, at 64 by 13,800 and 2,800, and at 64 the lines of a near wall wobble. The cat, whose
  triangles are small, does not change.

  Other builds and machines, the bench at the defaults. `-O3`, which is what the CMake Release
  build is, against the `-O2` the DOS scripts use, on the Pentium 100: the cat 7% and the 2,700
  room 6% faster, the long-span quad 3% slower. On a Pentium II 300 (86Box, Deschutes on a
  P2B-LS; `-march=pentium2` against `-march=pentium` is a few per cent): the cat 4.8 ms, the
  300-triangle room 11.1, the 2,700 room 19.3, the textured quad 7.6; about 3.5 times the Pentium
  100, for three times the clock. The Pentium II budget is not the hard one.

  A separate, narrower optimization: an inline one-pixel affine-span path in
  `kek/kek_3d.c` skips UV-step setup and the general texel loop when a row covers one pixel. The
  cat's 500-frame instrumented run made 914,270 affine-span calls (about 1,829 per frame); 38.3%
  were one pixel, 71.1% were at most four, and 88.9% at most eight:

  | Span length | Calls | Share |
  | --- | ---: | ---: |
  | 1 | 349,860 | 38.3% |
  | 2 | 129,120 | 14.1% |
  | 3 | 97,975 | 10.7% |
  | 4 | 72,865 | 8.0% |
  | 5–8 | 163,785 | 17.9% |
  | 9–16 | 87,980 | 9.6% |
  | 17–24 | 12,130 | 1.3% |
  | 25–31 | 1,370 | 0.15% |
  | 32+ | 25 | <0.01% |

  The result that supports keeping it is a same-executable A/B on the emulated Pentium 100: both
  handlers were compiled into one binary and a runtime switch selected the baseline or candidate,
  holding code layout constant. Cat-only runs bracketed the candidate with baseline runs:
  21.292 → 20.676 → 20.677 → 21.295 ms/frame, with 3,875 painted pixels and checksum
  `4636f895` every time (~2.9% faster). Then all 16 scenes were run with the candidate and baseline
  in the same executable. Painted counts and checksums matched in every pair:

  | Scene | Painted pixels | Baseline → one-pixel path, ms/frame | FPS change |
  | --- | ---: | ---: | ---: |
  | Clear only | 0 | 1.929 → 1.929 | +0.00% |
  | Flat quad | 64,000 | 12.592 → 12.586 | +0.05% |
  | Textured quad | 64,000 | 28.751 → 28.777 | −0.09% |
  | Textured quad, shaded | 64,000 | 41.650 → 41.681 | −0.07% |
  | Cube, flat | 18,800 | 5.792 → 5.834 | −0.72% |
  | Cube, textured | 18,800 | 11.192 → 11.210 | −0.16% |
  | Cube, textured, fog | 18,800 | 14.957 → 14.976 | −0.13% |
  | Demo's 2D overlay | 1,497 | 2.380 → 2.379 | +0.04% |
  | Cat, as in the demo | 3,875 | 21.285 → 20.673 | +2.96% |
  | Cat behind the camera | 0 | 1.961 → 1.961 | 0.00% |
  | Cat offscreen | 0 | 1.965 → 1.965 | 0.00% |
  | Cat far off | 1 | 7.776 → 7.689 | +1.13% |
  | Cat close up | 18,078 | 35.268 → 34.889 | +1.09% |
  | Room, 300 triangles | 64,000 | 44.188 → 44.257 | −0.16% |
  | Room, 2,700 triangles | 64,000 | 89.313 → 88.484 | +0.94% |
  | Room and a hidden one | 64,000 | 49.077 → 49.085 | −0.02% |

  Geometric-mean FPS change across the suite: +0.30%; gains are concentrated in the small-triangle
  cat scenes, while the other scenes are effectively neutral at this measurement's resolution.
  An earlier comparison of separate executables showed noisy broad regressions and was discarded;
  matching the binary and code layout was necessary to make this result credible. A direct
  constant-`du`/`dv` span step was slower by ~1.8%, and forcing the affine span handler `noinline`
  was slower by ~6.3%; neither was kept. The one-pixel path is committed as `0936612`.

Geometry is small beside that, and float suits it. A second standalone loop — rotate, translate and
project a vertex; set up a triangle's area and three attribute gradients — in cycles:

| | Pentium 100 | 486DX2-66 | 486SX-33, FPU emulated |
| --- | --- | --- | --- |
| Vertex, float, `(int)` casts | 185 | 535 | 199,577 |
| Vertex, float, `lrintf` | 157 | 539 | 200,131 |
| Vertex, 16.16 | 243 | 543 | 568 |
| Triangle, float | 375 (~515 with a true `fdiv`) | 1,351 | 526,084 |
| Triangle, 16.16 | 633 | 1,079 | 1,102 |

For 500 vertices and 300 triangles that is ~2.3 ms in float against ~3.1 in 16.16 on the Pentium, ~10
against ~9 on the 486DX: a millisecond either way, in frames of 40 and 130. The Pentium's pipelined FPU
beats its 10-cycle unpipelined `imul`, which is why Quake kept geometry in float. Only the 486SX
separates them, at ~8 seconds a frame in float, and it is not a target (see Settled decisions).

- **Measured gap between the textured span and the table.** ~49 cycles a pixel on the Pentium against
  38 for the standalone loop with the same dither. `f50ba29` took the span ends' conversions off x87's
  `fldcw` (a double's mantissa rounds them instead), the variable shift out of the texel index and the
  reloads out of the loop: from ~57. Measured on the Pentium only; timings there are `uclock()` now
  (`50fc42e`). Ideas deferred to Tier 7 for the rest:
  - *The span loop itself* is still ~35 instructions a pixel with most of its variables on the stack:
    x86-32 has seven registers, DJGPP's GCC keeps one for the frame pointer, and the loop wants more
    than a dozen. The standalone loop has its texture's size as a constant; the engine's is a mask in
    memory. Quake's was assembly. `-fomit-frame-pointer` changed nothing visible in the loop's code.
    u and v packed into one register, as some engines did for a fixed texture size, would take one
    back.
  - *The FPU in single precision* while rasterising, as Quake did: the Pentium's `fdiv` from 39 cycles
    to 19, once a span. C99 cannot say it, so it is a few lines of platform code, and optional.
  - *`lrintf` rather than the casts left*, per row and per vertex: measured, about 1% on the quads and
    3–4% on the cubes, not taken. It needs `-fno-math-errno` in every build of the library, or
    `lrintf` is a libm call slower than the cast; and it rounds vertices to the nearest pixel, which
    moves edges. The double-mantissa rounding the span ends use would do the same without a flag.
- **Work completed.** The arena for Tier 1, the per-pixel divides (`0945961`), 16-bit depth
  (`6da6808`), the scanline rasteriser (`035fd37`), the models' storage (`fb92a44`) and the per-face
  and per-triangle waste (`5269d9e`), the affine path for small triangles (`62981cb`), model
  frustum culling (`f948516`) and the one-pixel affine span (`0936612`). On the Pentium 100,
  the current DOS Release `-O3` benchmark (100 frames, best of five rounds, no VGA copy) takes
  19.126 ms for the demo cat, 32.382 ms close up, 43.669 ms for the 300-triangle room and
  82.271 ms for the 2,700-triangle room. A hidden second room adds 4.439 ms to the small
  room. These numbers make level visibility the next useful performance task, alongside
  building levels themselves. Further vertex, face and span tuning is deferred to Tier 7;
  a full-screen textured wall still has a measured gap to the standalone span loop. Fixed
  point across the engine is no longer on the list (see Settled decisions).

## Tier 3 — Engine: prerequisites for levels

- **Keep the math calls in libm; custom replacements rejected.** Candidate helpers were benchmarked
  both per-call and in the actual demo scene on the emulated Pentium 100. Despite wins in isolated
  microbenchmarks, the real scene showed no measurable frame-time improvement. The extra code and
  maintenance do not pay for themselves, so this optimization is abandoned and `libm` stays.
  Reference costs for DJGPP's fdlibm on 86Box, in cycles per call:

  | | Pentium 100 | 486DX2-66 |
  | --- | --- | --- |
  | `sinf`, `cosf` | 145 | 450–465 |
  | `tanf` | 232 | 767 |
  | `sqrtf` | 282 | 547 |
  | `floorf` | 26 | 32 |
  | `roundf` | 34 | 88 |
  | `lrintf` | 65 | 147 |
  | `(int)` cast | 26 | 58 |

  These isolated call costs did not predict a visible improvement in the real workload. Keep future
  math changes out of scope unless they show an end-to-end gain on the Pentium demo scene.

## Tier 4 — Levels

The engine has a level of rooms, portals and solids (`kek_level.h`), drawn as far as the camera can
see through the portals, stored as `.klf` (`kek_file_level.h`) with the instances placed in it, and
lit by point lights baked per vertex, models by their room's light, under a sky of six faces that
rooms open to it dissolve into with distance.
Things in the level are entities (`kek_entity.h`), arrays the game owns; frames of a loaded model
stay in the arena, shared by its instances, and an evicting model cache comes only if real levels
need one.

## Tier 5 — Editor

- **`SceneEditor` and `ModelEditor` are stubs** — labels only, see
  [scene_editor.h](tools/kek_editor/tools/scene_editor.h) and
  [model_editor.h](tools/kek_editor/tools/model_editor.h). The shell, the tool-plugin architecture and
  `DemoTool` with its palette editor all work.
- **The keystone is missing: nothing renders the engine framebuffer into ImGui.** Both tools need it and
  it is written once, as `components/engine_viewport.h`. `app_build_palette()` at
  [main_sdl.c#L38](demo/platform/main_sdl.c#L38) is the same palette expansion. It needs no OS, so it
  can move into the library as `kek_palette_to_rgbx8888` and be shared.
- **No file open/save** — no KMF/KIF import, no `.klf` output. SDL3 has `SDL_ShowOpenFileDialog`.
- **Releases.** Editor binaries through GitHub Releases, built against the installed package the way
  CI builds the demo. Nothing publishes them yet.
- **Level authoring pipeline** — `needs a decision`. Writing `src/level.c` by hand is error-prone
  at scale (manual doorway cutouts, room volumes, portals aligned within `1/1024`). Two
  complementary paths alongside or instead of a full ImGui `SceneEditor`: a **TrenchBroom `.map` →
  `.klf` importer** for hand-crafted levels (which pairs naturally with convex/non-box brushes in
  Tier 7, adding only room-volume and portal conventions since Quake relies on BSP/PVS), and a
  **high-level declarative level builder / skill** (rooms, openings, stairs, triggers, lights →
  automatic wall cuts, volumes, portals and a 2D floorplan check) for rapid iteration and
  AI-assisted level creation.

## Tier 6 — Demo

The game's own backlog lives with the game. The demo is one scene: a rotating cat, a tiled floor, a
mirror, the animated grunt with its club, a sky, debug palette bars and camera coordinates
([demo_scene_entry.c](demo/demo_scene_entry.c)).

- **The demo is far under its frame rate on the Pentium 100.** `KEKDEMO.EXE --frames 300` (`f099512`):
  73.0 ms a frame with the grunt, 63.4 without, 70.6 and 60.9 of it rendering. The bench's ~40 fps
  were before the full-screen textured floor and the mirror, which draws the floor and the 608-triangle
  cat a second time; the grunt is ~5 ms a draw, twice. Levers to measure, not guess: the mirror every
  other frame or smaller, a cheaper floor, a lighter cat. None touches the engine.

- **Cleanup once entities exist**: the dead `if (!e->assets)` at
  [demo_scene_entry.c#L69](demo/demo_scene_entry.c#L69) and the commented-out multi-model draw.
  `DEMO_init_scene()` ([demo_scene_loader.c](demo/demo_scene_loader.c)) is a switch with one case;
  `DEMO_SCENETAG_MENU` and `DEMO_SCENETAG_SETTINGS` in [demo_tag.h](demo/include/demo_tag.h) were
  never implemented. Implement them or delete them.
- **Camera and scene in one function.** `DEMO_EntryScene_update` still moves the camera and runs the
  scene together. The template's player is split out (`05e875b`); the demo's free camera could be
  the same, if the demo is kept as more than a rendering showcase.

## Tier 7 — Later

- **Further performance tuning.** Reprofile after level visibility is in place. The Tier 2
  measurements above identify remaining vertex, face, triangle/row setup and textured-span
  costs, but none is currently a blocker for the demo target. Keep image quality and whole-scene
  FPS in the comparison before taking another low-level optimization. Checkerboard rasterization
  is an optional experiment for distant, pixel-heavy surfaces: it could skip half their pixel
  work, but not triangle or row setup. Compare it with lower-resolution rendering, including
  reconstruction cost and artifacts on moving edges at 320×200, before considering it for the engine.
- **Settings and configuration** (core foundation in [Done](#done): `kek_cfg.h`,
  `KEK_GraphicsSettings`, `KEK_AudioSettings` (`6671ff9`), `e->storage`, `kek_request_quit`,
  `kek.cfg` and the template's Escape menu). Remaining as those subsystems land:
  - *Graphics*: `dynamic` lighting mode once dynamic light lands, and optionally a coarser light
    grid.
  - *Input* (when mouse lands): mouse sensitivity, invert Y, bindings.
- **Mouse, gamepad, joystick.** Only the keyboard exists. Their state goes into `KEK_engine` beside
  `KEK_KeyboardState`, fed by each platform the way keys are: SDL3 on the desktop, the INT 33h mouse
  driver and the game port on DOS. The headless runners get options to script them, as `--hold`
  scripts keys. Mouse-look in the template waits for this; sensitivity, Y-invert and bindings live
  in the shared configuration above.
- **Audio on the target.** All three stages are in [Done](#done): the mixer and `.ksb` banks
  (`6671ff9`), the DOS Sound Blaster driver (`f3fce27`) and tracker music (`c5462f7`), heard in
  86Box 6.0 (Pentium 100) on an SB16 and an SB Pro 2. Remaining:
  - *The 486's default rate*: measured in `22e8d49` (music + 4 PCM8 SFX, ms of a 30 fps frame):
    DX2-66 8.2 at 22050 stereo, 2.6 at 11025 mono 8-bit; DX4-100 5.5 and 1.7. The template still
    defaults to 22050 stereo everywhere; on a 486 11025 is the sane default, which wants a way to
    pick defaults per platform (or by CPU) without overriding a user's `kek.cfg`.
  - *Music slows down below ~7 fps on DOS*: heard on the 486DX4-100 (the template runs 4–10 fps
    there). The SB ring's lead is capped at half the ring (32 KB at 22050 stereo, ~185 ms); a
    frame longer than that lets the DMA replay old data, `dos_sb_pump` resyncs the write position
    past the cursor, and the frames the card played meanwhile were never mixed, so the song's
    clock (frames mixed) falls behind real time and the tracker audibly slows, SFX stutter.
    Fix in two parts: on a resync, advance the mixer by the skipped frames without mixing (a
    public `kek_audio_skip()`; the muted path in `kek_audio_mix` already does it), so tempo holds
    and a stall is a gap, not a slowdown; and a larger ring (the 16-bit channel takes 128 KB, the
    8-bit 64 KB) so frames up to ~0.7 s never underrun.
  - *A real card*: nothing has been heard outside 86Box yet.
  - *An A/B tool*: the libopenmpt-vs-kek renderer that checked the player lived in a scratchpad;
    a `tools/` version would let any `.mod` be checked the same way.
- **Level primitives beyond solid drawn boxes.** Today every brush in a room is both drawn and
  added to `level.solids`, and `.klf` has only point `INST` records with `params[2]`. Missing for
  real levels (hand-crafted and generated alike):
  - *`CLIP` brushes*: invisible solids (invisible walls, smooth collision ramps over stairs, player
    blockers, simple collision shells around detail geometry).
  - *Non-solid / detail / illusionary brushes*: drawn geometry that does not collide (trim, fake
    walls, water surfaces, cobwebs).
  - *Trigger volumes*: axis-aligned boxes in `.klf` (level exits, door auto-open zones, ambushes,
    hurt/water/ladder zones, checkpoints, secrets, ambient zones).
  - *Moving / interactive brush entities*: doors, lifts/elevators that carry the player, buttons,
    breakable walls (today a door requires a separate `.kmf` plus a manually moved box in
    `level.solids`).
  - *Entity wiring* (`needs a decision`): `target` / `targetname` (or IDs) connecting buttons and trigger volumes to
    doors, portals and spawners; `params[2]` alone is too tight.
  - *Cutout / alpha-masked surfaces* on geometry (grates, fences, windows — today only sprites
    support transparent pixels).
- **Non-box level geometry (ramps, angled walls, convex brushes)** — `needs a decision`.
  `KEK_Brush` and `kek_collide` are strictly axis-aligned boxes (`KEK_AABB`), limiting geometry to
  orthogonal rooms and stepped stairs. Supporting slopes/ramps, wedges, angled walls and arches
  means extending brushes and collision beyond boxes (e.g. Quake-style convex plane brushes with
  Minkowski-expanded AABB sweep and ray clipping, or wedge/slope primitives alongside AABBs, plus
  slope walking/sliding in player movement). Directly governs whether a TrenchBroom `.map` importer
  (Tier 5) can use real brush geometry rather than rejecting everything non-orthogonal.
- **A room's ceiling as sky.** A room is open to the sky by having no ceiling (and saying so,
  `KEK_LevelRoom.sky`), so it has to be the tallest thing around: what stands above its walls
  outside belongs to no portal and is not drawn. Quake's sky brushes, a ceiling drawn as the sky
  behind it, would let a courtyard sit among taller rooms. The flag, the fog it picks and skipping
  the sky when no open room is seen are done (below); the sky brushes are what is left. Rendering
  sky-flagged brush faces with real depth test and filling them directly by the skybox ray loop
  (as Quake and GoldSrc did) solves courtyards among taller rooms cleanly and avoids a full-frame
  depth scan when dissolve fog is off.
- **Dynamic light.** Baked level light (Tier 4, Done) does not move: muzzle flashes and explosions
  want extra shade for the vertices within a radius, added to the baked bytes for a frame. The cut
  is already where light varies, so a flash near a lit wall has vertices to land on; on a side the
  bake left whole it would show as a corner-to-corner gradient. No lightmaps: they need a surface
  cache, a unique UV unwrap and a level compiler, and four shading levels in 256 colours would throw
  away most of their resolution. Dynamic lights use radius falloff on visible rooms' vertices with
  no dynamic shadow rays (keeping them cheap on a Pentium) and sit behind the `off` / `static` /
  `dynamic` lighting setting so a 486DX can drop down.
- **Light brighter than the base colour.** Baked light saturates at the colour as it is (byte 255);
  overbright rows in the shading table, as Quake's colormap had, would let a light wash a wall
  brighter than its texture. Goes with a game's own palette, below.
- **Pixels through concave corners.** Found by the lit crack sweep in `test_level` (`kek_level`
  rooms in a row, cameras near the floor): the unlit row leaks 149 background pixels from 17 of
  300 cameras, single pixels and short runs along the lines where walls stand on the floor and
  against each other. Not T-junctions (`test_light` checks those directly) but the rasteriser
  rounding each triangle's corners on its own where two faces meet at an inside corner with
  nothing drawn behind. The lit row, with three to four times the triangles, leaks 19 from 4. Not
  seen in the template's shots; worth a look at the edge rule before levels get dark corners.
- **Written files do not survive a reload in the browser.** The SDL layer's file provider writes
  through stdio, which in the Emscripten build is MEMFS. Mounting IDBFS over the directory and
  syncing it after a flush is the web build's business, in the demo's and the template's
  `main_sdl.c` alike; nothing has needed it before a game saves.
- **Sprites, what is left.** The first cut (Done) is one depth per sprite, upright sprites that do not
  lean, a value-type set with fixed tables, and eight views. Remaining, each when a game asks:
  an upright sprite under a pitched camera is shortened but stays vertical on screen (Build's
  limit); a sheared draw would lean it. Transparency is tested per pixel, row by row; if profiling
  on the target shows it dear, a column/post layout (Doom's) skips the empty runs. A `.ksf` laid out
  for an atlas a power of two larger could load against a 2ⁿ smaller KIF, its frame rectangles
  divided (the 4-pixel grid is there for it); today the size must match. Sixteen views. A sprite
  is one depth, so it does not meet a wall where it stands in one; and the profile reports
  (`profile_report.c`, the template's overlay) fold sprite time into "rest".
- **Template handle pool limits.** [template/src/game.h](template/src/game.h) does not yet expose
  `KEK_desc.models` and `KEK_desc.textures`, leaving all platform layers on the default 64 slots
  (`KEK_DEFAULT_MODELS` / `KEK_DEFAULT_TEXTURES`), which multi-room levels will outgrow; revisit once
  larger levels need it.
- **Gouraud as a model option.** `424f69e` shades flat, one shade per face. That suits the look, costs one table
  lookup per pixel and let the normals go (`01673ea`). Smooth models would want a shade per corner, and the
  interpolation is already there for fog. The normals can come back small: Quake stored a vertex normal
  as a byte indexing a table of 162 directions. KMF still carries them, so the loader has them to read.
- **How much of libc the library needs** — `needs a decision`. Today: the freestanding headers
  (`stdint.h`, `stddef.h`, `limits.h`), `memcpy`/`memset` and one `strcmp` in the in-memory asset
  provider, plus libm, which stays (Tier 3: own replacements did not pay). GCC and Clang emit calls to
  `memcpy`/`memset`/`memmove`/`memcmp` even under `-ffreestanding`, so "no libc" means those four come
  from the platform or from kek. A CI build of the library with `-ffreestanding -nostdlib` would keep it
  honest either way, linking libm on purpose.
- **The DJGPP toolchain file needs the compiler's directory on `PATH`.** `cmake/toolchain-djgpp.cmake`
  names the compiler by its full path, but the gcc driver runs `stubify` to finish a DOS executable
  and looks for it on `PATH`; without `KEK_DJGPP_ROOT/bin` there, configuring fails at CMake's compiler
  check. The toolchain file could prepend the directory to `PATH` for the build.
- **Two test suites do not build for DJGPP under `-DKEK_WERROR=ON`.** `tests/test_brush.c` calls
  `fminf`/`fmaxf`, which DJGPP's `<math.h>` does not declare under strict C99, so they are implicit;
  `tests/test_file_level.c:791` puts `NAN` in a static initializer, and DJGPP's `NAN` is not a
  constant expression there, though the desktop libcs' is. Found while checking `2e3e0dd`, already so
  before it. Nothing in CI builds the tests for DOS, so nothing would have caught it.
- **Docs**: CONTRIBUTING.

## Done

Ordered oldest first. Each line is what the item was, not what replaced it; `git show`
on the hash has the reasoning, the measurements and what was verified.

### Tier 0

| | Was | Commit |
| --- | --- | --- |
| Licence | A public repository with a live demo and no statement of terms | `e1302c4` |
| Palette layout | `KEK_palette_item` was a union whose `sizeof` was 8, not 4, with a lossy `color:18` member; a 256-entry palette cost 2 KB and its layout was implementation-defined. Now a plain three-byte struct, 768 bytes for 256 entries — the VGA palette block — held by static asserts | `9bfb38b` |
| Shading palette overflow | `kek_set_shading_palette()` copied `256 * LEVELS * sizeof(KEK_palette_item)` into a `uint8_t[256 * LEVELS]`, overflowing it eightfold. The parameter is `const uint8_t*` now: a shading palette is a table of indices | `9bfb38b` |
| Leaked texture slot | `kek_file_model_load()` dropped the handle from `kek_file_image_load()` and kept the raw `KEK_texture*`, so the slot could never be released — the 16-slot pool ran out on the 15th load. `KEK_model` holds a handle and an `owns_texture` flag | `c8a20bf` |
| `kek_blit`/`kek_line` in the public header | Both are unclipped fast paths and had no business in `kek.h`. Moved to `kek/kek_internal.h` as `static inline` | `cad397a` |
| Compiler warnings | `CMakeLists.txt` had no `target_compile_options` at all. `-Wall -Wextra -Wpedantic` (`/W4` on MSVC) everywhere but vendored ImGui, behind `KEK_WERROR`; all 370 warnings cleared | `c2f5679` |
| `.clang-tidy` | The file was zero bytes. A narrow set with a reason recorded for every subtraction; the tree is clean against it | `ab7deb3` |
| Native CI | Only the web demo was built. Linux GCC, Linux Clang and Windows MSVC, plus a non-blocking clang-tidy job | `b16f62b` |
| Fixed simulation step | `kek_update()` passed `1000/target_fps` whatever had happened, so a frame that took 80 ms still advanced by 33 and the game ran slow in proportion to how far behind it was. Real dt from the platform layer, clamped to `KEK_MAX_FRAME_MS` and NaN-proof; `SDL_AppIterate` sleeps the remainder instead of waking every millisecond. The game accumulates seconds rather than frames | `18b72f7` |
| `kek_2d_triangle` clamped where it should reject | Off-screen spans collapsed onto the edge they fell off. Worse in y than recorded here: clamping `a.y`/`b.y` into range gave `ay == by == 0`, so a triangle at y = -300 drew a full 320-pixel row along the top. Both axes intersect now, spans go through `kek_2d_span` | `349beae` |
| ~50 KB of stack in the model loader | A worst-case KMF was staged in locals: 51,712 bytes of frame against 672 for the next largest in the engine. Static scratch, 240 bytes of frame, and the browser build's `-sSTACK_SIZE=1048576` is gone | `acbcbb7` |
| On-disk layout rested on compiler padding | The KMF and KIF headers matched their Python writers by coincidence. Size and every field offset asserted, plus the record types; `docs/formats.md` written | `3520df1` |
| `kek_palette.c` not self-contained | It read `KEK_PALETTE_SHADING_LEVELS` without including `kek_config.h`, so only the CMake `-D` made it compile. It includes it now, and the default became a signed `4` like the `-D`: as `4u` it would have clamped a negative shade to the top | `25d41a2` |
| No tests | Unity, fetched like SDL3 and ImGui, driven by CTest, one executable per suite, nothing that needs `fork`, SDL3 or a prebuilt library. Unit suites for the math, palette, line clipper and pools (public API only); KMF and KIF parsers against every truncation, bad magic and version, counts one past each limit and out-of-range indices, with a leak check after every rejection | `f2232be`, `1eefa93`, `3ace570` |
| No in-memory `KEK_AssetProvider` | `kek/io/kek_asset_memory.c`: a table of `{path, bytes, size}` the caller owns, no stdio, no allocation | `9b8a5fa` |
| Rendering untested | A guarded frame the engine renders into; the 2D and triangle hand passes as tests at two frame sizes, the depth test in both draw orders, `kek_texture_sample` at the edges under `CLAMP` and `REPEAT`, `kek_3d_clip_near` at 0, 3 and 4 plus a 5000-triangle sweep, and whole cubes through the near plane | `db60ba8` |
| clang-tidy did not block | The job was `continue-on-error` because the runner's clang-tidy drifted. Pinned to `ubuntu-24.04` and clang-tidy 22 from apt.llvm.org, `WarningsAsErrors: '*'`; the step also reported `tee`'s exit status, so it could never have failed | `4b48250` |
| No input state API | `kek_key_held`/`kek_key_pressed`/`kek_key_released` over three bitsets in `KEK_engine`, 192 bytes rather than the two sketched here: with only current and previous, a tap inside one frame is lost. Edges are cleared after the scene's update and on every scene switch, so each is seen by exactly one update. The entry scene dropped its own bitmask | `ffd9d95`, `9333d8e` |
| Reserved identifiers | `_kek_*`, `_GAME_*` and `_fs_asset_*` claimed names the standard reserves. 27 names in 7 files, not every translation unit; the marker moved to the end (`kek_apply_scene_switch_`) and `bugprone-reserved-identifier` is back on | `583fc89` |
| `KEK_POOL_MODEL_UVS_MAX` meant two things | It sized the per-face `face_textures`, but the loader checked it only against the distinct-UV count; with `UVS_MAX` below `FACES_MAX` a textured model wrote past its slot. `faces_count` is checked too, and a second engine build with small limits proves it under ASan | `89c8fb3` |
| Backface cull overflowed `int` | `kek_area_triangle_signed` multiplied screen coordinates the near clip had put tens of thousands of pixels out. Wraparound hid it until twice the area passed `INT_MAX`: a wall 35 units off and ~80 tall, not the 18 estimated here, and the back of it drew 2761 pixels. Edge form in `double` | `b51c188` |
| `kek_texture_sample` cast NaN | The clamp let NaN through and `REPEAT` made NaN of infinity; both reached a `(uint16_t)` cast. NaN now resolves to 0 in both modes | `470d233` |

### Tier 1

| | Was | Commit |
| --- | --- | --- |
| Game-named project | `GAME_NAME` was the CMake project name and the prefix of every target. The project is `kek`; the scene became the demo, with targets `kek_demo` and `kek_demo_sdl` | `c4bf800` |
| A sample in the public repository | The only consumer of the engine was the game, which was to leave. It stays as the demo, and the web demo builds it | `c4bf800` |
| Mixed assets | `assets/` was to be split into engine samples and game content. Everything in it is the demo's; it is `demo/assets` now | `c4bf800` |
| Platform layer wired to the game | `main_sdl.c` called the game's init from `<game.h>`, and the plan was a callback so a game could reuse it. The platform layer was never library code: it is the demo's, in `demo/platform`, and a game copies it. The stdio asset provider went with it rather than into `kek/io` | `8c104d4` |
| Everything in one CMake project | The top-level CMakeLists built engine, game, platform layer and editor as one. It builds the library and its tests; the demo and the editor are projects of their own over `kek::kek`, and as someone's subdirectory kek builds the library alone | `8c104d4` |
| Not installable | No install rules, no package. `cmake --install` and `find_package(kek)`; Native CI builds the demo against the install | `3b65957` |
| Frame, depth and palettes in library statics | Sized by `KEK_BUFFER_WIDTH`/`HEIGHT`, which were baked into the package. `kek_init` takes a `KEK_desc` and one block from the application and lays all four out in it; `KEK_MEMORY_SIZE` sizes a static array for it | `747952e` |
| Pools and scratch in library statics | Both pools, the KMF loader's staging and `kek_3d_draw_model`'s view-space vertices, sized by `KEK_POOL_*` limits baked into the package and shared by every engine in the process: a second `kek_init` reset the first one's pools. All of it is in the application's block now, as the arena and the handle tables; no `KEK_POOL_*` limit is left | `16ffe9d` |

### Tier 2

| | Was | Commit |
| --- | --- | --- |
| Worst-case slots | A model slot was 87,136 bytes whatever it held and a texture slot 65,560, ×90 and ×256 the defaults. A two-ended arena in the rest of the block: assets sized exactly from the low end, temporaries from the high end, a footer per block so that a destroy in any order gives the memory back once what is above it has gone, and `kek_arena_mark`/`kek_arena_release` for a level's lifetime. `kek_model_create` and `kek_texture_create` take sizes. Generations are unchanged | `16ffe9d` |
| Normals nobody read | `KEK_model_face_normal` was 36 bytes per face, 432 of the default cube's 1,264, and neither drawing nor lighting read it. Gone from the model; the KMF loader checks normal indices and reads past the normals without staging them. The builtin reserve went from 2,048 to 1,024 with it | `01673ea` |
| Bounding-box rasterisers | Both walked every pixel of a triangle's box with float edge functions, stepped float attributes through memory on x87 and sampled through a call per pixel: ~15× the standalone span loop. Edges walked row by row in exact integers, a span loop in 16.15 depth and 16.16 texels with masked wrap, perspective every 16 pixels. The benchmark's textured wall from ~1,290 cycles a pixel to ~130 on the 486, ~590 to ~57 on the Pentium; coverage the same, pixel for pixel | `035fd37` |
| UVs the largest per-face array | UVs expanded to a float pair per corner of every face, 24 bytes a face, vertices a float triple, faces three `uint32_t`. UVs indexed as the file has them, vertices a byte an axis with a per-model scale and offset as in Quake's MDL, 16-bit indices: the demo's cat from 26,304 bytes to 11,776. Vertices move by up to half a step as a model turns, which is accepted | `fb92a44` |
| Per-face and per-triangle waste | Back faces were lit, square root and all, clipped and projected before a screen-space test dropped them; every face projected its three corners though a vertex is shared by about six; an edge's setup was 64-bit divides, eight calls into libgcc a triangle; a row took two evaluations of each plane and a divide for its depth. Back faces dropped in view space first, each vertex projected once, 32-bit edge steps, a row's depth and shade stepped by the triangle's gradient. The demo's cat from 32.5 ms to ~22 on the Pentium | `5269d9e` |

### Tier 3

| | Was | Commit |
| --- | --- | --- |
| Resolution hardcoded | `KEK_BUFFER_WIDTH`/`KEK_BUFFER_HEIGHT`/`KEK_TARGET_FPS` were `#define`s at the top of `kek.c`. In `kek_config.h` with the other knobs now, with CMake cache entries | `f99074d` |
| No lighting | The shading palette was computed at init and `kek_3d_draw_model` never used it. Flat shading from a world-fixed directional light plus ambient, with the normal derived from the face; fog with view depth; Bayer 4×4 dither between rows | `424f69e` |
| Render to texture | A bound `KEK_texture` uses its pixels as the frame, a temporary depth buffer, and the texture's dimensions; bind/restore preserves the main view. The mirror demo draws the reflected scene into a texture | `2286811` |
| Fog stopped at a dim shade | Distance was added to the light shade, so distant faces stayed visible and dark faces faded sooner. Fog is now independent coverage toward a chosen palette index, dithered 4×4 and perspective-correct across large surfaces; light retains all its rows | `92b84f3` |
| No 2D image drawing | Region blits and transformed blits copy palette indices from textures, with clipping and an optional transparent index. They also work with a bound render target | `e470902` |
| No 3D scale or prepared view | `KEK_Transform3D` carries position, rotation and scale; `kek_3d_begin_view` caches the camera rotation, lens and near-plane depth scale once per view | `028da9d` |
| Divides in the per-pixel loop | Three per pixel in `kek_3d_triangle` (`w0 / area`), five in `kek_3d_triangle_textured` (and `u_over_z / inv_z`), and no way to measure them. A benchmark in `bench/`; one divide per triangle, attributes as planes stepped by adds, and perspective divided out every 16 pixels with affine spans between, as in Quake. On an emulated 486DX2-66 (86Box, DJGPP): flat quad 791 → 445 ms, textured quad 1,681 → 1,242 ms, textured cube 478 → 346 ms | `954cb4c`, `0945961` |
| Depth buffer the largest allocation | A `float` per pixel, 256,000 of a 320×200 block's 329,487 bytes. 1/z in a `uint16_t`, scaled so 65535 is the default near plane, saturating at both ends; the block is 201,487 | `6da6808` |
| The sampler per textured pixel | `kek_texture_sample` was a call per pixel with a branch on the warp mode, `floorf` twice under `REPEAT` and two conversions. The span loop steps u and v in 16.16 and masks for wrap; only textures whose sides are not powers of two still go through it | `035fd37` |
| Stepped floats through memory on x87 | Strict C99 stored and reloaded every `float` the pixel loops stepped. Nothing in the span loops is float now | `035fd37` |

### Tier 4

| | Was | Commit |
| --- | --- | --- |
| No collision | Nothing made a level walkable. `kek_collide.h`: axis-aligned boxes the caller owns; `kek_move_aabb` moves a box y, x, z with a skin, slides, does not tunnel and climbs steps; `kek_ray_aabbs` gives the nearest hit and its normal; `kek_aabb_overlap` for triggers. Against boxes, not model bounds: the level's brushes are the boxes | `05e875b` |
| Level geometry a byte an axis | Across 64 units a step was a quarter of a unit, and seams opened between pieces. `KEK_MODEL_WIDE_VERTS` stores two bytes an axis; `kek_brush_model` builds a room of solid boxes into one such model with world-space UVs, culled whole when out of view | `05e875b` |
| Player controller in the scene | A game's camera and movement lived in its scene's update. The template's player is its own module over `kek_move_aabb`; the demo's camera is still in its scene (Tier 6) | `05e875b` |
| No model animation | `KEK_model` had one pose and KMF v1 stored one. Frames with a box each, clips and events in the model; `kek_anim.h` plays them stepped, with events; `kek_3d_draw_model_frame`; KMF version 2; `blender_to_kmf.py` exports from a `.blend`; `game_model_view --clip`. Tags and the entity pass came after, below | `4c6d5e2` |
| No way to texture shaped models | Painting an unwrap needs an artist. `blender_turnaround.py` draws a model's silhouettes as a sheet to paint over and projects the painted sheet into its atlas; the head and the grunt were made with it | `b5b0e63` |
| Nothing animated in the demo | The grunt, keys 1–3 for its clips, events on the HUD; DOS keys 1–3 did nothing, since the DOS layer mapped only the old demo's keys; `KEKDEMO.EXE --frames N` measures the whole demo on the target | `f099512` |
| Nothing to hold, no entities | An animated model could not hold anything and every game would write its own step-and-draw loop. Tags (up to 8, a position and a rotation matrix a frame) in `KEK_model` and KMF version 2, `kek_anim_tag`; `kek_entity.h`, the entity pass over an array the game owns: model, transform, clip, two models on tags, events with whose they are | `c596530` |
| Empty-handed grunt | `blender_to_kmf.py` exports `tag_<name>` empties; `tag_hand_r` on the grunt and a 48-triangle club on it in the demo; `game_model_view --attach` | `7ac0352` |
| No enemy in the template | Two grunts through the entity pass in `src/enemy.c`: patrol, chase, swing (`hit` lands the blow, `step` kicks up dust), die to F | `71446ad` |
| Every room drawn every frame | A room hidden behind a wall cost all its faces: the bench's hidden room was 4.4 ms on the Pentium 100. `kek_level.h`: rooms of brush models and volumes, hand-placed portals checked against both volumes, closed flags, visibility walked at run time through a narrowing screen rectangle, the camera tracked through the portals it crosses, entities with a room and `kek_entity_draw_seen`. The template's level, grunts and pickups on it; the bench's rooms in a row, up against a wall, 99.4 → 28.3 ms on the Pentium 100 | `f7e9ae1` |
| Assets could only be read | Nothing could write a level or a save. `open_write` on the provider, `write` and `flush` on the stream, null where a provider or stream does not write; the in-memory provider writes into buffers the caller owns, the SDL layer's file provider through stdio | `621c5b0` |
| No level on disk | A level was C built at start-up, and what was placed in it was constants in the game. `.klf`: a header, a directory of tagged sections of fixed-size records (strings, texture and model paths, rooms, brushes, portals, spawn, instances), unknown sections skipped and larger records read for what is known; `kek_file_level_load` and `kek_file_level_write`, the writer the library's own rather than Python. The template's `level.c` is an exporter the build runs, and the game makes grunts, pickups and its pyramid from the instances by class | `5229e6c`, `3142c92` |
| Levels lit by one sun | Rooms had no falloff and no shadows. Point lights baked per vertex by `kek_level_bake_light`, soft shadows traced against the brushes; sides cut on a 2-unit world grid only where the light varies, the cut stored in `.klf` (`LITE`, `BAKE`, `CUTS`, `SHAD`, `RLIT`) with the bytes; `KEK_MODEL_VERTEX_SHADE` at run time; models in their room's light (`kek_entity_draw_level`). The bench's lit row: 1776 → 5588 triangles, 68 → 118 ms on the Pentium 100, 225 → 395 on the 486. The template's level lit by three lights | `50da318`, `ee2f4df` |
| No sky | The frame was cleared to a colour and fog faded into it. `kek_3d_draw_sky`: six faces round the camera, drawn after the world into pixels with empty depth by a span loop of its own, each pixel a direction and its face the largest component, so no gaps or seams at any pitch. A full screen 22 ms on the Pentium 100, a covered one 3.3 (the scan). The template's second room open to it, the demo and its mirror under it, `scripts/make_sky.py` | `0a93ac2`, `caf3ef3` |

### Tier 7

| | Was | Commit |
| --- | --- | --- |
| No DOS platform layer | Only SDL3 (`demo/platform/main_sdl.c`); the frame was mode-13h-shaped from the start but nothing ran it there. `demo/platform/dos/`: mode 13h via a real-mode `int 0x10` and DJGPP's near-pointer window, the palette straight to ports `0x3C8`/`0x3C9` with no widening, an IRQ9 handler for real held/pressed/released keys, `uclock()` for frame pacing. `cmake/toolchain-djgpp.cmake` reaches the existing CMake tree with the installed cross compiler rather than a build file of its own — `kek`, `tests/` and `bench/` had no OS dependency and cross-build unchanged. Verified in 86Box's 486DX2-66 VM from a FreeDOS floppy: the cat renders, rotates and moves with the keyboard | `cba7a07` |
| A clamp and a divide per lit pixel | The shaded span loop clamped every pixel's shade and found its dither level with a divide, a modulo and a compare. A span in range at both ends, as baked light's always are, takes a loop with neither: the lit wall −19%, the lit row −9% on the Pentium 100, unlit scenes unchanged, measured in one executable | `9726bfc` |
| Fog only faded into a colour | Fog painted a dithered share of a far pixel the fog colour, so an open sky needed its horizon matched and interiors fogged into sky blue. `KEK_FOG_DISSOLVE` leaves that share empty for the sky, in loops of its own; rooms open to the sky (`KEK_LevelRoom.sky`, a byte of `.klf`'s room record that was reserved) dissolve, closed ones keep colour fog, entities by their room; `kek_level_sky_seen` lets a game skip the sky. Pentium 100, one executable: unfogged scenes unchanged within layout noise, dissolving as cheap as colour fog. The template's open room dissolves, its hall fogs dark | `ae6a94f`, `3f6b7c7` |
| No profiler for the hot path | What a frame spent was found by cutting stages out of the bench on the VM or read as one number off the HUD; the template's 100 ms at its spawn had no breakdown. `-DKEK_PROFILE=ON` (`kek_profile.h`): counters per engine (faces by where they went, triangles by path, rows, divides, spans and pixels tested and written per pixel loop, the level's walk) and stage times from a clock the platform hands in (`rdtsc` or `uclock()` on DOS, the performance counter on SDL, `clock()` headless); the hooks compile to nothing without it. The bench prints them under each scene, the template's F5 is an overlay, `--profile` and DOS's `PROFILE.TXT` average a run. It says where to look, not by how much a change won: that is still one executable with both variants | `8d8ce95`, `d1d8faf`, `0276f8a`, `8008f89` |
| Rooms drawn whole behind their doorways | A room seen through a portal was drawn whole: what lay outside its doorway was set up and walked for the depth test to reject, ~9,400 pixels a frame of the template's open room through the dissolving loop alone, and the room beyond could show through an open room's dissolving wall. `kek_3d_set_scissor`; `kek_level_draw` cuts each room to the rectangle `kek_level_see` found for it. Pentium 100, one executable, the template's spawn: 105.9 → 87.4 ms | `3b8e88f` |
| Some DOS builds faulted before `main` | A GPF in libc's first `__dpmi_int`, by layout alone. 86Box leaves ESP low when an INT's frame, which CWSDPMI's ring-3 INT 31h gate puts on our stack, faults into a stack page not yet mapped; libc's first call met that whenever the stack top was 0xF0 into a page. Every DOS executable now sets `_CRT0_FLAG_LOCK_MEMORY`, so every page is present before `main` | `2e3e0dd` |
| No sprites in the world | The 2D blits drew in screen pixels and neither tested nor wrote depth, so every effect was a model and the template's dust a grey box. `kek_sprite.h`: a picture from a KIF atlas at a point in the world, one scaled rectangle at the pivot's depth (no divide a pixel), depth-tested and written as the rasteriser does, one shade and one fog value (colour or dissolving) from its room, dithered translucency, eight views with mirror frames, clips over `KEK_AnimTable`; sets from `.ksf` (`kek_file_sprite.h`, `scripts/sprite_to_ksf.py`); the template's dust and a potion pickup | `e7f3bfd`, `0ad0600`, `8ed0440` |
| Settings, config file and template menu | No runtime settings or persistent config (`KEK.CFG`). Streaming no-alloc INI reader/writer (`kek_cfg.h`), `KEK_GraphicsSettings` (`lighting`, `fog`, `sky`, `sprite_translucency`), `e->storage` and `kek_request_quit`, wired across SDL, DOS, `--storage` headless and the template's Escape menu | `729444c` |
| Depth-only clear and dirty-tracked palette uploads | `kek_flush_buffers` cleared colour with depth, palette updates always recomputed shading, and SDL/DOS rebuilt or pushed 768 DAC bytes every frame. Added `kek_clear_depth` for 3D viewmodels/render targets, `kek_set_display_palette` and `kek_palette_version` dirty tracking | `2b1b4df` |
| Custom palette workflow, .kpf format and script deduplication | Default VGA palette duplicated in three places, no `.kpf` loader, and no `--palette` across asset scripts or `game_model_view`. Added `KPAL` (`.kpf`) loader with optional precomputed shading (`kek_file_palette.h`), `scripts/kek_palette.py` reading `kek/kek_palette.c`, `make_palette.py`, `--palette` across converters and `game_model_view`, `scripts/requirements.txt` and pipeline round-trip tests | `49c44dc`, `62b0df8` |
| Audio Stage 1: integer mixer, .ksb banks, sfxr pipeline and SDL3 backend | No audio playback, sound bank format or `[audio]` settings. Added pure-C99 fixed-point push-mixer (`kek_audio.h`: PCM8/PCM16/4-bit IMA-ADPCM, 8/16-bit mono/stereo, 2D/3D spatialization, voice stealing, generation handles, arena-release auto-stop), `.ksb` (`KSND`) loader (`kek_file_sound.h`), stdlib `scripts/wav_to_ksb.py` with seeded `sfxr` synth, `[audio]` in `kek.cfg` and expanded Escape menu, SDL3 push stream in `template/platform/main_sdl.c`, and 8 template SFX | `6671ff9` |
| Audio Stage 2: DOS Sound Blaster auto-init DMA | The template's DOS layer had no sound. Added `template/platform/dos/platform_dos_sb.*`: SB16 16-bit stereo / SB Pro and 2.0 8-bit mono from an auto-init DMA ring topped up once a frame by the 8237 play position, ack-only IRQ, `[audio] blaster` (opaque `KEK_AudioSettings.blaster`) then `BLASTER` then `A220 I5 D1 H5`. Silent on any failure; heard in 86Box on SB16 and SB Pro 2 | `f3fce27` |
| Audio Stage 3: tracker music | `music_volume` existed but nothing played music. Added `kek_music.h` (ProTracker replayer inside `kek_audio_mix`, 4–8 own channels, frame-counted ticks, queued transitions, pause/fade), `.kmu` (`KMUS`) with `kek_file_music.h` and stdlib `scripts/mod_to_kmu.py`; checked against libopenmpt on six modules (fixed finetune tables and arpeggio past B-3). Template plays Drozerix's public-domain "May is 4 Her", credited in `template/art/CREDITS.md` | `c5462f7` |

### Found on the way, not from a backlog item

`88f1b93`: camera orientation now uses the transpose of the world rotation,
shared by point projection and model drawing. Projection checks its float coordinates before
integer conversion; triangles beyond the ±2^20-pixel guard band take a bounded near/side
clipping path with double intersections and interpolated UVs. Direct rasterizer calls reject
coordinates outside that band. Public signatures and resource formats are unchanged.

Verified locally: 218 tests in 14 suites with GCC and Clang under ASan/UBSan (including
float-cast-overflow), clang-tidy, and DJGPP cross-builds of the library, tests, benchmark and
DOS demo. A separate Linux sanitizer job is now in native CI. The external DOS measurement
setup stays outside this repository.

Native performance against `a62c07a`: GCC 16.2.1, Release (`-O3`), x86-64, CPU 2;
three alternating before/after runs, 3,000 frames per scene, best of five rounds,
with `--assets demo/assets`. The benchmark's temporary output copy printed six decimal
places instead of three; its workloads were unchanged. All 11 frame checksums matched
in every run. The largest median slowdown was 1.9%; the cat behind the camera improved
by 31.9% and the distant cat by 4.6%. Pixel loops are unchanged: public boundary checks
wrap the internal rasterizers, native GCC/Clang align the hot functions to 64 bytes
(DJGPP retains its default alignment), and vertex transforms stay inside their loop.

Emulated, against `a62c07a` (86Box, DJGPP `-O2`, bench with `--assets`, best of five rounds,
frame checksums identical). Pentium 100, 100 frames: the cat as in the demo 24.68 → 25.74 ms
(+4.3%, the same at 10 frames), behind the camera 5.48 → 3.71 (−32.3%), far off 8.41 → 7.79
(−7.4%), the cubes +0.2% to +0.5%, quads and the 2D overlay within 0.03%. So the 1.9% above
is native only: on DOS the demo's cat is 4.3% slower. Two of the added checks were taken out
one at a time (per-vertex finite test, the normal's overflow guard) and explain about 0.15 ms of
the 1.09 ms; taking out the screen-bound checks crashes the rasteriser, so those were not
measured. 486DX2-66, 10 frames, without the cat: everything within 0.25%. The affine path
for small triangles, below, is worth far more than this.

| | Was | Commit |
| --- | --- | --- |
| Null scene dereference | `_kek_apply_scene_switch` reached `e->scene->exit` unguarded, so a `kek_request_scene()` before the first `kek_set_scene()` was a segfault on the next `kek_update()` | `a8e6020` |
| Near-plane clip bound | `kek_3d_clip_near` relied on an unenforced four-vertex bound while writing into a four-element array on the caller's stack. Four is provable; it is checked now | `443b7a4` |
| Zero-size read reported success | `kek_file_model_read_exact` returned true for a zero-size read on a stream with no vtable | `443b7a4` |
| `kek_2d_rect_border` | Drew the same diagonal four times instead of the four edges | `d4776d4` |
| Unclipped 2D primitives | `kek_2d_circle`, `kek_2d_circle_border` and `kek_2d_rect` handed unclipped coordinates to `kek_blit`/`kek_line`. Under ASan: a `negative-size-param` memset of -65455 bytes, a global-buffer-overflow and a SEGV. `kek_2d_span`/`kek_2d_point` are the clipping counterparts | `d4776d4` |
| Undefined shift | `error << 1` in the Bresenham loop of `kek_2d_line`, where `error` is routinely negative | `d4776d4` |
| `KEK_STATIC_ASSERT_DECL` collided with itself | It named its typedef after `__LINE__`, so two headers asserting on the same line number in one translation unit were a duplicate typedef — an error in C99, not a tolerated redeclaration. It would have broken on the second header that used it. Takes an explicit tag now | `3520df1` |
| `kek_palette_shade` read past its table | It clamped the shade to `[0, LEVELS]` and read row `LEVELS` — one row past the end, a global-buffer-overflow under ASan. Nothing calls it yet; lighting would have been first | `eb2b0b6` |
| `kek_2d_clip_line` accepted segments that miss | Ends in two different outside regions got past the trivial reject even when the segment passed clear of a corner, and the final clamp pulled the stray intersections onto the edge: a segment missing the top-left corner drew the whole left column. 2298 of 20000 random segments | `fd4b3b2` |
| `kek_2d_line` dropped its last pixel | The Bresenham loop tested after stepping, so every non-horizontal line stopped one short, and a line drawn the other way drew a different set. Closed borders hid it | `3a66b54` |
