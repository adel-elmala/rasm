# The fox game

A small game on RASM, to play, to read and to start from. A fox wakes in walled ruins before dawn. Each lantern it lights lets the sun rise a little, and all five open the gate to the morning. Shades walk the ruins and chase the fox when they see it. The light of a lantern dissolves them.

```sh
cmake --build --preset macOS-release --target rasm_fox_game      # or x64-release, linux-release
./build/macOS-release/apps/fox_game/rasm_fox_game
```

| Key | What it does |
|---|---|
| W A S D | Run, where the camera looks. Hold Shift to walk |
| Space | Jump |
| Mouse | Turn the camera. Tab lets go of the mouse and takes it again |
| R | Start over |
| M | Sound off and on |
| Escape | Quit |

`--demo` lets the game play itself, and `--skip <seconds>` starts later in the demo. `--plain` turns off ambient occlusion, environment shadows, soft shadows, fog, bloom and TAA. `--wav <file>` writes the sound to a file instead of playing it. The game also takes the run flags of every example (`examples/exampleArgs.h`), such as `--backend vulkan` or `--headless --frames 60 --out frame.png`.

## How it is made

It uses only RASM's public API. Each part has one job:

| File | Its job |
|---|---|
| `level.cpp` | The place: walls, steps, lanterns, and the rays that find a wall |
| `game.cpp`, `shades.cpp` | The rules and the enemies. They know nothing of the engine, so `tests/foxGameTests.cpp` plays the game on the CPU |
| `followCamera.cpp` | The camera behind the fox, which stays out of the walls |
| `scenery.cpp` | What the place looks like: stone, grass and hills made in code |
| `effects.cpp` | Smoke, sparks, dust and paw prints |
| `synth.cpp`, `gameSounds.cpp` | The sounds, computed in code, and their playing through [miniaudio](https://miniaud.io), which only the game uses |
| `main.cpp` | Joins them |

Three guides explain the ideas: [a character and its camera](../../docs/guides/character-movement.html), [enemies](../../docs/guides/enemy-behavior.html) and [sound](../../docs/guides/game-sound.html).

`-DRASM_BUILD_GAME=OFF` leaves the game out of a build. The fox is Khronos' [Fox](../../assets/models/gltf/Fox/README.md) sample model.
