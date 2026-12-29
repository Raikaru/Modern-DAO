#pragma once

// PC-side GFF4 extraction shared by party and area snapshots.
#include "item.h"
#include "convert/gff3.h"
#include "data/resources.h"
#include "Gff4/FieldIds.h"
#include "Game/ScriptConstants.h"

namespace dao::vita::campaign::saved {
inline bool present(const data::Gff::Record &row, unsigned key)
{
    return row.has(key) && (!(row.kind(key) & 0x20000000u) || row.get<unsigned>(key) != data::nullRef);
}

inline void templateDefaults(Actor &actor, const data::Installation &game)
{
    const auto name = data::lower(actor.resource) + ".utc";
    if (actor.resource.empty() || !game.contains(name)) return;
    const auto bytes = game.read(name);
    const convert::Gff3 file(bytes,"UTC V3.2");
    const auto root = file.record();
    actor.conversation.emplace();
    for (const auto *key : {"Conversation","DialogResRef"}) {
        const auto it = root.find(key);
        if (it == root.end()) continue;
        const auto field = it->second;
        if (field.word(0) != 11) throw std::runtime_error("Invalid template conversation");
        const auto at = std::size_t(field.word(8));
        actor.conversation = file.values.ascii(at+1, file.values.get<std::uint8_t>(at));
    }
    const auto field = root.find("Appearance Data");
    if (field == root.end()) return;
    if (field->second.word(0) != 14) throw std::runtime_error("Invalid template appearance");
    const auto appearance = file.record(field->second.word(8));
    if (!actor.appearance && appearance.count("Appearance_Type"))
        actor.appearance = appearance.at("Appearance_Type").get<std::uint16_t>(8);
    if (actor.gender < 0 && appearance.count("Gender"))
        actor.gender = appearance.at("Gender").get<std::uint8_t>(8);
}

inline Actor traits(data::Gff::Record row, const data::Installation &game)
{
    using namespace Gff4::FieldId;
    Actor member;
    member.id = row.number(ObjectID);
    if (row.has(SavegameObjectTag)) member.tag = row.text(SavegameObjectTag);
    if (row.has(TemplateResRef)) member.resource = row.text(TemplateResRef);
    if (member.tag.empty()) member.tag = member.resource;
    if (row.has(SavegameCreatureRace)) member.race = int(row.number(SavegameCreatureRace));
    if (row.has(Position) && row.kind(Position) == 10)
        member.position = row.get<std::array<float,3>>(Position);
    if (present(row, SavegameAppearance)) {
        const auto appearance = row.child(SavegameAppearance);
        if (appearance.has(SavegameAppearanceGender))
            member.gender = int(appearance.number(SavegameAppearanceGender));
        if (appearance.has(SavegameAppearanceType))
            member.appearance = appearance.number(SavegameAppearanceType);
    }
    if (row.has(SavegameCreatureStealth)) member.stealth = int(row.number(SavegameCreatureStealth));
    if (row.has(SavegameTeamID)) member.team = int(row.number(SavegameTeamID));
    if (row.has(SavegameObjectImmortal)) member.immortal = row.number(SavegameObjectImmortal) != 0;
    if (row.has(SavegameCanLevelUp)) member.canLevelUp = row.number(SavegameCanLevelUp) != 0;
    if (row.has(SavegamePartyMembers)) member.followerState = int(row.number(SavegamePartyMembers));
    member.active = member.followerState == ScriptConst::FOLLOWER_STATE_ACTIVE ||
                    member.followerState == ScriptConst::FOLLOWER_STATE_LOCKEDACTIVE;
    templateDefaults(member, game);
    return member;
}

template<class Accept>
void attributes(Actor &member, data::Gff::Record stats, const Accept &accept)
{
    using namespace Gff4::FieldId;
    if (stats.has(SavegameAutoLevelUp))
        member.autoLevel = int(std::int8_t(stats.number(SavegameAutoLevelUp)));
    if (stats.has(SavegameCreatureModalAbilityList)) {
        const auto list = stats.integers(SavegameCreatureModalAbilityList);
        auto &modals = member.activeModals.emplace();
        for (size_t i = 0; i < list.size; i += 4) modals.push_back(list.get<std::int32_t>(i));
    }
    // CCCreatureStats::Load assigns the three lists to ability types 1..3.
    unsigned type = 0;
    for (auto field : {SavegameTalentList, SavegameSpellList, SavegameSkillList}) {
        ++type;
        if (!stats.has(field)) continue;
        const auto list = stats.words(field);
        for (size_t i = 0; i < list.size; i += 4) {
            const auto ability = list.word(i);
            if (accept(ability, type)) member.abilities.push_back(int(ability));
        }
    }
    unsigned index = 0;
    for (auto field : {SavegameStatList, SavegameHeroicStatList, SavegameHeroicPartyStatList}) {
        const auto list = SavedStat::List(index++);
        if (!stats.has(field)) continue;
        for (data::Gff::Record row : stats.children(field)) {
            SavedStat value;
            value.list = list;
            value.id = row.number(SavegameStatPropertyIndex);
            if (row.has(SavegameStatPropertyBase)) value.base = row.get<float>(SavegameStatPropertyBase);
            if (row.has(SavegameStatPropertyModifier))
                value.modifier = row.get<float>(SavegameStatPropertyModifier);
            if (row.has(SavegameStatPropertyCurrent)) {
                value.current = row.get<float>(SavegameStatPropertyCurrent);
                value.regen = int(row.number(SavegameStatPropertyRegen));
                value.combatRegen = int(row.number(SavegameStatPropertyComRegen));
            }
            member.saved.push_back(value);
        }
    }
}
} // namespace dao::vita::campaign::saved
