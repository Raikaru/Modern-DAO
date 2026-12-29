#include "campaign/talk.h"
#ifdef DAO_TALK_REFERENCE
#include "data/resources.h"
#include "Gff4/FieldIds.h"
#endif

#include <chrono>
#include <cstdio>
#include <cstring>
#include <stdexcept>

namespace {
using dao::vita::campaign::TalkTables;
using Word = std::uint32_t;
using Bytes = std::vector<std::uint8_t>;

void check(bool ok)
{
    if (!ok) throw std::runtime_error("Unexpected talk-table test result");
}

struct File {
    std::string path;
    File(std::string name, const Bytes &data) : path(std::move(name))
    {
        auto *fp = std::fopen(path.c_str(), "wbx");
        check(fp != nullptr);
        auto n = std::fwrite(data.data(), 1, data.size(), fp);
        check(!std::fclose(fp) && n == data.size());
    }
    ~File() { std::remove(path.c_str()); }
};

void put(Bytes &bytes, Word offset, Word value)
{
    for (int i = 0; i < 4; ++i) bytes.at(offset+i) = std::uint8_t(value >> (8*i));
}

Bytes fixture(bool compressed)
{
    // Two structures. A single entry table followed by either a UTF-16
    // string crossing a page boundary or a bit stream crossing a word.
    const Word base = compressed ? 120 : 96;
    Bytes data(compressed ? base + 64 : 4108);
    std::memcpy(data.data(), "GFF V4.0PC  TLK V0.2", 20);
    put(data, 20, 2);
    put(data, 24, base);
    put(data, 32, compressed ? 3 : 1);
    put(data, 36, 60);
    put(data, 40, compressed ? 12 : 4);
    put(data, 48, 2);
    put(data, 52, base-24);
    put(data, 56, 8);
    auto field = [&](Word at, Word key, Word kind, Word offset) {
        put(data, at, key);
        put(data, at+4, kind);
        put(data, at+8, offset);
    };
    field(60, compressed ? 19006 : 19001, 0xc0000001u, 0);
    field(base-24, compressed ? 19004 : 19002, 4, 0);
    field(base-12, compressed ? 19005 : 19003, compressed ? 4 : 14, 4);
    if (!compressed) {
        put(data, base, 4);
        put(data, base+4, 1);
        put(data, base+8, 41);
        put(data, base+12, 4091-base);
        put(data, 4091, 5);
        put(data, 4095, 0x00e90043);
        put(data, 4099, 0xde00d83d);
    } else {
        field(72, 19007, 0x80000005u, 4);
        field(84, 19008, 0x80000004u, 8);
        put(data, base, 12);
        put(data, base+4, 32);
        put(data, base+8, 52);
        put(data, base+12, 2);
        put(data, base+16, 42);
        put(data, base+20, 32);
        put(data, base+24, 41);
        put(data, base+28, 31);
        put(data, base+32, 4);
        // Root 1. Zero is A, 11 is B and 10 ends the string.
        put(data, base+36, ~0u);
        put(data, base+40, ~66u);
        put(data, base+44, ~65u);
        put(data, base+48, 0);
        put(data, base+52, 2);
        put(data, base+56, 0);
        put(data, base+60, 7);
    }
    return data;
}

void synthetic(const std::string &directory)
{
    const auto suffix = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const auto prefix = directory + "/speech-" + suffix;
    const File plain(prefix + "-a", fixture(false)), compressed(prefix + "-b", fixture(true));
    for (auto mode : {TalkTables::Mode::paged, TalkTables::Mode::residentIndex}) {
        TalkTables tables;
        tables.add(plain.path, mode);
        tables.add(compressed.path, mode);
        check(tables.count() == 2 && tables.find(41) == "C\xc3\xa9\xf0\x9f\x98\x80" &&
              tables.find(42) == "B" && !tables.find(99) && !tables.find(~0u));
        auto reads = tables.pageReads();
        check(tables.find(42) == "B" && tables.pageReads() == reads);
        TalkTables order;
        order.add(compressed.path, mode);
        order.add(plain.path, mode);
        check(order.find(41) == "AB");
    }
    auto reject = [&](Bytes data) {
        const File bad(prefix + "-bad", data);
        try {
            TalkTables tables;
            tables.add(bad.path);
            tables.find(41);
        } catch (const std::exception &) { return; }
        throw std::runtime_error("Malformed talk table accepted");
    };
    for (unsigned i = 0; i < 16; ++i) {
        auto data = fixture(i % 2 != 0);
        data[i] ^= 1;
        reject(data);
    }
    for (auto offset : {24, 36, 56, 96, 100, 108, 4091}) {
        auto data = fixture(false);
        put(data, offset, ~1u);
        reject(data);
    }
    for (auto offset : {120+28, 120+32, 120+44, 120+52}) {
        auto data = fixture(true);
        put(data, offset, 0x40000000);
        reject(data);
    }
    auto loop = fixture(true);
    put(loop, 120+44, 1);
    put(loop, 120+48, 1);
    reject(loop);
}

#ifdef DAO_TALK_REFERENCE
void reference(const char *path)
{
    using namespace Gff4::FieldId;
    dao::data::Gff original(dao::data::readFile(path), "TLK ");
    TalkTables tables;
    tables.add(path, TalkTables::Mode::residentIndex);
    std::size_t count = 0, bytes = 0;
    for (auto row : original.root().children(TalkStringList)) {
        const auto id = row.number(TalkStringID);
        if (id == ~0u || row.get<Word>(TalkString) == ~0u) continue;
        const auto value = tables.find(id);
        check(value && *value == row.text(TalkString));
        ++count;
        bytes += value->size();
    }
    check(count > 0);
    std::printf("matched=%zu text_bytes=%zu cached_bytes=%zu page_reads=%llu\n", count, bytes,
                tables.cachedBytes(), static_cast<unsigned long long>(tables.pageReads()));
}
#endif
} // namespace

int main(int argc, char **argv) try
{
    if (argc < 2) return 2;
    synthetic(argv[1]);
#ifdef DAO_TALK_REFERENCE
    for (int i = 2; i < argc; ++i) reference(argv[i]);
#endif
    return 0;
} catch (const std::exception &e) {
    std::fprintf(stderr, "%s\n", e.what());
    return 1;
}
