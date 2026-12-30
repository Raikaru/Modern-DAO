#include "party.h"
#include "Game/ScriptConstants.h"

#include <algorithm>

namespace dao::vita::campaign {
namespace {
void require(bool condition, const char *reason)
{
    if (!condition) throw UnsupportedScript(reason);
}

// CCCreature::JoinPartyInventory leaves worn equipment on the creature
// and moves the contents of its old backpack into the shared inventory.
void joinInventory(unsigned id, Snapshot &snapshot, Inventory &global, Inventory *placed)
{
    auto *source = global.holders.count(id) ? &global : placed;
    require(source && source->holders.count(id), "Missing recruit inventory");
    auto &holder = source->holders.at(id);
    require(holder.type == ScriptConst::OBJECT_TYPE_CREATURE && holder.shared == ~0u,
            "Invalid recruit inventory");
    require(!holder.money || snapshot.money.has_value(),"Missing party balance for recruit");
    InventoryChanges changes;
    for (auto *bag : {&holder.backpack,&holder.plot}) {
        for (auto item : *bag) {
            auto row = source->items.extract(item);
            require(!row.empty(), "Missing recruit item");
            global.insert(global.party,std::move(row.mapped()),changes);
        }
        bag->clear();
    }
    if (holder.money) {
        snapshot.money = int(unsigned(*snapshot.money) + unsigned(holder.money));
        holder.money = 0;
    }
    holder.shared = global.party;
    if (source != &global) {
        for (auto entry : holder.equipped) {
            auto row = source->items.extract(entry.id);
            require(!row.empty() && global.items.insert(std::move(row)).inserted,
                    "Invalid recruit equipment");
        }
        require(global.holders.insert(source->holders.extract(id)).inserted, "Duplicate recruit");
        source->templateActors.erase(id);
    }
    global.apply({},{},changes);
}

void leaveInventory(Actor actor, Inventory &global, Inventory *placed)
{
    const auto id = actor.id;
    require(placed && !placed->holders.count(id) && !placed->templateActors.count(id) &&
            global.holders.count(id), "Missing destination for departing companion");
    auto &holder = global.holders.at(id);
    holder.shared = ~0u;
    holder.tactics.emplace();
    for (auto entry : holder.equipped) {
        auto row = global.items.extract(entry.id);
        require(!row.empty() && placed->items.insert(std::move(row)).inserted,
                "Invalid departing equipment");
    }
    placed->holders.insert(global.holders.extract(id));
    actor.active = false;
    actor.followerState = ScriptConst::FOLLOWER_STATE_INVALID;
    placed->templateActors.emplace(id,std::move(actor));
}

void updateRoster(const PartyUpdate &update, Snapshot &snapshot, Inventory &global, Inventory *placed)
{
    require(!snapshot.party.empty() && !update.active.empty() &&
            update.active.front().id == snapshot.party.front().id, "Unsupported hero change");
    std::map<unsigned,Actor> actors;
    for (auto *list : {&snapshot.party,&snapshot.reserve})
        for (auto &actor : *list)
            require(actors.emplace(actor.id,std::move(actor)).second, "Duplicate party actor");
    auto pool = update.pool;
    std::vector<Actor> party, reserve;
    party.resize(update.active.size());
    std::set<unsigned> members;
    for (const auto &row : pool) {
        const auto id = row.id;
        require(id != ~0u && members.insert(id).second, "Duplicate pool member");
        if (!actors.count(id)) {
            auto found = update.recruits.find(id);
            require(found != update.recruits.end() && found->second.id == id, "Missing recruit");
            actors.emplace(id,found->second);
            joinInventory(id,snapshot,global,placed);
        }
        auto &actor = actors.at(id);
        actor.followerState = row.followerState;
        actor.active = row.active;
        auto slot = std::find_if(update.active.begin(),update.active.end(),
                                 [id](const Object &member) { return member.id == id; });
        require(row.active == (slot != update.active.end()), "Follower activity mismatch");
        if (row.active) party[slot - update.active.begin()] = std::move(actor);
        else reserve.push_back(std::move(actor));
        actors.erase(id);
    }
    require(party.size() + reserve.size() == members.size(), "Unregistered party member");
    for (auto &[id,actor] : actors) leaveInventory(std::move(actor),global,placed);
    snapshot.party = std::move(party);
    snapshot.reserve = std::move(reserve);
    snapshot.pool = std::move(pool);
    snapshot.leader = update.leader;
    snapshot.controlled = update.controlled;
    global.validate();
    global.validateParty(snapshot);
    if (placed) placed->validate();
}
} // namespace

void applyParty(const AreaEffects &effects, Snapshot &snapshot, Inventory &global, Inventory *placed)
{
    if (effects.partyUpdate) updateRoster(*effects.partyUpdate,snapshot,global,placed);
    for (const auto &[id,change] : effects.actorUpdates) {
        auto *inventory = global.holders.count(id) ? &global : placed;
        if (!inventory || !inventory->holders.count(id)) continue;
        auto &holder = inventory->holders.at(id);
        if (change.plot) holder.plotObject = *change.plot;
        if (holder.type != ScriptConst::OBJECT_TYPE_CREATURE) continue;
        if (change.bodyBagId) holder.bodyBagId = *change.bodyBagId;
        if (change.eventScript) holder.eventScript = *change.eventScript;
        if (change.statue) holder.statue = *change.statue;
        if (change.controllable) holder.controllable = *change.controllable;
        if (change.roam) holder.roam = *change.roam;
        if (change.rank) holder.rank = *change.rank;
        if (change.tactics) holder.tactics = *change.tactics;
        if (change.immortal || change.abilities || change.activeModals) {
            auto edit = [&update=change](Actor &actor) {
                if (update.immortal) actor.immortal = *update.immortal;
                if (update.abilities) actor.abilities = *update.abilities;
                if (update.activeModals) actor.activeModals = update.activeModals;
            };
            for (auto *list : {&snapshot.party,&snapshot.reserve})
                for (auto &actor : *list)
                    if (actor.id == id) edit(actor);
            auto actor = inventory->templateActors.find(id);
            if (actor != inventory->templateActors.end()) edit(actor->second);
        }
    }
}

void validatePartyUpdate(const AreaEffects &effects, const Snapshot &snapshot,
                         const Inventory &global, const Inventory *placed)
{
    if (!effects.partyUpdate) return;
    auto group = snapshot;
    auto items = global;
    std::optional<Inventory> local;
    if (placed) {
        local.emplace(*placed);
        local->apply(effects.templateIndestructible,effects.templateCapacities,
                     effects.templateInventoryChanges);
    }
    items.apply(effects.indestructible,effects.capacities,effects.inventoryChanges);
    applyParty(effects,group,items,local ? &*local : nullptr);
}

void bindParty(AreaContext &context, const Snapshot &snapshot, std::function<GroupMember(unsigned)> other)
{
    if (snapshot.party.empty()) throw std::invalid_argument("Missing campaign hero");
    context.party.clear();
    for (auto &member : snapshot.party) context.party.push_back({member.id, member.tag});
    auto resolve = [&](unsigned id) {
        if (id == ~0u) return snapshot.party.front().id;
        for (auto &member : snapshot.party) if (member.id == id) return id;
        throw std::invalid_argument("Unregistered party member");
    };
    context.hero = snapshot.party.front().id;
    context.leader = resolve(snapshot.leader);
    context.controlled = resolve(snapshot.controlled);
    context.selected = {context.controlled};
    context.pool = snapshot.pool ? &*snapshot.pool : nullptr;
    context.autoLevelDefault = snapshot.autoLevelDefault;
    if (!context.hostility && snapshot.pool) context.hostility = &snapshot.hostility;
    context.groupMember = [&snapshot, other = std::move(other)](unsigned id) {
        if (snapshot.pool)
            for (auto &member : *snapshot.pool) if (member.id == id) return member.membership;
        if (other) return other(id);
        throw UnsupportedScript("Missing creature group membership");
    };
    context.savedActor = [&snapshot](unsigned id) { return snapshot.findActor(id); };
    if (!context.money && snapshot.money) context.money = [&snapshot](unsigned id) {
        if (!snapshot.findActor(id)) throw UnsupportedScript("Missing non-party balance");
        return *snapshot.money;
    };
    context.hasAbility = [&snapshot](unsigned id, int ability) {
        if (const auto *member = snapshot.findActor(id))
            return std::find(member->abilities.begin(), member->abilities.end(), ability) != member->abilities.end();
        throw UnsupportedScript("Missing saved actor abilities");
    };
    context.modalActive = [&snapshot](unsigned id, int ability) {
        if (const auto *member = snapshot.findActor(id); member && member->activeModals) {
            const auto &active = *member->activeModals;
            return std::find(active.begin(), active.end(), ability) != active.end();
        }
        throw UnsupportedScript("Missing active abilities in actor snapshot");
    };
    context.property = [&snapshot](unsigned actor, int id, int mode) -> float {
        if (const auto *member = snapshot.findActor(actor)) {
            for (auto &prop : member->properties) if (prop.id == id) {
                switch (mode) {
                case ScriptConst::PROPERTY_VALUE_TOTAL: return prop.total;
                case ScriptConst::PROPERTY_VALUE_BASE: return prop.base;
                case ScriptConst::PROPERTY_VALUE_MODIFIER: return prop.modifier;
                case ScriptConst::PROPERTY_VALUE_CURRENT: return prop.current;
                }
            }
            // Reading a stored input requires no derived calculation.
            for (const auto &row : member->saved)
                if (row.list == SavedStat::List::ordinary && row.id == unsigned(id)) {
                    if (mode == ScriptConst::PROPERTY_VALUE_BASE && row.base) return *row.base;
                    if (mode == ScriptConst::PROPERTY_VALUE_MODIFIER && row.modifier) return *row.modifier;
                    if (mode == ScriptConst::PROPERTY_VALUE_CURRENT && row.current) return *row.current;
                }
        }
        throw UnsupportedScript("Missing property " + std::to_string(id) + "/" + std::to_string(mode));
    };
}
} // namespace dao::vita::campaign
