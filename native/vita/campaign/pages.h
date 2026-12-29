#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <string>

namespace dao::vita::campaign::detail {
struct CloseFile {
    void operator()(std::FILE *file) const { std::fclose(file); }
};
// A single page access covers most probes. Unaligned fields and strings
// crossing pages use a checked copy without casting file bytes to structs.
class Pages {
    using Word = std::uint32_t;
    static constexpr Word none = ~Word(0), pageSize = 4096;
    static void check(bool valid)
    {
        if (!valid) throw std::runtime_error("Invalid campaign data span");
    }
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
                    throw std::runtime_error("Campaign data read failed");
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
        if (!file || std::fseek(file.get(), 0, SEEK_END)) throw std::runtime_error("Cannot open campaign data");
        const long size = std::ftell(file.get());
        check(size > 0 && size <= 512*1024*1024);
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
    Word size() const { return length; }
    Word unit(Word at) const
    {
        unsigned char b[2];
        copy(at, b, 2);
        return b[0] | (Word(b[1]) << 8);
    }
    std::uint64_t pageReads() const { return reads; }
};
} // namespace dao::vita::campaign::detail
