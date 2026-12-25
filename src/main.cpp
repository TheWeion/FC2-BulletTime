// FC2 Bullet Time - slow motion on a key, with rounds that fly. See README.md.
#include "animation.h"
#include "clock.h"
#include "engine.h"
#include "hud.h"
#include "meter.h"
#include "player.h"
#include "rounds.h"
#include "screen.h"
#include "sound.h"
#include "thrown.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iterator>

namespace {
    using namespace BulletTime;

    const char* const kKeyNames[] = {"Caps Lock", "Middle mouse", "Mouse 4", "Mouse 5", "Left Alt",
                                     "X",         "Z",            "V",       "B",       "T"};
    constexpr int kKeys[] = {VK_CAPITAL, VK_MBUTTON, VK_XBUTTON1, VK_XBUTTON2, VK_LMENU, 'X', 'Z', 'V', 'B', 'T'};
    static_assert(std::size(kKeyNames) == std::size(kKeys));

    // Choices, as the menu shows no number beside a slider. Bare numbers, as a slider saves them, so that what
    // was set with one still counts.
    const char* const kGameSpeeds[] = {"10", "15", "20", "25", "30", "35", "40", "45", "50", "55", "60", "65", "70", "75"};
    const char* const kPlayerSpeeds[] = {"10", "15", "20", "25", "30", "35", "40", "45", "50", "55",
                                         "60", "65", "70", "75", "80", "85", "90", "95", "100"};
    const char* const kDurations[] = {"3", "5", "8", "10", "12", "15", "20", "25", "30"};
    const char* const kRoundSpeeds[] = {"50",  "75",  "100", "125", "150", "175", "200", "225",
                                        "250", "275", "300", "325", "350", "375", "400"};

    int g_key = kKeys[0];
    float g_slowest = 0.3f;
    float g_playerSpeed = 0.6f;
    float g_duration = 15.0f;
    bool g_screen = true;
    bool g_sound = true;
    bool g_endless = false;

    // Real seconds to ease in and out, and for the pulse to fade.
    constexpr float kEase = 0.25f;
    constexpr float kPulse = 0.4f;
    // The world's voices go no lower than this, about as low as the game itself pitches one, unless the
    // player's do.
    constexpr float kLowest = 0.6f;

    Meter g_meter;
    Heart g_heart;
    float g_amount = 0.0f;
    float g_pulse = 0.0f;
    float g_gauge = 0.0f;
    bool g_down = false;
    bool g_playerRate = false;

    // CXGame, once a frame and as the world unloads.
    using GameFn = void(__fastcall*)(void* game, void* unused);
    FCSE::Relocation<GameFn> g_update{FCSE::Uplay(0x0065AEA0)};
    FCSE::Relocation<GameFn> g_unloadWorld{FCSE::Uplay(0x00658AF0)};
    GameFn g_originalUpdate = nullptr;
    GameFn g_originalUnloadWorld = nullptr;

    // Whether the key went down since last asked, with the game in front.
    bool Pressed() {
        DWORD process = 0;
        GetWindowThreadProcessId(GetForegroundWindow(), &process);
        const bool down = process == GetCurrentProcessId() && (GetAsyncKeyState(g_key) & 0x8000) != 0;
        const bool pressed = down && !g_down;
        g_down = down;
        return pressed;
    }

    // Puts the game at `amount` of bullet time; `shown` is nought where a menu covers it.
    void Apply(float amount, float shown) {
        const float speed = std::lerp(1.0f, g_slowest, amount);
        // The menus go by the clock's scale even while the game is paused.
        Clock::SetSpeed(Clock::Paused() ? 1.0f : speed);
        // Never slower than the rest.
        const float slowestPlayer = g_playerRate ? (std::max)(g_playerSpeed, g_slowest) : g_slowest;
        Player::SetRate(std::lerp(1.0f, slowestPlayer, amount) / speed);
        // In third person the player's gun has a place like any other, so the world's voices follow the
        // player's speed too, up to where they would no longer sound slowed.
        const float lowest = (std::min)(slowestPlayer, (std::max)(std::sqrt(g_slowest), kLowest));
        const float heard = g_sound ? shown : 0.0f;
        Sound::SetPitch(std::lerp(1.0f, lowest, heard), std::lerp(1.0f, slowestPlayer, heard));
        Screen::Set(g_screen ? shown : 0.0f, g_pulse);
        Screen::SetGauge(g_meter.charge, g_gauge);
    }

    void Stop() {
        g_meter.active = false;
        g_heart = {};
        g_amount = 0.0f;
        g_pulse = 0.0f;
        g_gauge = 0.0f;
        Rounds::SetFlying(false);
        Apply(0.0f, 0.0f);
    }

