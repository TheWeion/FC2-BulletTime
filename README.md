# FC2 Bullet Time

An [FCSE](https://github.com/jbebe/farcry-sdk/tree/main/tools/FCSE) plugin for Far Cry 2 v1.03: a key slows the game down, and rounds fly instead of hitting at once. For single player.

## What it does

- **Slow motion** (`clock.cpp`). The game's clock has a scale nothing else uses; people, physics, animation and effects all follow it. The mouse still turns at full speed. Physics takes smaller steps, so it does not stutter.
- **Rounds that fly** (`rounds.cpp`). The game's bullets hit the moment they are fired. In bullet time a shot makes its sound, flash and tracer at once, but hits only when the round arrives. Its path is looked at again every frame, so a target can step out of the way, and so can you: soldiers' rounds fly too. Within 3 m a shot still hits at once.
- **Picture** (`screen.cpp`, `shaders/slow.hlsl`). Colder and drained of colour, the edges blurred, split and darkened, with a pulse as it starts. A thin bar at the bottom shows what is left.
- **Sound** (`sound.cpp`). Every voice in the game drops in pitch, and a whoosh, made by the plugin, plays in and out.

A full charge lasts 6 real seconds and refills in twice that.

## Settings

Under `[Bullet Time]` in `bin\fcse.ini` and on FCSE's Mod Configuration Menu:

| Setting | Default |
|---|---|
| `Key` | Caps Lock |
| `Game speed (%)` | 30 |
| `Duration (s)` | 6 |
| `Bullet speed (m/s)`, in game time | 150 |
| `Screen effects`, the bar included | on |
| `Sound effects` | on |

## Building

```
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-i686.cmake
ninja -C build
```

From Windows, configure with an x86 MSVC toolchain (`cmake -B build -A Win32`). Copy `build/BulletTime.dll` to `<game>\bin\plugins\` and start the game with `FCSE.exe` (plugin API 10, FCSE 1.5.0 or later).

- `tests/run.sh` runs the logic tests, then the whole plugin on the real `Dunia.dll` (Steam) under wine with the engine's functions faked.
- `tools/compile_shaders.sh` rebuilds `slow_ps.h` after a change to the shader.

The engine's addresses come from the farcry-sdk's reverse engineering.
