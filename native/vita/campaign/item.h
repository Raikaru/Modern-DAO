#pragma once
#include "hostility.h"
#include <array>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace dao::vita::campaign {

// This is the state read by a scripted item test. Keep it separate from
// any UI, world entity pointers and the physical layout of a saved game.
struct Property {
    int id;
    float base, modifier, current, total;
};
struct Object {
    unsigned id{};
    std::string tag;
};
struct PoolMember : Object {
    int followerState{};
    bool active{}, summoned{};
    GroupMember membership{};
    unsigned charType{~0u};
    int substate{};
    bool locked{}, followLeader{true}, nonPartyFollower{};
};
// Saved fields are inputs to CreatureProperties, not computed totals.
// An absent base/modifier/current is distinct from an authored zero.
struct SavedStat {
    enum class List : unsigned { ordinary, heroic, party };
    List list{};
    unsigned id{};
    std::optional<float> base, modifier, current;
    int regen{}, combatRegen{};
};
struct Actor : Object {
    int race{-1};
    int followerState{};
    bool active{};
    std::vector<int> abilities;
    std::vector<Property> properties;
    std::optional<std::vector<int>> activeModals;
    std::vector<SavedStat> saved;
    std::optional<std::array<float, 3>> position;
    int gender{-1};
    std::optional<int> stealth;
    std::optional<int> team, autoLevel;
    std::optional<bool> immortal, canLevelUp;
    std::optional<unsigned> appearance;
    std::string resource;
    std::optional<std::string> conversation;
};
struct UseEvent {
    const Actor &actor;
    const Actor &hero;
    const Object &item;
};
struct Decision {
    bool allowed;
    unsigned instructions, commands;
};

// A trusted, unmodified compiled item-property rule from the installation.
// Unsupported opcodes and commands are rejected before executing any action.
class ItemScript {
    std::string name_;
    std::vector<std::uint8_t> program_;
public:
    ItemScript(std::string name, std::vector<std::uint8_t> ncs);
    const std::string &name() const { return name_; }
    const std::vector<std::uint8_t> &bytes() const { return program_; }
    // Throws on execution failure. A successful denial is a distinct result.
    Decision run(const UseEvent &event) const;
};
} // namespace dao::vita::campaign
