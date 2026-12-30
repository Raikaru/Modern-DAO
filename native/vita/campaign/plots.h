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
// Only low flags persist. Computed flags still produce notifications
// and script events, but never occupy bits in the four saved words.
struct PlotState {
    std::map<std::pair<std::string, int>, bool> values;
    void apply(const std::vector<PlotChange> &changes)
    {
        for (const auto &op : changes)
            if (unsigned(op.flag) < 128) values[{op.guid,op.flag}] = op.value;
    }
};

// One shared table plus sparse overrides from local saves. Identity uses
// exact GUID spelling with PlotManager's resource-name fallback.
struct Plots {
    std::map<std::string, Plot, std::less<>> definitions;
    std::vector<PlotSnapshot> saves;
    const Plot *find(std::string_view key) const;
    const Plot *byResource(std::string_view name) const;
    bool savedOnly(const std::string &guid, int flag, unsigned snapshot) const;
    bool stored(const Plot &plot, int flag, unsigned snapshot = ~0u) const;
    std::vector<std::uint8_t> encode() const;
    static Plots decode(const std::vector<std::uint8_t> &bytes);
};
} // namespace dao::vita::campaign
