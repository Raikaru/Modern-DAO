#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace dao::vita::campaign {
// An ordered, validated index over one private file. A resource name
// selects a range in that file. It never becomes a filesystem path.
class ResourceBank {
    struct Span { unsigned offset, length; };
    std::string path_;
    std::map<std::string, Span> index_;
    unsigned bytes_{}, largest_{};
protected:
    enum class Format : unsigned { script = 0x31535644, dialog = 0x31435644 }; // DVS1, DVC1
    using Entries = std::map<std::string, std::vector<std::uint8_t>>;
    ResourceBank(std::string path, Format format);
    std::vector<std::uint8_t> readEntry(std::string name) const;
    static void writeEntries(const char *newFile, const Entries &entries, Format format);
public:
    std::size_t count() const { return index_.size(); }
    unsigned bytes() const { return bytes_; }
    unsigned largest() const { return largest_; }
};
} // namespace dao::vita::campaign
