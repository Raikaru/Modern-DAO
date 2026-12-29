#include "dialog.h"
#include "area.h"
#include "Game/ScriptConstants.h"
#include "pack_io.h"

#include <algorithm>

namespace dao::vita::campaign {
namespace {
using binary::require;
constexpr unsigned maxLines = 8192;
constexpr unsigned maxEdges = 65536;

void putAction(binary::Writer &writer, const DialogAction &action)
{
    writer.write(action.script);
    writer.write(action.plot);
    writer.number(unsigned(action.parameter));
    writer.number(unsigned(action.flag));
    writer.number(action.value);
}

DialogAction getAction(binary::Reader &reader)
{
    return {reader.text(), reader.text(), int(reader.number()), int(reader.number()), reader.count(1) != 0};
}
} // namespace

std::vector<std::uint8_t> Dialog::encode() const
{
    binary::Writer writer;
    writer.write(voiceBank);
    putAction(writer, end);
    writer.count(lines);
    auto putLinks = [&](const std::vector<unsigned> &ids) {
        writer.count(ids);
        for (unsigned id : ids) writer.number(id);
    };
    putLinks(starts);
    for (const auto &row : lines) {
        writer.number(row.text);
        writer.number(row.icon);
        writer.number(row.animation);
        writer.number(row.language);
        writer.number(row.visibility);
        writer.number(row.reply | row.ambient << 1 | row.skip << 2 | row.cut << 3 | row.fast << 4 |
                      row.noVoice << 5 | row.stageHere << 6 | row.revert << 7);
        writer.write(row.speaker);
        writer.write(row.listener);
        writer.write(row.stage);
        writer.write(row.slide);
        putAction(writer, row.condition);
        putAction(writer, row.action);
        putLinks(row.children);
        writer.count(row.switches);
        for (const auto &change : row.switches) {
            writer.write(change.actor);
            writer.number(change.when);
        }
    }
    return std::move(writer.bytes);
}

Dialog Dialog::decode(const std::vector<std::uint8_t> &bytes)
{
    require(bytes.size() <= (1u << 20));
    binary::Reader reader{bytes};
    Dialog graph;
    graph.voiceBank = reader.text();
    graph.end = getAction(reader);
    const unsigned size = reader.count(maxLines);
    unsigned edgesLeft = maxEdges;
    auto links = [&] {
        std::vector<unsigned> ids;
        const auto count = reader.count(edgesLeft);
        edgesLeft -= count;
        for (unsigned n = 0; n < count; ++n) {
            const unsigned id = reader.number();
            require(id < size);
            ids.push_back(id);
        }
        return ids;
    };
    graph.starts = links();
    require(size <= (bytes.size() - reader.pos) / 88u);
    graph.lines.resize(size);
    for (auto &row : graph.lines) {
        row.text = reader.number();
        row.icon = reader.number();
        row.animation = reader.number();
        row.language = reader.number();
        row.visibility = reader.number();
        const auto options = reader.count(255);
        row.reply = options & 1;
        row.ambient = options & 2;
        row.skip = options & 4;
        row.cut = options & 8;
        row.fast = options & 16;
        row.noVoice = options & 32;
        row.stageHere = options & 64;
        row.revert = options & 128;
        row.speaker = reader.text();
        row.listener = reader.text();
        row.stage = reader.text();
        row.slide = reader.text();
        row.condition = getAction(reader);
        row.action = getAction(reader);
        row.children = links();
        for (auto n = reader.count(1024); n; --n)
            row.switches.push_back({reader.text(), reader.number()});
    }
    require(reader.pos == bytes.size());
    return graph;
}

std::shared_ptr<const Dialog> DialogBank::load(const std::string &name) const
{
    const auto bytes = readEntry(name);
    if (bytes.empty()) return {};
    return std::make_shared<Dialog>(Dialog::decode(bytes));
}

unsigned dialogActor(const AreaContext &context, std::string_view tag, bool includeInactive,
                     const DialogNearest &nearest)
{
    if (tag == "OWNER") return context.owner.id;
    if (tag == "PLAYER") return context.leader;
    if (tag.size() > 9 && tag.substr(0,5) == "HENCH") {
        if (tag[5] == ':') {
            for (std::size_t i = 1; i < context.party.size(); ++i)
                if (context.party[i].tag == tag.substr(6)) return context.party[i].id;
            return ~0u;
        }
        unsigned slot = 0;
        for (char c : tag.substr(9)) {
            if (c < '0' || c > '9') break;
            slot = slot * 10u + unsigned(c - '0');
            if (slot >= context.party.size()) return ~0u;
        }
        if (slot < context.party.size() && context.party[slot].id != context.owner.id)
            return context.party[slot].id;
        return ~0u;
    }
    const auto origin = context.owner.type == ScriptConst::OBJECT_TYPE_CREATURE ?
                        context.owner.id : context.leader;
    if (tag.empty() || origin == ~0u) return ~0u;
    if (!nearest) throw UnsupportedScript("Missing dialog actor lookup");
    // CCObject::FindNearestByTag filters the query through ToIdentifier.
    std::string name;
    for (char c : tag) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '_') name += c;
        if (name.size() == 63) break;
    }
    return nearest(origin, name, includeInactive);
}

