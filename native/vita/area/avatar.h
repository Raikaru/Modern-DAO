#pragma once
#include "template_actor.h"
#include <string>
#include <vector>

namespace dao::vita {
// A local preview scene has one complete character. A campaign resolves
// each key separately since the installed catalog stores scenes by hash.
struct AvatarSelection {
    std::string directory, resource;
    std::vector<TemplateActorSelection> companions{};
    std::vector<EncounterSelection> encounters{};
};

inline std::string avatarResource(int classId, const std::string &preset)
{
    // Warrior and rogue share the initial Dalish shortbow set. The
    // converter verifies the two UTCs before emitting a shared scene.
    if (classId!=1 && classId!=3) return {};
    return "av0"+preset;
}
} // namespace dao::vita
