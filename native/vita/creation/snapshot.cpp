#include "detail.h"
#include "../campaign/area.h"
#include "../campaign/pack_io.h"
#include "../world/area.h"
#include "Game/ScriptConstants.h"
#include <algorithm>

namespace dao::vita::creation {
namespace {
using detail::check;
constexpr unsigned profileMagic = 0x31515644; // DVQ1

float base(const campaign::Actor &actor, int id)
{
    for (const auto &value : actor.properties) if (value.id == id) return value.base;
    throw std::runtime_error("Incomplete creation property set");
}

void checkIdentity(const Rules &rules, const Profile &profile)
{
    const auto &id = profile.identity;
    check(rules.data && id.race == elf && id.background == dalish &&
          rules.data->classes.count(id.classId) && (id.gender == male || id.gender == female) &&
          detail::validName(id.name),"Invalid character identity");
    const auto &presets = rules.presets.at(id.gender-1);
    check(std::find(presets.begin(),presets.end(),id.preset) != presets.end(),"Invalid head preset");
    check(std::any_of(rules.voices.begin(),rules.voices.end(),[&](const auto &voice) {
        return id.soundset == voice.id && id.gender == voice.gender && voice.resource == profile.soundSet;
    }),"Invalid character voice");
}
} // namespace

void detail::captureStats(campaign::Actor &actor, const campaign::PropertyState &committed)
{
    using namespace ScriptConst;
    // Keep a private property view. Unwritten normal values use the UTC
    // template defaults. Fresh heroic and shared party counters start at
    // zero. A committed script write takes precedence in all three lists.
    auto state = committed;
    state.useTemplate(actor.id);
    campaign::AreaContext context;
    context.hero = actor.id;
    context.savedActor = [&](unsigned id) { return id == actor.id ? &actor : nullptr; };
    context.property = [](unsigned,int,int mode) { return mode == PROPERTY_VALUE_CURRENT ? -1.f : 0.f; };
    std::vector<campaign::SavedStat> saved;
    std::vector<campaign::Property> properties;
    for (int first : {0,1000,2000}) {
        for (int id = first+1; id < first+1000 && state.type(id) != PROPERTY_TYPE_INVALID; ++id) {
            const auto type = state.type(id);
            if (type == PROPERTY_TYPE_DERIVED) continue;
            const auto get = [&](int mode){ return state.get(context,{},actor.id,id,mode); };
            campaign::Property p{id,get(PROPERTY_VALUE_BASE),get(PROPERTY_VALUE_MODIFIER),
                                get(PROPERTY_VALUE_CURRENT),get(PROPERTY_VALUE_TOTAL)};
            properties.push_back(p);
            campaign::SavedStat field;
            field.list = campaign::SavedStat::List(first/1000);
            field.id = unsigned(id-first);
            field.base = p.base;
            if (type == PROPERTY_TYPE_ATTRIBUTE || type == PROPERTY_TYPE_DEPLETABLE)
                field.modifier = p.modifier;
            if (type == PROPERTY_TYPE_DEPLETABLE) {
                field.current = p.current;
                field.regen = state.regenerationRate(id,false,&actor);
                field.combatRegen = state.regenerationRate(id,true,&actor);
            }
            saved.push_back(field);
        }
    }
    actor.saved = std::move(saved);
    actor.properties = std::move(properties);
}

Result fromCampaign(const Rules &rules, const Draft &draft, const campaign::CreationState &state,
                    const campaign::PropertyState &properties)
{
    check(preview(rules,draft).ready(),"Invalid campaign creation input");
    Result result;
    result.identity = draft.identity;
    result.package = state.package;
    result.soundSet = state.soundSet;
    result.presetIds = state.presetIds;
    result.tacticPreset = state.tacticPreset;
    result.quickslots = state.quickslots;
    checkIdentity(rules,result);
    const auto origin = std::find_if(rules.origins.begin(),rules.origins.end(),[&](const auto &value) {
        return value.classId == draft.identity.classId;
    });
    check(origin != rules.origins.end(),"Missing Dalish campaign origin");
    result.origin = *origin;
    result.actor = state.actor;
    result.inventory = state.inventory;
    result.inventory.validate();
    detail::captureStats(result.actor,properties);
    const auto &actor = result.actor;
    check(actor.gender == draft.identity.gender && actor.race == draft.identity.race &&
          base(actor,27) == draft.identity.classId && base(actor,37) == draft.identity.background,
          "Campaign hero does not match the selected origin");
    return result;
}

campaign::Snapshot snapshot(const Result &result)
{
    const auto &inventory = result.inventory;
    const auto &actor = result.actor;
    inventory.validate();
    check(world::resourceName(result.origin.area) && actor.activeModals && !actor.saved.empty() &&
          inventory.holders.at(actor.id).shared == inventory.party,
          "Fresh hero is missing campaign state");
    campaign::Snapshot save;
    save.moduleId = inventory.module;
    save.areaId = inventory.area;
    save.partyId = inventory.party;
    save.area = result.origin.area;
    save.party.push_back(actor);
    auto &hero = save.party.front();
    hero.active = true;
    hero.followerState = ScriptConst::FOLLOWER_STATE_ACTIVE;
    save.controlled = save.leader = actor.id;
    save.pool.emplace();
    campaign::PoolMember member;
    member.id = actor.id;
    member.tag = actor.tag;
    member.active = true;
    member.followerState = hero.followerState;
    member.charType = 0; // default_player.utc has no CharType override
    save.pool->push_back(std::move(member));
    save.money = 0;
    save.autoLevelDefault = 0;
    save.seenLines.emplace();
    inventory.validateParty(save);
    return save;
}

// Saves keep unmodified Replay/DVI5 bytes for shared engine fields.
// This optional independent section carries only the creator's extra data.
Bytes encodeProfile(const Profile &value)
{
    campaign::binary::Writer out;
    out.number(profileMagic);
    out.number(0);
    const auto &id = value.identity;
    out.number(id.race);
    out.number(id.gender);
    out.number(id.classId);
    out.number(id.background);
    out.write(id.name);
    out.write(id.preset);
    out.number(id.soundset);
    out.write(value.soundSet);
    out.number(value.tacticPreset);
    out.count(value.presetIds);
    for (int preset : value.presetIds) out.number(preset);
    out.count(value.quickslots);
    for (const auto &[slot,key] : value.quickslots) {
        out.number(slot);
        out.number(key.ability);
        out.write(key.tag);
        out.write(key.resource);
    }
    check(out.bytes.size() <= 16384,"Character profile is too large");
    return std::move(out.bytes);
}

Profile decodeProfile(const Rules &rules, const Bytes &bytes)
{
    using campaign::binary::require;
    require(bytes.size() <= 16384);
    campaign::binary::Reader in{bytes};
    require(in.number() == profileMagic && in.number() == 0);
    Profile value;
    auto &id = value.identity;
    id.race = int(in.number());
    id.gender = int(in.number());
    id.classId = int(in.number());
    id.background = int(in.number());
    id.name = in.read<std::string>(128);
    id.preset = in.text();
    id.soundset = int(in.number());
    value.soundSet = in.text();
    checkIdentity(rules,value);
    value.tacticPreset = int(in.number());
    std::set<int> seen;
    for (auto n = in.count(256); n; --n) {
        const int preset = int(in.number());
        require(preset > 0 && seen.insert(preset).second);
        value.presetIds.push_back(preset);
    }
    for (auto n = in.count(50); n; --n) {
        const int slot = int(in.count(49));
        const int ability = int(in.number());
        auto tag = in.text();
        auto resource = in.text();
        require(ability > 0 && (resource.empty() || world::resourceName(resource)));
        require(value.quickslots.emplace(slot,campaign::CreationState::Quickslot{
                    ability,std::move(tag),std::move(resource)}).second);
    }
    require(in.pos == bytes.size());
    return value;
}
} // namespace dao::vita::creation
