#include "campaign/catalog.h"
#include "convert/gff3.h"
#include "data/resources.h"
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
using Columns = std::map<Word, Word>;

void require(bool valid, const char *why)
{
    if (!valid) throw std::runtime_error(why);
}

// GdaStore::Load indexes worksheet prefixes by ID. Individual parts may use
// different column positions. Resolve them by the engine's column hashes.
template<class F>
void rows(const Installation &game, const std::string &prefix, F visit)
{
    require(!prefix.empty(), "Empty GDA prefix");
    const auto parts = game.list(prefix, ".gda");
    require(!parts.empty(), "Missing GDA parts");
    for (const auto &name : parts) {
        const Gff table(game.read(name), "G2DA");
        Columns columns;
        Word key = G2DAColumn1;
        for (auto column : table.root().children(G2DAColumnList))
            columns.emplace(column.number(G2DAColumnHash), key++);
        for (auto row : table.root().children(G2DARowList))
            visit(row.number(columns.at(0x66fbc936)), row, columns);
    }
}

struct Rules {
    std::map<unsigned, unsigned> abilityTypes;
    float minClass{}, maxClass{};
    static constexpr unsigned classIndex = 0x1b; // CCCreatureStats::GetClass
};

Rules readRules(const Installation &game, Catalog &catalog)
{
    std::map<Word, std::string> worksheets;
    rows(game, "m2da_", [&](Word id, Gff::Record r, const Columns &c) {
        worksheets[id] = data::lower(r.text(c.at(0xabd5a48d)));
    });
    Rules rules;
    rows(game, worksheets.at(1), [&](Word id, Gff::Record r, const Columns &c) {
        rules.abilityTypes[id] = r.number(c.at(0xe1a8f4ea));
    });
    rows(game, worksheets.at(0x62), [&](Word id, Gff::Record r, const Columns &c) {
        if (id != Rules::classIndex) return;
        require(data::lower(r.text(c.at(0x12a02374))) == "simple" &&
                r.number(c.at(0x106ccdd5)) == 0, "Unexpected class property");
        rules.minClass = r.get<float>(c.at(0xb8f84387));
        rules.maxClass = r.get<float>(c.at(0x61d4debf));
    });
    require(rules.minClass < rules.maxClass, "Missing class property");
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
    member.followerState = int(row.number(SavegamePartyMembers));
    member.active = row.number(SavegameObjectActive) &&
        (member.followerState == ScriptConst::FOLLOWER_STATE_ACTIVE ||
         member.followerState == ScriptConst::FOLLOWER_STATE_LOCKEDACTIVE);

    const auto stats = row.child(SavegameCreatureStats);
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
    // The supplied rules read only CurrentClass. Other properties need
    // their own derived functions, modifiers or regeneration before use.
    for (auto p : stats.children(SavegameStatList)) {
        if (p.number(SavegameStatPropertyIndex) != Rules::classIndex) continue;
        const auto base = p.get<float>(SavegameStatPropertyBase);
        require(std::isfinite(base), "Invalid saved class");
        member.properties.push_back({Rules::classIndex, base, 0.f, -1.f,
                                     std::clamp(base, rules.minClass, rules.maxClass)});
    }
    require(member.properties.size() == 1, "Missing or ambiguous saved class");
    return member;
}

Snapshot readParty(const char *path, const Rules &rules)
{
    Gff file(data::readFile(path), "SAVE");
    const auto root = file.root();
    Snapshot result;
    result.party.push_back(readActor(root.child(SavegamePlayerchar).child(SavegamePlayerCharChar), rules));
    for (auto row : root.child(SavegamePartyList).children(SavegamePartyPoolMembers)) {
        if (!row.number(SavegameObjectActive) || !row.number(SavegamePartyMembers)) continue;
        result.party.push_back(readActor(row, rules));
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
    for (int i = 3; i < argc; ++i) pack.saves.push_back(readParty(argv[i], rules));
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
