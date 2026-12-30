#pragma once

#include "effect.h"
#include "events.h"
#include "location.h"
#include <array>
#include <functional>
#include <limits>
#include <optional>
#include <set>
#include <string_view>

namespace dao::vita::campaign {
class Worksheets;
struct AreaContext;
struct AreaEffects;
struct Inventory;

// RunEventScript selects the event table override, then the event's own
// program, then the actor's saved or template handler.
std::string eventHandler(const AreaContext &, const AreaEvent &, std::string_view fallback = {});
std::string eventHandlerFor(const AreaContext &, unsigned owner, const AreaEvent &, std::string_view fallback = {});
AreaEvent effectEvent(unsigned owner, const ScriptEffect &, bool removing);

struct PerceptionChange {
    unsigned observer, target;
    bool remembered, seenByParty;

    // Preserve the order of clears and discoveries in one script dispatch.
    static PerceptionChange clear(unsigned observer) { return {observer,~0u,false,false}; }
    bool clears() const { return target == ~0u; }
};
struct PerceptionState {
    std::map<unsigned,std::set<unsigned>> perceived;
    std::set<unsigned> seenByParty;
    std::map<unsigned,float> stealthCountdown;
    std::map<unsigned,std::vector<unsigned>> pendingHostility;
    bool contains(unsigned observer, unsigned target) const;
    void apply(const std::vector<PerceptionChange> &);
};

// The ring is populated before script-side hostility filtering. A nearer
// friendly body can obscure an enemy in the same sector.
std::vector<unsigned> meleeBodiesInArc(const AreaContext &, const AreaEffects &, unsigned observer,
    const std::set<unsigned> &perceivedCreatures, float start, float end, unsigned ringIndex);

enum class CommandClear { none, soft, hard };
struct AttackOrder {
    unsigned attacker{~0u}, target{~0u};
    int forcedResult{};
    bool playerIssued{};

    static AttackOrder player(unsigned attacker, unsigned target);
    CommandClear clearMode(const Worksheets &, bool repeating, unsigned previousTarget) const;
    // Deliver added on the attacker before queue insertion, received
    // after insertion, and pending only when the strike is due.
    AreaEvent added() const;
    AreaEvent received() const;
    AreaEvent pending() const;
    AreaEvent complete(int result, unsigned pathBlocker = ~0u) const;
};

struct AttackSetup {
    unsigned mainHand{~0u}, offHand{~0u};
    int style{}; // ScriptConst::WEAPONSTYLE_*
    bool humanoid{}, ranged{};
    float reach{}; // Ranged reach before the personal-space adjustment.
    static AttackSetup load(const AreaContext &, unsigned attacker);
    float approach(float personalSpaces) const;
    // Both swings and range-zero talents use creature reach. A caster
    // can have a ranged weapon equipped when this check runs.
    static bool inStrikingReach(float personalSpaces, ScriptVector attacker, ScriptVector strikePoint);
};

struct AttackHand {
    int result{};
    unsigned target{~0u}, effectId{~0u};
};
struct SwingResult {
    int animationResult{}, wieldMask{};
};
struct ThreatEntry {
    unsigned enemy;
    float amount{}, proximity{};
    float total() const { return amount + proximity; }
};
struct CombatTransition {
    unsigned actor;
    int previous, state;
    bool humanoid;
    std::optional<bool> combatTrees;
};
struct CombatPose {
    bool weaponsDrawn{}, templateWeaponsDrawn{}, moving{}, commandRunning{};
    std::function<bool(int)> animationActive;
};
struct Cooldown {
    int ability;
    std::string tag;
    float duration, remaining;
    bool matches(int id, std::string_view item) const;
};
struct ThreatTable {
    std::vector<ThreatEntry> entries;
    const ThreatEntry *find(unsigned enemy) const;
    void adjust(unsigned enemy, float amount);
    void remove(unsigned enemy);
    void tick(float change, ScriptVector observer,
              const std::function<std::optional<ScriptVector>(unsigned)> &position);
};
// Captured by SetAbilityResult from the command running at that instant.
struct CastRecord {
    int ability{}, result{std::numeric_limits<int>::min()}, targetHook{};
    unsigned target{~0u}, item{~0u};
    ScriptVector location{};
};
struct AttackState {
    unsigned actor{~0u}, target{~0u};
    std::optional<AttackOrder> current, previous;
    int commandResult{std::numeric_limits<int>::min()}, attackDurationMs{}, aimLoopMs{};
    std::array<AttackHand,2> hands{};
    std::vector<ScriptEffect> impacts;
    ThreatTable threat;
    int combatState{}; // CCCombatData default, separate from the current order.
    std::optional<float> gore; // Updated appearance overrides the original save.
    std::vector<Cooldown> cooldowns; // Only running entries consume space.
    std::optional<CastRecord> cast;
    float remainingCooldown(int ability, std::string_view tag) const;
    void setCooldown(int ability, std::string_view tag, float seconds);
    void setHand(unsigned hand, int result, const ScriptEffect *effect);
    std::optional<ScriptEffect> takeImpact(unsigned effectId);
    std::optional<SwingResult> swing(int weaponStyle) const;
    // Queue the returned self-signal on the animation or projectile
    // impact marker. Hand 0 is main and hand 1 is off-hand.
    std::optional<Signal> impact(unsigned hand) const;
};

// A dispatch only copies records for actors it writes. Commit those with
// the other script effects once the entire invocation succeeds.
using CombatChanges = std::map<unsigned,AttackState>;
struct CombatState {
    CombatChanges actors;
    const AttackState *find(unsigned actor) const;
    AttackState &begin(const AttackOrder &);
    void finish(unsigned actor);
    void tickCooldowns(float seconds);
    void validate(const CombatChanges &) const;
    void apply(const CombatChanges &);
};

// Script-visible command arguments, indexed as in CDataArrays. A move
// to a location carries position and facing vectors. Location area IDs
// do not participate in the original command.
struct ActionData {
    std::vector<int> integers, flags;
    std::vector<float> floats;
    std::vector<unsigned> objects;
    std::vector<ScriptVector> vectors;
    std::vector<std::string> strings;
};
struct ActorCommand : ActionData {
    int type{};
    unsigned sequence{};
    bool playerIssued{}, isStatic{}, signalComplete{true};
    bool operator==(const ActorCommand &) const;
    static ActorCommand attack(const AttackOrder &);
};
struct CommandRequest {
    unsigned actor;
    ActorCommand command;
    bool front{};
    int mode{-1}; // -1 selects the mode from the command worksheet.
    CommandClear clearMode(const Worksheets &, bool repeating, unsigned previousTarget) const;
    AttackOrder attack() const;
};
} // namespace dao::vita::campaign