unsigned dialogSpeaker(const AreaContext &context, const DialogLine &line, const DialogNearest &nearest)
{
    const auto id = dialogActor(context, line.speaker, false, nearest);
    return id == ~0u ? context.owner.id : id;
}

unsigned dialogListener(const AreaContext &context, const DialogLine &line, unsigned other,
                        const DialogNearest &nearest)
{
    const auto id = dialogActor(context, line.listener, false, nearest);
    return id == ~0u ? other : id;
}

Conversation::Conversation(std::shared_ptr<const Dialog> graph) : graph_(std::move(graph))
{
    if (!graph_) throw std::invalid_argument("Missing dialog graph");
}

bool Conversation::available(DialogHost &host, unsigned id) const
{
    const auto &row = line(id);
    const bool allowed = row.condition.empty() || host.condition(row.condition, row.ambient);
    const bool seen = row.visibility == 2 && host.seen(row.text);
    return passed_ < 1000 && allowed && !seen && !used_.count(id);
}

unsigned Conversation::first(DialogHost &host, const std::vector<unsigned> &ids, bool replies) const
{
    for (auto id : ids)
        if (line(id).reply == replies && available(host, id)) return id;
    return proceed;
}

void Conversation::switches(DialogHost &host, bool ending) const
{
    for (const auto &change : line(current_).switches) {
        if (change.when == 1u + ending) host.activate(change.actor, true);
        if (change.when == 3u + ending) host.activate(change.actor, false);
    }
}

void Conversation::use(DialogHost &host, unsigned id)
{
    const auto &row = line(id);
    if (row.visibility == 2) host.markSeen(row.text);
    if (row.visibility == 1) used_.insert(id);
    if (!row.action.empty()) host.action(row.action, ambient_);
}

void Conversation::begin(DialogHost &host, std::optional<unsigned> startString)
{
    if (begun_) throw std::logic_error("Conversation already started");
    begun_ = true;
    unsigned id = proceed;
    if (startString) {
        for (unsigned i = 0; i < graph_->lines.size(); ++i)
            if (line(i).text == *startString) { id = i; break; }
    } else {
        id = first(host, graph_->starts, false);
    }
    play(host, id);
}

void Conversation::finish(DialogHost &host)
{
    if (!begun_ || ended_) return;
    ended_ = true;
    choices_.clear();
    current_ = proceed;
    waits_ = false;
    if (!graph_->end.empty()) host.action(graph_->end, ambient_);
}

unsigned Conversation::advance(DialogHost &host, unsigned reply)
{
    switches(host, true);
    if (ambient_) {
        reply = first(host, line(current_).children, true);
        if (reply == proceed) return proceed;
        // Conversation::Advance loops after selecting an ambient response.
        switches(host, true);
    }
    if (reply != proceed) use(host, reply);
    return first(host, line(reply == proceed ? current_ : reply).children, false);
}

void Conversation::choose(DialogHost &host, unsigned reply)
{
    if (std::find(choices_.begin(), choices_.end(), reply) == choices_.end())
        throw std::invalid_argument("Unavailable conversation choice");
    play(host, advance(host, reply == proceed ? empty_ : reply));
}

void Conversation::play(DialogHost &host, unsigned id)
{
    // Iterate skipped lines and empty replies without recursing on the
    // platform stack. Respect the original cap for cycles of silent lines.
    while (id != proceed) {
        current_ = id;
        const auto &row = line(id);
        choices_.clear();
        empty_ = proceed;
        waits_ = false;
        switches(host, false);
        if (ambient_ && !row.ambient) break;
        ambient_ = row.ambient;
        const bool shown = ambient_ ? host.hasText(row.text) :
                                      !row.skip && (row.cut || host.hasText(row.text));
        if (shown) passed_ = 0;
        else ++passed_;
        use(host, id);

        if (!ambient_) {
            for (auto next : row.children) {
                const auto &reply = line(next);
                if (!reply.reply || !available(host, next)) continue;
                if (host.hasText(reply.text)) choices_.push_back(next);
                else if (empty_ == proceed) empty_ = next;
            }
        }
        if (shown || !choices_.empty()) {
            if (choices_.empty()) {
                choices_.push_back(proceed);
                waits_ = !ambient_ && row.noVoice;
            }
            passed_ = 0;
            return;
        }
        if (!ambient_) ++passed_; // OfferReplies adds another pass on a silent line.
        id = advance(host, empty_);
    }
    finish(host);
}
} // namespace dao::vita::campaign
