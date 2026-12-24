// The game's own HUD, only read.
#pragma once

namespace BulletTime::Hud {

// Whether the health bar is up. The game hides it on its own countdown, and mods that hide the HUD hold
// that countdown at nought, so this follows them without knowing them. The game thread only.
bool Shown();

}
