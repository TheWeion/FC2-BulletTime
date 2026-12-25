// The logic that needs no game: what a round meets, and the meter. tests/run.sh
#include "flight.h"
#include "meter.h"
#include "wake.h"

#undef NDEBUG
#include <cassert>
#include <cstdio>

using namespace BulletTime;

static Hit At(float x) { return {{x, 0.0f, 0.0f}, {}}; }
static bool Near(float a, float b) { return std::fabs(a - b) < 1e-3f; }

int main() {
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
