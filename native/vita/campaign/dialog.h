#pragma once

#include "resource_bank.h"

#include <memory>
#include <functional>
#include <optional>
#include <set>
#include <string_view>

namespace dao::vita::campaign {

struct DialogAction {
    std::string script, plot;
    int parameter{}, flag{-1};
    bool value{};
    bool empty() const { return script.empty() && plot.empty(); }
};

struct DialogSwitch {
    std::string actor;
    unsigned when{}; // 1,2 = activate on start,end. 3,4 = deactivate on start,end.
};

struct DialogLine {
    unsigned text{~0u}, icon{}, animation{}, language{}, visibility{};
    bool reply{}, ambient{}, skip{}, cut{}, fast{}, noVoice{}, stageHere{}, revert{};
    std::string speaker, listener, stage, slide;
    DialogAction condition, action;
    std::vector<unsigned> children;
    std::vector<DialogSwitch> switches;
};

// Lines contain string references, never a translated transcript. Fetch
// text from the language tables selected by the caller.
struct Dialog {
    std::string voiceBank;
    DialogAction end;
    std::vector<unsigned> starts;
    std::vector<DialogLine> lines;
    std::vector<std::uint8_t> encode() const;
    static Dialog decode(const std::vector<std::uint8_t> &bytes);
};

class DialogBank : public ResourceBank {
public:
    using Graphs = Entries;
    explicit DialogBank(std::string path) : ResourceBank(std::move(path), Format::dialog) {}
    std::shared_ptr<const Dialog> load(const std::string &name) const;
    static void write(const char *newFile, const Graphs &graphs)
    {
        writeEntries(newFile, graphs, Format::dialog);
    }
};

// The caller stages its world and script changes until the turn succeeds.
// Condition scripts and plot tests both run, in that order, even if the
// first test fails. Seen string IDs are shared across conversations.
class DialogHost {
public:
    virtual ~DialogHost() = default;
    virtual bool hasText(unsigned stringId) const = 0;
    virtual bool seen(unsigned stringId) const = 0;
    virtual void markSeen(unsigned stringId) = 0;
    virtual bool condition(const DialogAction &, bool ambient) = 0;
    virtual void action(const DialogAction &, bool ambient) = 0;
    virtual void activate(std::string_view actor, bool enabled) = 0;
};

struct DialogTurn {
    enum class Kind { begin, choose, finish };
    Kind kind = Kind::begin;
    std::optional<unsigned> startString;
    unsigned reply{~0u};
    std::function<bool(unsigned)> hasText;
    const std::set<unsigned> *history{};
};

struct AreaContext;
// The live area owns positions and activation. A lookup returns ~0u if
// the requested tag has no eligible instance, or the nearest object ID.
using DialogNearest = std::function<unsigned(unsigned origin, std::string_view tag, bool includeInactive)>;
unsigned dialogActor(const AreaContext &, std::string_view tag, bool includeInactive,
                     const DialogNearest &nearest);
unsigned dialogSpeaker(const AreaContext &, const DialogLine &, const DialogNearest &nearest);
unsigned dialogListener(const AreaContext &, const DialogLine &, unsigned other, const DialogNearest &nearest);

class Conversation {
public:
    // A continue entry is the empty reply fallback or a direct link to
    // the next NPC line. Other choices are authored line indices.
    static constexpr unsigned proceed = ~0u;
    explicit Conversation(std::shared_ptr<const Dialog> graph);
    void begin(DialogHost &, std::optional<unsigned> startString = {});
    void choose(DialogHost &, unsigned reply);
    void finish(DialogHost &);
    bool ended() const { return ended_; }
    bool ambient() const { return ambient_; }
    bool waitsForInput() const { return waits_; }
    unsigned current() const { return current_; }
    bool begun() const { return begun_; }
    const Dialog &graph() const { return *graph_; }
    const auto &used() const { return used_; }
    unsigned emptyReply() const { return empty_; }
    unsigned passed() const { return passed_; }
    const std::vector<unsigned> &choices() const { return choices_; }
    const DialogLine &line(unsigned index) const { return graph_->lines.at(index); }

private:
    std::shared_ptr<const Dialog> graph_;
    std::set<unsigned> used_;
    std::vector<unsigned> choices_;
    unsigned current_{proceed}, empty_{proceed}, passed_{};
    bool begun_{}, ended_{}, ambient_{}, waits_{};
    bool available(DialogHost &, unsigned id) const;
    unsigned first(DialogHost &, const std::vector<unsigned> &ids, bool replies) const;
    void switches(DialogHost &, bool ending) const;
    void use(DialogHost &, unsigned id);
    unsigned advance(DialogHost &, unsigned reply);
    void play(DialogHost &, unsigned line);
};
} // namespace dao::vita::campaign
