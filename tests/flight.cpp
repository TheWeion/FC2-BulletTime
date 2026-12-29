// The logic that needs no game: what a round meets, and the meter. tests/run.sh
#include "flight.h"
#include "meter.h"
#include "shaders/gauge_ps.h"
#include "shaders/ripple_ps.h"
#include "shaders/slow_ps.h"
#include "shaders/smear_ps.h"
#include "wake.h"

#undef NDEBUG
#include <cassert>
#include <cstdio>

using namespace BulletTime;

static Hit At(float x) { return {{x, 0.0f, 0.0f}, {}}; }
static bool Near(float a, float b) { return std::fabs(a - b) < 1e-3f; }

// Pixel shader 2.0's rules, which Windows holds a shader to and wine does not: 64 arithmetic instructions, and
// a register's parts read in a few orders only, or in none but their own by a texture read. 2.a is let off both.
template <size_t N>
bool WindowsTakes(const uint32_t (&code)[N]) {
    const bool extended = code[0] == 0xFFFF0201;
    if (!extended && code[0] != 0xFFFF0200) {
        return false;
    }
    int arithmetic = 0;
    for (size_t i = 1; i < N;) {
        const uint32_t op = code[i] & 0xFFFF;
        if (op == 0xFFFF) {
            return i + 1 == N && arithmetic <= (extended ? 512 : 64);
        }
        const size_t length = op == 0xFFFE ? code[i] >> 16 & 0x7FFF : code[i] >> 24 & 0xF;
        constexpr uint32_t kComment = 0xFFFE, kDeclare = 31, kDefine = 81, kTexture = 66;
        if (op != kComment && op != kDeclare && op != kDefine) {
            // Those that take more than one: lrp, pow, crs, nrm, sincos and dp2add.
            arithmetic += op == kTexture ? 0 : op == 37 ? 8 : op == 32 || op == 36 ? 3 : op == 18 || op == 33 || op == 90 ? 2 : 1;
            for (size_t source = i + 2; source <= i + length; source++) {
                const uint32_t order = code[source] >> 16 & 0xFF;
                const bool plain = order == 0xE4;
                const bool allowed = order == 0x00 || order == 0x55 || order == 0xAA || order == 0xFF ||
                                     order == 0xC9 || order == 0xD2 || order == 0x1B;
                if (!extended && !plain && (op == kTexture || !allowed)) {
                    return false;
                }
            }
        }
        i += length + 1;
    }
    return false;
}

