#include "combat.h"
#include "area.h"
#include "inventory.h"
#include "worksheets.h"
#include "Game/ScriptConstants.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace dao::vita::campaign {
namespace {
using namespace ScriptConst;
void require(bool valid)
{
    if (!valid) throw std::runtime_error("Invalid campaign attack state");
}

float rangedReach(const Worksheets &rules, int base)
{
    // AttackStart defaults to an unlimited range before ClampReach60.
    const auto raw = rules.number(6,base,0x81f2a384);
    if (!raw) return 60.f;
    float reach;
    std::memcpy(&reach,&*raw,sizeof(reach));
    require(std::isfinite(reach));
    return std::min(reach,60.f);
}

int animationResult(int result)
{
    return result == COMBAT_RESULT_CRITICALHIT ? COMBAT_RESULT_HIT : result;
}
bool usesHand(int result)
{
    return result == COMBAT_RESULT_HIT || result == COMBAT_RESULT_MISS || result == COMBAT_RESULT_BACKSTAB;
}
int merge(int a, int b)
{
    // CCCreature::MergeAttackResults uses a hit over a miss. Preserve
    // the record's actual result for the later ATTACK_IMPACT event.
    if (!b) return a;
    if (!a) return b;
    if ((a == COMBAT_RESULT_HIT || a == COMBAT_RESULT_MISS) &&
        (b == COMBAT_RESULT_HIT || b == COMBAT_RESULT_MISS))
        return a == COMBAT_RESULT_HIT ? a : b;
    return COMBAT_RESULT_INVALID;
}
} // namespace

const Inventory *AreaContext::inventoryOf(unsigned id) const
{
    if (id == ~0u) return nullptr;
    for (auto *source : {inventory,templateInventory})
        if (source && (source->holders.count(id) || source->items.count(id))) return source;
    return nullptr;
}

const ItemHolder *AreaContext::holder(unsigned id) const
{
    if (id == ~0u) return nullptr;
    for (auto *source : {inventory,templateInventory}) if (source) {
        auto row = source->holders.find(id);
        if (row != source->holders.end()) return &row->second;
    }
    return actorMetadata ? actorMetadata(id) : nullptr;
}

const Actor *AreaContext::actorData(unsigned id) const
{
    if (id == ~0u) return nullptr;
    if (savedActor) if (const auto *actor = savedActor(id)) return actor;
    if (templateInventory) {
        auto row = templateInventory->templateActors.find(id);
        if (row != templateInventory->templateActors.end()) return &row->second;
    }
    return nullptr;
}

std::string eventHandler(const AreaContext &context, const AreaEvent &event, std::string_view fallback)
{
    return eventHandlerFor(context,context.owner.id,event,fallback);
}

std::string eventHandlerFor(const AreaContext &context, unsigned owner, const AreaEvent &event,
                            std::string_view fallback)
{
    const auto *holder = context.holder(owner);
    if (holder) {
        const auto &disabled = holder->disabledEvents;
        if (std::find(disabled.begin(),disabled.end(),event.type) != disabled.end()) return {};
    }
    if (context.worksheets) {
        auto handler = context.worksheets->text(0x72,event.type,0xf333fe09);
        if (!handler.empty()) return handler;
    }
    if (!event.script.empty()) return event.script;
    if (!fallback.empty()) return std::string(fallback);
    if (holder && holder->eventScript) return *holder->eventScript;
    throw UnsupportedScript("Missing actor event handler");
}

AreaEvent effectEvent(unsigned owner, const ScriptEffect &effect, bool removing)
{
    require(owner != ~0u);
    // RaiseApplyEffect and RaiseRemoveEffect leave creator invalid.
    // DeliverEventScript fills an invalid target with the receiver.
    const int type = removing ? EVENT_TYPE_REMOVE_EFFECT : EVENT_TYPE_APPLY_EFFECT;
    AreaEvent event{type,~0u,{},owner};
    event.attachedEffect = std::make_shared<const ScriptEffect>(effect);
    return event;
}

bool PerceptionState::contains(unsigned observer, unsigned target) const
{
    auto it = perceived.find(observer);
    return it != perceived.end() && it->second.count(target);
}

void PerceptionState::apply(const std::vector<PerceptionChange> &changes)
{
    for (const auto &change : changes)
        require(change.observer != ~0u && change.observer != change.target &&
                (!change.clears() || (!change.remembered && !change.seenByParty)));
    for (const auto &change : changes) {
        // ClearPerceptionList is local to the observer. It does not undo
        // a target's prior discovery by a member of the party.
        if (change.clears()) {
            perceived.erase(change.observer);
            pendingHostility.erase(change.observer);
        }
        if (change.remembered) perceived[change.observer].insert(change.target);
        if (change.seenByParty) seenByParty.insert(change.target);
    }
}

