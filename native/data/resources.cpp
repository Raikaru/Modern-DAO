#include "resources.h"

#include <algorithm>
#include <fstream>
#include <limits>

namespace dao::data {
namespace {
constexpr size_t maxBytes = 512u << 20;

void require(bool ok, const std::string &why)
{
    if (!ok) throw std::runtime_error(why);
}

Bytes range(const fs::path &file, uint64_t offset, uint64_t size)
{
    require(size <= maxBytes, "Resource exceeds size limit");
    std::ifstream f(file, std::ios::binary);
    f.seekg(std::streamoff(offset));
    Bytes bytes(static_cast<size_t>(size));
    require(bool(f.read(reinterpret_cast<char *>(bytes.data()), std::streamsize(size))),
            "Cannot read " + file.filename().string());
    return bytes;
}

bool ends(const std::string &s, const std::string &suffix)
{
    return s.size() >= suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}
} // namespace

View View::sub(size_t offset, size_t count) const
{
    if (offset > size || count > size - offset)
        throw std::out_of_range("Invalid game data span");
    return {p ? p + offset : nullptr, count};
}

std::string View::ascii(size_t offset, size_t count) const
{
    const auto bytes = sub(offset, count);
    if (!count) return {};
    return {reinterpret_cast<const char *>(bytes.p), count};
}

std::string View::utf16(size_t offset, size_t units) const
{
    if (units > size / 2) throw std::out_of_range("Invalid UTF-16 length");
    const auto bytes = sub(offset, units * 2);
    std::string text;
    for (size_t i = 0; i < units; ++i) {
        Word cp = bytes.get<uint16_t>(2*i);
        if (!cp) break;
        if (cp >= 0xd800 && cp <= 0xdbff && i+1 < units) {
            const Word next = bytes.get<uint16_t>(2*i+2);
            if (next >= 0xdc00 && next <= 0xdfff) {
                cp = 0x10000 + ((cp - 0xd800) << 10) + (next - 0xdc00);
                ++i;
            }
        }
        if (cp >= 0xd800 && cp <= 0xdfff) cp = 0xfffd;
        if (cp < 128) text += char(cp);
        else {
            if (cp < 0x800) text += char(0xc0 | (cp >> 6));
            else {
                if (cp < 0x10000) text += char(0xe0 | (cp >> 12));
                else {
                    text += char(0xf0 | (cp >> 18));
                    text += char(0x80 | ((cp >> 12) & 63));
                }
                text += char(0x80 | ((cp >> 6) & 63));
            }
            text += char(0x80 | (cp & 63));
        }
    }
    return text;
}

std::string lower(std::string s)
{
    for (char &c : s) if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return s;
}

Bytes readFile(const fs::path &file) { return range(file, 0, fs::file_size(file)); }

void Installation::index(const fs::path &path)
{
    const uint64_t size = fs::file_size(path);
    if (size < 32) return;
    const auto header = range(path, 0, 32);
    const View h{header.data(), header.size()};
    if (h.utf16(0, 8) != "ERF V2.0") return;
    const Word count = h.word(16);
    const uint64_t tableBytes = uint64_t(count) * 72;
    require(count <= 1000000 && tableBytes + 32 <= size, "Bad ERF directory");
    const auto table = range(path, 32, tableBytes);
    const View data{table.data(), table.size()};
    for (size_t i = 0; i < count; ++i) {
        const auto entry = data.sub(i * 72, 72);
        const auto name = lower(entry.utf16(0, 32));
        const uint64_t offset = entry.word(64), bytes = entry.word(68);
        if (!bytes || name.empty()) continue;
        require(offset >= tableBytes + 32 && offset <= size && bytes <= size - offset, "Bad ERF entry");
        resources.insert_or_assign(name, Entry{path, offset, bytes});
    }
}

Installation::Installation(const fs::path &root)
{
    // Core and campaign archives are ordered deterministically. Apply
    // official numbered patches last. DLC and user overrides are separate.
    std::vector<fs::path> archives, patches;
    for (const auto &rel : {"packages/core", "modules/single player"}) {
        const auto base = root / rel;
        require(fs::is_directory(base), "Missing install directory " + std::string(rel));
        for (const auto &item : fs::recursive_directory_iterator(base)) {
            if (!item.is_regular_file()) continue;
            const auto &file = item.path();
            const auto extension = lower(file.extension().string());
            if (extension == ".arl") {
                resources.insert_or_assign(lower(file.filename().string()), Entry{file, 0, item.file_size()});
            } else if (extension == ".erf" || extension == ".rim") {
                const bool patch = lower(file.parent_path().filename().string()) == "patch";
                (patch ? patches : archives).push_back(file);
            }
        }
    }
    std::sort(archives.begin(), archives.end());
    std::sort(patches.begin(), patches.end());
    for (const auto &file : archives) index(file);
    for (const auto &file : patches) index(file);
}

bool Installation::contains(const std::string &name) const { return resources.count(lower(name)) != 0; }

Bytes Installation::read(const std::string &name) const
{
    const auto it = resources.find(lower(name));
    if (it == resources.end()) throw std::runtime_error("Missing game resource " + name);
    const auto &r = it->second;
    return range(r.archive, r.offset, r.size);
}

std::vector<std::string> Installation::list(const std::string &prefix, const std::string &extension) const
{
    std::vector<std::string> result;
    const auto key = lower(prefix), suffix = lower(extension);
    for (auto i = resources.lower_bound(key); i != resources.end() && i->first.compare(0, key.size(), key) == 0; ++i)
        if (ends(i->first, suffix)) result.push_back(i->first);
    return result;
}

Gff::Gff(Bytes data, std::string_view expected) : storage(std::move(data))
{
    const View all{storage.data(), storage.size()};
    require(all.ascii(0, 12) == "GFF V4.0PC  ", "Expected PC GFF V4.0");
    fileType = all.ascii(12, 4);
    require(expected.empty() || fileType == expected, "Unexpected GFF type " + fileType);
    const size_t count = all.word(20), base = all.word(24);
    const size_t end = 28 + count * 16;
    require(count && count <= 65535 && end <= base && base <= all.size, "Bad GFF structure table");
    body = all.sub(base, all.size - base);
    types.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        const View h = all.sub(28 + 16*i, 16);
        const size_t n = h.word(4), offset = h.word(8);
        require(!n || (offset >= end && offset <= base && n <= (base-offset)/12), "Bad GFF field table");
        Type type{h.ascii(0, 4), h.word(12), {}};
        for (size_t j = 0; j < n; ++j) {
            const auto f = all.sub(offset + j*12, 12);
            const Field field{f.word(4), f.word(8)};
            require(field.offset <= type.width, "GFF field outside structure");
            type.fields.emplace(f.word(0), field);
        }
        types.push_back(std::move(type));
    }
}

