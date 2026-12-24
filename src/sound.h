// What bullet time sounds like: every voice of the game's played lower and slower, and a whoosh in and out.
#pragma once

namespace BulletTime::Sound {

// Hooks the game's voices. False, and logged, when they cannot be hooked and keep their pitch.
bool Install();

// The pitch of every voice against its own; 1 is the game's. Any thread.
void SetPitch(float pitch);

// The sound of time slowing down, or coming back.
void PlayWhoosh(bool in);

}
