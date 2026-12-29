#include "campaign/catalog.h"
#include "tables.h"
#include "convert/gff3.h"
#include "data/resources.h"
#include "data/save_area.h"
#include "Game/ScriptConstants.h"
#include "Gff4/FieldIds.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <stdexcept>

namespace dao::vita::campaign {
namespace {
using namespace Gff4::FieldId;
using data::Gff;
using data::Installation;
using data::Word;
using tables::Columns;
using tables::rows;

void require(bool valid, const char *why)
{
    if (!valid) throw std::runtime_error(why);
}

struct Rules {
    std::map<unsigned, unsigned> abilityTypes;
    struct Definition { float lower, upper; bool depletable; };
    std::map<unsigned, Definition> limits;
    static constexpr unsigned classIndex = 0x1b; // CCCreatureStats::GetClass
};

Rules readRules(const Installation &game, Catalog &catalog)
{
    const auto worksheets = tables::worksheets(game);
    Rules rules;
    rows(game, worksheets.at(1), [&](Word id, Gff::Record r, const Columns &c) {
        rules.abilityTypes[id] = r.number(c.at(0xe1a8f4ea));
    });
    rows(game, worksheets.at(0x62), [&](Word id, Gff::Record r, const Columns &c) {
        const auto kind = data::lower(r.text(c.at(0x12a02374)));
        if ((kind != "simple" && kind != "attribute" && kind != "depletable") ||
            r.number(c.at(0x106ccdd5))) return;
        const float lo = r.get<float>(c.at(0xb8f84387));
        const float hi = r.get<float>(c.at(0x61d4debf));
        require(std::isfinite(lo) && std::isfinite(hi) && lo <= hi &&
                rules.limits.emplace(id, Rules::Definition{lo,hi,kind == "depletable"}).second,
                "Invalid or duplicate simple property");
    });
    require(rules.limits.count(Rules::classIndex) && rules.limits.count(ScriptConst::PROPERTY_SIMPLE_LEVEL),
            "Missing class or level property");
    // CCCreature::ForScript_CanUseItem selects exactly property kind 3.
    rows(game, worksheets.at(0x6b), [&](Word id, Gff::Record r, const Columns &c) {
        if (r.number(c.at(0x4fe5e973)) != 3) return;
        auto name = data::lower(r.text(c.at(0x75784cde)));
        require(catalog.scripts.try_emplace(id, name, game.read(name + ".ncs")).second,
                "Ambiguous scripted property");
    });
    require(!catalog.scripts.empty(), "No item scripts");
    return rules;
}

void readEquipment(const Installation &game, Catalog &catalog)
{
    for (const auto &resource : game.list("", ".uti")) {
        const auto bytes = game.read(resource);
        const convert::Gff3 item(bytes, "UTI V3.2");
        const auto root = item.record();
        auto field = root.find("PropertiesList");
        if (field == root.end()) continue;
        require(field->second.word(0) == 15, "Expected item property list");
        const auto start = size_t(field->second.word(8));
        const auto count = item.lists.word(start);
        require(count <= item.lists.size / 4, "Bad property count");
        const auto entries = item.lists.sub(start + 4, 4 * size_t(count));
        Equipment record;
        for (size_t i = 0; i < count; ++i) {
            const auto prop = item.record(entries.word(4 * i));
            // CCItem drops a record if either read returns the -1 default.
            if (!prop.count("PropertyID") || !prop.count("PropertyPower")) continue;
            const auto id = prop.at("PropertyID"), power = prop.at("PropertyPower");
            require(id.word(0) == 5 && power.word(0) == 5, "Expected item property integers");
            if (power.word(8) != data::nullRef && catalog.scripts.count(id.word(8)))
                record.restrictions.push_back(id.word(8));
        }
        if (!record.restrictions.empty()) {
            record.resource = resource;
            record.tag = item.text(root.at("Tag"));
            catalog.templates.push_back(std::move(record));
        }
    }
}

Actor readActor(Gff::Record row, const Rules &rules)
{
    Actor member;
    member.id = row.number(ObjectID);
    member.tag = row.text(SavegameObjectTag);
    if (member.tag.empty()) member.tag = row.text(TemplateResRef);
    member.race = int(row.number(SavegameCreatureRace));
    if (row.has(Position) && row.kind(Position) == 10)
        member.position = row.get<std::array<float, 3>>(Position);
    if (row.has(SavegameAppearance)) {
        const auto appearance = row.child(SavegameAppearance);
        if (appearance.has(SavegameAppearanceGender))
            member.gender = int(appearance.number(SavegameAppearanceGender));
    }
    if (row.has(SavegameCreatureStealth)) member.stealth = int(row.number(SavegameCreatureStealth));
    member.followerState = int(row.number(SavegamePartyMembers));
    member.active = member.followerState == ScriptConst::FOLLOWER_STATE_ACTIVE ||
                    member.followerState == ScriptConst::FOLLOWER_STATE_LOCKEDACTIVE;

    const auto stats = row.child(SavegameCreatureStats);
    if (stats.has(SavegameCreatureModalAbilityList)) {
        const auto list = stats.integers(SavegameCreatureModalAbilityList);
        auto &modals = member.activeModals.emplace();
        for (size_t i = 0; i < list.size; i += 4) modals.push_back(list.get<std::int32_t>(i));
    }
    // CCCreatureStats::Load assigns the three lists to ability types 1..3.
    unsigned type = 0;
    for (auto field : {SavegameTalentList, SavegameSpellList, SavegameSkillList}) {
        ++type;
        const auto list = stats.words(field);
        for (size_t i = 0; i < list.size; i += 4) {
            const auto ability = list.word(i);
            const auto found = rules.abilityTypes.find(ability);
            if (found != rules.abilityTypes.end() && found->second == type)
                member.abilities.push_back(int(ability));
        }
    }
    // Preserve sparse input fields, including the heroic and party lists.
    // Calculated totals require the original derived rules and effects.
    unsigned index = 0;
    for (auto field : {SavegameStatList, SavegameHeroicStatList, SavegameHeroicPartyStatList}) {
        const auto list = SavedStat::List(index++);
        if (!stats.has(field)) continue;
        for (auto row : stats.children(field)) {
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
    // CreatureProperties starts with zeroed definitions, then restores
    // sparse values in order. A zero engine link has no derived component.
    for (auto &[id, definition] : rules.limits) {
        Property p{int(id), 0, 0, definition.depletable ? 0.f : -1.f, 0};
        for (auto &row : member.saved) {
            if (row.list != SavedStat::List::ordinary || row.id != id) continue;
            if (row.base) p.base = *row.base;
            if (row.modifier) p.modifier = *row.modifier;
            if (row.current) p.current = *row.current;
        }
        p.total = std::clamp(p.base + p.modifier, definition.lower, definition.upper);
        member.properties.push_back(p);
    }
    return member;
}

Snapshot readParty(const char *path, const Rules &rules, const Installation &game)
{
    Gff file(data::readFile(path), "SAVE");
    const auto root = file.root();
    Snapshot result;
    const auto hero = root.child(SavegamePlayerchar).child(SavegamePlayerCharChar);
    const auto party = root.child(SavegamePartyList);
    result.party.push_back(readActor(hero, rules));
    result.leader = party.number(SavegamePartyLeader);
    result.controlled = party.number(SavegameSelectedCharacter);
    result.area = data::activeArea(root);
    if (party.has(SavegameMoney)) result.money = int(party.number(SavegameMoney));
    auto &seen = result.seenLines.emplace();
    if (party.has(SavegamePartySeenLines)) {
        const auto list = party.words(SavegamePartySeenLines);
        for (size_t i = 0; i < list.size; i += 4) seen.insert(list.word(i));
    }
    auto &pool = result.pool.emplace();
    auto add = [&](Gff::Record row) {
        auto tag = row.text(SavegameObjectTag);
        if (tag.empty()) tag = row.text(TemplateResRef);
        const unsigned id = row.number(ObjectID);
        const auto state = int(row.number(SavegamePartyMembers));
        // CCCreature::Load promotes active followers even if the saved
        // object was deactivating when the file was written.
        const bool active = state == ScriptConst::FOLLOWER_STATE_ACTIVE ||
                            state == ScriptConst::FOLLOWER_STATE_LOCKEDACTIVE;
        unsigned links = 0;
        bool summoned = false;
        if (row.has(SavegameEffectList)) {
            for (auto effect : row.children(SavegameEffectList)) {
                if (effect.number(SavegameEffectType) != 0x3f1) continue;
                ++links;
                const auto objects = effect.child(SavegameDataarray).words(SavegameDataarrayOID);
                require(objects.size >= 8, "Malformed summon effect");
                summoned = objects.word(0) != id;
            }
        }
        pool.push_back({{id, std::move(tag)}, state, active || row.number(SavegameObjectActive) != 0,
                        links == 1 && summoned, {row.number(SavegameGroupID)}});
        auto &member = pool.back();
        const auto resource = data::lower(row.text(TemplateResRef)) + ".utc";
        if (game.contains(resource)) {
            const auto bytes = game.read(resource);
            const auto fields = convert::Gff3(bytes, "UTC V3.2").record();
            const auto ct = fields.find("CharType");
            member.charType = ct == fields.end() ? 0u : ct->second.get<std::uint8_t>(8);
        }
        if (row.has(SavegamePartyMemberSubstate)) member.substate = int(row.number(SavegamePartyMemberSubstate));
        if (row.has(SavegamePartyMemberLocked)) member.locked = row.number(SavegamePartyMemberLocked);
        if (row.has(SavegamePartyMemberFollow)) member.followLeader = row.number(SavegamePartyMemberFollow);
        if (row.has(SavegameNonPartyMembers)) member.nonPartyFollower = row.number(SavegameNonPartyMembers);
    };
    const auto campaign = root.child(SavegameCampaign);
    for (auto row : campaign.children(SavegameGroupList)) {
        const auto group = row.number(SavegameGroupID);
        const auto values = row.words(SavegameGroupHostiles);
        for (size_t i = 0; i < values.size; i += 4)
            result.hostility.set(group, values.word(i), 1);
    }
    add(hero); // CCParty::Save stores the hero separately from the pool list.
    for (auto row : party.children(SavegamePartyPoolMembers)) {
        add(row);
        const auto &member = pool.back();
        if (member.active && (member.followerState == ScriptConst::FOLLOWER_STATE_ACTIVE ||
                              member.followerState == ScriptConst::FOLLOWER_STATE_LOCKEDACTIVE))
            result.party.push_back(readActor(row, rules));
        else result.reserve.push_back(readActor(row, rules));
    }
    return result;
}
} // namespace

int collect(int argc, char **argv)
{
    if (argc < 4) {
        std::fprintf(stderr, "usage: dao_item_collect GAME NEW_PRIVATE.dvi SAVE.das [SAVE.das ...]\n");
        return 2;
    }
    Installation game(argv[1]);
    Replay pack;
    const auto rules = readRules(game, pack.catalog);
    readEquipment(game, pack.catalog);
    for (int i = 3; i < argc; ++i) pack.saves.push_back(readParty(argv[i], rules, game));
    const auto bytes = pack.encode();
    require(Replay::decode(bytes).encode() == bytes, "Item replay round trip failed");
    auto *file = std::fopen(argv[2], "wbx");
    require(file, "Cannot create private pack, use a new path");
    const auto written = std::fwrite(bytes.data(), 1, bytes.size(), file);
    require(!std::fclose(file) && written == bytes.size(), "Item pack write failed");
    std::printf("installation_scripts=%zu item_rules=%zu restricted_templates=%zu snapshots=%zu bytes=%zu\n",
                game.list("", ".ncs").size(), pack.catalog.scripts.size(),
                pack.catalog.templates.size(), pack.saves.size(), bytes.size());
    return 0;
}
} // namespace dao::vita::campaign

int main(int argc, char **argv) try
{
    return dao::vita::campaign::collect(argc, argv);
} catch (const std::exception &e) {
    std::fprintf(stderr, "%s\n", e.what());
    return 1;
}
