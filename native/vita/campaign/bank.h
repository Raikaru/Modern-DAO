#pragma once

#include "area.h"

#include <memory>

namespace dao::vita::campaign {
// A private bank lets the port page scripts on demand. Every lookup stays
// inside one preselected data file. Resource names never become paths.
class ScriptBank {
    struct Span { unsigned offset, length; };
    std::string path_;
    std::map<std::string, Span> index_;
    unsigned bytes_{}, largest_{};
public:
    using Programs = std::map<std::string, std::vector<std::uint8_t>>;
    explicit ScriptBank(std::string path);
    std::size_t count() const { return index_.size(); }
    unsigned bytes() const { return bytes_; }
    unsigned largest() const { return largest_; }
    // A caller can cache these handles. Every in-flight invocation holds
    // its own reference until nested execution returns.
    std::shared_ptr<const Scripts> load(std::string name) const;
    static void write(const char *newFile, const Programs &programs);
};
} // namespace dao::vita::campaign
