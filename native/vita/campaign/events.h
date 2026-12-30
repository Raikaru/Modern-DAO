#pragma once
#include <string>
#include <vector>

namespace dao::vita::campaign {
struct AreaEvent {
    int type{};                 // ScriptConst::EVENT_TYPE_*
    unsigned creator{~0u};
    std::vector<int> integers;
    unsigned target{~0u};
    std::vector<unsigned> objects;
    std::vector<std::string> strings;
    std::string script;
};
struct Signal {
    unsigned source, recipient;
    AreaEvent event;
    float delay{};
};
} // namespace dao::vita::campaign
