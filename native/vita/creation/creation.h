#pragma once

#include "../campaign/character.h"
#include "../campaign/catalog.h"
#include "../campaign/properties.h"
#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace dao::vita::creation {
// IDs from the base campaign's race, class, gender and background tables.
constexpr int elf = 2, dalish = 1, warrior = 1, rogue = 3, male = 1, female = 2;
enum Attribute : unsigned { strength, dexterity, willpower, magic, cunning, constitution, attributeCount };
using Attributes = std::array<int, attributeCount>;

struct Identity {
    int race{elf}, gender{male}, classId{warrior}, background{dalish};
    std::string name, preset; // First name and extensionless morph resource
    int soundset{};
};
struct Draft {
    Identity identity;
    Attributes spent{}; // Points above the race and class defaults
    std::vector<int> skills, talents; // Selected IDs in purchase order, excluding automatic grants
};
struct Origin {
    int classId{};
    std::string area, waypoint, resource;
    unsigned maleName{}, femaleName{}, surname{}; // Talk table IDs
};
struct Voice {
    int id{}, gender{};
    unsigned nameId{};
    std::string resource;
};
struct Ability {
    int id{};
    unsigned nameId{}, descriptionId{};
    std::string label, icon;
    bool granted{}, selected{}, available{};
};
struct Preview {
    Attributes attributes{};
    int attributePoints{}, skillPoints{}, talentPoints{}; // Remaining
    std::vector<Ability> skills, talents;
    std::vector<std::string> errors;
    bool ready() const { return errors.empty() && !attributePoints && !skillPoints && !talentPoints; }
};

struct RuleData;
struct Rules {
    std::vector<Origin> origins;
    std::array<std::vector<std::string>, 2> presets; // Indexed by gender - 1
    std::vector<Voice> voices;
    std::shared_ptr<const RuleData> data;
};
struct ObjectIds {
    unsigned module{~0u}, area{~0u}, party{~0u}, hero{~0u};
    std::function<unsigned()> allocate; // Fresh item IDs in the host's transaction
};
// Presentation and hotbar state intentionally kept outside DVI5.
struct Profile {
    Identity identity;
    std::string soundSet;
    int tacticPreset{};
    std::vector<int> presetIds;
    std::map<int,campaign::CreationState::Quickslot> quickslots;
};
struct Result : Profile {
    campaign::Actor actor;
    campaign::Inventory inventory;
    Origin origin;
    int package{1}; // Validated default_player.utc Package, distinct from PackageAI
};

using Bytes = std::vector<std::uint8_t>;
Rules load(const campaign::Worksheets &tables, const Bytes &templates);
Draft defaults(const Rules &rules, int gender = male, int classId = warrior);
Draft autofill(const Rules &rules, const Draft &draft);
// Only call on explicit user undo. Remove the requested purchase and
// downstream purchases that no longer satisfy their prerequisites.
Draft undo(const Rules &rules, const Draft &draft, int ability);
Preview preview(const Rules &rules, const Draft &draft);
// PC CreateHero uses default_player before the creation UI runs.
campaign::Actor initialHero(const Rules &rules, unsigned id);
Result begin(const Rules &rules, const ObjectIds &ids);
// Intermediate templates used by the campaign's LoadItemsFromTemplate
// and CreateItemOnObject commands. Names exclude the UTC/UTI extension.
Result materialize(const Rules &rules, const std::string &resource, const ObjectIds &ids);
campaign::InventoryItem item(const Rules &rules, const std::string &resource, unsigned id);
Result finish(const Rules &rules, const Draft &draft, const ObjectIds &ids);
// Capture committed VM state after character generation. The host owns
// area arrival, the startup hostility map, plot changes and party money.
Result fromCampaign(const Rules &, const Draft &, const campaign::CreationState &,
                    const campaign::PropertyState &);
campaign::Snapshot snapshot(const Result &);
Bytes encodeProfile(const Profile &);
Profile decodeProfile(const Rules &, const Bytes &);
} // namespace dao::vita::creation