    void Tick(float seconds) {
        const bool pressed = Pressed();
        if (Player::Entity() == nullptr) {
            Stop();
            return;
        }
        if (Clock::Paused()) {
            g_gauge = 0.0f;
            Apply(g_amount, 0.0f);
            return;
        }
        const bool was = g_meter.active;
        g_meter.Tick(seconds, pressed, g_duration, g_endless);
        if (g_meter.active != was) {
            Rounds::SetFlying(g_meter.active);
            g_pulse = g_meter.active ? 1.0f : 0.0f;
            if (g_sound) {
                Sound::PlayWhoosh(g_meter.active);
            }
        }
        if (g_heart.Tick(seconds, g_meter.active) && g_sound) {
            Sound::PlayBeat();
        }
        const float step = seconds / kEase;
        g_amount = std::clamp(g_amount + (g_meter.active ? step : -step), 0.0f, 1.0f);
        g_pulse = (std::max)(g_pulse - seconds / kPulse, 0.0f);
        // Always up in bullet time and until refilled; full, it comes and goes with the game's HUD.
        const bool gauge = g_meter.active || g_meter.charge < 1.0f || Hud::Shown();
        g_gauge = std::clamp(g_gauge + (gauge ? step : -step), 0.0f, 1.0f);
        Apply(g_amount, g_amount);
    }

    void __fastcall UpdateDetour(void* game, void* unused) {
        g_originalUpdate(game, unused);
        using Time = std::chrono::steady_clock;
        static Time::time_point last = Time::now();
        const Time::time_point now = Time::now();
        const float seconds = std::chrono::duration<float>(now - last).count();
        last = now;
        // A hitch or a load does not use the charge up.
        Tick((std::min)(seconds, 0.1f));
    }

    void __fastcall UnloadWorldDetour(void* game, void* unused) {
        Rounds::Clear();
        Stop();
        g_meter = {};
        g_originalUnloadWorld(game, unused);
    }

    void OnKey(const FCSE_SettingValue* value, void*) { g_key = kKeys[value->asChoice]; }
    float Number(const char* label) { return static_cast<float>(std::atoi(label)); }
    void OnSlowest(const FCSE_SettingValue* value, void*) { g_slowest = Number(kGameSpeeds[value->asChoice]) / 100.0f; }
    void OnPlayerSpeed(const FCSE_SettingValue* value, void*) { g_playerSpeed = Number(kPlayerSpeeds[value->asChoice]) / 100.0f; }
    void OnDuration(const FCSE_SettingValue* value, void*) { g_duration = Number(kDurations[value->asChoice]); }
    void OnRoundSpeed(const FCSE_SettingValue* value, void*) { Rounds::SetSpeed(Number(kRoundSpeeds[value->asChoice])); }
    void OnScreen(const FCSE_SettingValue* value, void*) { g_screen = value->asCheckbox; }
    void OnSound(const FCSE_SettingValue* value, void*) { g_sound = value->asCheckbox; }
    void OnEndless(const FCSE_SettingValue* value, void*) { g_endless = value->asCheckbox; }
}

extern "C" __declspec(dllexport) bool FCSE_Load(const FCSE_PluginAPI* api) {
    if (api == nullptr || api->apiVersion != FCSE_API_VERSION) {
        if (api != nullptr) {
            api->Log("FC2 Bullet Time was built against a different FCSE plugin API, not loading");
        }
        return false;
    }
    if (!FCSE::Bind(api) || !g_update || !g_unloadWorld) {
        api->Log("FC2 Bullet Time does not know this build of the game, not loading");
        return false;
    }
    if (!Clock::Install()) {
        return false;
    }
    // A hook is live from here, so the plugin has to stay loaded whatever happens next.
    g_playerRate = Player::Install();
    if (g_playerRate) {
        Animation::Install();
    }
    if (Rounds::Install()) {
        Thrown::Install();
    }
    Sound::Install();
    Screen::Install();

    const FCSE_Setting settings[] = {
        {"Key", FCSE_CHOICE(0), &OnKey, nullptr, kKeyNames, std::size(kKeyNames), 0, 0, nullptr, 0, 0},
        {"Game speed (%)", FCSE_CHOICE(4), &OnSlowest, nullptr, kGameSpeeds, std::size(kGameSpeeds), 0, 0, nullptr, 0, 0},
        {"Player speed (%)", FCSE_CHOICE(10), &OnPlayerSpeed, nullptr, kPlayerSpeeds, std::size(kPlayerSpeeds), 0, 0, nullptr, 0, 0},
        {"Duration (s)", FCSE_CHOICE(5), &OnDuration, nullptr, kDurations, std::size(kDurations), 0, 0, nullptr, 0, 0},
        {"Bullet speed (m/s)", FCSE_CHOICE(4), &OnRoundSpeed, nullptr, kRoundSpeeds, std::size(kRoundSpeeds), 0, 0, nullptr, 0, 0},
        {"Screen effects", FCSE_CHECKBOX(true), &OnScreen, nullptr, nullptr, 0, 0, 0, nullptr, 0, 0},
        {"Sound effects", FCSE_CHECKBOX(true), &OnSound, nullptr, nullptr, 0, 0, 0, nullptr, 0, 0},
        {"Debug: infinite bullet time", FCSE_CHECKBOX(false), &OnEndless, nullptr, nullptr, 0, 0, 0, nullptr, 0, 0},
    };
    api->RegisterSettings("Bullet Time", settings, std::size(settings));

    // Last, so nothing starts before the rest is in.
    if (!Hook(g_unloadWorld, &UnloadWorldDetour, &g_originalUnloadWorld) ||
        !Hook(g_update, &UpdateDetour, &g_originalUpdate)) {
        api->Log("the game's frame cannot be hooked, so there is no bullet time");
        return true;
    }
    api->Log("FC2 Bullet Time loaded");
    return true;
}
