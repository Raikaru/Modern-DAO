#pragma once

#include <map>
#include <memory>
#include <optional>
#include <set>
#include <vector>

namespace dao::vita::campaign {
struct Actor;
struct AreaContext;
class Worksheets;

// Property IDs select a per-creature, heroic or shared party definition.
// Only the mutable inputs are stored. Derived totals always see earlier
// changes in the same script and changes committed in previous turns.
struct PropertyDefinition {
    int id, type, engineLink;
    float lower, upper;
    int regeneration{}, combatRegeneration{};
};
struct PropertyValues {
    float base{}, modifier{}, current{};
};
struct PropertyChange {
    unsigned actor, owner;  // actor receives notifications, owner holds the data
    int id;
    PropertyValues previous, next;
};
class PropertyState {
    std::shared_ptr<const std::vector<PropertyDefinition>> definitions;
    std::map<std::pair<unsigned, int>, PropertyValues> live;
    std::set<unsigned> templates;
    const PropertyDefinition *rule(int id) const;
    PropertyValues inputs(const AreaContext &, const std::vector<PropertyChange> &,
                          unsigned owner, const PropertyDefinition &) const;
    float total(const AreaContext &, const std::vector<PropertyChange> &, unsigned owner,
                const PropertyDefinition &, PropertyValues, unsigned evaluating = 0) const;
public:
    explicit PropertyState(const Worksheets &);
    explicit PropertyState(std::vector<PropertyDefinition>);
    // Register only known, template-backed creatures. The absence of a
    // saved stat list alone cannot establish a new actor's starting values.
    void useTemplate(unsigned actor);
    const auto &overrides() const { return live; }
    const auto &templateIds() const { return templates; }
    void restore(std::map<std::pair<unsigned,int>,PropertyValues> values,
                 std::set<unsigned> templateActors);
    int type(int id) const;
    // Stored depletables can override a worksheet link, including with zero.
    int regenerationRate(int id,bool fighting,const Actor *saved = nullptr) const;
    float get(const AreaContext &, const std::vector<PropertyChange> &, unsigned actor,
              int id, int mode) const;
    void write(const AreaContext &, std::vector<PropertyChange> &, unsigned actor, int id,
               int mode, float amount, bool increment, std::optional<bool> immortal = {}) const;
    void apply(const std::vector<PropertyChange> &);
};
} // namespace dao::vita::campaign
