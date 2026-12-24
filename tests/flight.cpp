// The logic that needs no game: what a round meets, and the meter. tests/run.sh
#include "flight.h"
#include "meter.h"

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
    std::puts("flight and meter: ok");
}