Gff::Record::Record(const Gff &file, size_t record, size_t at) : doc(file), index(record), offset(at)
{
    doc.body.sub(offset, type().width);
}

const Gff::Field &Gff::Record::field(Word key) const
{
    const auto &fields = type().fields;
    auto it = fields.find(key);
    if (it == fields.end())
        throw std::runtime_error("Missing " + type().tag + " field " + std::to_string(key));
    return it->second;
}

Word Gff::Record::number(Word key) const
{
    switch (kind(key)) {
    case 0: case 1: return get<uint8_t>(key);
    case 2: case 3: return get<uint16_t>(key);
    case 4: case 5: return get<Word>(key);
    default: throw std::runtime_error("Expected integer field");
    }
}

std::string Gff::Record::text(Word key) const
{
    require(kind(key) == 14, "Expected string field");
    const size_t at = get<Word>(key);
    if (at == nullRef) return {};
    return doc.body.utf16(at + 4, doc.body.word(at));
}

Gff::Localized Gff::Record::localized(Word key, size_t maxUnits) const
{
    // TlkString::ReadFromStruct stores the ID and an optional offset to a
    // UTF-16 list. An explicit empty string is distinct from a missing list.
    const auto &f = field(key);
    require(f.type == 17, "Expected localized string field");
    const auto value = raw().sub(f.offset, 8);
    Localized result;
    result.id = value.word(0);
    const size_t at = value.word(4);
    // Some SAVE records leave an absent optional text child at zero.
    // Zero addresses the root structure, never a child UTF-16 list.
    if (at != 0 && at != nullRef) {
        const size_t units = doc.body.word(at);
        require(units <= maxUnits, "Localized string exceeds limit");
        result.literal = doc.body.utf16(at + 4, units);
        result.hasLiteral = true;
    }
    return result;
}

