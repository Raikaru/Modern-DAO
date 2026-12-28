#pragma once
#include <cstdint>

namespace dao { namespace port { namespace files {
// Numeric values already stored by the engine. The backend translates these
// when the native API uses different flags or seek origins.
constexpr unsigned readAccess = 0x80000000u;
constexpr unsigned writeAccess = 0x40000000u;
constexpr unsigned watchAccess = 1;
constexpr unsigned createNew = 1, createAlways = 2, openExisting = 3, openAlways = 4;
constexpr unsigned char begin = 0, current = 1, end = 2;
constexpr std::uint32_t invalidPosition = 0xffffffffu;

// Some codecs and save writers still require a C stream. They own the
// returned FILE and close it with fclose.
enum class Mode { Read, Write };

// Legacy resource tags are four bytes in little-endian order, even on
// hosts where char is signed. The caller supplies four readable bytes.
constexpr std::uint32_t fourCC(const char *tag) noexcept
{
    return std::uint32_t(static_cast<unsigned char>(tag[0])) |
           std::uint32_t(static_cast<unsigned char>(tag[1])) << 8 |
           std::uint32_t(static_cast<unsigned char>(tag[2])) << 16 |
           std::uint32_t(static_cast<unsigned char>(tag[3])) << 24;
}

struct Open
{
    unsigned access;
    unsigned disposition;
    int hint;
    bool writing() const { return (access & writeAccess) != 0; }
};

struct Entry
{
    const wchar_t *name; // Borrowed for one visit.
    bool directory;
    std::uint32_t size;
    std::uint64_t modified;
};

constexpr std::uint32_t bytes(unsigned size, unsigned count)
{
    return count && size > 0xffffffffu / count ? 0u : size * count;
}

constexpr std::int64_t offset(std::int32_t low, std::int32_t high)
{
    return std::int64_t(high) * 4294967296LL + static_cast<std::uint32_t>(low);
}
}}} // namespace dao::port::files
