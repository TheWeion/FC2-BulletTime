# FC2 Bullet Time

![Far Cry 2 Bullet Time](media/header.png)

An [FCSE](https://github.com/jbebe/farcry-sdk/tree/main/tools/FCSE) plugin for Far Cry 2 v1.03: a key slows the game down, and rounds fly instead of hitting at once. For single player.

## What it does

- **Slow motion** (`clock.cpp`). The game's clock has a scale nothing else uses; people, physics, animation and effects all follow it. The mouse still turns at full speed. Physics takes smaller steps, so it does not stutter.
- **A faster player** (`player.cpp`). As in Max Payne and Stranglehold the player is slowed less than the rest: they walk, aim, fire and reload at their own speed, and their rounds fly faster than the enemies' by as much. Falling keeps the world's time, and so does a car the player drives, though not the player in it.
- **Their animations with them** (`animation.cpp`). The game times every clip off one clock, so the player's arms and gun have clocks of their own, which run ahead in bullet time and never fall back. What an animation puts in their hands, as a syringe, goes by theirs.
- **Rounds that fly** (`rounds.cpp`). The game's bullets hit the moment they are fired. In bullet time a shot makes its sound, flash and tracer at once, but hits only when the round arrives. Its path is looked at again every frame, so a target can step out of the way, and so can you: soldiers' rounds fly too. Within 3 m a shot still hits at once.
- **Grenades and molotovs shot out of the air** (`thrown.cpp`). In bullet time, a round of the player's that passes within 30 cm of one in flight sets it off, whoever threw it.
- **Picture** (`screen.cpp`, `shaders/slow.hlsl`). Colder and drained of colour, the edges blurred, split and darkened, with a pulse as it starts.
- **Ripples** (`wake.h`, `shaders/ripple.hlsl`). A flying round leaves rings in the air, from the gun's own muzzle on, that bend the picture behind them, widen and fade. They are drawn in the world, so the gun and whatever else is nearer covers them.
- **Gauge** (`shaders/gauge.hlsl`, `smear.hlsl`). A watch and a five-block bar, drawn like the game's life bar and red when low. It is always up in bullet time and until it has refilled. Once full, it comes and goes with the game's health bar (`hud.cpp`), so it hides with any mod that hides the HUD through the game's own countdown.
- **Sound** (`sound.cpp`). Every voice in the game drops in pitch, the player's own by their speed, so a reload sounds as long as it looks, and a whoosh, made by the plugin, plays in and out, with a heartbeat in between.

A full charge lasts 15 real seconds and refills in twice that.

## Settings

Under `[Bullet Time]` in `bin\fcse.ini` and on FCSE's Mod Configuration Menu:

| Setting | Default |
|---|---|
| `Key` | Caps Lock |
| `Game speed (%)` | 30 |
| `Player speed (%)`, never below the game's | 60 |
| `Duration (s)` | 15 |
| `Bullet speed (m/s)`, in game time, of the enemies' rounds | 150 |
| `Screen effects`, the ripples included but not the gauge | on |
| `Sound effects` | on |
| `Debug: infinite bullet time` | off |

## Installing

Install [FCSE](https://github.com/jbebe/farcry-sdk/tree/main/tools/FCSE) 1.5.0 or later, unpack the release's zip into the game's folder, so that `BulletTime.dll` lands in `bin\plugins\`, and start the game with `FCSE.exe`.

The game must run in DirectX 9: in DirectX 10 the gauge, the tint and the ripples are not drawn, and only the slow motion and sound work. To check, look for `Platform="d3d9"` in `Documents\My Games\Far Cry 2\GamerProfile.xml`, and leave `-3dplatform d3d10` out of the launch options.

## Building

```
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-i686.cmake
ninja -C build
```

From Windows, configure with an x86 MSVC toolchain (`cmake -B build -A Win32`). Copy `build/BulletTime.dll` to `<game>\bin\plugins\` and start the game with `FCSE.exe` (plugin API 10, FCSE 1.5.0 or later).

- `tests/run.sh` runs the logic tests, then the whole plugin on the real `Dunia.dll` (Steam) under wine with the engine's functions faked. Set `FC2_DUNIA` to that file's path, or the second part is skipped.
- `tools/compile_shaders.sh` rebuilds the `*_ps.h` files after a change to a shader.

## Releases

Every push to `main` runs `.github/workflows/release.yml`, which versions from the [Conventional Commits](https://www.conventionalcommits.org) since the last tag: `fix:` is a patch, `feat:` a minor and `!` a major release. `scripts/dist.sh <version>` makes the same zip here.

## Credits

Contains code from Far Cry 2 Modding by Bálint Juhász — https://github.com/jbebe/farcry-sdk

That is `external/fcse/fcse_api.h`, which stays under its own licence and out of the release zip. The engine's addresses come from the same project's reverse engineering.
