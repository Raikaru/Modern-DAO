#include "plots.h"
#include "pack_io.h"

namespace dao::vita::campaign {
namespace {
constexpr unsigned magic = 0x31505644; // DVP1
constexpr unsigned questData = 0x31545351; // QST1
using binary::require;

PlotWords readFlags(binary::Reader &in)
{
    return {in.number(), in.number(), in.number(), in.number()};
}
} // namespace

bool Plot::hasQuestData() const
{
    if (entryType!=1) return false;
    for (const auto &[id,flag] : flags)
        if (flag.journal!=~0u || flag.endsQuest) return true;
    return false;
}

namespace {
bool sameResource(std::string_view a, std::string_view b)
{
    auto lower=[](char c) { return c>='A' && c<='Z' ? char(c-'A'+'a') : c; };
    if (a.size()!=b.size()) return false;
    for (std::size_t i=0;i<a.size();++i) if (lower(a[i])!=lower(b[i])) return false;
    return true;
}

// A parent that is not itself a quest names a journal group.
const Plot *parentQuest(const Plots &plots, const Plot &plot)
{
    if (plot.parent.empty()) return nullptr;
    for (const auto &[guid,other] : plots.definitions)
        if (other.entryType==1 && sameResource(other.resource,plot.parent)) return &other;
    return nullptr;
}
} // namespace

const QuestEntry *QuestLog::find(std::string_view guid) const
{
    for (const auto &entry : entries) if (entry.guid==guid) return &entry;
    return nullptr;
}

void QuestLog::apply(const Plots &plots, const PlotChange &op)
{
    if (!op.value || op.previous) return;
    const auto *plot=plots.find(op.guid);
    if (!plot || plot->entryType!=1) return;
    const auto flag=plot->flags.find(unsigned(op.flag));
    if (flag==plot->flags.end()) return;
    const bool text=flag->second.journal!=0 && flag->second.journal!=~0u;
    const auto at=[&](const std::string &guid) {
        std::size_t i=0;
        while (i<entries.size() && entries[i].guid!=guid) ++i;
        return i;
    };
    auto index=at(plot->guid);
    if (index<entries.size() && entries[index].completed) return;

    const auto *parent=parentQuest(plots,*plot);
    const auto *listed=parent ? find(parent->guid) : nullptr;
    const bool open=!parent || (listed && !listed->orphan && !listed->completed);
    if (text) {
        const bool added=index==entries.size();
        if (added) entries.push_back({plot->guid,flag->first,false,!open});
        else {
            entries[index].flag=flag->first;
            if (open) entries[index].orphan=false;
        }
        // A quest that appears adopts the sub-quests waiting for it.
        if (open) for (auto &entry : entries) {
            if (!entry.orphan) continue;
            const auto *child=plots.find(entry.guid);
            if (child && sameResource(child->parent,plot->resource)) entry.orphan=false;
        }
    }
    if (!open || !flag->second.endsQuest || index==entries.size()) return;
    entries[index].completed=true;
    if (parent) return;
    // Ending a main quest closes everything under it. A second pass
    // picks up sub-quests of sub-quests whatever order they arrived in.
    for (bool changed=true;changed;) {
        changed=false;
        for (auto &entry : entries) {
            if (entry.completed || entry.orphan) continue;
            const auto *child=plots.find(entry.guid);
            const auto *above=child ? parentQuest(plots,*child) : nullptr;
            const auto *done=above ? find(above->guid) : nullptr;
            if (done && done->completed) entry.completed=changed=true;
        }
    }
}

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
    // Optional section after the last snapshot. Legacy packs retain their
    // exact bytes. Store string references only, in the existing flag order.
    unsigned count=0;
    for (const auto &[guid,plot] : definitions) count+=plot.hasQuestData();
    if (count) {
        out.number(questData);
        out.number(count);
        for (const auto &[guid,plot] : definitions) {
            if (!plot.hasQuestData()) continue;
            out.write(guid);
            out.write(plot.parent);
            out.count(plot.flags);
            for (const auto &[id,flag] : plot.flags) {
                out.number(id);
                out.number(flag.journal);
                out.number(flag.endsQuest);
            }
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
    if (in.pos!=bytes.size()) {
        require(in.number()==questData);
        for (auto n=in.count(unsigned(result.definitions.size()),1);n;--n) {
            auto it=result.definitions.find(in.text());
            require(it!=result.definitions.end());
            auto &plot=it->second;
            require(plot.entryType==1 && !plot.hasQuestData());
            plot.parent=in.text();
            require(in.number()==plot.flags.size());
            for (auto &[id,flag] : plot.flags) {
                require(in.number()==id);
                flag.journal=in.number();
                flag.endsQuest=in.count(1)!=0;
            }
            require(plot.hasQuestData());
        }
    }
    require(in.pos == bytes.size());
    return result;
}
} // namespace dao::vita::campaign
