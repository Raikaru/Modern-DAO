#include "campaign/interaction.h"
#include "convert/gff3.h"
#include "tables.h"
#include "template_collect.h"
#include "utf.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <set>

namespace dao::vita::campaign {
namespace {
using namespace Gff4::FieldId;
using tables::Columns;
using data::Installation;
using data::Gff;
using data::Word;

PerceptionRules readPerception(const Installation &game, const Worksheets &tables)
{
    PerceptionRules result;
    auto scalar = [&](int table, int row, Word column) {
        const auto bits = tables.number(table,row,column).value_or(0);
        float value;
        std::memcpy(&value,&bits,sizeof(value));
        return value;
    };
    for (unsigned i=0; i<result.ranges.size(); ++i)
        result.ranges[i] = scalar(0x86,int(i),0x45bd822c);
    result.stealthIntervalMs = scalar(0x69,0xb,0x3fc13de1);
    for (auto file : game.list("",".utc")) {
        const auto source = game.read(file);
        const convert::Gff3 utc(source,"UTC V3.2");
        // The constructor supplies class 9 when the byte is absent.
        const auto cls = templates::number(utc.record(0),"PerceptionClass",9);
        file.resize(file.size()-4);
        if (cls < 0 || cls > 255 || !result.classes.emplace(file,std::uint8_t(cls)).second)
            throw std::runtime_error("Invalid UTC perception class");
    }
    return result;
}

void readStates(const Installation &game, Interactions &out, const std::string &name)
{
    if (name.empty() || out.states.count(name) || !game.contains(name + ".gda")) return;
    const Gff table(game.read(name + ".gda"), "G2DA");
    auto root = table.root();
    const auto columns = root.children(G2DAColumnList);
    const auto rows = root.children(G2DARowList);
    // PlaceableStateTable reads two leading columns, an animation column
    // per state, up to two action/result triples, then BlockVis.
    const auto block = std::find_if(columns.begin(), columns.end(),
        [](const auto &c) { return c.number(G2DAColumnHash) == 0x86a27132; });
    const auto column = std::size_t(block - columns.begin());
    const auto first = rows.size() + 2;
    if (block == columns.end() || column < first) return;
    const auto slots = std::min<std::size_t>(2, (column - first) / 3);
    auto &states = out.states[name];
    for (auto &row : rows) {
        InteractionState state{};
        for (std::size_t s = 0; s < slots; ++s) {
            auto field = Word(G2DAColumn1 + first + 3 * s);
            state[s] = {std::uint16_t(row.number(field)), std::uint16_t(row.number(field+1)),
                        std::uint16_t(row.number(field+2))};
        }
        states.push_back(state);
    }
}

void readTables(const Installation &game, Interactions &out)
{
    const auto names = tables::worksheets(game);
    // CCPlaceable::Load resolves the appearance row in worksheet 0x5d.
    tables::rows(game, names.at(0x5d), [&](Word id, Gff::Record row, const Columns &columns) {
        Appearance info{int(row.number(columns.at(0x5010edc3))),
                        data::lower(row.text(columns.at(0x9a320a51)))};
        readStates(game, out, info.table);
        out.appearances[id] = std::move(info);
    });
    for (const auto &[id,name] : names) {
        if (name.find("loadhints") == std::string::npos) continue;
        // GETM2DAROWS returns zero for a worksheet declared without parts.
        auto &ids = out.rowIds[int(id)];
        if (game.list(name, ".gda").empty()) continue;
        tables::rows(game, name, [&](Word row, Gff::Record, const Columns &) {
            ids.push_back(int(row));
        });
    }
}

// CCObject::ReadFields reads LocName first from the template, then from
// the placement. A present but empty placement supersedes its template.
std::optional<InstanceName> locName(const convert::Gff3 &file, Word record, const char *key="LocName")
{
    const auto fields = file.record(record);
    const auto it = fields.find(key);
    if (it == fields.end()) return {};
    if (it->second.word(0) != 12) throw std::runtime_error("Expected localized placement name");
    const std::size_t offset = it->second.word(8);
    const auto span = file.values.sub(offset+4,file.values.word(offset));
    InstanceName value{span.word(0),{}};
    if (span.word(4)) {
        const auto size = span.word(12);
        if (size > 2048) throw std::runtime_error("Placement name exceeds limit");
        detail::Text text;
        for (unsigned char ch : span.ascii(16,size)) {
            if (!ch) break;
            text.push(ch);
        }
        value.literal = text.take();
        value.ref = ~0u;
    }
    return value;
}

std::optional<std::int16_t> healthField(const convert::Gff3::Record &fields,const char *name)
{
    const auto it = fields.find(name);
    if (it == fields.end()) return {};
    if (it->second.word(0) != 3) throw std::runtime_error("Expected signed placeable health");
    return it->second.get<std::int16_t>(8);
}
std::optional<int> treasureField(const convert::Gff3::Record &fields,const char *name)
{
    const auto it=fields.find(name);
    if (it==fields.end()) return {};
    if (it->second.word(0)!=5) throw std::runtime_error("Expected signed placeable treasure field");
    return int(it->second.word(8));
}
void collectAreas(const Installation &game, const std::string &dir, Interactions &out)
{
    std::set<std::string> handlers{"trigger_core","placeable_core"};
    struct Labels {
        std::optional<InstanceName> name, popup;
        std::optional<std::int16_t> current, maximum;
        std::optional<int> rank, category;
    };
    std::map<std::string,Labels> templates;
    for (const auto &file : std::filesystem::directory_iterator(dir)) {
        if (!file.is_regular_file() || file.path().extension() != ".daw") continue;
        const auto name = file.path().stem().string();
        if (!game.contains(name + ".are")) throw std::runtime_error("Unknown area file");
        const auto area = world::Area::read(dir, name);
        out.areas.push_back(name);
        const auto bytes = game.read(name + ".are");
        const convert::Gff3 placements(bytes,"ARE V3.2");
        for (auto &obj : area.objects) {
            if (area.configuredLink(obj) && obj.script)
                handlers.insert(std::string(area.text(obj.script)));
            const bool creature = obj.type == world::Type::creature;
            const bool location = obj.type == world::Type::area;
            if (!creature && obj.type != world::Type::placeable && !location) continue;
            auto label = locName(placements,obj.record,location ? "Name" : "LocName");
            const bool placeable = obj.type == world::Type::placeable;
            auto popup = placeable ? locName(placements,obj.record,"LocPopupText") : std::nullopt;
            std::optional<std::int16_t> current, maximum;
            std::optional<int> rank, category;
            if (placeable) {
                const auto row = placements.record(obj.record);
                current = healthField(row,"Health");
                maximum = healthField(row,"MaxHealth");
                rank = treasureField(row,"Rank");
                category = treasureField(row,"TreasureCategory");
            }
            if (!location && (!label || (placeable && (!popup || !current || !maximum || !rank || !category))) &&
                obj.resource) {
                const auto fileName = std::string(area.text(obj.resource)) + (creature ? ".utc" : ".utp");
                auto [entry,fresh] = templates.try_emplace(fileName);
                if (fresh && game.contains(fileName)) {
                    const auto source = game.read(fileName);
                    const convert::Gff3 definition(source,creature ? "UTC V3.2" : "UTP V3.2");
                    entry->second.name = locName(definition,0);
                    if (placeable) {
                        entry->second.popup = locName(definition,0,"LocPopupText");
                        const auto row = definition.record(0);
                        entry->second.current = healthField(row,"Health");
                        entry->second.maximum = healthField(row,"MaxHealth");
                        entry->second.rank = treasureField(row,"Rank");
                        entry->second.category = treasureField(row,"TreasureCategory");
                    }
                }
                if (!label) label = entry->second.name;
                if (!popup) popup = entry->second.popup;
                if (!current) current = entry->second.current;
                if (!maximum) maximum = entry->second.maximum;
                if (!rank) rank = entry->second.rank;
                if (!category) category = entry->second.category;
            }
            // CCPlaceable starts at 0/0. LoadTemplate precedes ReadFields,
            // so an explicit zero on the placement overrides a live UTP.
            if (placeable) out.placeableHealth[name][obj.record] = {current.value_or(0),maximum.value_or(0)};
            if (placeable && (rank.value_or(0) || category.value_or(0)))
                out.placeableTreasure[name][obj.record] = {rank.value_or(0),category.value_or(0)};
            if (label && (!label->literal.empty() || (label->ref && label->ref != ~0u)))
                out.names[name].emplace(obj.record,std::move(*label));
            if (popup && (!popup->literal.empty() || (popup->ref && popup->ref != ~0u)))
                out.popupTexts[name].emplace(obj.record,std::move(*popup));
        }
    }
    if (out.areas.empty()) throw std::runtime_error("No converted areas");
    std::sort(out.areas.begin(), out.areas.end());
    for (const auto &handler : handlers)
        if (game.contains(handler + ".ncs")) out.scripts.add(handler, game.read(handler + ".ncs"));
}
} // namespace

int collectAreas(int argc, char **argv)
{
    if (argc != 4 && argc != 5) {
        std::fprintf(stderr, "usage: dao_interaction_collect GAME AREA_DIRECTORY NEW_PRIVATE.dva [RULES.dvg]\n");
        return 2;
    }
    const Installation game(argv[1]);
    Interactions pack;
    collectAreas(game, argv[2], pack);
    readTables(game, pack);
    if (argc == 5) {
        const Worksheets worksheets(argv[4]);
        pack.perception = readPerception(game,worksheets);
        templates::Collector items(game,worksheets);
        for (auto file : game.list("",".uti")) {
            file.resize(file.size()-4);
            pack.itemTemplates.emplace(file,items.definition(file));
        }
    }
    const auto bytes = pack.encode();
    if (Interactions::decode(bytes).encode() != bytes) throw std::runtime_error("Interaction pack round trip");
    auto file = std::fopen(argv[3], "wbx");
    if (!file) throw std::runtime_error("Cannot create a new private interaction pack");
    const auto written = std::fwrite(bytes.data(), 1, bytes.size(), file);
    if (std::fclose(file) || written != bytes.size()) throw std::runtime_error("Interaction pack write failed");
    std::printf("areas=%zu handlers=%zu appearances=%zu states=%zu hint_tables=%zu items=%zu creatures=%zu bytes=%zu\n",
                pack.areas.size(), pack.scripts.resources().size(), pack.appearances.size(),
                pack.states.size(), pack.rowIds.size(), pack.itemTemplates.size(),
                pack.perception ? pack.perception->classes.size() : 0, bytes.size());
    return 0;
}
} // namespace dao::vita::campaign

int main(int argc, char **argv) try
{
    return dao::vita::campaign::collectAreas(argc, argv);
} catch (const std::exception &e) {
    std::fprintf(stderr, "%s\n", e.what());
    return 1;
}
