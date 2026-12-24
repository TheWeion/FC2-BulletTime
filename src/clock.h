// The game's clock: its speed, and what has to keep up with it or stay out of it.
#pragma once

namespace BulletTime::Clock {

// Hooks the player's look, so the mouse turns as fast in slow motion. False when the clock is not found,
// and nothing can be slowed.
bool Install();

// The game's speed against real time; 1 is the game's own. The game thread only.
void SetSpeed(float speed);

// Whether the game is paused, or has no clock yet.
bool Paused();

}
