#include "resource_bank.h"
#include "pack_io.h"

#include <algorithm>
#include <cstdio>
#include <memory>

namespace dao::vita::campaign {
namespace {
using binary::Bytes;
using binary::require;
struct CloseFile {
    void operator()(std::FILE *file) const { std::fclose(file); }
};
using File = std::unique_ptr<std::FILE, CloseFile>;
constexpr unsigned capacity = 64u << 20;
constexpr unsigned indexLimit = 2u << 20;
constexpr unsigned headerSize = 12;

Bytes read(std::FILE *file, unsigned offset, unsigned count)
{
    Bytes result(count);
    if (std::fseek(file, long(offset), SEEK_SET) ||
        std::fread(result.data(), 1, result.size(), file) != result.size())
        throw std::runtime_error("Incomplete campaign resource bank");
    return result;
}

void checkEntry(const std::string &name, unsigned length)
{
    require(!name.empty() && name.size() <= 28 && length > 13 && length <= (1u << 20));
    require(name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-") == std::string::npos);
}
} // namespace

ResourceBank::ResourceBank(std::string path, Format format) : path_(std::move(path))
{
    File in(std::fopen(path_.c_str(), "rb"));
    if (!in) throw std::runtime_error("Cannot open campaign resource bank");
    const auto header = read(in.get(), 0, headerSize);
    binary::Reader h{header};
    require(h.number() == unsigned(format));
    const auto size = h.count(indexLimit, 4);
    bytes_ = h.count(capacity, 1);
    require(std::fseek(in.get(), 0, SEEK_END) == 0 &&
            std::ftell(in.get()) == long(headerSize + size + bytes_));
    const auto index = read(in.get(), headerSize, size);
    binary::Reader r{index};
    unsigned pos = 0;
    for (auto n = r.count(32768, 1); n; --n) {
        auto name = r.text();
        const auto length = r.count(bytes_ - pos);
        checkEntry(name, length);
        require(index_.empty() || index_.rbegin()->first < name);
        index_.emplace(std::move(name), Span{headerSize + size + pos, length});
        largest_ = std::max(largest_, length);
        pos += length;
    }
    require(pos == bytes_ && r.pos == index.size());
}

Bytes ResourceBank::readEntry(std::string name) const
{
    for (auto &c : name) if (c >= 'A' && c <= 'Z') c += 'a'-'A';
    const auto it = index_.find(name);
    if (it == index_.end()) return {};
    File in(std::fopen(path_.c_str(), "rb"));
    if (!in) throw std::runtime_error("Cannot reopen campaign resource bank");
    return read(in.get(), it->second.offset, it->second.length);
}

void ResourceBank::writeEntries(const char *newFile, const Entries &entries, Format format)
{
    binary::Writer index;
    require(!entries.empty() && entries.size() <= 32768);
    index.count(entries);
    unsigned total = 0;
    for (auto &[name, contents] : entries) {
        require(contents.size() <= capacity - total);
        checkEntry(name, unsigned(contents.size()));
        index.write(name);
        index.count(contents);
        total += unsigned(contents.size());
    }
    require(index.bytes.size() <= indexLimit);
    binary::Writer header;
    header.number(unsigned(format));
    header.count(index.bytes);
    header.number(total);
    File out(std::fopen(newFile, "wbx"));
    if (!out) throw std::runtime_error("Cannot create private campaign resource bank");
    auto append = [&](const Bytes &b) {
        if (std::fwrite(b.data(), 1, b.size(), out.get()) != b.size())
            throw std::runtime_error("Campaign resource bank write failed");
    };
    append(header.bytes);
    append(index.bytes);
    for (auto &[name, contents] : entries) append(contents);
    if (std::fclose(out.release())) throw std::runtime_error("Campaign resource bank close failed");
}
} // namespace dao::vita::campaign
