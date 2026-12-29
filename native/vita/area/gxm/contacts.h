#pragma once

#include "../contact.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace dao::vita::gxm {
// The colored shader consumes a single position + straight RGBA8 stream.
struct Flat {
    float x, y, z;
    std::uint32_t color;
};

inline constexpr unsigned contactSides = 12;
inline constexpr unsigned verticesPerContact = 1 + 2 * contactSides;
inline constexpr unsigned indicesPerContact = 9 * contactSides;
inline constexpr unsigned maxContactVertices = GroundContacts::capacity * verticesPerContact;

// A center fan and an outer strip, both wound toward the floor normal.
// A prefix of this immutable table draws any number of accepted contacts.
inline constexpr auto contactIndices = [] {
    std::array<std::uint16_t, GroundContacts::capacity * indicesPerContact> indices{};
    unsigned next = 0;
    for (unsigned base = 0; base < maxContactVertices; base += verticesPerContact) {
        for (unsigned i = 0; i < contactSides; ++i) {
            const unsigned a = base + 1 + i, b = base + 1 + (i + 1) % contactSides;
            const unsigned c = a + contactSides, d = b + contactSides;
            for (const unsigned v : {base, a, b, a, c, d, a, d, b})
                indices[next++] = static_cast<std::uint16_t>(v);
        }
    }
    return indices;
}();

namespace contact_detail {
struct Direction { float x, y; };
inline constexpr float h = .866025404f;
inline constexpr Direction circle[contactSides] = {
    {1,0}, {h,.5f}, {.5f,h}, {0,1}, {-.5f,h}, {-h,.5f},
    {-1,0}, {-h,-.5f}, {-.5f,-h}, {0,-1}, {.5f,-h}, {h,-.5f}
};

struct Bounds {
    float left = 1, right = -1, top = 1, bottom = -1;
    bool beyondFar = true;

    bool include(const gfx::Matrix &clip, const Flat &v)
    {
        auto row = [&](unsigned i) {
            return clip[i]*v.x + clip[i+4]*v.y + clip[i+8]*v.z + clip[i+12];
        };
        const float w = row(3), z = row(2);
        // Suppress contacts intersecting the eye or near plane. They can
        // otherwise cover the screen when the camera enters a character.
        if (!(w > .0001f && z >= 0) || !std::isfinite(w) || !std::isfinite(z)) return false;
        const float iw = 1.f/w, x = row(0)*iw, y = row(1)*iw;
        if (!std::isfinite(x) || !std::isfinite(y)) return false;
        beyondFar &= z > w;
        left = std::min(left,x);
        right = std::max(right,x);
        top = std::min(top,y);
        bottom = std::max(bottom,y);
        return true;
    }

    float coverage() const
    {
        const float dx = std::min(right,1.f) - std::max(left,-1.f);
        const float dy = std::min(bottom,1.f) - std::max(top,-1.f);
        return !beyondFar && dx > 0 && dy > 0 ? .25f * dx * dy : 0;
    }
};

inline bool append(const GroundContact &d, const gfx::Matrix &clip, Flat *out, float &budget)
{
    if (!(d.radius > 0 && d.radius <= 1.5f && d.opacity > 0 && std::isfinite(d.opacity))) return false;
    const auto *n = d.normal;
    const float length2 = n[0]*n[0] + n[1]*n[1] + n[2]*n[2];
    if (!(length2 > 1.e-8f && std::isfinite(length2))) return false;
    const float inv = 1.f/std::sqrt(length2);
    const float nx = n[0]*inv, ny = n[1]*inv, nz = n[2]*inv;
    if (nz < .5f) return false; // Reject walls and invalid floor directions.

    // Rotate XY onto the hit plane by the shortest rotation from +Z.
    // The denominator stays away from zero on every accepted slope.
    const float scale = d.radius / (1.f + nz);
    constexpr float lift = .01f;
    Flat center{d.center[0] + lift*nx, d.center[1] + lift*ny, d.center[2] + lift*nz, 0};
    Flat rim[contactSides];
    Bounds bounds;
    for (unsigned i = 0; i < contactSides; ++i) {
        const auto u = circle[i];
        const float slope = nx*u.x + ny*u.y;
        rim[i] = {center.x + d.radius*u.x - scale*nx*slope,
                  center.y + d.radius*u.y - scale*ny*slope,
                  center.z - d.radius*slope, 0};
        if (!bounds.include(clip,rim[i])) return false;
    }

    // Bound total shaded area by one viewport of conservative rectangles.
    // Fade large close-ups out before dropping them entirely.
    const float area = bounds.coverage();
    if (!(area > 0 && area <= budget)) return false;
    const float fade = std::clamp((.35f-area)*5.f,0.f,1.f);
    const float alpha = 255.f * std::min(d.opacity,1.f) * fade;
    if (alpha < .5f) return false;
    budget -= area;
    center.color = std::uint32_t(alpha + .5f) << 24;
    const auto middle = std::uint32_t(.38f * alpha + .5f) << 24;
    out[0] = center;
    for (unsigned i = 0; i < contactSides; ++i) {
        const auto &v = rim[i];
        out[1+i] = {.5f*(center.x+v.x), .5f*(center.y+v.y), .5f*(center.z+v.z), middle};
        out[1+i+contactSides] = v;
    }
    return true;
}
} // namespace contact_detail

// The caller provides maxContactVertices slots. Keep calculations in local
// storage and write each accepted vertex once to the GPU-visible stream.
inline unsigned buildContacts(const GroundContacts &contacts, Flat *out)
{
    unsigned count = 0;
    float budget = 1;
    const unsigned n = std::min(contacts.count,GroundContacts::capacity);
    for (unsigned i = 0; i < n; ++i)
        if (contact_detail::append(contacts.discs[i],contacts.clip,out + count*verticesPerContact,budget))
            ++count;
    return count;
}
} // namespace dao::vita::gxm
