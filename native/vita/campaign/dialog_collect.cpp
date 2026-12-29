#include "campaign/dialog.h"
#include "data/resources.h"
#include "Gff4/FieldIds.h"

#include <cstdio>

namespace dao::vita::campaign {
namespace {
using namespace Gff4::FieldId;
using data::Gff;
using data::Word;

std::vector<unsigned> links(data::View list)
{
    std::vector<unsigned> ids;
    for (std::size_t at = 0; at < list.size; at += 4) ids.push_back(list.word(at));
    return ids;
}

DialogAction action(Gff::Record row)
{
    return {row.text(ConversationScript), row.text(ConversationPlotGuid),
            int(row.number(ConversationScriptParameter)), int(row.number(ConversationPlotFlag)),
            row.number(ConversationPlotTest) != 0};
}

Dialog collect(const Gff &file)
{
    const auto root = file.root();
    Dialog graph;
    graph.voiceBank = root.text(ConversationVOBank);
    graph.starts = links(root.words(ConversationStartingList));
    graph.end = action(root.child(ConversationEnd));
    for (auto row : root.children(ConversationLineList)) {
        if ((row.tag() != "NTRY" && row.tag() != "RPLY") || row.kind(ConversationLineText) != 17 ||
            row.kind(ConversationLineCut) != 0x2000ffff)
            throw std::runtime_error("Invalid conversation row");
        DialogLine line;
        line.reply = row.tag() == "RPLY";
        line.text = row.get<Word>(ConversationLineText);
        line.speaker = row.text(ConversationLineSpeaker);
        line.listener = row.text(ConversationLineListener);
        line.stage = row.text(ConversationStageName);
        line.slide = row.text(ConversationLineSlideShowTexture);
        line.visibility = row.number(ConversationLineVisibility);
        line.animation = row.number(ConversationLineAnimation);
        line.icon = row.number(ConversationLineIcon);
        line.language = row.number(ConversationLineGameLanguage);
        line.ambient = row.number(ConversationLineAmbient) != 0;
        line.skip = row.number(ConversationLineSkip) != 0;
        line.cut = row.get<std::array<Word,2>>(ConversationLineCut)[1] != data::nullRef;
        line.fast = row.number(ConversationLineFastPath) != 0;
        line.noVoice = row.number(ConversationLineNoVOIngame) != 0;
        line.stageHere = row.number(ConversationStageAtCurrentLocation) != 0;
        line.revert = row.number(ConversationLineRevertAnim) != 0;
        line.condition = action(row.child(ConversationLineCond));
        line.action = action(row.child(ConversationLineAction));
        line.children = links(row.words(ConversationLineChildrenList));
        for (auto item : row.children(ConversationLineActive))
            line.switches.push_back({item.text(ConversationKeyTag), item.number(ConversationValueTag)});
        graph.lines.push_back(std::move(line));
    }
    return graph;
}
} // namespace

int collectDialogues(int argc, char **argv)
{
    if (argc != 3) {
        std::fprintf(stderr, "usage: dao_dialog_collect GAME NEW_PRIVATE.dvc\n");
        return 2;
    }
    const data::Installation game(argv[1]);
    DialogBank::Graphs graphs;
    std::size_t lines = 0, edges = 0, actions = 0, gates = 0, starts = 0, switches = 0;
    for (const auto &name : game.list("", ".dlg")) {
        auto graph = collect(Gff(game.read(name), "CONV"));
        auto bytes = graph.encode();
        if (Dialog::decode(bytes).encode() != bytes) throw std::runtime_error("Dialog graph round trip");
        graphs.emplace(name.substr(0, name.size() - 4), std::move(bytes));
        lines += graph.lines.size();
        starts += graph.starts.size();
        actions += !graph.end.empty();
        for (const auto &line : graph.lines) {
            edges += line.children.size();
            actions += !line.action.empty();
            gates += !line.condition.empty();
            switches += line.switches.size();
        }
    }
    DialogBank::write(argv[2], graphs);
    const DialogBank bank(argv[2]);
    for (auto &[name, bytes] : graphs) {
        const auto graph = bank.load(name);
        if (!graph || graph->encode() != bytes) throw std::runtime_error("Dialog bank mismatch");
    }
    std::printf("graphs=%zu starts=%zu lines=%zu edges=%zu gates=%zu actions=%zu switches=%zu "
                "bytes=%u largest=%u\n", bank.count(), starts, lines, edges, gates, actions, switches,
                bank.bytes(), bank.largest());
    return 0;
}
} // namespace dao::vita::campaign

int main(int argc, char **argv) try
{
    return dao::vita::campaign::collectDialogues(argc, argv);
} catch (const std::exception &e) {
    std::fprintf(stderr, "%s\n", e.what());
    return 1;
}
