#include "talk.h"
#include "Gff4/FieldIds.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <utility>

namespace dao::vita::campaign {
namespace {
using Word = std::uint32_t;
using namespace Gff4::FieldId;
constexpr Word none = ~Word(0), pageSize = 4096, maximumText = 1u << 20;

void check(bool valid)
{
    if (!valid) throw std::runtime_error("Invalid campaign talk table");
}

struct CloseFile {
    void operator()(std::FILE *file) const { std::fclose(file); }
};
// A single page access covers most probes. Unaligned fields and strings
// crossing pages use a checked copy without casting file bytes to structs.
class Pages {
    struct Page {
        Word base{none};
        std::uint64_t age{};
        std::array<unsigned char, pageSize> data{};
    };
    std::unique_ptr<std::FILE, CloseFile> file;
    mutable std::array<Page, 8> pages;
    mutable std::uint64_t clock{}, reads{};
    mutable std::size_t last{};
    Word length{};

    const Page &page(Word offset) const
    {
        const Word base = offset & ~(pageSize-1);
        if (pages[last].base != base) {
            std::size_t victim = 0;
            for (std::size_t i = 0; i < pages.size(); ++i) {
                if (pages[i].base == base) { victim = i; break; }
                if (pages[i].age < pages[victim].age) victim = i;
            }
            auto &p = pages[victim];
            if (p.base != base) {
                const auto count = std::min(pageSize, length-base);
                p.base = none;
                if (std::fseek(file.get(), long(base), SEEK_SET) ||
                    std::fread(p.data.data(), 1, count, file.get()) != count)
                    throw std::runtime_error("Talk table read failed");
                p.base = base;
                ++reads;
            }
            last = victim;
        }
        pages[last].age = ++clock;
        return pages[last];
    }
public:
    explicit Pages(const std::string &path) : file(std::fopen(path.c_str(), "rb"))
    {
        if (!file || std::fseek(file.get(), 0, SEEK_END)) throw std::runtime_error("Cannot open talk table");
        const long size = std::ftell(file.get());
        check(size >= 44 && size <= 512*1024*1024);
        length = Word(size);
    }
    void range(Word at, Word size) const { check(at <= length && size <= length-at); }
    void copy(Word at, unsigned char *dst, Word size) const
    {
        range(at, size);
        while (size) {
            auto &p = page(at);
            const auto start = at-p.base, count = std::min(size, pageSize-start);
            std::memcpy(dst, p.data.data()+start, count);
            dst += count;
            at += count;
            size -= count;
        }
    }
    Word word(Word at) const
    {
        unsigned char b[4];
        copy(at, b, 4);
        return b[0] | (Word(b[1]) << 8) | (Word(b[2]) << 16) | (Word(b[3]) << 24);
    }
    Word unit(Word at) const
    {
        unsigned char b[2];
        copy(at, b, 2);
        return b[0] | (Word(b[1]) << 8);
    }
    std::uint64_t pageReads() const { return reads; }
};

// Both the direct and Huffman encodings contain UTF-16 code units.
struct Text {
    std::string result;
    Word high{};
    void append(Word cp)
    {
        if (cp <= 0x7f) result += char(cp);
        else {
            if (cp <= 0x7ff) result += char(0xc0 | (cp >> 6));
            else {
                if (cp <= 0xffff) result += char(0xe0 | (cp >> 12));
                else {
                    result += char(0xf0 | (cp >> 18));
                    result += char(0x80 | ((cp >> 12) & 63));
                }
                result += char(0x80 | ((cp >> 6) & 63));
            }
            result += char(0x80 | (cp & 63));
        }
    }
    void push(Word unit)
    {
        if (high) {
            const Word start = std::exchange(high, 0);
            if (unit >= 0xdc00 && unit <= 0xdfff) {
                append(0x10000 + ((start-0xd800) << 10) + unit-0xdc00);
                return;
            }
            append(0xfffd);
        }
        if (unit >= 0xd800 && unit <= 0xdbff) high = unit;
        else append(unit >= 0xdc00 && unit <= 0xdfff ? 0xfffd : unit);
    }
    std::string take()
    {
        if (high) append(0xfffd);
        return std::move(result);
    }
};

struct Field { Word kind{none}, offset{}; };
struct List { Word start{}, count{}, width{}; };
struct Slot { Word id, offset; };
} // namespace

struct TalkTables::Table {
    Pages file;
    Word typeCount{}, body{};
    List slots, stream;
    Word idField{}, valueField{};
    std::vector<Slot> index;
    std::vector<Word> tree;

