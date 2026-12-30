#pragma once

#include "module.h"
#include "inventory.h"
#include <array>
#include <optional>

namespace dao::vita::campaign {
struct Snapshot;
struct SavedPin : Object {
    int state{}, lastState{};
    bool activatedOnce{}, recent{};
    unsigned name{~0u};
};
struct SavedMapObject : Object {
    std::string playerArea;
    std::vector<SavedPin> pins;
    std::vector<std::array<float,2>> before, after;
};
struct SavedObject : Object {
    int type{};                  // ScriptConst::OBJECT_TYPE_*
    unsigned sourceIndex{};      // position within its SAVE area list
    std::string resource, script;
    std::optional<world::Point> position;
    std::optional<std::array<float,4>> orientation;
    std::optional<bool> active, plot, interactive, plotGiver, immortal;
    std::optional<bool> ghost, statue, poolAvailable;
    std::optional<unsigned> group;
    std::optional<int> team, state, stealth, deathTime;
    std::optional<float> health;
    std::optional<int> areaEffectAbility;
};

// One indexed snapshot per DVI save. IDs refer to original save objects.
// The live world must reserve even unmatched IDs before allocating new ones.
struct SavedObjects {
    unsigned module{~0u}, area{~0u};
    std::string areaTag;
    std::vector<SavedObject> objects;
    std::map<unsigned, Actor> actors;
    std::map<unsigned, Locals> locals;
    std::vector<SavedMapObject> maps;
    std::string primary, secondary;
    unsigned gui{}, lastPin{};
    std::optional<Inventory> inventory;

    // For each ARE placement return its index in objects, or ~0u when
    // the slot is the area root, ambiguous or absent from the save.
    std::vector<unsigned> match(const world::Area &) const;
    // Recruited NPCs are saved in the party, independently of area lists.
    // Resolve only otherwise-unmatched, unique tags and templates. Each
    // entry is a party OBJECT_ID, or ~0u when there is no such match.
    std::vector<unsigned> partyPlacements(const world::Area &, const Snapshot &,
                                          const std::vector<unsigned> &matches) const;
    // Apply matched fields to a fresh, private copy before binding script
    // objects. Interning an event override can invalidate area text views.
    void applyPlacements(world::Area &, const std::vector<unsigned> &matches) const;
    // Resolves map and pin tags against the supplied module. Registers
    // their original IDs and returns the restored player and pin state.
    TravelState restoreTravel(const Module &, NamedObjects &) const;
    const Actor *findActor(unsigned id) const;
    // A snapshot with ability-bearing area effects requires live trigger
    // geometry before a host can supply an actor's area ability list.
    bool needsAreaAbilityTriggers() const;
    void overlayLocals(unsigned id, Locals &target) const;
    static SavedObjects read(const std::string &path, unsigned snapshot);
    static world::Bytes encode(const std::vector<SavedObjects> &);
};
} // namespace dao::vita::campaign
