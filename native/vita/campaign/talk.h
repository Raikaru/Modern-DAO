#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace dao::vita::campaign {
// Read the original PC talk tables directly. The first table containing
// a string wins. Use one instance per reader thread for the file cache.
class TalkTables {
    struct Table;
    std::vector<std::unique_ptr<Table>> tables_;
public:
    // The default retains a small file cache. Resident mode additionally
    // keeps each uncompressed slot index in RAM for frequent UI lookups.
    enum class Mode { paged, residentIndex };
    TalkTables();
    ~TalkTables();
    TalkTables(TalkTables &&) noexcept;
    TalkTables &operator=(TalkTables &&) noexcept;
    TalkTables(const TalkTables &) = delete;
    TalkTables &operator=(const TalkTables &) = delete;

    void add(const std::string &path, Mode mode = Mode::paged);
    std::optional<std::string> find(std::uint32_t id) const; // UTF-8
    std::size_t count() const { return tables_.size(); }
    std::size_t cachedBytes() const;
    std::uint64_t pageReads() const;
};
} // namespace dao::vita::campaign
