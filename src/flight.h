// What a round in flight meets along its ray. No engine calls, so tests/flight.cpp runs it on its own.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace BulletTime {

// The engine's SPhysRayHit; only the point is read here.
struct Hit {
    float point[3];
    uint8_t rest[0x24];
};
static_assert(sizeof(Hit) == 0x30, "the engine's own ray hit");

// The most hits the engine casts a bullet for.
inline constexpr uint32_t kMostHits = 5;

struct Path {
    float start[3];
    float delta[3];

    float Length() const { return std::hypot(delta[0], delta[1], delta[2]); }

    // How far along the path a hit is, in metres.
    float Along(const Hit& hit) const {
        float dot = 0.0f;
        for (int i = 0; i < 3; i++) {
            dot += (hit.point[i] - start[i]) * delta[i];
        }
        return dot / Length();
    }

    // The point `metres` along the path.
    void At(float metres, float (&point)[3]) const {
        for (int i = 0; i < 3; i++) {
            point[i] = start[i] + delta[i] * metres / Length();
        }
    }

    // The point `off` metres ahead of the start, to its right and down, Z being up.
    void Beside(const float (&off)[3], float (&point)[3]) const {
        At(off[0], point);
        const float level = std::hypot(delta[0], delta[1]);
        if (level > 0.0f) {
            point[0] += delta[1] / level * off[1];
            point[1] -= delta[0] / level * off[1];
        }
        point[2] -= off[2];
    }
};

struct Ahead {
    std::array<Hit, kMostHits> hits;
    uint32_t count = 0;
    // How far along the path the first is; the path's length when there is none.
    float first = 0.0f;
};

// The nearest hits no nearer than `from` metres along the path, in order.
inline Ahead HitsAhead(const Path& path, const Hit* hits, uint32_t count, float from) {
    Ahead ahead;
    const auto nearer = [&](const Hit& a, const Hit& b) { return path.Along(a) < path.Along(b); };
    for (uint32_t i = 0; i < count; i++) {
        if (path.Along(hits[i]) < from) {
            continue;
        }
        auto end = ahead.hits.begin() + ahead.count;
        const auto at = std::upper_bound(ahead.hits.begin(), end, hits[i], nearer);
        if (at == ahead.hits.end()) {
            continue;
        }
        ahead.count = (std::min)(ahead.count + 1, kMostHits);
        end = ahead.hits.begin() + ahead.count;
        std::move_backward(at, end - 1, end);
        *at = hits[i];
    }
    ahead.first = ahead.count > 0 ? path.Along(ahead.hits[0]) : path.Length();
    return ahead;
}

}
