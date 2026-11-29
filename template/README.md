# A game on kek

The starting point for a game: one scene with a floor, spinning cubes, a
free-flying camera and a HUD, a window build (SDL3, desktop and browser) and a
headless build that writes frames as PNG.

Copy this directory into a new repository, then:

```sh
cmake -B build -DKEK_DIR=/path/to/kek
cmake --build build
./build/Debug/game_sdl
```

`KEK_DIR` builds the engine from its source tree. With kek installed
(`cmake --install` in kek's tree), pass `-DCMAKE_PREFIX_PATH=<prefix>` instead.
SDL3 is taken from the system or fetched.

W/A/S/D move, arrows look, Space/Shift go up and down.

[AGENTS.md](AGENTS.md) explains the headless runner, the layout and the
engine; it is written for coding agents and works as well for people.

For the browser, with `emcc` on PATH:

```sh
emcmake cmake -B build-web -DKEK_DIR=/path/to/kek -DCMAKE_BUILD_TYPE=Release
cmake --build build-web
python3 -m http.server -d build-web/Release
```
