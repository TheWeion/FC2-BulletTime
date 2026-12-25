// The player's animations at the player's own speed, their gun's included. The game works out where every
// clip is from one clock, the world's, whatever seconds an entity is updated by.
#pragma once

namespace BulletTime::Animation {

// Hooks how animations are updated and started. False, and logged, when that is not found, and the player's
// are as slow as everyone's.
bool Install();

// As the player's update begins and ends: in between, whatever asks the animations' clock is told the player's,
// not only the components' own code. Asked for by gameplay code, a clip would else be timed by the world's.
void SetPlayers(bool updating);

}