AttackOrder AttackOrder::player(unsigned attacker, unsigned target)
{
    require(attacker != ~0u && target != ~0u);
    return {attacker,target,0,true};
}

CommandClear AttackOrder::clearMode(const Worksheets &rules, bool repeating, unsigned previousTarget) const
{
    return CommandRequest{attacker,ActorCommand::attack(*this),true}.clearMode(rules,repeating,previousTarget);
}

CommandClear CommandRequest::clearMode(const Worksheets &rules, bool repeating, unsigned previousTarget) const
{
    // AddCommand consults a different column for a repeated command.
    const unsigned key = repeating ? 0x7569547a : 0xed36668a;
    const auto disposition = mode == -1 ? int(rules.number(0x5e,command.type,key).value_or(0)) : mode;
    const unsigned target = command.objects.empty() ? ~0u : command.objects[0];
    switch (disposition) {
    case COMMAND_ADDBEHAVIOR_SOFTCLEAR: return CommandClear::soft;
    case COMMAND_ADDBEHAVIOR_HARDCLEAR: return CommandClear::hard;
    case 3: return target == previousTarget ? CommandClear::soft : CommandClear::hard;
    default: return CommandClear::none;
    }
}

ActorCommand ActorCommand::attack(const AttackOrder &order)
{
    ActorCommand command;
    command.type = COMMAND_TYPE_ATTACK;
    command.objects.push_back(order.target);
    if (!order.playerIssued) command.integers = {0,0,order.forcedResult};
    command.playerIssued = order.playerIssued;
    return command;
}

AttackOrder CommandRequest::attack() const
{
    require(command.type == COMMAND_TYPE_ATTACK && !command.objects.empty());
    const int forced = command.integers.size() > 2 ? command.integers[2] : 0;
    return {actor,command.objects[0],forced,command.playerIssued};
}

bool ActorCommand::operator==(const ActorCommand &other) const
{
    // Command::operator== does not compare playerIssued or signalComplete.
    return type == other.type && sequence == other.sequence && isStatic == other.isStatic &&
           integers == other.integers && flags == other.flags && floats == other.floats &&
           objects == other.objects && vectors == other.vectors && strings == other.strings;
}

AreaEvent AttackOrder::added() const
{
    require(playerIssued);
    return {EVENT_TYPE_PLAYER_COMMAND_ADDED,attacker,{COMMAND_TYPE_ATTACK},attacker,{attacker}};
}
AreaEvent AttackOrder::received() const
{
    require(playerIssued);
    return {EVENT_TYPE_ON_ORDER_RECEIVED,attacker,{},target};
}
AreaEvent AttackOrder::pending() const
{
    return {EVENT_TYPE_COMMAND_PENDING,attacker,{COMMAND_TYPE_ATTACK,1},attacker,{attacker,target}};
}
AreaEvent AttackOrder::complete(int result, unsigned pathBlocker) const
{
    AreaEvent event{EVENT_TYPE_COMMAND_COMPLETE,attacker,{COMMAND_TYPE_ATTACK,result},attacker,{attacker,target}};
    if (result == COMMAND_FAILED_PATH_ACTION_REQUIRED) event.objects.push_back(pathBlocker);
    return event;
}

