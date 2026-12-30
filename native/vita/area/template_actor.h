#pragma once
#include <string>
#include <string_view>

namespace dao::vita {
struct TemplateActorSelection {
    std::string directory, resource;
    // Set only on a map that also contains this actor. Its original
    // placement may then supply the rig, never an additional copy.
    unsigned sourceRecord = ~0u;
};

// A supplemental placed rig follows the local creature record, not the
// leader. Carry the ARE position by value across the loading thread.
struct EncounterSelection {
    TemplateActorSelection character;
    float feet[3]{}, yaw = 0;
    std::string sourceTemplate{};
    bool prone = false, active = false;
};

inline std::string templateActorResource(std::string_view tag)
{
    if (tag.empty() || tag.size()>29) return {};
    std::string key = "ta_";
    for (char c : tag) {
        if (c>='A' && c<='Z') c = char(c-'A'+'a');
        if (!(c>='a' && c<='z') && !(c>='0' && c<='9') && c!='_' && c!='-') return {};
        key += c;
    }
    return key;
}

// Names of local encounter rigs must remain unambiguous when the same
// template appears several times with different equipment or poses.
// Reject names that cannot fit the runtime's 32-byte resource field.
inline std::string placedActorResource(std::string_view area, unsigned record)
{
    if (record==~0u) return {};
    auto key = templateActorResource(area);
    if (key.empty()) return {};
    key[0] = 'e';
    key += '_';
    key += std::to_string(record);
    if (key.size()>32) return {};
    return key;
}
} // namespace dao::vita
