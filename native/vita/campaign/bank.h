#pragma once

#include "area.h"
#include "resource_bank.h"

#include <list>
#include <memory>

namespace dao::vita::campaign {
class ScriptBank : public ResourceBank {
    struct Cached {
        std::string name;
        std::size_t bytes;
        std::shared_ptr<const Scripts> program;
    };
    std::size_t limit_;
    mutable std::size_t retained_{};
    mutable std::list<Cached> recent_;
public:
    using Programs = Entries;
    static constexpr std::size_t maxBytes=512u<<10, maxPrograms=24;
    // A nonzero budget is for an immutable bank owned by one simulation
    // thread. By default each lookup checks the file again, so tools can
    // validate a changed or truncated bank without consulting old bytes.
    explicit ScriptBank(std::string path,std::size_t budget=0)
        : ResourceBank(std::move(path),Format::script),limit_(budget>maxBytes ? maxBytes : budget) {}
    // In-flight calls keep their own reference through nested execution.
    std::shared_ptr<const Scripts> load(std::string name) const;
    static void write(const char *newFile, const Programs &programs)
    {
        writeEntries(newFile, programs, Format::script);
    }
};
} // namespace dao::vita::campaign
