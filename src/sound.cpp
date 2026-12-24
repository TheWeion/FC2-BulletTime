#include "sound.h"

#include "engine.h"

#include <windows.h>

#include <mmsystem.h>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <numbers>
#include <random>
#include <vector>

namespace {
    using BulletTime::Field;

    // DARE works out a playing voice's pitch, volume and place, positioned or not, into `out`, whose first
    // word is the pitch in 16.16 fixed point.
    using UpdateVoiceFn = void(__cdecl*)(void* voice, int32_t* out, int32_t kind);
    FCSE::Relocation<UpdateVoiceFn> g_updateVoice{FCSE::Uplay(0x00A66AA0)};
    UpdateVoiceFn g_originalUpdateVoice = nullptr;

    // Its flags; the first is set for one with no place in the world, as the player's own gun has.
    constexpr ptrdiff_t kVoiceFlags = 0x38;
    constexpr uint8_t kUnplaced = 0x01;

    std::atomic<float> g_worldPitch{1.0f};
    std::atomic<float> g_playerPitch{1.0f};

    void __cdecl UpdateVoiceDetour(void* voice, int32_t* out, int32_t kind) {
        g_originalUpdateVoice(voice, out, kind);
        const float pitch = (Field<uint8_t>(voice, kVoiceFlags) & kUnplaced) != 0 ? g_playerPitch : g_worldPitch;
        if (pitch != 1.0f) {
            out[0] = static_cast<int32_t>(static_cast<float>(out[0]) * pitch);
        }
    }

    constexpr uint32_t kRate = 22050;
    constexpr float kSeconds = 0.8f;

    // A WAV file of noise and a low tone, both sweeping down as time slows and up as it comes back.
    std::vector<uint8_t> MakeWhoosh(bool in) {
        constexpr uint32_t kSamples = static_cast<uint32_t>(kRate * kSeconds);
        constexpr uint32_t kHeader = 44;
        std::vector<uint8_t> file(kHeader + kSamples * 2);
        const auto put = [&](size_t at, uint32_t value) { std::memcpy(&file[at], &value, 4); };
        std::memcpy(&file[0], "RIFF", 4);
        put(4, kHeader - 8 + kSamples * 2);
        std::memcpy(&file[8], "WAVEfmt ", 8);
        put(16, 16);
        put(20, 1 | 1 << 16); // PCM, mono
        put(24, kRate);
        put(28, kRate * 2);
        put(32, 2 | 16 << 16); // 2 bytes a sample, 16 bits
        std::memcpy(&file[36], "data", 4);
        put(40, kSamples * 2);

        std::minstd_rand random{1};
        std::uniform_real_distribution<float> noise(-1.0f, 1.0f);
        float low = 0.0f;
        float phase = 0.0f;
        for (uint32_t i = 0; i < kSamples; i++) {
            const float t = static_cast<float>(i) / kSamples;
            const float sweep = in ? 1.0f - t : t;
            low += (noise(random) - low) * (0.02f + 0.3f * sweep * sweep);
            phase += 2.0f * std::numbers::pi_v<float> * (38.0f + 110.0f * sweep) / kRate;
            // Quick in and slow out.
            const float loud = std::sin(std::numbers::pi_v<float> * std::sqrt(t));
            const float sample = (0.6f * low + 0.35f * std::sin(phase)) * loud * 0.5f;
            const int16_t value = static_cast<int16_t>(sample * 32767.0f);
            std::memcpy(&file[kHeader + i * 2], &value, 2);
        }
        return file;
    }

    // Two thumps, the second softer, each a tone falling fast into the bass.
    std::vector<int16_t> MakeBeat() {
        constexpr float kLength = 0.6f;
        std::vector<int16_t> samples(static_cast<size_t>(kRate * kLength));
        const struct {
            float at, loud, pitch;
        } thumps[] = {{0.0f, 1.0f, 52.0f}, {0.27f, 0.7f, 60.0f}};
        for (size_t i = 0; i < samples.size(); i++) {
            float sum = 0.0f;
            for (const auto& [at, loud, pitch] : thumps) {
                const float t = static_cast<float>(i) / kRate - at;
                if (t < 0.0f) {
                    continue;
                }
                const float turns = pitch * t + 1.4f * (1.0f - std::exp(-t * 40.0f));
                sum += loud * (1.0f - std::exp(-t * 300.0f)) * std::exp(-t * 16.0f) *
                       std::sin(2.0f * std::numbers::pi_v<float> * turns);
            }
            // Pushed into overtones, which small speakers play where they cannot play the tone.
            samples[i] = static_cast<int16_t>(0.6f * std::tanh(2.2f * sum) * 32767.0f);
        }
        return samples;
    }

    // The beat's own way out: PlaySound plays one sound at a time, and the whoosh has it.
    HWAVEOUT g_out = nullptr;
}

bool BulletTime::Sound::Install() {
    // Here, as opening it can take long enough to be seen in play.
    const WAVEFORMATEX format = {WAVE_FORMAT_PCM, 1, kRate, kRate * 2, 2, 16, 0};
    if (waveOutOpen(&g_out, WAVE_MAPPER, &format, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR) {
        g_out = nullptr;
        FCSE::Logf("sound: there is no output for the heartbeat, so it is not heard");
    }
    if (!Hook(g_updateVoice, &UpdateVoiceDetour, &g_originalUpdateVoice)) {
        FCSE::Logf("sound: the game's voices cannot be hooked, so they keep their pitch in bullet time");
        return false;
    }
    return true;
}

void BulletTime::Sound::SetPitch(float world, float player) {
    g_worldPitch = world;
    g_playerPitch = player;
}

void BulletTime::Sound::PlayWhoosh(bool in) {
    // Played from memory while the game goes on, so they are never freed.
    static const std::vector<uint8_t> slowing = MakeWhoosh(true);
    static const std::vector<uint8_t> returning = MakeWhoosh(false);
    PlaySoundA(reinterpret_cast<const char*>((in ? slowing : returning).data()), nullptr,
               SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
}

void BulletTime::Sound::PlayBeat() {
    static std::vector<int16_t> samples = MakeBeat();
    static WAVEHDR beat = {reinterpret_cast<char*>(samples.data()), static_cast<DWORD>(samples.size() * 2), 0, 0, 0, 0, nullptr, 0};
    if (g_out == nullptr || (beat.dwFlags & WHDR_INQUEUE) != 0) {
        return;
    }
    if ((beat.dwFlags & WHDR_PREPARED) != 0 || waveOutPrepareHeader(g_out, &beat, sizeof(beat)) == MMSYSERR_NOERROR) {
        waveOutWrite(g_out, &beat, sizeof(beat));
    }
}
