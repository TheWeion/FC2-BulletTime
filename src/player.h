// The player's own time. Bullet time slows everyone, but the player less than the rest: they move, aim,
// fire and reload faster than the enemies do.
#pragma once

#include <cstdint>

namespace BulletTime::Player {

// Hooks how entities are updated. False, and logged, when that is not found, and the player is slowed as
// much as everyone.
bool Install();

// The local player's entity, or null. The game thread only.
const uint8_t* Entity();

// How many times faster than the game's own time the player goes; 1 is the same. The game thread only.
void SetRate(float rate);
float Rate();

// Whether what is being updated is the player or something they carry. The game thread only, as is the next.
bool Updating();

// While an entity is updated, the seconds it is given past the world's: nought for all but the player and
// what they carry.
float ExtraSeconds();

}
