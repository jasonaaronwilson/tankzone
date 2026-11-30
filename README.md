# TANKZONE

A Battlezone-style green-vector-on-black 3D wireframe tank game in C and SDL2.

## Play Live

**[Play TANKZONE in your browser](https://jasonaaronwilson.github.io/tankzone/)**

## Features
- Procedurally generated battlefields with rolling terrain, lakes, fences, destructible houses (4 styles), trees, and fractal shrubs
- Goal-oriented missions: reach the Extraction Beacon on the opposite side while fighting offensive interceptors and defensive guards
- ±12° barrel auto-targeting lock-on
- Full `SDL_GameController` support + keyboard fallback

## Controls
- **Game Controller**: Left Stick / D-Pad to drive & turn, `RT` / `A` / `X` / `RB` to fire, `Start` to pause, `Y` / `Back` for a new board
- **Keyboard**: `W`/`S` or `Up`/`Down` to drive, `A`/`D` or `Left`/`Right` to turn, `Space` / `Z` to fire, `Enter` / `P` to pause, `N` for a new board, `Esc` / `Q` to quit

## Build
```bash
make        # Desktop binary (./tankzone)
make web    # Emscripten WebAssembly build (docs/)
```
