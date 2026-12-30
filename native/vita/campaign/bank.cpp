#include "bank.h"

namespace dao::vita::campaign {
std::shared_ptr<const Scripts> ScriptBank::load(std::string name) const
{
    for (auto &c : name) if (c >= 'A' && c <= 'Z') c += 'a'-'A';
    if (limit_) {
        for (auto it=recent_.begin(); it!=recent_.end(); ++it) {
            if (it->name!=name) continue;
            recent_.splice(recent_.begin(),recent_,it);
            return recent_.front().program;
        }
    }
    auto bytes = readEntry(name);
    if (bytes.empty()) return {};
    const auto size=bytes.size();
    auto scripts = std::make_shared<Scripts>();
    if (size>limit_) {
        scripts->add(std::move(name),std::move(bytes));
        return scripts;
    }
    // Validate before eviction. Only immutable bytecode is reused. Each
    // invocation still binds its own VM stack, operands and script state.
    scripts->add(name,std::move(bytes));
    while (recent_.size()>=maxPrograms || retained_+size>limit_) {
        retained_-=recent_.back().bytes;
        recent_.pop_back();
    }
    recent_.push_front({std::move(name),size,scripts});
    retained_+=size;
    return scripts;
}
} // namespace dao::vita::campaign
