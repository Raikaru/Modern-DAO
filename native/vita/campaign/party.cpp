#include "party.h"
#include "Game/ScriptConstants.h"

#include <algorithm>

namespace dao::vita::campaign {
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
    if (!context.hostility && snapshot.pool) context.hostility = &snapshot.hostility;
    context.groupMember = [&snapshot, other = std::move(other)](unsigned id) {
        if (snapshot.pool)
            for (auto &member : *snapshot.pool) if (member.id == id) return member.membership;
        if (other) return other(id);
        throw UnsupportedScript("Missing creature group membership");
    };
    context.hasAbility = [&snapshot](unsigned id, int ability) {
        for (const auto &member : snapshot.party) if (member.id == id)
            return std::find(member.abilities.begin(), member.abilities.end(), ability) != member.abilities.end();
        throw UnsupportedScript("Missing saved actor abilities");
    };
    context.modalActive = [&snapshot](unsigned id, int ability) {
        for (auto &member : snapshot.party) if (member.id == id && member.activeModals) {
            const auto &active = *member.activeModals;
            return std::find(active.begin(), active.end(), ability) != active.end();
        }
        throw UnsupportedScript("Missing active abilities in actor snapshot");
    };
    context.property = [&snapshot](unsigned actor, int id, int mode) -> float {
        for (auto &member : snapshot.party) if (member.id == actor)
            for (auto &prop : member.properties) if (prop.id == id) {
                switch (mode) {
                case ScriptConst::PROPERTY_VALUE_TOTAL: return prop.total;
                case ScriptConst::PROPERTY_VALUE_BASE: return prop.base;
                case ScriptConst::PROPERTY_VALUE_MODIFIER: return prop.modifier;
                case ScriptConst::PROPERTY_VALUE_CURRENT: return prop.current;
                }
            }
        throw UnsupportedScript("Missing property in actor snapshot");
    };
}
} // namespace dao::vita::campaign
