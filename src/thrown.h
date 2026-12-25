// Grenades and molotovs in the air, which the player's rounds can set off.
#pragma once

#include "flight.h"

namespace BulletTime::Thrown {

// False, and logged, when something it needs is not found, and rounds pass them by as in the game.
bool Install();

// Once a frame, before the rounds fly: where each is now. The game thread only, as are the others.
void Move(float seconds);

// Sets off the first one in the air that a round going from `from` to `to` this frame meets, if any.
bool SetOff(const float (&from)[3], const float (&to)[3]);

// Forgets them all, as the world they are in unloads.
void Clear();

}
