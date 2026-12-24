// The ripples a round leaves in the air: rings that stay where it passed, widen and fade. No engine calls,
// so tests/flight.cpp runs it on its own.
#pragma once

#include "flight.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace BulletTime {

struct Wake {
    // The line the round is seen to fly, tracer and all, and how fast.
    Path path;
    float speed;
    // How far the round would be by now; it goes on past the end until the last ring has faded.
    float flown = 0.0f;

    // Seconds of game time a ring lasts, and its radius in metres as it fades.
    static constexpr float kLife = 0.18f;
    static constexpr float kRadius = 0.45f;
    // Metres from the muzzle over which rings open out to their full size.
    static constexpr float kOpening = 2.5f;
    // Metres between rings, further when a fast round would leave more than kMostRings of them.
    static constexpr float kSpacing = 0.8f;
    static constexpr float kMostRings = 45.0f;

    float Trail() const { return speed * kLife; }
    bool Done() const { return flown - Trail() > path.Length(); }
};

struct Ring {
    float centre[3];
    // The two unit sides of the square it is drawn in.
    float axes[2][3];
    float radius;
    float strength;
};

// Turns the ring halfway from facing along `path` to facing the eye, and gives how nearly the two agree:
// one looking down the path, nought from its side.
inline float Turn(Ring& ring, const Path& path, const float (&eye)[3]) {
    float back[3];
    for (int i = 0; i < 3; i++) {
        back[i] = eye[i] - ring.centre[i];
    }
    const float away = (std::max)(std::hypot(back[0], back[1], back[2]), 0.001f);
    float dot = 0.0f;
    for (int i = 0; i < 3; i++) {
        dot += back[i] * path.delta[i];
    }
    // The end of the path's axis that is on the eye's side, or the two could cancel out.
    const float along = (dot < 0.0f ? -1.0f : 1.0f) / path.Length();
    float normal[3];
    for (int i = 0; i < 3; i++) {
        normal[i] = path.delta[i] * along + back[i] / away;
    }
    const float length = std::hypot(normal[0], normal[1], normal[2]);
    for (float& axis : normal) {
        axis /= length;
    }
    // Any two sides square to it: level, or along X for a normal that points straight up.
    const float level = std::hypot(normal[0], normal[1]);
    float(&a)[3] = ring.axes[0];
    float(&b)[3] = ring.axes[1];
    a[0] = level > 0.001f ? -normal[1] / level : 1.0f;
    a[1] = level > 0.001f ? normal[0] / level : 0.0f;
    a[2] = 0.0f;
    b[0] = normal[1] * a[2] - normal[2] * a[1];
    b[1] = normal[2] * a[0] - normal[0] * a[2];
    b[2] = normal[0] * a[1] - normal[1] * a[0];
    return (std::min)(std::fabs(dot) / (path.Length() * away), 1.0f);
}

// Adds the wake's rings as seen from `eye`.
inline void AddRings(const Wake& wake, const float (&eye)[3], std::vector<Ring>& rings) {
    const float spacing = (std::max)(Wake::kSpacing, wake.Trail() / Wake::kMostRings);
    const float head = (std::min)(wake.flown, wake.path.Length());
    const float tail = (std::max)(wake.flown - wake.Trail(), 0.0f);
    // At whole steps of the path, so a ring stays put from frame to frame.
    for (float at = std::ceil(tail / spacing) * spacing; at <= head; at += spacing) {
        const float age = std::clamp((wake.flown - at) / wake.Trail(), 0.0f, 1.0f);
        Ring ring;
        wake.path.At(at, ring.centre);
        ring.radius = (0.03f + (Wake::kRadius - 0.03f) * std::sqrt(age)) * (std::min)(0.15f + at / Wake::kOpening, 1.0f);
        ring.strength = 1.0f - age * age;
        // Seen down the barrel they lie one over another, so each is fainter.
        const float along = Turn(ring, wake.path, eye);
        ring.strength *= 1.0f - 0.15f * along * along;
        rings.push_back(ring);
    }
}

// The camera a frame was drawn from, as the engine gives it to its shaders.
struct View {
    float position[3];
    float direction[3];
    float right[3];
    float up[3];
    float scaleX;
    float scaleY;
    // The rows that take a point in the world to its depth in the scene's depth buffer.
    float depth[2][4];

    float SceneDepth(const float (&point)[3]) const {
        // The world runs to thousands of metres, which leaves floats too few places.
        double clip[2];
        for (int row = 0; row < 2; row++) {
            clip[row] = depth[row][3];
            for (int i = 0; i < 3; i++) {
                clip[row] += static_cast<double>(depth[row][i]) * point[i];
            }
        }
        return static_cast<float>(std::clamp(clip[0] / clip[1], 0.0, 1.0));
    }

    // Where a point is in the picture, nought to one from the top left; false behind the eye.
    bool Project(const float (&point)[3], float (&uv)[2], float& depth) const {
        float x = 0.0f, y = 0.0f;
        depth = 0.0f;
        for (int i = 0; i < 3; i++) {
            const float from = point[i] - position[i];
            depth += from * direction[i];
            x += from * right[i];
            y += from * up[i];
        }
        if (depth < 0.1f) {
            return false;
        }
        uv[0] = 0.5f + 0.5f * scaleX * x / depth;
        uv[1] = 0.5f - 0.5f * scaleY * y / depth;
        return true;
    }
};

}
