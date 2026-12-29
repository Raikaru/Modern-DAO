#pragma once
#include "area.h"
#include "world/area.h"
#include <array>

namespace dao::vita::campaign {
// Two original in-memory event handlers, safe to run without game data.
bool interactionSmokeTest() noexcept;

// The first column is the action and the next two columns are the default
// and alternate states. The original state table supports two actions.
struct InteractionAction {
    std::uint16_t id{}, normal{0xffff}, alternate{0xffff};
};
using InteractionState = std::array<InteractionAction, 2>;
struct Appearance {
    int baseType{};
    std::string table;
};
struct UseOrder {
    int command{}, queuePosition{}, action{};
    unsigned actor{}, target{};
    std::optional<AreaEvent> actorClick;
};

struct Interactions {
    Scripts scripts;
    std::map<unsigned, Appearance> appearances;
    std::map<std::string, std::vector<InteractionState>> states;
    std::map<int, std::vector<int>> rowIds;
    std::vector<std::string> areas;

    // Use the currently active object's state. The caller supplies live
    // object IDs, party, property reads, random stream and area lookup.
    int action(const world::Object &object, unsigned slot) const;
    UseOrder order(const world::Object &object, unsigned target, unsigned actor, unsigned slot) const;
    AreaEffects use(const world::Area &area, const world::Object &object, AreaContext context,
                    unsigned creator, unsigned slot, bool side) const;
    AreaEffects crossing(const world::Area &area, const world::Object &object, AreaContext context,
                         unsigned creator, bool entering) const;

    // Files contain original private data. Keep them outside the VPK.
    world::Bytes encode() const;
    static Interactions decode(const world::Bytes &bytes);
private:
    void bind(const world::Area &area, const world::Object &object, AreaContext &context) const;
    const InteractionState *state(const world::Object &object) const;
};
} // namespace dao::vita::campaign
