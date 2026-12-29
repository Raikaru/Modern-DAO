#include "campaign/interaction.h"
#include "tables.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <set>

namespace dao::vita::campaign {
namespace {
using namespace Gff4::FieldId;
using tables::Columns;
using data::Installation;
using data::Gff;
using data::Word;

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

void collectAreas(const Installation &game, const std::string &dir, Interactions &out)
{
    std::set<std::string> handlers{"trigger_core","placeable_core"};
    for (const auto &file : std::filesystem::directory_iterator(dir)) {
        if (!file.is_regular_file() || file.path().extension() != ".daw") continue;
        const auto name = file.path().stem().string();
        if (!game.contains(name + ".are")) throw std::runtime_error("Unknown area file");
        const auto area = world::Area::read(dir, name);
        out.areas.push_back(name);
        for (auto &obj : area.objects)
            if (area.configuredLink(obj) && obj.script)
                handlers.insert(std::string(area.text(obj.script)));
    }
    if (out.areas.empty()) throw std::runtime_error("No converted areas");
    std::sort(out.areas.begin(), out.areas.end());
    for (const auto &handler : handlers)
        if (game.contains(handler + ".ncs")) out.scripts.add(handler, game.read(handler + ".ncs"));
}
} // namespace

int collectAreas(int argc, char **argv)
{
    if (argc != 4) {
        std::fprintf(stderr, "usage: dao_interaction_collect GAME AREA_DIRECTORY NEW_PRIVATE.dva\n");
        return 2;
    }
    const Installation game(argv[1]);
    Interactions pack;
    collectAreas(game, argv[2], pack);
    readTables(game, pack);
    const auto bytes = pack.encode();
    if (Interactions::decode(bytes).encode() != bytes) throw std::runtime_error("Interaction pack round trip");
    auto file = std::fopen(argv[3], "wbx");
    if (!file) throw std::runtime_error("Cannot create a new private interaction pack");
    const auto written = std::fwrite(bytes.data(), 1, bytes.size(), file);
    if (std::fclose(file) || written != bytes.size()) throw std::runtime_error("Interaction pack write failed");
    std::printf("areas=%zu handlers=%zu appearances=%zu states=%zu hint_tables=%zu bytes=%zu\n",
                pack.areas.size(), pack.scripts.resources().size(), pack.appearances.size(),
                pack.states.size(), pack.rowIds.size(), bytes.size());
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
