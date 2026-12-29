#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace dao::vita::campaign {
// M2DA worksheet and column names use CRC32 over trimmed, lowercase,
// UTF-16LE names. The scripting interface accepts ASCII identifiers.
std::uint32_t worksheetHash(std::string_view name);

// One reader per I/O thread. The directory, row IDs and column hashes
// are resident. The cells and text use a small shared page cache.
class Worksheets {
    struct Reader;
    std::unique_ptr<Reader> data;
public:
    explicit Worksheets(const std::string &path);
    ~Worksheets();
    Worksheets(Worksheets &&) noexcept;
    Worksheets &operator=(Worksheets &&) noexcept;
    int named(std::string_view name) const;
    bool contains(int table) const;
    const std::vector<int> &rowIds(int table) const;
    unsigned columns(int table) const;
    std::optional<std::uint32_t> number(int table, int row, std::uint32_t column) const;
    std::string text(int table, int row, std::uint32_t column) const;
    std::size_t count() const;
    std::size_t cachedBytes() const;
    std::uint64_t pageReads() const;
};
} // namespace dao::vita::campaign
