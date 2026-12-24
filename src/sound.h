// What bullet time sounds like: every voice of the game's played lower and slower, a whoosh in and out,
// and a heartbeat between.
#pragma once

namespace BulletTime::Sound {

// Hooks the game's voices. False, and logged, when they cannot be hooked and keep their pitch.
bool Install();

// The pitch of the world's voices, and of the player's own, against theirs; 1 is the game's. A voice's length
// goes with its pitch, so the player's has to be their speed for a reload to sound as long as it looks. Any thread.
void SetPitch(float world, float player);

// The sound of time slowing down, or coming back.
void PlayWhoosh(bool in);

// One heartbeat, over whatever else plays. The game thread only.
void PlayBeat();

}
