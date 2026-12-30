#include "wire.h"
#include "../campaign/utf.h"
#include <cmath>
#include <set>

namespace dao::vita::adventure::checkpoint {
namespace {
using wire::require;
using wire::Byte;
using wire::bits;
using wire::Writer;

constexpr auto crcTable()
{
    std::array<std::uint32_t,256> table{};
    for (unsigned i = 0; i < table.size(); ++i) {
        auto value = i;
        for (unsigned bit = 0; bit < 8; ++bit)
            value = value & 1 ? (value >> 1)^0xedb88320u : value >> 1;
        table[i] = value;
    }
    return table;
}

bool resource(std::string_view value)
{
    return !value.empty() && value.size() <= 32 &&
           value.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-") == value.npos;
}

void checkControls(const Controls &input)
{
    for (const float axis : {input.right,input.forward,input.lookX,input.lookY,input.zoom,
                             input.face.value_or(0)}) require(std::isfinite(axis));
}

unsigned buttons(const Controls &input)
{
    return unsigned(input.inspect) | (unsigned(input.reset)<<1) | (unsigned(input.order)<<2) |
           (unsigned(input.face.has_value())<<3);
}

std::array<float,6> axes(const Controls &input)
{
    return {input.right,input.forward,input.lookX,input.lookY,input.zoom,input.face.value_or(0)};
}

struct Record {
    std::array<Byte,wire::maxRecord> storage{};
    Writer out{storage.data(),unsigned(storage.size())};
    explicit Record(Byte kind) { out.byte(kind); }
};
} // namespace

bool Identity::operator==(const Identity &other) const
{
    return content == other.content && revision == other.revision && seed == other.seed;
}

Digest &Digest::bytes(const void *source,std::size_t size)
{
    static constexpr auto table = crcTable();
    const auto *p = static_cast<const Byte *>(source);
    for (std::size_t i = 0; i < size; ++i) value_ = (value_>>8)^table[Byte(value_^p[i])];
    return *this;
}
Digest &Digest::word(std::uint32_t value)
{
    const Byte encoded[]{Byte(value),Byte(value>>8),Byte(value>>16),Byte(value>>24)};
    return bytes(encoded,4);
}
Digest &Digest::scalar(float value) { return word(bits(value)); }
Digest &Digest::text(std::string_view value)
{
    require(value.size() <= 0xffffffffu);
    return word(std::uint32_t(value.size())).bytes(value.data(),value.size());
}

namespace wire {
void validate(const Identity &identity,const std::optional<creation::Draft> &draft)
{
    require((identity.content.size() == 32 || identity.content.size() == 64) &&
            identity.content.find_first_not_of("0123456789abcdef") == std::string::npos);
    if (!draft) return;
    const auto &id = draft->identity;
    require(id.race > 0 && id.gender > 0 && id.classId > 0 && id.background > 0 &&
            id.soundset > 0 && resource(id.preset) && !id.name.empty() && id.name.size() <= 128);
    for (unsigned char ch : id.name) require(ch >= 32 && ch != 127);
    std::wstring units;
    try { campaign::detail::appendUtf8(units,id.name); }
    catch (const std::runtime_error &) { throw FormatError(); }
    require(units.size() <= 32);
    for (const auto value : draft->spent) require(unsigned(value) <= 255);
    std::set<int> learned;
    for (const auto *list : {&draft->skills,&draft->talents}) {
        require(list->size() <= 16);
        for (int id : *list) require(id > 0 && learned.insert(id).second);
    }
}

void Pages::append(const Byte *source,unsigned count)
{
    require(count <= maxPayload-size);
    const auto needed = (size+count+pageBytes-1)/pageBytes;
    while (blocks.size() < needed) blocks.emplace_back(std::make_unique<Byte[]>(pageBytes));
    while (count) {
        auto n = std::min(count,pageBytes-size%pageBytes);
        std::memcpy(blocks[size/pageBytes].get()+size%pageBytes,source,n);
        source += n;
        size += n;
        count -= n;
    }
}
void Pages::copy(unsigned at,Byte *dest,unsigned count) const
{
    require(at <= size && count <= size-at);
    while (count) {
        auto n = std::min(count,pageBytes-at%pageBytes);
        std::memcpy(dest,blocks[at/pageBytes].get()+at%pageBytes,n);
        dest += n;
        at += n;
        count -= n;
    }
}
void Pages::word(unsigned at,unsigned value)
{
    require(at <= size && 4 <= size-at);
    for (unsigned shift = 0; shift < 32; shift += 8, ++at)
        blocks[at/pageBytes][at%pageBytes] = Byte(value >> shift);
}

unsigned decode(Reader &in,Controls &previous,Event &event)
{
    event = {};
    const auto tag = in.byte();
    if (tag < repeat) {
        const auto flags = in.byte();
        require(flags <= 15);
        const bool face = flags & 8;
        require(!(tag & 32) || face);
        require(!face || (tag & 32) || previous.face);
        auto values = axes(previous);
        for (unsigned i = 0; i < values.size(); ++i)
            if (tag & (1u << i)) values[i] = in.scalar();
        event.kind = Kind::tick;
        event.controls = {values[0],values[1],values[2],values[3],values[4],
                          bool(flags&1),bool(flags&2),bool(flags&4),{}};
        if (face) event.controls.face = values[5];
        checkControls(event.controls);
        previous = event.controls;
    } else if (tag == repeat) {
        event.kind = Kind::tick;
        event.controls = previous;
        const auto extra = in.word();
        require(extra > 0 && extra < maxTicks);
        return extra;
    } else if (tag == pause) {
        event.kind = Kind::pause;
    } else if (tag == key) {
        event.kind = Kind::key;
        event.key = in.byte();
        require(event.key < 6);
    } else if (tag == use || tag == attack) {
        event.kind = tag == use ? Kind::use : Kind::attack;
        event.index = in.word();
        if (tag == use) {
            event.slot = in.byte();
            require(event.slot < 2);
        }
        event.accepted = in.flag();
    } else if (tag == transition) {
        event.kind = Kind::transition;
        event.area = in.text();
        event.committed = in.flag();
        event.stamp = in.word();
        require(resource(event.area) || (!event.committed && event.area.empty()));
    } else throw FormatError();
    return 1;
}
} // namespace wire

Journal::Journal(Identity id,std::optional<creation::Draft> draft) : data(std::make_unique<Data>())
{
    wire::validate(id,draft);
    data->identity = std::move(id);
    data->draft = std::move(draft);
}
Journal::Journal(Journal &&) noexcept = default;
Journal &Journal::operator=(Journal &&) noexcept = default;
Journal::~Journal() = default;
const Identity &Journal::identity() const { return data->identity; }
const std::optional<creation::Draft> &Journal::draft() const { return data->draft; }
unsigned Journal::ticks() const { return data->count.ticks; }
unsigned Journal::legacyTicks() const { return data->legacyTicks; }
void Journal::finishLegacyReplay() { data->legacyTicks=ticks(); }
unsigned Journal::events() const { return data->count.events; }
unsigned Journal::bytes() const { return data->pages.size; }

void Journal::Data::limit(bool exceeded)
{
    if (overflowed || exceeded) {
        overflowed = true;
        throw std::length_error("Campaign checkpoint journal limit exceeded");
    }
}

void Journal::Data::append(const Writer &record)
{
    limit(record.pos > wire::maxPayload-pages.size);
    pages.append(record.data,record.pos);
    tail.tick = false;
    tail.run = wire::noRun;
    ++count.events;
}

void Journal::tick(const Controls &input)
{
    data->limit(ticks() >= maxTicks);
    checkControls(input);
    auto &tail = data->tail;
    const auto before = axes(tail.controls), now = axes(input);
    unsigned mask = 0;
    for (unsigned i = 0; i < 5; ++i)
        if (bits(before[i]) != bits(now[i])) mask |= 1u << i;
    if (input.face && (!tail.controls.face || bits(now[5]) != bits(before[5]))) mask |= 32;
    if (tail.tick && !mask && buttons(input) == buttons(tail.controls)) {
        if (tail.run == wire::noRun) {
            Record record(wire::repeat);
            record.out.word(1);
            data->append(record.out);
            tail.run = bytes()-4;
        } else {
            Byte raw[4];
            data->pages.copy(tail.run,raw,4);
            data->pages.word(tail.run,wire::Reader{raw,4}.word()+1);
            ++data->count.events;
        }
    } else {
        Record record{Byte(mask)};
        record.out.byte(buttons(input));
        for (unsigned i = 0; i < now.size(); ++i)
            if (mask & (1u << i)) record.out.word(bits(now[i]));
        data->append(record.out);
    }
    tail.tick = true;
    tail.controls = input;
    ++data->count.ticks;
}

void Journal::pause() { data->append(Record(wire::pause).out); }
void Journal::key(unsigned button)
{
    require(button < 6);
    Record record(wire::key);
    record.out.byte(button);
    data->append(record.out);
}
void Journal::use(unsigned index,unsigned slot,bool accepted)
{
    require(slot < 2);
    Record record(wire::use);
    record.out.word(index);
    record.out.byte(slot);
    record.out.byte(accepted);
    data->append(record.out);
}
void Journal::attack(unsigned index,bool accepted)
{
    Record record(wire::attack);
    record.out.word(index);
    record.out.byte(accepted);
    data->append(record.out);
}
void Journal::transition(std::string_view area,bool committed,std::uint32_t stamp)
{
    require(resource(area) || (!committed && area.empty()));
    Record record(wire::transition);
    record.out.text(area);
    record.out.byte(committed);
    record.out.word(stamp);
    data->append(record.out);
}

Cursor::Cursor(const Journal &input) : journal(input),length(input.events()) {}
bool Cursor::next(Event &event)
{
    if (length != journal.events()) throw std::logic_error("Checkpoint changed during replay");
    if (repeats) {
        --repeats;
        event = {};
        event.kind = Kind::tick;
        event.controls = controls;
        return true;
    }
    if (offset == journal.bytes()) return false;
    Byte data[wire::maxRecord];
    const auto n = std::min(wire::maxRecord,journal.bytes()-offset);
    journal.data->pages.copy(offset,data,n);
    wire::Reader in{data,n};
    repeats = wire::decode(in,controls,event)-1;
    offset += in.pos;
    return true;
}
} // namespace dao::vita::adventure::checkpoint
