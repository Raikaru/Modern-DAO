#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace dao::vita::campaign {
using PlotWords = std::array<unsigned, 4>;
struct PlotFlag {
    std::string name;
    int reward{};
    unsigned journal{~0u};
    bool endsQuest{};
};
struct Plot {
    std::string guid, resource, script;
    int name{-1}, entryType{};
    PlotWords initial{};
    std::map<unsigned, PlotFlag> flags;
    std::string parent{};
    bool hasQuestData() const;
};
using PlotSnapshot = std::map<std::string, PlotWords>;
struct PlotChange {
    std::string guid;
    int flag;
    unsigned owner;
    bool previous, value;
};
struct Plots;
// One journal line. An orphan is a sub-quest whose parent quest is not
// open yet: it is remembered and stays hidden until the parent appears.
struct QuestEntry {
    std::string guid;
    unsigned flag{};
    bool completed{}, orphan{};
};
// Built from flag changes in the order they happen, following
// PlotManager::SetPlotFlag and Journal::UpdateEntry and CompletePlot.
// The highest set flag says nothing about which text is current.
struct QuestLog {
    std::vector<QuestEntry> entries; // oldest first
    void apply(const Plots &, const PlotChange &);
    const QuestEntry *find(std::string_view guid) const;
};

// Only low flags persist. Computed flags still produce notifications
// and script events, but never occupy bits in the four saved words.
struct PlotState {
    std::map<std::pair<std::string, int>, bool> values;
    QuestLog quests;
    // Without definitions only the flags are kept.
    void apply(const std::vector<PlotChange> &changes, const Plots *definitions = nullptr)
    {
        for (const auto &op : changes) {
            if (unsigned(op.flag) < 128) values[{op.guid,op.flag}] = op.value;
            if (definitions) quests.apply(*definitions,op);
        }
    }
};

// One shared table plus sparse overrides from local saves. Identity uses
// exact GUID spelling with PlotManager's resource-name fallback.
struct Plots {
    std::map<std::string, Plot, std::less<>> definitions;
    std::vector<PlotSnapshot> saves;
    // Many quest flags reference a string that is empty. The original
    // game ignores those, so drop them once the text tables are loaded.
    template<class HasText> void dropEmptyJournal(HasText hasText)
    {
        for (auto &[guid,plot] : definitions)
            for (auto &[id,flag] : plot.flags)
                if (flag.journal!=~0u && !hasText(flag.journal)) flag.journal=~0u;
    }
    const Plot *find(std::string_view key) const;
    const Plot *byResource(std::string_view name) const;
    bool savedOnly(const std::string &guid, int flag, unsigned snapshot) const;
    bool stored(const Plot &plot, int flag, unsigned snapshot = ~0u) const;
    std::vector<std::uint8_t> encode() const;
    static Plots decode(const std::vector<std::uint8_t> &bytes);
};
} // namespace dao::vita::campaign
