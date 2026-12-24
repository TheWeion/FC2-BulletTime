// What bullet time looks like, drawn over the finished picture and under the interface: colour drained
// toward a cold blue, the edges blurred outward, split and darkened, a pulse as it starts, and the meter.
#pragma once

namespace BulletTime::Screen {

// False, and logged, when the end of the game's frame cannot be hooked and nothing is drawn.
bool Install();

// How far into bullet time the picture is, nought to one; the pulse, the same; and the charge the meter
// shows, or below nought for no meter. Any thread.
void Set(float amount, float pulse, float charge);

}
