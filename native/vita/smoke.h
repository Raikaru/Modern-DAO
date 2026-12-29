#pragma once
#include <functional>
#include <string>

namespace smoke {
enum class Preset { standard, crowd, cloth, queries };
struct Report {
    std::string csv;
    bool passed = true;
};

// An interrupted run returns an empty CSV, never a partial report.
Report measure(Preset preset, const char *runId, const std::function<bool()> &cancel = {});
bool save(const char *path, const std::string &csv);

#ifdef DAO_VITA_LINK
int linked(const char *directory);
#endif
} // namespace smoke
