#include "bank.h"

namespace dao::vita::campaign {
std::shared_ptr<const Scripts> ScriptBank::load(std::string name) const
{
    auto bytes = readEntry(name);
    if (bytes.empty()) return {};
    for (auto &c : name) if (c >= 'A' && c <= 'Z') c += 'a'-'A';
    auto scripts = std::make_shared<Scripts>();
    scripts->add(std::move(name), std::move(bytes));
    return scripts;
}
} // namespace dao::vita::campaign
