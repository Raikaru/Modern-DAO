#pragma once

#include "format.h"
#include <cstdint>
#include <string_view>
#include <vector>

namespace dao::vita {
enum class Motion : std::uint32_t { named, attack, hit };
// The top two bits distinguish authored weapon trees from shared body
// and locomotion tracks, without changing the size of a MOT1 record.
enum class WeaponTrack : std::uint32_t { common, primary = 1u<<30, alternate = 1u<<31 };

// EVT records use double-precision seconds. Keep them in file order,
// including multiple events with the same time.
struct MotionEvent {
    double seconds;
    std::uint32_t type, target;
    char text[128];
    std::string_view value() const { return text; }
    bool validTime(float duration) const
    {
        // An EVT at the last pose can be rounded to hundredths of a second.
        return seconds>=0 && seconds<=duration+.00501;
    }
};

struct MotionEvents {
    const MotionEvent *first = nullptr;
    unsigned count = 0;
    const MotionEvent *begin() const { return first; }
    const MotionEvent *end() const { return count ? first+count : first; }
    unsigned size() const { return count; }
    bool empty() const { return !count; }
};

// Resident indices refer to placements, including those sharing a rig.
struct MotionActor {
    enum class Role { hero, companion, resident };
    Role role;
    unsigned index;
    static constexpr MotionActor hero() { return {Role::hero,0}; }
    static constexpr MotionActor companion() { return {Role::companion,0}; }
    static constexpr MotionActor party(unsigned slot) {
        return slot ? MotionActor{Role::companion,slot-1} : hero();
    }
    static constexpr MotionActor resident(unsigned slot) { return {Role::resident,slot}; }
};

namespace dpl {
// MOT1 follows NAV1 when present. A track's first mesh identifies its
// source rig. Each sampled pose is local to that rig's bone range.
struct MotionHeader {
    char magic[4] = {'M','O','T','1'};
    std::uint32_t tracks, samples, events, paletteChecksum;
};
struct MotionTrack {
    std::uint32_t firstMesh, firstSample, frames, bones;
    Motion action;
    std::uint32_t animationRow = ~0u; // anim_base or anim_combat, when present
    std::uint32_t firstEvent, events;
    float seconds, linearScale, translationScale;
    char node[48], resource[64];
    // A second weapon tree can use the same row and node as the first
    // with a different clip and impact time. Preserve both, keeping
    // MOT1's existing record size and primary-only encodings unchanged.
    // A creature's sync tree can replace an ordinary actor clip with a
    // different reaction on exactly the same GDA row. Store the other
    // actor's APR row plus one, leaving old rows as generic fallbacks.
    static constexpr std::uint32_t weaponMask = 3u<<30;
    static constexpr std::uint32_t partnerLimit = 0xffffu;
    static constexpr std::uint32_t partnerMask = partnerLimit<<8;
    WeaponTrack weapon() const { return WeaponTrack(std::uint32_t(action)&weaponMask); }
    std::uint32_t partner() const { return ((std::uint32_t(action)&partnerMask)>>8)-1u; }
    Motion kind() const { return Motion(std::uint32_t(action)&~(weaponMask|partnerMask)); }
    void bind(Motion value, WeaponTrack tree, std::uint32_t appearance = ~0u) {
        action = Motion(std::uint32_t(value) | std::uint32_t(tree) | ((appearance+1u)<<8));
    }
};
struct MotionSample {
    // Quantized 3x4 skin matrix. Translation and linear terms have
    // separate per-track scales to retain precision in large creatures.
    std::int16_t m[12];
};
static_assert(sizeof(MotionHeader)==20 && sizeof(MotionTrack)==156 && sizeof(MotionSample)==24 &&
              sizeof(MotionEvent)==144);

inline bool motionName(std::string_view name)
{
    if (name.empty() || name.size()>=sizeof(MotionTrack::resource)) return false;
    for (const auto c : name)
        if (!(c>='a' && c<='z') && !(c>='A' && c<='Z') &&
            !(c>='0' && c<='9') && c!='_' && c!='.' && c!='-') return false;
    return true;
}

struct Motions {
    static constexpr unsigned limit = 256;
    std::vector<MotionTrack> tracks;
    std::vector<MotionSample> samples;
    std::vector<MotionEvent> events;
    bool empty() const { return tracks.empty(); }
    MotionEvents cues(unsigned track) const
    {
        if (track>=tracks.size() || !tracks[track].events) return {};
        return {events.data()+tracks[track].firstEvent,tracks[track].events};
    }
};
} // namespace dpl
} // namespace dao::vita
