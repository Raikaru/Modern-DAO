#pragma once

#include "interaction.h"

namespace dao::vita::campaign {
// The room visibility mask is a separate test via AreaContext::roomsVisible.
// For hostile newcomers the host must also check room connectivity for
// sight and a clear segment between the supplied eye-height positions.
using SightTest = std::function<bool(unsigned observer, unsigned target,
                                     ScriptVector from, ScriptVector to)>;

struct PerceptionUpdate {
    std::vector<Signal> queued;
    void apply(PerceptionState &state) const;

private:
    friend PerceptionUpdate updatePerception(const Interactions &, const AreaContext &,
                                             const std::vector<unsigned> &, const SightTest &, unsigned);
    struct PairEdit {
        unsigned observer, target;
        bool add, updateSeen;
    };
    std::vector<PairEdit> pairs;
    std::vector<std::pair<unsigned,float>> timers;
    std::vector<unsigned> notified;
};

// All placed creatures and party members in their normal update order.
// A party member may share a placement ID. Only the first instance runs.
// Call in modes that run perception. Commit the full update before
// delivering the queued signals in order. No scripts run inside the scan.
PerceptionUpdate updatePerception(const Interactions &rules, const AreaContext &context,
                                  const std::vector<unsigned> &creatures, const SightTest &hostileSight,
                                  unsigned elapsedMs = 0);

// Queue changes to already perceived groups on commit, before applying
// new script discoveries and clears. Uses the committed membership table.
void notifyPerception(PerceptionState &, const AreaContext &, const AreaEffects &);

// SetLocation sends this at most once per creature lifetime. The host owns
// the sent marker, including when the event was disabled on initial entry.
std::optional<Signal> creatureSpawn(const AreaContext &context, unsigned actor);

// Run once per creature update after movement. The original timer checks
// the previous accumulated interval before adding this tick.
std::optional<Signal> checkRoamDistance(unsigned actor, ItemHolder &holder, ScriptVector position,
                                        unsigned elapsedMs);
} // namespace dao::vita::campaign