AttackSetup AttackSetup::load(const AreaContext &context, unsigned attacker)
{
    const auto *inventory = context.inventoryOf(attacker);
    if (!inventory || !context.worksheets) throw UnsupportedScript("Missing combat loadout");
    const auto *holder = context.holder(attacker);
    if (!holder || holder->type != OBJECT_TYPE_CREATURE)
        throw UnsupportedScript("Missing combat equipment");
    const auto &owner = *holder;
    const auto &rules = *context.worksheets;
    AttackSetup setup;
    // HasRangedWeapon and ChooseWeaponSetRecord read the actual main
    // slot. GETITEMINEQUIPSLOT's bite override does not apply here.
    for (const auto &entry : owner.equipped) if (entry.set == owner.activeSet) {
        if (entry.slot == INVENTORY_SLOT_MAIN) setup.mainHand = entry.id;
        else if (entry.slot == INVENTORY_SLOT_OFFHAND) setup.offHand = entry.id;
    }
    std::optional<unsigned> appearance;
    if (auto actor = context.actorData(attacker)) appearance = actor->appearance;
    if (!appearance && context.appearance) appearance = context.appearance(attacker);
    if (!appearance) throw UnsupportedScript("Missing combat appearance");
    setup.humanoid = rules.text(2,int(*appearance),0xde80b418).find("combat_humanoid") != std::string::npos;
    if (setup.mainHand == ~0u) return setup;
    const auto base = inventory->items.at(setup.mainHand).base;
    const auto kind = rules.number(6,base,0x12a02374).value_or(0);
    setup.ranged = setup.humanoid && (kind == 5 || kind == 6);
    if (setup.ranged) setup.reach = rangedReach(rules,base);
    if (kind == 2) {
        if (rules.number(6,base,0xd5b0ae22) == (1u << INVENTORY_SLOT_MAIN))
            setup.style = WEAPONSTYLE_TWOHANDED;
        else if (setup.offHand == ~0u) setup.style = WEAPONSTYLE_SINGLE;
        else {
            const auto off = inventory->items.at(setup.offHand).base;
            const auto secondary = rules.number(6,off,0x12a02374).value_or(0);
            if (secondary == 3) setup.style = WEAPONSTYLE_SINGLE;
            else if (secondary == 2) setup.style = WEAPONSTYLE_DUAL;
        }
    }
    return setup;
}

float AttackSetup::approach(float personalSpaces) const
{
    return personalSpaces + (ranged ? reach : 1.2f);
}

bool AttackSetup::inStrikingReach(float personalSpaces, ScriptVector attacker, ScriptVector strikePoint)
{
    // CCCreature::InStrikingReach allows an extra metre after approach.
    // Use the same planar check at the end of a melee talent's windup.
    const float reach = personalSpaces + 1.2f;
    const auto x = attacker.x - strikePoint.x, y = attacker.y - strikePoint.y;
    return std::sqrt(y*y + x*x) <= reach + 1.f;
}

namespace {
void rankThreats(std::vector<ThreatEntry> &entries)
{
    std::sort(entries.begin(),entries.end(),[](const ThreatEntry &a, const ThreatEntry &b) {
        return a.total() > b.total();
    });
}
}
const ThreatEntry *ThreatTable::find(unsigned enemy) const
{
    for (const auto &entry : entries) if (entry.enemy == enemy) return &entry;
    return nullptr;
}
void ThreatTable::remove(unsigned enemy)
{
    for (auto it = entries.begin(); it != entries.end(); ++it) if (it->enemy == enemy) {
        entries.erase(it);
        break;
    }
}
void ThreatTable::adjust(unsigned enemy, float amount)
{
    // ForScript_UpdateThreatTable uses the count before insertion both
    // times. At five an equal/higher entry is accepted into slot six.
    // At six the original erases the sixth entry after sorting.
    const auto count = entries.size();
    auto it = std::find_if(entries.begin(),entries.end(),[=](const auto &e){ return e.enemy == enemy; });
    if (it != entries.end()) it->amount = std::max(it->amount + amount,0.f);
    else {
        if (count == 5 && amount < entries[4].total()) return;
        entries.push_back({enemy,std::max(amount,0.f),0.f});
    }
    rankThreats(entries);
    if (count > 5) entries.erase(entries.begin() + (count - 1));
}
void ThreatTable::tick(float change, ScriptVector observer,
                       const std::function<std::optional<ScriptVector>(unsigned)> &position)
{
    for (auto &entry : entries) {
        entry.amount = std::max(entry.amount + change,0.f);
        entry.proximity = 0.f;
        if (auto target = position(entry.enemy)) {
            const float x = observer.x - target->x, y = observer.y - target->y;
            const float distance = std::sqrt(x*x + y*y);
            if (distance < 60.f) entry.proximity = ((60.f - distance) / 60.f) * 100.f;
        }
    }
    rankThreats(entries);
}

void AttackState::setHand(unsigned hand, int result, const ScriptEffect *effect)
{
    if (!current) return;
    auto &record = hands.at(hand);
    record.target = current->target;
    record.result = result;
    if (result == COMBAT_RESULT_MISS || !effect || !effect->type) return;
    record.effectId = effect->id;
    // CCCombatData keeps the five most recent impact effects, including
    // those still travelling in projectiles after an attack completed.
    impacts.push_back(*effect);
    if (impacts.size() > 5) impacts.erase(impacts.begin());
}

std::optional<ScriptEffect> AttackState::takeImpact(unsigned id)
{
    auto it = std::find_if(impacts.begin(),impacts.end(),[=](const auto &e) { return e.id == id; });
    if (it == impacts.end()) return std::nullopt;
    auto value = std::move(*it);
    impacts.erase(it);
    return value;
}

