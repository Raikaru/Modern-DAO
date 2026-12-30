#include "campaign/bank.h"
#include "campaign/plots.h"
#include "data/resources.h"
#include "Gff4/FieldIds.h"

#include <cstdio>
#include <set>

namespace dao::vita::campaign {
namespace {
using namespace Gff4::FieldId;
using data::Gff;

PlotWords flags(Gff::Record record, data::Word first)
{
    return {record.number(first), record.number(first+1), record.number(first+2), record.number(first+3)};
}

Plots collectPlots(const data::Installation &game)
{
    Plots result;
    for (auto &name : game.list("", ".plo")) {
        const Gff file(game.read(name), "PLTS");
        for (auto row : file.root().children(PlotPlots)) {
            Plot plot;
            plot.guid = row.text(PlotGuid);
            plot.resource = row.text(TemplateResRef);
            // PlotManager prefers a duplicate in its named .plo file.
            if (result.definitions.count(plot.guid) && data::lower(plot.resource) + ".plo" != name) continue;
            plot.script = row.text(PlotScript);
            plot.initial = flags(row, PlotFlags1);
            plot.entryType = int(row.number(PlotEntryType));
            if (plot.entryType==1 && row.has(PlotParentPlot)) plot.parent=row.text(PlotParentPlot);
            if (row.kind(PlotName) != 17) throw std::runtime_error("Invalid plot localization");
            plot.name = int(row.get<data::Word>(PlotName));
            for (auto flag : row.children(PlotFlags)) {
                const auto id = flag.number(PlotFlagID);
                PlotFlag value{flag.text(PlotFlagName), int(flag.number(PlotFlagReward))};
                if (plot.entryType==1) {
                    if (flag.has(PlotFlagJournal)) {
                        if (flag.kind(PlotFlagJournal)!=17)
                            throw std::runtime_error("Invalid quest localization");
                        value.journal=flag.get<data::Word>(PlotFlagJournal);
                    }
                    value.endsQuest=flag.has(PlotFlagEndsPlot) && flag.number(PlotFlagEndsPlot);
                }
                plot.flags.emplace(id,std::move(value));
            }
            result.definitions[plot.guid] = std::move(plot);
        }
    }
    return result;
}

PlotSnapshot collectSnapshot(const Plots &plots, const char *save)
{
    const Gff file(data::readFile(save), "SAVE");
    const auto manager = file.root().child(SavegamePartyList).child(SavegamePlotManager);
    std::set<std::string> seen;
    PlotSnapshot changed;
    for (auto row : manager.children(SavegamePlotList)) {
        auto guid = row.text(SavegamePlotGuid);
        if (!seen.insert(guid).second) throw std::runtime_error("Duplicate saved plot");
        const auto it = plots.definitions.find(guid);
        const auto bits = flags(row, SavegamePlotFlags1);
        if (it == plots.definitions.end() || it->second.initial != bits)
            changed.emplace(std::move(guid), bits);
    }
    return changed;
}

int collectBank(const data::Installation &game, const char *path)
{
    ScriptBank::Programs programs;
    for (const auto &name : game.list("", ".ncs"))
        programs.emplace(name.substr(0, name.size()-4), game.read(name));
    ScriptBank::write(path, programs);
    const ScriptBank bank(path);
    // Check that every indexed span recovers the exact selected resource.
    for (auto &[name, bytes] : programs) {
        auto entry = bank.load(name);
        if (!entry || entry->find(name) != bytes) throw std::runtime_error("Program bank mismatch");
    }
    std::printf("indexed=%zu bytecode=%u largest=%u\n", bank.count(), bank.bytes(), bank.largest());
    return 0;
}
} // namespace

int collectPlotData(int argc, char **argv)
{
    if (argc == 4 && std::string_view(argv[1]) == "--bank")
        return collectBank(data::Installation(argv[2]), argv[3]);
    if (argc < 3) {
        std::fprintf(stderr, "usage: dao_plot_collect GAME NEW_PRIVATE.dvp [SAVE.das ...]\n"
                             "       dao_plot_collect --bank GAME NEW_PRIVATE.dvs\n");
        return 2;
    }
    const data::Installation game(argv[1]);
    auto plots = collectPlots(game);
    for (int i = 3; i < argc; ++i) plots.saves.push_back(collectSnapshot(plots, argv[i]));
    const auto bytes = plots.encode();
    if (Plots::decode(bytes).encode() != bytes) throw std::runtime_error("Plot pack round trip");
    auto out = std::fopen(argv[2], "wbx");
    if (!out) throw std::runtime_error("Cannot create private plot pack");
    const auto written = std::fwrite(bytes.data(), 1, bytes.size(), out);
    if (std::fclose(out) || written != bytes.size()) throw std::runtime_error("Plot pack write failed");
    size_t total = 0, scripted = 0;
    for (auto &[guid, plot] : plots.definitions) {
        total += plot.flags.size();
        scripted += !plot.script.empty();
    }
    std::printf("definitions=%zu flags=%zu scripted=%zu snapshots=%zu bytes=%zu\n",
                plots.definitions.size(), total, scripted, plots.saves.size(), bytes.size());
    return 0;
}
} // namespace dao::vita::campaign

int main(int argc, char **argv) try
{
    return dao::vita::campaign::collectPlotData(argc, argv);
} catch (const std::exception &e) {
    std::fprintf(stderr, "%s\n", e.what());
    return 1;
}
