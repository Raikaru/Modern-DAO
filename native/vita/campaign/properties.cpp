#include "properties.h"
#include "area.h"
#include "worksheets.h"
#include "Game/ScriptConstants.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>

namespace dao::vita::campaign {
namespace {
std::vector<PropertyDefinition> load(const Worksheets &sheets)
{
    std::vector<PropertyDefinition> result;
    // CreatureProperties::LoadDefinitions and LoadHeroicDefinitions use
    // row positions, not an arbitrary sparse lookup by value.
    for (auto [table, first] : {std::pair{0x62, 0}, {0x10d, 1000}, {0x10e, 2000}}) {
        const auto &rows = sheets.rowIds(table);
        if (rows.size() > 1000) throw std::runtime_error("Too many creature property rows");
        for (int row : rows) {
            if (row != first++) throw std::runtime_error("Non-contiguous creature property rows");
            auto number = [&sheets,tableId=table,row](unsigned column) {
                const auto value = sheets.number(tableId, row, column);
                if (!value) throw std::runtime_error("Missing creature property cell");
                return *value;
            };
            auto real = [&](unsigned column) {
                const auto value = number(column);
                float f;
                std::memcpy(&f, &value, sizeof(f));
                return f;
            };
            auto kind = sheets.text(table, row, 0x12a02374u);
            for (auto &c : kind) if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
            // CreatureProperty::Create defaults invalid rows to simple.
            int type = ScriptConst::PROPERTY_TYPE_SIMPLE;
            if (kind == "ATTRIBUTE") type = ScriptConst::PROPERTY_TYPE_ATTRIBUTE;
            if (kind == "DEPLETABLE") type = ScriptConst::PROPERTY_TYPE_DEPLETABLE;
            if (kind == "DERIVED") type = ScriptConst::PROPERTY_TYPE_DERIVED;
            PropertyDefinition definition{row,type,int(number(0x106ccdd5)),real(0xb8f84387),real(0x61d4debf)};
            if (table == 0x62 && type == ScriptConst::PROPERTY_TYPE_DEPLETABLE) {
                definition.regeneration = int(sheets.number(table,row,0x7a3df160).value_or(0));
                definition.combatRegeneration = int(sheets.number(table,row,0xe24b074d).value_or(0));
            }
            result.push_back(definition);
        }
    }
    return result;
}

unsigned storage(const AreaContext &context, unsigned actor, int id)
{
    if (id < 2000) return actor;
    if (context.hero == ~0u) throw UnsupportedScript("No shared party property owner");
    return context.hero;
}

// AddToPool calls EnsureCreatureAbilities even for inactive followers.
// The resulting heroic counters start at zero independently of a UTC's
// ordinary properties. Party counters use the hero as their storage.
bool newCounter(const AreaContext &context,const Actor *actor,unsigned owner,int id)
{
    if (!actor || !actor->saved.empty()) return false;
    for (const auto &property : actor->properties)
        if (property.id==id) return false;
    if (owner==context.hero) return true;
    if (context.pool)
        for (const auto &member : *context.pool) if (member.id==owner) return true;
    for (const auto &member : context.party) if (member.id==owner) return true;
    return false;
}

float checked(float value)
{
    if (!std::isfinite(value)) throw std::runtime_error("Invalid creature property result");
    return value;
}
} // namespace

PropertyState::PropertyState(const Worksheets &sheets) : PropertyState(load(sheets)) {}

PropertyState::PropertyState(std::vector<PropertyDefinition> rows)
{
    int previous = -1;
    for (const auto &row : rows) {
        if (row.id <= previous || row.id >= 3000 ||
            row.type < ScriptConst::PROPERTY_TYPE_ATTRIBUTE || row.type > ScriptConst::PROPERTY_TYPE_DERIVED ||
            row.engineLink < 0 || !std::isfinite(row.lower) || !std::isfinite(row.upper) ||
            row.lower > row.upper)
            throw std::runtime_error("Invalid creature property definition");
        previous = row.id;
    }
    definitions = std::make_shared<const std::vector<PropertyDefinition>>(std::move(rows));
}

const PropertyDefinition *PropertyState::rule(int id) const
{
    auto it = std::lower_bound(definitions->begin(), definitions->end(), id,
                               [](const PropertyDefinition &row, int key) { return row.id < key; });
    return it == definitions->end() || it->id != id ? nullptr : &*it;
}

int PropertyState::type(int id) const
{
    const auto *definition = rule(id);
    return definition ? definition->type : ScriptConst::PROPERTY_TYPE_INVALID;
}

void PropertyState::useTemplate(unsigned actor)
{
    if (actor == ~0u) throw std::invalid_argument("Invalid creature template ID");
    templates.insert(actor);
}

int PropertyState::regenerationRate(int id,bool fighting,const Actor *saved) const
{
    const auto *definition = rule(id);
    if (!definition || definition->type != ScriptConst::PROPERTY_TYPE_DEPLETABLE) return 0;
    if (saved) {
        for (const auto &field : saved->saved)
            if (field.list == SavedStat::List::ordinary && field.id == unsigned(id) && field.current)
                return fighting ? field.combatRegen : field.regen;
    }
    return fighting ? definition->combatRegeneration : definition->regeneration;
}

PropertyValues PropertyState::inputs(const AreaContext &context, const std::vector<PropertyChange> &pending,
                                     unsigned owner, const PropertyDefinition &row) const
{
    for (auto it = pending.rbegin(); it != pending.rend(); ++it)
        if (it->owner == owner && it->id == row.id) return it->next;
    const auto found = live.find({owner, row.id});
    if (found != live.end()) return found->second;
    const bool depletable = row.type == ScriptConst::PROPERTY_TYPE_DEPLETABLE;
    const bool modifier = row.type == ScriptConst::PROPERTY_TYPE_ATTRIBUTE || depletable;
    PropertyValues values{0,0,depletable ? 0.f : -1.f};
    if (row.type == ScriptConst::PROPERTY_TYPE_DERIVED) return values;
    const Actor *actor = context.savedActor ? context.savedActor(owner) : nullptr;
    if (actor && !actor->saved.empty()) {
        for (const auto &field : actor->saved) {
            if (unsigned(field.list) != unsigned(row.id/1000) || field.id != unsigned(row.id%1000)) continue;
            if (field.base) values.base = checked(*field.base);
            if (field.modifier && modifier) values.modifier = checked(*field.modifier);
            if (field.current && depletable) values.current = checked(*field.current);
        }
        return values;
    }
    if (row.id >= 1000 && templates.count(owner) && newCounter(context,actor,owner,row.id))
        return values;
    if (row.id < 1000 && templates.count(owner)) {
        // CCCreatureStats::LoadFromTemplate calls ResetToDefaultsFromTemplate.
        // Ordinary properties get base and current set to zero clamped to
        // the worksheet interval. Script writes and saves take priority.
        values.base = std::clamp(0.f, row.lower, row.upper);
        if (depletable) values.current = std::max(0.f, values.base);
        return values;
    }
    // Legacy snapshots and host-managed creatures may only expose inputs.
    if (!context.property) throw UnsupportedScript("Missing creature stat inputs");
    values.base = checked(context.property(owner, row.id, ScriptConst::PROPERTY_VALUE_BASE));
    if (modifier) values.modifier = checked(context.property(owner, row.id, ScriptConst::PROPERTY_VALUE_MODIFIER));
    if (depletable) values.current = checked(context.property(owner, row.id, ScriptConst::PROPERTY_VALUE_CURRENT));
    return values;
}

float PropertyState::total(const AreaContext &context, const std::vector<PropertyChange> &pending,
                           unsigned owner, const PropertyDefinition &row, PropertyValues values,
                           unsigned evaluating) const
{
    // DerivedFunctionality::Evaluate references only the six primary
    // attributes. Recursion suppresses the linked bonus on re-entry.
    const unsigned mask = row.id <= 6 ? 1u << row.id : 0u;
    auto delta = [&](int id) -> double {
        const auto *source = rule(id);
        if (!source) return -10;
        auto base = inputs(context, pending, owner, *source);
        return double(total(context, pending, owner, *source, base, evaluating | mask)) - 10.0;
    };
    auto positive = [&](int id) { return std::max(0.0, delta(id)); };
    using namespace ScriptConst;
    float bonus = 0;
    if (!(evaluating & mask) && row.id < 2000) switch (row.engineLink) {
    case 1: bonus = float((positive(PROPERTY_ATTRIBUTE_STRENGTH) + positive(PROPERTY_ATTRIBUTE_DEXTERITY)) * .5); break;
    case 2: bonus = float(positive(PROPERTY_ATTRIBUTE_DEXTERITY)); break;
    case 4: bonus = float(positive(PROPERTY_ATTRIBUTE_INTELLIGENCE)) / 7.f; break;
    case 5: bonus = float(positive(PROPERTY_ATTRIBUTE_MAGIC)); break;
    case 6: bonus = float(positive(PROPERTY_ATTRIBUTE_CONSTITUTION)) * 5.f; break;
    case 7: bonus = float(positive(PROPERTY_ATTRIBUTE_WILLPOWER)) * 5.f; break;
    case 8: bonus = float(delta(PROPERTY_ATTRIBUTE_MAGIC) + delta(PROPERTY_ATTRIBUTE_WILLPOWER) +
                          delta(PROPERTY_ATTRIBUTE_INTELLIGENCE)) * .5f; break;
    case 9: bonus = float(delta(PROPERTY_ATTRIBUTE_STRENGTH) + delta(PROPERTY_ATTRIBUTE_CONSTITUTION) +
                          delta(PROPERTY_ATTRIBUTE_DEXTERITY)) * .5f; break;
    }
    const auto sum = checked(float(double(values.base) + bonus + values.modifier));
    return std::clamp(sum, row.lower, row.upper);
}

float PropertyState::get(const AreaContext &context, const std::vector<PropertyChange> &pending,
                         unsigned actor, int id, int mode) const
{
    if (mode < ScriptConst::PROPERTY_VALUE_TOTAL || mode > ScriptConst::PROPERTY_VALUE_MODIFIER) return -1;
    const auto *row = rule(id);
    if (!row) return 0;
    const auto owner = storage(context, actor, id);
    // A partial host record can expose current HP for a placed creature
    // without claiming to know the whole set of attributes behind its cap.
    if (mode != ScriptConst::PROPERTY_VALUE_TOTAL && context.property &&
        !(id < 1000 && templates.count(owner)) &&
        !live.count({owner, id}) &&
        std::none_of(pending.begin(), pending.end(), [=](const auto &change) {
            return change.owner == owner && change.id == id;
        })) {
        const auto *source = context.savedActor ? context.savedActor(owner) : nullptr;
        if ((!source || source->saved.empty()) &&
            !(id>=1000 && templates.count(owner) && newCounter(context,source,owner,id)))
            return checked(context.property(owner, id, mode));
    }
    const auto values = inputs(context, pending, owner, *row);
    switch (mode) {
    case ScriptConst::PROPERTY_VALUE_TOTAL: return total(context, pending, owner, *row, values);
    case ScriptConst::PROPERTY_VALUE_BASE: return values.base;
    case ScriptConst::PROPERTY_VALUE_MODIFIER: return values.modifier;
    case ScriptConst::PROPERTY_VALUE_CURRENT: return values.current;
    }
    return -1;
}

void PropertyState::write(const AreaContext &context, std::vector<PropertyChange> &pending,
                          unsigned actor, int id, int mode, float amount, bool increment,
                          std::optional<bool> immortal) const
{
    checked(amount);
    const auto *row = rule(id);
    if (!row || row->type == ScriptConst::PROPERTY_TYPE_DERIVED) return;
    const bool depletable = row->type == ScriptConst::PROPERTY_TYPE_DEPLETABLE;
    const bool setBase = mode == ScriptConst::PROPERTY_VALUE_TOTAL || mode == ScriptConst::PROPERTY_VALUE_BASE;
    const bool setMod = mode == ScriptConst::PROPERTY_VALUE_MODIFIER;
    const bool setCurrent = mode == ScriptConst::PROPERTY_VALUE_CURRENT;
    if (!(setBase || setMod || setCurrent) || (setBase && increment) ||
        (setMod && row->type == ScriptConst::PROPERTY_TYPE_SIMPLE) || (setCurrent && !depletable)) return;
    const unsigned owner = storage(context, actor, id);
    const auto before = inputs(context, pending, owner, *row);
    auto after = before;
    if (setBase) after.base = amount;
    if (setMod) after.modifier = increment ? checked(before.modifier + amount) : amount;
    if (setCurrent) after.current = increment ? checked(before.current + amount) : amount;
    if (depletable) {
        const auto maximum = total(context, pending, owner, *row, after);
        const bool health = id == ScriptConst::PROPERTY_DEPLETABLE_HEALTH;
        if (health && after.current < 1 && !immortal)
            throw UnsupportedScript("Missing immortality state for health change");
        const float minimum = health && immortal.value_or(false) ? 1.f : 0.f;
        after.current = std::min(maximum, std::max(minimum, after.current));
    }
    if (pending.size() >= 1024) throw std::runtime_error("Too many staged stat changes");
    pending.push_back({actor, owner, id, before, after});
}

void PropertyState::restore(std::map<std::pair<unsigned,int>,PropertyValues> values,
                            std::set<unsigned> templateActors)
{
    if (templateActors.count(~0u)) throw std::invalid_argument("Invalid creature template ID");
    for (const auto &entry : values)
        if (!rule(entry.first.second)) throw std::invalid_argument("Unknown saved property");
    live=std::move(values);
    templates=std::move(templateActors);
}

void PropertyState::apply(const std::vector<PropertyChange> &changes)
{
    for (const auto &change : changes) live[{change.owner, change.id}] = change.next;
}
} // namespace dao::vita::campaign