    Word structure(Word i) const
    {
        check(i < typeCount);
        return 28 + 16*i;
    }
    Field field(Word i, Word id) const
    {
        const auto desc = structure(i);
        const auto count = file.word(desc+4), table = file.word(desc+8), width = file.word(desc+12);
        check(count <= 4096 && table >= 28+16*typeCount && table <= body && count <= (body-table)/12);
        for (Word j = 0; j < count; ++j) {
            const auto at = table+12*j;
            if (file.word(at) != id) continue;
            const auto offset = file.word(at+8);
            check(offset <= width && 4 <= width-offset);
            return {file.word(at+4), offset};
        }
        return {};
    }
    List list(Field f, Word width) const
    {
        const Word offset = file.word(body + f.offset);
        if (offset == none) return {};
        check(offset <= none-body);
        const Word count = file.word(body + offset);
        const Word start = body + offset + 4;
        check(width && count <= (none-start)/width);
        file.range(start, count*width);
        return {start, count, width};
    }
    Slot readSlot(Word i) const
    {
        const Word at = slots.start+i*slots.width;
        return {file.word(at+idField), file.word(at+valueField)};
    }
    explicit Table(const std::string &path, Mode mode) : file(path)
    {
        unsigned char signature[16];
        file.copy(0, signature, 16);
        check(!std::memcmp(signature, "GFF V4.0PC  TLK ", 16));
        typeCount = file.word(20);
        body = file.word(24);
        check(typeCount && typeCount <= 65535 && body >= 28+16*typeCount);
        file.range(body, file.word(structure(0)+12));
        auto records = field(0, TalkStringList);
        const bool compressed = records.kind == none;
        if (compressed) records = field(0, HuffTalkStringList);
        check((records.kind & 0xffff0000u) == 0xc0000000u);
        const Word entry = records.kind & 0xffffu;
        slots = list(records, file.word(structure(entry)+12));
        check(slots.count <= (1u << 22));
        auto id = field(entry, compressed ? HuffTalkStringID : TalkStringID);
        auto value = field(entry, compressed ? HuffTalkStringBitOffset : TalkString);
        check(id.kind == 4 && value.kind == (compressed ? 4u : 14u));
        idField = id.offset;
        valueField = value.offset;
        if (compressed || mode == Mode::residentIndex) {
            index.reserve(slots.count);
            for (Word i = 0; i < slots.count; ++i) index.push_back(readSlot(i));
        }
        if (!compressed) return;
        std::sort(index.begin(), index.end(), [](Slot a, Slot b) { return a.id < b.id; });
        const auto nodes = field(0, HuffTalkStringHuffTree), bits = field(0, HuffTalkStringBitStream);
        check(nodes.kind == 0x80000005u || nodes.kind == 0x80000004u);
        check(bits.kind == 0x80000004u || bits.kind == 0x80000000u);
        const auto edges = list(nodes, 4);
        check(edges.count && !(edges.count & 1) && edges.count <= 131072);
        stream = list(bits, bits.kind == 0x80000004u ? 4 : 1);
        check(stream.count && (stream.count * stream.width) % 4 == 0);
        tree.reserve(edges.count);
        for (Word i = 0; i < edges.count; ++i) {
            const auto child = file.word(edges.start+4*i);
            check(child < edges.count/2 || ~child <= 0xffff);
            tree.push_back(child);
        }
    }

    std::string plain(Word offset) const
    {
        check(offset <= none-body);
        const auto n = file.word(body+offset);
        check(n <= maximumText);
        const Word start = body+offset+4;
        file.range(start, 2*n);
        Text text;
        for (Word i = 0; i < n; ++i) {
            auto u = file.unit(start+2*i);
            if (!u) break;
            text.push(u);
        }
        return text.take();
    }
    std::string huffman(Word bit) const
    {
        Text text;
        const auto root = Word(tree.size()/2-1);
        Word last = none, bits = 0;
        for (Word units = 0; units < maximumText; ++units) {
            Word node = root;
            for (unsigned depth = 0; ; ++depth) {
                check(depth < 64 && bit/32 < stream.count*stream.width/4);
                if (last != bit/32) {
                    last = bit/32;
                    bits = file.word(stream.start+4*last);
                }
                const auto child = tree[2*node + ((bits >> (bit%32)) & 1)];
                ++bit;
                if (child < tree.size()/2) { node = child; continue; }
                const auto unit = ~child;
                if (!unit) return text.take();
                text.push(unit);
                break;
            }
        }
        throw std::runtime_error("Unterminated talk-table string");
    }

    std::optional<std::string> find(Word id) const
    {
        if (id == none || !slots.count) return {};
        if (!tree.empty()) {
            const auto it = std::lower_bound(index.begin(), index.end(), id,
                [](Slot s, Word key) { return s.id < key; });
            if (it == index.end() || it->id != id || it->offset == none) return {};
            return huffman(it->offset);
        }
        // TlkFile::FindString uses unsigned arithmetic and linear probing.
        Word hash = id*0x8000u + ~id;
        hash = ((hash >> 12) ^ hash) * 5;
        hash = ((hash >> 4) ^ hash) * 0x809;
        Word slot = ((hash >> 16) ^ hash) % slots.count;
        for (Word n = 0; n < slots.count; ++n) {
            const auto record = index.empty() ? readSlot(slot) : index[slot];
            if (record.id == none) break;
            if (record.id == id) {
                if (record.offset == none) break;
                return plain(record.offset);
            }
            if (++slot == slots.count) slot = 0;
        }
        return {};
    }
};

TalkTables::TalkTables() = default;
TalkTables::~TalkTables() = default;
TalkTables::TalkTables(TalkTables &&) noexcept = default;
TalkTables &TalkTables::operator=(TalkTables &&) noexcept = default;

void TalkTables::add(const std::string &path, Mode mode)
{
    tables_.push_back(std::make_unique<Table>(path, mode));
}
std::optional<std::string> TalkTables::find(std::uint32_t id) const
{
    for (auto &table : tables_) if (auto result = table->find(id)) return result;
    return {};
}
std::size_t TalkTables::cachedBytes() const
{
    std::size_t total = 0;
    for (auto &table : tables_)
        total += sizeof(Table) + table->tree.capacity()*sizeof(Word) + table->index.capacity()*sizeof(Slot);
    return total;
}
std::uint64_t TalkTables::pageReads() const
{
    std::uint64_t total = 0;
    for (auto &table : tables_) total += table->file.pageReads();
    return total;
}
} // namespace dao::vita::campaign
