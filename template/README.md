# A game on kek

The starting point for a game: a level of three rooms built from boxes and
joined by portals, so only what can be seen is drawn, a first-person player that collides, climbs stairs and jumps, five cubes to
collect and a HUD; a window build (SDL3, desktop and browser) and a headless
build that writes frames as PNG. The level is `src/level.c`, which the build
compiles into `game_level_export` and runs to write `level.klf` next to the
game's assets.

Copy this directory into a new repository, then:

```sh
cmake -B build -DKEK_DIR=/path/to/kek
cmake --build build
./build/Debug/game_sdl
```

`KEK_DIR` builds the engine from its source tree. With kek installed
(`cmake --install` in kek's tree), pass `-DCMAKE_PREFIX_PATH=<prefix>` instead.
SDL3 is taken from the system or fetched.

W/A/S/D walk, Shift runs, Space jumps, arrows look, F strikes a grunt in
front of you, Tab shows which rooms are drawn (twice: draws them all). F1-F4
switch the light, fog, sky and things off; F5 shows where the frame goes when
kek is built with `-DKEK_PROFILE=ON`, and F6 adds the time in triangles' rows.

[AGENTS.md](AGENTS.md) explains the headless runner, the layout and the
engine; it is written for coding agents and works as well for people.

For the browser, with `emcc` on PATH:

```sh
emcmake cmake -B build-web -DKEK_DIR=/path/to/kek -DCMAKE_BUILD_TYPE=Release
cmake --build build-web
python3 -m http.server -d build-web/Release
```

The level exporter is built with `emcc` too and run with node, which emsdk
ships; the level is written on the host and embedded in the page.