Gff::Scalar Gff::Record::scalar(Word key) const
{
    const auto &f = field(key);
    require(f.type == 0x2000ffff, "Expected generic scalar reference");
    const auto descriptor = raw().sub(f.offset, 8);
    const Word type = descriptor.word(0);
    const size_t at = descriptor.word(4);
    switch (type) {
    case nullRef:
        require(at == nullRef, "Invalid unassigned scalar");
        return {};
    case 4: case 5: case 8:
        return {type, doc.body.word(at), {}};
    case 14:
        if (at == nullRef) return {type, 0, {}};
        return {type, 0, doc.body.utf16(at + 4, doc.body.word(at))};
    default:
        throw std::runtime_error("Unsupported generic scalar type");
    }
}

View Gff::Record::listData(Word key, size_t width) const
{
    const size_t at = get<Word>(key);
    if (at == nullRef) return {};
    const size_t count = doc.body.word(at);
    require(width && count <= doc.body.size / width, "Invalid list length");
    return doc.body.sub(at + 4, count * width);
}

View Gff::Record::blob(Word key) const
{
    require(kind(key) == 0x80000000, "Expected byte list");
    return listData(key, 1);
}

View Gff::Record::shorts(Word key) const
{
    require(kind(key) == 0x80000003, "Expected signed 16-bit list");
    return listData(key, sizeof(std::int16_t));
}

View Gff::Record::words(Word key) const
{
    require(kind(key) == 0x80000004, "Expected unsigned 32-bit list");
    return listData(key, sizeof(Word));
}

View Gff::Record::integers(Word key) const
{
    require(kind(key) == 0x80000005, "Expected signed 32-bit list");
    return listData(key, sizeof(std::int32_t));
}

View Gff::Record::floats(Word key) const
{
    require(kind(key) == 0x80000008, "Expected 32-bit float list");
    return listData(key, sizeof(float));
}

View Gff::Record::vectors(Word key) const
{
    require(kind(key) == 0x8000000a, "Expected 3D vector list");
    return listData(key, 3 * sizeof(float));
}

std::vector<std::string> Gff::Record::strings(Word key, size_t maxEntries, size_t maxUnits) const
{
    require(kind(key) == 0x8000000e, "Expected string list");
    const auto refs = listData(key, sizeof(Word));
    require(refs.size / sizeof(Word) <= maxEntries, "String list too long");
    std::vector<std::string> result;
    result.reserve(refs.size / sizeof(Word));
    for (size_t i = 0; i < refs.size; i += sizeof(Word)) {
        const size_t at = refs.word(i);
        if (at == nullRef) {
            result.emplace_back();
            continue;
        }
        const size_t units = doc.body.word(at);
        require(units <= maxUnits, "Excessive text in string list");
        maxUnits -= units;
        result.push_back(doc.body.utf16(at + sizeof(Word), units));
    }
    return result;
}

Gff::Record Gff::Record::child(Word key) const
{
    const auto &f = field(key);
    require((f.type & 0xc0000000u) == 0x40000000u, "Expected structure field");
    const size_t next = f.type & 0xffff;
    const bool ref = (f.type & 0x20000000u) != 0;
    if (!ref) raw().sub(f.offset, doc.types.at(next).width);
    return Record(doc, next, ref ? get<Word>(key) : offset + f.offset);
}

std::vector<Gff::Record> Gff::Record::children(Word key) const
{
    const Word t = kind(key);
    const Word index = t & 0xffff;
    const bool generic = index == 0xffff;
    const bool ref = (t & 0x20000000u) != 0;
    require((t & 0x80000000u) && (generic || (t & 0x40000000u)), "Expected structure list");
    const size_t width = generic ? 8 : ref ? 4 : doc.types.at(index).width;
    const auto list = listData(key, width);
    if (!list.size) return {};
    require(list.size / width <= 1000000, "Oversized structure list");
    std::vector<Record> result;
    result.reserve(list.size / width);
    for (size_t i = 0; i < list.size; i += width) {
        const auto next = generic ? list.word(i) & 0xffff : index;
        const size_t pos = ref ? list.word(i + (generic ? 4 : 0)) : size_t(list.p - doc.body.p) + i;
        if (pos != nullRef) result.emplace_back(doc, next, pos);
    }
    return result;
}
} // namespace dao::data
