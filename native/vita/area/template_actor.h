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
} // namespace dao::vita
