// Rounds that fly. The game casts a shot's ray and hits with it at once; in bullet time the shot leaves
// the gun with its sound, flash and tracer, and hits only once the round gets there.
#pragma once

namespace BulletTime::Rounds {

// False, and logged, when something it needs is not found, and rounds hit at once as in the game.
bool Install();

// Whether rounds fired from now on fly; those in the air fly on. The game thread only.
void SetFlying(bool flying);

// Metres a round flies in a second of game time.
void SetSpeed(float metres);

// Forgets every round in the air, as the world they fly in unloads.
void Clear();

}
