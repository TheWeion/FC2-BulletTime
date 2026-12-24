// What bullet time looks like, drawn over the finished picture and under the interface: colour drained
// toward a cold blue, the edges blurred outward, split and darkened, a pulse as it starts, the ripples
// rounds leave in the air, and the gauge.
#pragma once

#include "wake.h"

#include <vector>

namespace BulletTime::Screen {

// False, and logged, when the end of the game's frame cannot be hooked and nothing is drawn.
bool Install();

// How far into bullet time the picture is, nought to one, and the pulse, the same. Any thread.
void Set(float amount, float pulse);

// The charge the gauge shows and how opaque it is. Any thread.
void SetGauge(float charge, float opacity);

// The wakes to draw from now on. Any thread.
void SetWakes(const std::vector<Wake>& wakes);

// Where the last frame was seen from; false until one has been. Any thread.
bool Eye(float (&eye)[3]);

}
