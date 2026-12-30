#pragma once
#include "area.h"
#include "world/area.h"
#include <array>

namespace dao::vita::campaign {
// Two original in-memory event handlers, safe to run without game data.
bool interactionSmokeTest() noexcept;

// Bind installed template values and placement overrides, followed by a
// caller's live changes. Script-visible IDs belong to the session.
int instanceType(world::Type type);
void bindInstance(ScriptObject &target, const world::Area &area, const world::Object &row);

struct Appearance {
    int baseType{};
    std::string table;
};
struct UseOrder {
    int command{}, queuePosition{}, action{};
    unsigned actor{}, target{};
    std::optional<AreaEvent> actorClick;
};

// CCCreatureStats loads its perception class from a UTC, then resolves
// that byte through table 0x86. Cache the source values outside the hot loop.
struct PerceptionRules {
    std::map<std::string,std::uint8_t> classes;
    std::array<float,256> ranges{};
    float stealthIntervalMs{};
};

struct Interactions {
    Scripts scripts;
    std::map<unsigned, Appearance> appearances;
    std::map<std::string, std::vector<InteractionState>> states;
    std::map<int, std::vector<int>> rowIds;
    std::vector<std::string> areas;
    // An area's original GFF record is stable across loads. Tags and
    // repeated templates aren't unique among placements.
    using InstanceText = std::map<std::string,std::map<unsigned,InstanceName>>;
    InstanceText names, popupTexts;
    struct Durability { std::int16_t current, maximum; };
    std::map<std::string,std::map<unsigned,Durability>> placeableHealth;
    std::map<std::string,std::map<unsigned,Treasure>> placeableTreasure;
    std::map<std::string,InventoryItem> itemTemplates;
    std::optional<PerceptionRules> perception;
    void bindItems(AreaContext &context) const
    {
        context.itemTemplates = itemTemplates.empty() ? nullptr : &itemTemplates;
    }
    const InstanceName *displayName(const std::string &area, unsigned record) const;

    // Use the currently active object's state. The caller supplies live
    // object IDs, party, property reads, random stream and area lookup.
    int action(const world::Object &object, unsigned slot) const;
    std::optional<Placeable> describePlaceable(const world::Area &, const world::Object &) const;
    UseOrder order(const world::Object &object, unsigned target, unsigned actor, unsigned slot) const;
    // A queued action can become stale while walking. Recheck the action
    // itself against both slots instead of reusing a stale slot number.
    std::optional<AreaEffects> arrive(const world::Area &area, const world::Object &object,
                                      AreaContext context, const UseOrder &order, bool side) const;
    AreaEffects use(const world::Area &area, const world::Object &object, AreaContext context,
                    unsigned creator, unsigned slot, bool side) const;
    AreaEffects crossing(const world::Area &area, const world::Object &object, AreaContext context,
                         unsigned creator, bool entering) const;
    AreaEffects receive(const world::Area &area, const world::Object &object, AreaContext context,
                        const Signal &signal) const;

    // Files contain original private data. Keep them outside the VPK.
    world::Bytes encode() const;
    static Interactions decode(const world::Bytes &bytes);
private:
    void bind(const world::Area &area, const world::Object &object, AreaContext &context) const;
    const InteractionState *state(const world::Object &object) const;
};
} // namespace dao::vita::campaign
