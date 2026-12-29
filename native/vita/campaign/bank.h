#pragma once

#include "area.h"
#include "resource_bank.h"

#include <memory>

namespace dao::vita::campaign {
class ScriptBank : public ResourceBank {
public:
    using Programs = Entries;
    explicit ScriptBank(std::string path) : ResourceBank(std::move(path), Format::script) {}
    // A caller can cache these handles. Every in-flight invocation holds
    // its own reference until nested execution returns.
    std::shared_ptr<const Scripts> load(std::string name) const;
    static void write(const char *newFile, const Programs &programs)
    {
        writeEntries(newFile, programs, Format::script);
    }
};
} // namespace dao::vita::campaign
