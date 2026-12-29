#include "plots.h"
#include "pack_io.h"

namespace dao::vita::campaign {
namespace {
constexpr unsigned magic = 0x31505644; // DVP1
using binary::require;

PlotWords readFlags(binary::Reader &in)
{
    return {in.number(), in.number(), in.number(), in.number()};
}
} // namespace

const Plot *Plots::byResource(std::string_view name) const
{
    for (auto &[guid, plot] : definitions) if (plot.resource == name) return &plot;
    return nullptr;
}

const Plot *Plots::find(std::string_view key) const
{
    const auto it = definitions.find(key);
    return it != definitions.end() ? &it->second : byResource(key);
}

bool Plots::savedOnly(const std::string &guid, int flag, unsigned snapshot) const
{
    // PlotManager::Load retains words for saved add-in plots even when
    // the corresponding resource is no longer installed.
    if (snapshot == ~0u || unsigned(flag) >= 128) return false;
    const auto &save = saves.at(snapshot);
    const auto it = save.find(guid);
    return it != save.end() && (it->second[unsigned(flag) >> 5] & (1u << (unsigned(flag) & 31))) != 0;
}

bool Plots::stored(const Plot &plot, int flag, unsigned snapshot) const
{
    // PlotManager::GetStoredFlag uses four little-endian 32-bit words.
    // Higher numbered flags are evaluated by the plot's script.
    if (unsigned(flag) >= 128) return false;
    const auto *bits = &plot.initial;
    if (snapshot != ~0u) {
        const auto &save = saves.at(snapshot);
        const auto override = save.find(plot.guid);
        if (override != save.end()) bits = &override->second;
    }
    return ((*bits)[unsigned(flag) >> 5] & (1u << (unsigned(flag) & 31))) != 0;
}

binary::Bytes Plots::encode() const
{
    binary::Writer out;
    out.number(magic);
    out.count(definitions);
    for (auto &[guid, plot] : definitions) {
        require(guid == plot.guid);
        out.write(guid);
        out.write(plot.resource);
        out.write(plot.script);
        out.number(plot.name);
        out.number(plot.entryType);
        for (unsigned word : plot.initial) out.number(word);
        out.count(plot.flags);
        for (auto &[id, flag] : plot.flags) {
            out.number(id);
            out.write(flag.name);
            out.number(flag.reward);
        }
    }
    out.count(saves);
    for (auto &save : saves) {
        out.count(save);
        for (auto &[guid, words] : save) {
            out.write(guid);
            for (unsigned word : words) out.number(word);
        }
    }
    require(out.bytes.size() <= binary::maximumSize);
    return std::move(out.bytes);
}

Plots Plots::decode(const binary::Bytes &bytes)
{
    binary::Reader in{bytes};
    require(bytes.size() <= binary::maximumSize && in.number() == magic);
    Plots result;
    for (auto n = in.count(16384, 1); n; --n) {
        auto guid = in.text();
        require(guid.size() == 32 && guid.find_first_not_of("0123456789ABCDEFabcdef") == std::string::npos);
        auto [it, added] = result.definitions.try_emplace(guid);
        require(added);
        auto &plot = it->second;
        plot.guid = std::move(guid);
        plot.resource = in.text();
        plot.script = in.text();
        plot.name = int(in.number());
        plot.entryType = int(in.number());
        plot.initial = readFlags(in);
        for (auto k = in.count(16384); k; --k) {
            const auto id = in.number();
            PlotFlag flag{in.text(), int(in.number())};
            require(plot.flags.emplace(id, std::move(flag)).second);
        }
    }
    for (auto n = in.count(128); n; --n) {
        PlotSnapshot save;
        for (auto k = in.count(16384); k; --k) {
            auto guid = in.text();
            require(guid.size() == 32 &&
                    guid.find_first_not_of("0123456789ABCDEFabcdef") == std::string::npos);
            require(save.emplace(std::move(guid), readFlags(in)).second);
        }
        result.saves.push_back(std::move(save));
    }
    require(in.pos == bytes.size());
    return result;
}
} // namespace dao::vita::campaign