std::optional<SwingResult> AttackState::swing(int style) const
{
    const int a = animationResult(hands[0].result), b = animationResult(hands[1].result);
    if ((!a && !b) || a == COMBAT_RESULT_DEATHBLOW || b == COMBAT_RESULT_DEATHBLOW)
        return std::nullopt;
    int mask = style == WEAPONSTYLE_DUAL ? int(usesHand(a)) | (int(usesHand(b)) << 1) : 3;
    return SwingResult{merge(a,b),mask};
}

std::optional<Signal> AttackState::impact(unsigned hand) const
{
    const auto &hit = hands.at(hand);
    if (hit.result == COMBAT_RESULT_INVALID) return std::nullopt;
    AreaEvent event{EVENT_TYPE_ATTACK_IMPACT,actor,{hit.result,int(hit.effectId)},hit.target,{actor,hit.target}};
    return Signal{actor,actor,std::move(event),0};
}

const AttackState *CombatState::find(unsigned actor) const
{
    auto it = actors.find(actor);
    return it == actors.end() ? nullptr : &it->second;
}

AttackState &CombatState::begin(const AttackOrder &order)
{
    require(order.attacker != ~0u && order.target != ~0u);
    auto &state = actors[order.attacker];
    require(!state.current);
    state.actor = order.attacker;
    state.target = order.target;
    state.current = order;
    return state;
}

void CombatState::finish(unsigned actor)
{
    auto &state = actors.at(actor);
    state.previous = state.current;
    state.current.reset();
    state.hands = {};
    state.attackDurationMs = state.aimLoopMs = 0;
    // EndShared resets hand records and timing. The last attack target
    // persists until ClearTargetIfGone, combat exit or another attack.
}

bool Cooldown::matches(int id, std::string_view item) const
{
    // Script item tags use ASCII. CooldownManager::Find compares them
    // case-insensitively, unlike inventory lookups by tag.
    if (id != ability || item.size() != tag.size()) return false;
    auto fold = [](char c){ return c >= 'A' && c <= 'Z' ? c + 'a' - 'A' : int(c); };
    for (size_t i = 0; i < item.size(); ++i) if (fold(tag[i]) != fold(item[i])) return false;
    return true;
}

float AttackState::remainingCooldown(int ability, std::string_view tag) const
{
    for (const auto &entry : cooldowns) if (entry.matches(ability,tag)) return entry.remaining;
    return 0;
}

void AttackState::setCooldown(int ability, std::string_view tag, float seconds)
{
    require(std::isfinite(seconds) && tag.size() <= 128);
    for (auto it=cooldowns.begin(); it!=cooldowns.end(); ++it) {
        if (!it->matches(ability,tag)) continue;
        if (seconds <= 0) cooldowns.erase(it);
        else it->remaining = it->duration = seconds;
        return;
    }
    if (seconds > 0) {
        require(cooldowns.size() < 1024);
        cooldowns.push_back({ability,std::string(tag),seconds,seconds});
    }
}

void CombatState::tickCooldowns(float seconds)
{
    require(seconds >= 0 && std::isfinite(seconds));
    for (auto &[id,actor] : actors) {
        auto &running = actor.cooldowns;
        running.erase(std::remove_if(running.begin(),running.end(),[seconds](Cooldown &entry) {
            entry.remaining -= seconds;
            return entry.remaining <= 0;
        }),running.end());
    }
}

void CombatState::validate(const CombatChanges &changes) const
{
    for (const auto &[id,state] : changes) {
        require(id != ~0u && state.actor == id && state.impacts.size() <= 5);
        require(!state.gore || (*state.gore >= 0 && *state.gore <= 1));
        require(state.cooldowns.size() <= 1024);
        for (const auto &entry : state.cooldowns)
            require(std::isfinite(entry.duration) && entry.remaining > 0 &&
                    entry.remaining <= entry.duration && entry.tag.size() <= 128);
        require(state.threat.entries.size() <= 6);
        for (const auto &e : state.threat.entries)
            require(std::isfinite(e.total()) && e.amount >= 0 && e.proximity >= 0 && e.proximity <= 100);
        const auto *before = find(id);
        require(bool(state.current) == bool(before && before->current));
        if (state.current)
            require(state.current->attacker == id && state.current->target == before->current->target);
    }
}

void CombatState::apply(const CombatChanges &changes)
{
    validate(changes);
    for (const auto &[id,state] : changes) actors[id] = state;
}
} // namespace dao::vita::campaign
