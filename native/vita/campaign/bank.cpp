#include "bank.h"
#include "pack_io.h"

#include <algorithm>
#include <cstdio>

namespace dao::vita::campaign {
namespace {
using binary::Bytes;
using binary::require;
struct CloseFile {
    void operator()(std::FILE *file) const { std::fclose(file); }
};
using File = std::unique_ptr<std::FILE, CloseFile>;
constexpr unsigned magic = 0x31535644; // DVS1
constexpr unsigned capacity = 64u << 20;
constexpr unsigned indexLimit = 2u << 20;
constexpr unsigned headerSize = 12;

Bytes read(std::FILE *file, unsigned offset, unsigned count)
{
    Bytes result(count);
    if (std::fseek(file, long(offset), SEEK_SET) ||
        std::fread(result.data(), 1, result.size(), file) != result.size())
        throw std::runtime_error("Incomplete campaign program bank");
    return result;
}

void checkEntry(const std::string &name, unsigned length)
{
    require(!name.empty() && name.size() <= 28 && length > 13 && length <= (1u << 20));
    require(name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-") == std::string::npos);
}
} // namespace

ScriptBank::ScriptBank(std::string path) : path_(std::move(path))
{
    File in(std::fopen(path_.c_str(), "rb"));
    if (!in) throw std::runtime_error("Cannot open campaign program bank");
    const auto header = read(in.get(), 0, headerSize);
    binary::Reader h{header};
    require(h.number() == magic);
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

std::shared_ptr<const Scripts> ScriptBank::load(std::string name) const
{
    for (auto &c : name) if (c >= 'A' && c <= 'Z') c += 'a'-'A';
    const auto it = index_.find(name);
    if (it == index_.end()) return {};
    File in(std::fopen(path_.c_str(), "rb"));
    if (!in) throw std::runtime_error("Cannot reopen campaign program bank");
    auto scripts = std::make_shared<Scripts>();
    auto bytes = read(in.get(), it->second.offset, it->second.length);
    scripts->add(std::move(name), std::move(bytes));
    return scripts;
}

void ScriptBank::write(const char *newFile, const Programs &programs)
{
    binary::Writer index;
    require(!programs.empty() && programs.size() <= 32768);
    index.count(programs);
    unsigned total = 0;
    for (auto &[name, program] : programs) {
        require(program.size() <= capacity - total);
        checkEntry(name, unsigned(program.size()));
        index.write(name);
        index.count(program);
        total += unsigned(program.size());
    }
    require(index.bytes.size() <= indexLimit);
    binary::Writer header;
    header.number(magic);
    header.count(index.bytes);
    header.number(total);
    File out(std::fopen(newFile, "wbx"));
    if (!out) throw std::runtime_error("Cannot create private campaign program bank");
    auto append = [&](const Bytes &b) {
        if (std::fwrite(b.data(), 1, b.size(), out.get()) != b.size())
            throw std::runtime_error("Campaign program bank write failed");
    };
    append(header.bytes);
    append(index.bytes);
    for (auto &[name, program] : programs) append(program);
    if (std::fclose(out.release())) throw std::runtime_error("Campaign program bank close failed");
}
} // namespace dao::vita::campaign