int main() {
    assert(WindowsTakes(kSlowPixelShader) && WindowsTakes(kRipplePixelShader));
    assert(WindowsTakes(kSmearPixelShader) && WindowsTakes(kGaugePixelShader));

    const Path path{{10.0f, 0.0f, 0.0f}, {200.0f, 0.0f, 0.0f}};

    // Nothing on the path: the first is its end.
    Ahead ahead = HitsAhead(path, nullptr, 0, 0.0f);
    assert(ahead.count == 0 && Near(ahead.first, 200.0f));

    // Out of order, one of them behind the round.
    const Hit mixed[] = {At(60.0f), At(12.0f), At(40.0f)};
    ahead = HitsAhead(path, mixed, 3, 20.0f);
    assert(ahead.count == 2 && Near(ahead.first, 30.0f));
    assert(Near(ahead.hits[0].point[0], 40.0f) && Near(ahead.hits[1].point[0], 60.0f));

    // More than fit: the nearest stay, whichever order they come in.
    Hit many[8];
    for (int i = 0; i < 8; i++) {
        many[i] = At(100.0f - 10.0f * i);
    }
    ahead = HitsAhead(path, many, 8, 0.0f);
    assert(ahead.count == kMostHits);
    for (uint32_t i = 0; i < kMostHits; i++) {
        assert(Near(ahead.hits[i].point[0], 30.0f + 10.0f * i));
    }
    std::reverse(many, many + 8);
    ahead = HitsAhead(path, many, 8, 0.0f);
    assert(ahead.count == kMostHits && Near(ahead.hits[4].point[0], 70.0f));

    // Facing +Y, right is +X.
    float point[3];
    Path{{0.0f, 0.0f, 1.0f}, {0.0f, 50.0f, 0.0f}}.Beside({0.8f, 0.12f, 0.1f}, point);
    assert(Near(point[0], 0.12f) && Near(point[1], 0.8f) && Near(point[2], 0.9f));

    // A wake's rings stay put as it moves on, widen, and are gone once it is done.
    BulletTime::Wake wake = {{{0.0f, 0.0f, 0.0f}, {0.0f, 30.0f, 0.0f}}, 150.0f};
    const float eye[3] = {5.0f, 10.0f, 0.0f};
    std::vector<BulletTime::Ring> rings;
    wake.flown = 12.1f;
    AddRings(wake, eye, rings);
    assert(rings.size() == 16 && Near(rings[1].centre[1], 0.8f) && rings[9].radius > rings[14].radius && rings[0].radius < 0.08f);
    for (const BulletTime::Ring& ring : rings) {
        const auto& [a, b] = ring.axes;
        assert(Near(std::hypot(a[0], a[1], a[2]), 1.0f) && Near(std::hypot(b[0], b[1], b[2]), 1.0f));
        assert(Near(a[0] * b[0] + a[1] * b[1] + a[2] * b[2], 0.0f));
    }
    wake.flown = 56.9f;
    assert(!wake.Done());
    wake.flown = 57.1f;
    rings.clear();
    AddRings(wake, eye, rings);
    assert(wake.Done() && rings.empty());

    // Looking along +Y: right of the middle and above it.
    const BulletTime::View view = {{}, {0, 1, 0}, {1, 0, 0}, {0, 0, 1}, 1.0f, 2.0f, {}};
    float uv[2], depth;
    assert(view.Project({1.0f, 10.0f, 1.0f}, uv, depth) && Near(uv[0], 0.55f) && Near(uv[1], 0.4f));
    assert(!view.Project({0.0f, -1.0f, 0.0f}, uv, depth));

    // They cross at the middle; pass a metre apart; and one that stays put is met at the end.
    assert(Near(BulletTime::Nearest({0, 0, 0}, {10, 0, 0}, {5, -5, 0}, {5, 5, 0}), 0.0f));
    assert(Near(BulletTime::Nearest({0, 0, 0}, {10, 0, 0}, {5, -5, 1}, {5, 5, 1}), 1.0f));
    assert(Near(BulletTime::Nearest({0, 0, 0}, {10, 0, 0}, {13, 4, 0}, {13, 4, 0}), 5.0f));

    // Endless, it stays full and on.
    BulletTime::Meter endless;
    endless.Tick(0.0f, true, 6.0f, true);
    endless.Tick(100.0f, false, 6.0f, true);
    assert(endless.active && endless.charge == 1.0f);

    // A 6 s charge runs out after 6 s, refuses at empty, and refills in 12.
    Meter meter;
    meter.Tick(0.0f, true, 6.0f);
    assert(meter.active);
    int ticks = 0;
    for (; meter.active; ticks++) {
        meter.Tick(0.01f, false, 6.0f);
    }
    assert(ticks > 595 && ticks < 605);
    meter.Tick(0.01f, true, 6.0f);
    assert(!meter.active);
    for (int i = 0; i < 1201; i++) {
        meter.Tick(0.01f, false, 6.0f);
    }
    assert(meter.charge == 1.0f);
    // The key turns it off again.
    meter.Tick(0.01f, true, 6.0f);
    meter.Tick(0.01f, true, 6.0f);
    assert(!meter.active);

    // Silent out of bullet time, then after the whoosh and evenly, and from the start again next time.
    Heart heart;
    const auto beats = [&](bool active, int hundredths) {
        int count = 0;
        for (int i = 0; i < hundredths; i++) {
            count += heart.Tick(0.01f, active);
        }
        return count;
    };
    assert(beats(false, 500) == 0 && beats(true, 45) == 0 && beats(true, 10) == 1);
    assert(beats(true, 330) == 3);
    assert(beats(false, 1) == 0 && beats(true, 45) == 0 && beats(true, 10) == 1);
    std::puts("flight and meter: ok");
}
