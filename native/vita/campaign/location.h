#pragma once
#include <array>

namespace dao::vita::campaign {
struct ScriptVector {
    float x{}, y{}, z{};
    bool operator==(ScriptVector other) const { return x == other.x && y == other.y && z == other.z; }
    float magnitude() const;
    ScriptVector normalized() const;
    float angle(bool flipY = false) const;
    static ScriptVector fromAngle(float degrees, bool flipY = false);
};

struct ScriptLocation {
    unsigned area{~0u};
    ScriptVector position, orientation;
    // Some older party saves provide position alone. Position queries can
    // still proceed, while a facing-dependent branch needs more input.
    bool orientationKnown{true};

    static ScriptLocation placed(unsigned area, ScriptVector position, float yawRadians);
    static ScriptLocation rotated(unsigned area, ScriptVector position, std::array<float,4> rotation);
    ScriptVector direction() const;
    bool valid(unsigned loadedArea) const;
    bool operator==(const ScriptLocation &other) const;
};
} // namespace dao::vita::campaign
