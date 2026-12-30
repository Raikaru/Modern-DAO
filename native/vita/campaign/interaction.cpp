#include "interaction.h"
#include "inventory_io.h"
#include "pack_io.h"
#include "utf.h"
#include "Game/ScriptConstants.h"

#include <algorithm>
#include <cstring>

namespace dao::vita::campaign {
namespace {
constexpr unsigned magic = 0x31415644; // DVA1
constexpr unsigned nameTable = 0x314d414e; // NAM1
constexpr unsigned popupTable = 0x31504f50; // POP1
constexpr unsigned healthTable = 0x314e4c50; // PLN1
constexpr unsigned treasureTable = 0x31525450; // PTR1
constexpr unsigned itemTable = 0x31495455; // UTI1
constexpr unsigned perceptionTable = 0x31435250; // PRC1
using binary::require;

void validateItem(const InventoryItem &item)
{
    require(!item.id && world::resourceName(item.resource) && !item.tag.empty() &&
            item.traits && item.grouping && item.price && item.stack > 0);
    const auto &properties = item.grouping->properties;
    require(properties.size() <= 1024);
    for (unsigned i=1; i<properties.size(); ++i) require(properties[i-1].first < properties[i].first);
}

void validateName(const InstanceName &value)
{
    require(value.literal.size() <= 4096 && value.literal.find('\0') == std::string::npos);
    require(!value.literal.empty() || (value.ref && value.ref != ~0u));
    std::u16string units;
    detail::appendUtf8(units,value.literal);
}

void populate(ScriptObject &target, const world::Area &area, const world::Object &row, int type)
{
    target.tag = area.text(row.tag);
    target.type = type;
    target.active = row.active != 0;
    Locals locals;
    // Instance variables follow template defaults. Live writes take
    // precedence over the original placement on every subsequent event.
    for (unsigned n = 0; n < row.variables; ++n) {
        const auto &v = area.variables.at(std::size_t(row.firstVar) + n);
        auto key = std::string(area.text(v.name));
        for (char &ch : key) if (ch >= 'A' && ch <= 'Z') ch += 'a'-'A';
        if (v.type == world::Value::integer) locals.integers[key] = int(v.data);
        else if (v.type == world::Value::text) locals.strings[key] = area.text(v.data);
        else if (v.type == world::Value::resource) locals.resources[key] = area.text(v.data);
        else if (v.type == world::Value::object) locals.objects[key] = v.data;
        else if (v.type == world::Value::real) std::memcpy(&locals.reals[key], &v.data, 4);
    }
    for (auto &[k,v] : target.locals.integers) locals.integers[k] = v;
    for (auto &[k,v] : target.locals.strings) locals.strings[k] = std::move(v);
    for (auto &[k,v] : target.locals.resources) locals.resources[k] = std::move(v);
    for (auto &[k,v] : target.locals.objects) locals.objects[k] = v;
    for (auto &[k,v] : target.locals.reals) locals.reals[k] = v;
    target.locals = std::move(locals);
}
} // namespace

int instanceType(world::Type kind)
{
    int type=ScriptConst::OBJECT_TYPE_INVALID;
    switch (kind) {
    case world::Type::area: type=ScriptConst::OBJECT_TYPE_AREA; break;
    case world::Type::waypoint: type=ScriptConst::OBJECT_TYPE_WAYPOINT; break;
    case world::Type::trigger: type=ScriptConst::OBJECT_TYPE_TRIGGER; break;
    case world::Type::placeable: type=ScriptConst::OBJECT_TYPE_PLACEABLE; break;
    case world::Type::creature: type=ScriptConst::OBJECT_TYPE_CREATURE; break;
    case world::Type::store: type=ScriptConst::OBJECT_TYPE_STORE; break;
    case world::Type::sound: type=ScriptConst::OBJECT_TYPE_SOUND; break;
    case world::Type::stage: case world::Type::reverb: break;
    }
    return type;
}

void bindInstance(ScriptObject &target, const world::Area &area, const world::Object &row)
{
    populate(target,area,row,instanceType(row.type));
}

void Interactions::bind(const world::Area &area, const world::Object &object, AreaContext &context) const
{
    if (area.objects.empty() || context.area.id == ~0u || context.owner.id == ~0u ||
        (context.area.id == context.owner.id) != (object.type == world::Type::area) ||
        context.area.id == context.module.id) throw std::runtime_error("Invalid area IDs");
    bindInstance(context.area, area, area.objects.front());
    if (object.type == world::Type::area) context.owner = context.area;
    else bindInstance(context.owner, area, object);
    context.handler = area.text(object.script);
    if (!context.rowIds)
        context.rowIds = [this](int table, std::string_view) -> const std::vector<int> & {
            const auto it = rowIds.find(table);
            if (it == rowIds.end()) throw std::runtime_error("Missing area table " + std::to_string(table));
            return it->second;
        };
}

const InteractionState *Interactions::state(const world::Object &object) const
{
    if (object.type != world::Type::placeable) return nullptr;
    const auto it = appearances.find(object.appearance);
    if (it == appearances.end()) return nullptr;
    const auto table = states.find(it->second.table);
    const auto index = object.state == world::unknown ? 0u : object.state;
    if (table == states.end() || index >= table->second.size()) return nullptr;
    return &table->second[index];
}

int Interactions::action(const world::Object &object, unsigned slot) const
{
    const auto *row = state(object);
    if (!row || slot >= row->size()) return ScriptConst::PLACEABLE_ACTION_INVALID;
    const int id = (*row)[slot].id;
    // CCPlaceable::GetAction suppresses destructive table actions on plot
    // objects before Orders::UseObject gets a chance to queue an attack.
    if (id == ScriptConst::PLACEABLE_ACTION_DESTROY && object.plot != world::unknown && object.plot)
        return ScriptConst::PLACEABLE_ACTION_INVALID;
    return id;
}

UseOrder Interactions::order(const world::Object &object, unsigned target, unsigned actor, unsigned slot) const
{
    const int id = action(object, slot);
    if (!id || target == ~0u || actor == ~0u || actor == target || !object.active || object.interactive == 0)
        throw std::runtime_error("Invalid placeable order");
    // Orders::UseObject sends destruction directly to Orders::Attack.
    // The remaining actions queue movement and notify the actor first.
    if (id == ScriptConst::PLACEABLE_ACTION_DESTROY)
        return {ScriptConst::COMMAND_TYPE_ATTACK, 1, id, actor, target, {}};
    AreaEvent click{ScriptConst::EVENT_TYPE_PLACEABLE_ONCLICK, actor, {id}, target};
    return {ScriptConst::COMMAND_TYPE_USE_OBJECT, 0, id, actor, target, std::move(click)};
}

std::optional<AreaEffects> Interactions::arrive(const world::Area &area, const world::Object &object,
                                               AreaContext context, const UseOrder &order, bool side) const
{
    if (order.command != ScriptConst::COMMAND_TYPE_USE_OBJECT || !object.active ||
        object.interactive == 0 || order.actor == ~0u || order.actor == order.target ||
        order.target != context.owner.id || order.action == ScriptConst::PLACEABLE_ACTION_INVALID)
        return {};
    for (unsigned slot = 0; slot < 2; ++slot) {
        if (action(object, slot) == order.action)
            return use(area, object, std::move(context), order.actor, slot, side);
    }
    return {};
}

AreaEffects Interactions::use(const world::Area &area, const world::Object &object, AreaContext context,
                               unsigned creator, unsigned slot, bool side) const
{
    const int id = action(object, slot);
    if (id == ScriptConst::PLACEABLE_ACTION_INVALID || id == ScriptConst::PLACEABLE_ACTION_DESTROY ||
        object.interactive == 0 || creator == ~0u)
        throw std::runtime_error("Placeable action unavailable");
    bind(area, object, context);
    context.placeable = *describePlaceable(area,object);
    context.placeable.action = id;
    // CSSubActionHandler sends USE to the placeable. The actor's earlier
    // PLACEABLE_ONCLICK event and navigation are separate gameplay steps.
    return scripts.dispatch(context, {ScriptConst::EVENT_TYPE_USE, creator, {int(side)}});
}

std::optional<Placeable> Interactions::describePlaceable(const world::Area &area,
                                                       const world::Object &object) const
{
    if (object.type != world::Type::placeable) return {};
    Placeable instance;
    instance.state = object.state == world::unknown ? 0 : int(object.state);
    instance.action = ScriptConst::PLACEABLE_ACTION_INVALID;
    instance.interactive = object.interactive != 0;
    instance.plot = object.plot != world::unknown && object.plot != 0;
    if (const auto it = appearances.find(object.appearance); it != appearances.end()) {
        instance.baseType = it->second.baseType;
        const auto table = states.find(it->second.table);
        if (table != states.end()) instance.states = &table->second;
    }
    if (object.lock != world::unknown) {
        const auto &lock = area.locks.at(object.lock);
        instance.pickLock = lock.pickLock;
        instance.keyRequired = lock.keyRequired != 0;
        instance.autoRemoveKey = lock.autoRemoveKey != 0;
        instance.keyName = area.text(lock.keyName);
    }
    if ((!popupTexts.empty() || !placeableHealth.empty() || !placeableTreasure.empty()) && !area.objects.empty()) {
        const auto key = std::string(area.text(area.objects.front().resource));
        const auto group = popupTexts.find(key);
        if (group != popupTexts.end()) {
            const auto row = group->second.find(object.record);
            if (row != group->second.end()) instance.popup = &row->second;
        }
        if (const auto entries=placeableTreasure.find(key);entries!=placeableTreasure.end()) {
            const auto row=entries->second.find(object.record);
            if (row!=entries->second.end()) instance.treasure=row->second;
        }
        const auto values = placeableHealth.find(key);
        if (values != placeableHealth.end()) {
            const auto row = values->second.find(object.record);
            if (row != values->second.end()) {
                instance.health = row->second.current;
                instance.maxHealth = row->second.maximum;
            }
        }
    }
    return instance;
}

AreaEffects Interactions::receive(const world::Area &area, const world::Object &object,
                                  AreaContext context, const Signal &signal) const
{
    if (signal.recipient != context.owner.id) throw std::runtime_error("Wrong signal recipient");
    bind(area, object, context);
    if (object.type == world::Type::placeable) {
        if (!state(object)) throw UnsupportedScript("Missing placeable appearance");
        context.placeable = *describePlaceable(area,object);
    }
    if (!signal.event.script.empty()) context.handler = signal.event.script;
    const auto suffix = context.handler.find('.');
    if (suffix != std::string::npos && world::equal(context.handler.substr(suffix), ".ncs"))
        context.handler.resize(suffix);
    if (context.handler.empty()) return {};
    return scripts.dispatch(context, signal.event);
}

AreaEffects Interactions::crossing(const world::Area &area, const world::Object &object, AreaContext context,
                                    unsigned creator, bool entering) const
{
    if (object.type != world::Type::trigger || creator == ~0u) throw std::runtime_error("Invalid trigger");
    bind(area, object, context);
    const int type = entering ? ScriptConst::EVENT_TYPE_ENTER : ScriptConst::EVENT_TYPE_EXIT;
    // CCCreature::UpdateTriggerSet uses the creature as both creator and
    // target. CCObject::RaiseEnterOrExitEvent stores ability 0 and the
    // trigger itself in the first integer and object slots.
    return scripts.dispatch(context, {type, creator, {0}, creator, {context.owner.id}});
}

const InstanceName *Interactions::displayName(const std::string &area, unsigned record) const
{
    const auto found = names.find(area);
    if (found == names.end()) return nullptr;
    const auto row = found->second.find(record);
    return row == found->second.end() ? nullptr : &row->second;
}

world::Bytes Interactions::encode() const
{
    binary::Writer out;
    out.number(magic);
    out.count(areas);
    for (auto &name : areas) out.write(name);
    out.count(scripts.resources());
    for (auto &[name,program] : scripts.resources()) { out.write(name); out.write(program); }
    out.count(appearances);
    for (auto &[appearance, info] : appearances) {
        out.number(appearance);
        out.number(info.baseType);
        out.write(info.table);
    }
    out.count(states);
    for (auto &[name,rows] : states) {
        out.write(name);
        out.count(rows);
        for (auto &row : rows) for (auto entry : row) {
            out.number(entry.id);
            out.number(entry.normal);
            out.number(entry.alternate);
        }
    }
    out.count(rowIds);
    for (auto &[id,rows] : rowIds) {
        out.number(id);
        out.count(rows);
        for (int row : rows) out.number(row);
    }
    // Optional so existing DVA1 packs round-trip unchanged. This belongs
    // with the localized interaction data, separate from script locals.
    auto writeText = [&](unsigned section, const InstanceText &entries) {
        if (entries.empty()) return;
        require(entries.size() <= areas.size());
        out.number(section);
        out.count(entries);
        for (const auto &[area,rows] : entries) {
            require(std::binary_search(areas.begin(),areas.end(),area));
            require(!rows.empty() && rows.size() <= 65536);
            out.write(area);
            out.count(rows);
            for (const auto &[record,value] : rows) {
                validateName(value);
                out.number(record);
                out.number(value.ref);
                out.write(value.literal);
            }
        }
    };
    writeText(nameTable,names);
    writeText(popupTable,popupTexts);
    if (!placeableHealth.empty()) {
        require(placeableHealth.size() <= areas.size());
        out.number(healthTable);
        out.count(placeableHealth);
        for (const auto &[area,rows] : placeableHealth) {
            require(std::binary_search(areas.begin(),areas.end(),area));
            require(!rows.empty() && rows.size() <= 65536);
            out.write(area);
            out.count(rows);
            for (const auto &[record,value] : rows) {
                out.number(record);
                out.number(std::uint16_t(value.current) | (unsigned(std::uint16_t(value.maximum))<<16));
            }
        }
    }
    if (!placeableTreasure.empty()) {
        require(placeableTreasure.size()<=areas.size());
        out.number(treasureTable);
        out.count(placeableTreasure);
        for (const auto &[area,rows] : placeableTreasure) {
            require(std::binary_search(areas.begin(),areas.end(),area));
            require(!rows.empty() && rows.size()<=65536);
            out.write(area);
            out.count(rows);
            for (const auto &[record,value] : rows) {
                out.number(record);
                out.number(value.rank);
                out.number(value.category);
            }
        }
    }
    if (!itemTemplates.empty()) {
        out.number(itemTable);
        require(itemTemplates.size() <= 32768);
        out.count(itemTemplates);
        for (const auto &[name,item] : itemTemplates) {
            require(item.resource == name);
            validateItem(item);
            binary::putItem(out,item);
        }
    }
    if (perception) {
        out.number(perceptionTable);
        for (auto value : perception->ranges) {
            require(std::isfinite(value) && value >= 0);
            out.scalar(value);
        }
        require(std::isfinite(perception->stealthIntervalMs) && perception->stealthIntervalMs >= 0);
        out.scalar(perception->stealthIntervalMs);
        require(!perception->classes.empty() && perception->classes.size() <= 65536);
        out.count(perception->classes);
        for (const auto &[name,id] : perception->classes) {
            require(world::resourceName(name));
            out.write(name);
            out.number(id);
        }
    }
    require(out.bytes.size() <= binary::maximumSize);
    return std::move(out.bytes);
}

Interactions Interactions::decode(const world::Bytes &bytes)
{
    binary::Reader in{bytes};
    require(bytes.size() <= binary::maximumSize && in.number() == magic);
    Interactions result;
    for (auto n = in.count(4096); n; --n) {
        auto name = in.text();
        require(world::resourceName(name) && (result.areas.empty() || name > result.areas.back()));
        result.areas.push_back(std::move(name));
    }
    for (auto n = in.count(4096,1); n; --n) {
        auto name = in.text();
        result.scripts.add(std::move(name), in.read<world::Bytes>(1u << 20));
    }
    for (auto n = in.count(65536); n; --n) {
        const auto appearance = in.number();
        Appearance info{int(in.number()), in.text()};
        require(result.appearances.emplace(appearance, std::move(info)).second);
    }
    for (auto n = in.count(4096); n; --n) {
        auto name = in.text();
        std::vector<InteractionState> rows(in.count(4096));
        for (auto &row : rows) for (auto &entry : row) {
            entry.id = std::uint16_t(in.count(0xffff));
            entry.normal = std::uint16_t(in.count(0xffff));
            entry.alternate = std::uint16_t(in.count(0xffff));
        }
        require(result.states.emplace(std::move(name), std::move(rows)).second);
    }
    for (auto n = in.count(4096); n; --n) {
        const int id = int(in.number());
        auto [it, inserted] = result.rowIds.try_emplace(id);
        require(inserted);
        for (auto k = in.count(65536); k; --k) it->second.push_back(int(in.number()));
    }
    if (in.pos == bytes.size()) return result;
    auto extension = in.number();
    auto readText = [&](InstanceText &entries) {
        for (auto n = in.count(unsigned(result.areas.size()),1); n; --n) {
            const auto area = in.text();
            require(std::binary_search(result.areas.begin(),result.areas.end(),area));
            auto [it,inserted] = entries.try_emplace(area);
            require(inserted);
            for (auto k = in.count(65536,1); k; --k) {
                const auto record = in.number();
                InstanceName value{in.number(),in.read<std::string>(4096)};
                validateName(value);
                require(it->second.emplace(record,std::move(value)).second);
            }
        }
    };
    if (extension == nameTable) {
        readText(result.names);
        if (in.pos == bytes.size()) return result;
        extension = in.number();
    }
    if (extension == popupTable) {
        readText(result.popupTexts);
        if (in.pos == bytes.size()) return result;
        extension = in.number();
    }
    if (extension == healthTable) {
        for (auto n = in.count(unsigned(result.areas.size()),1); n; --n) {
            const auto area = in.text();
            require(std::binary_search(result.areas.begin(),result.areas.end(),area));
            auto [it,inserted] = result.placeableHealth.try_emplace(area);
            require(inserted);
            for (auto k = in.count(65536,1); k; --k) {
                const auto record = in.number(), values = in.number();
                const Durability row{std::int16_t(values & 0xffff),std::int16_t(values >> 16)};
                require(it->second.emplace(record,row).second);
            }
        }
        if (in.pos == bytes.size()) return result;
        extension = in.number();
    }
    if (extension == treasureTable) {
        for (auto n=in.count(unsigned(result.areas.size()),1);n;--n) {
            const auto area=in.text();
            require(std::binary_search(result.areas.begin(),result.areas.end(),area));
            auto [it,inserted]=result.placeableTreasure.try_emplace(area);
            require(inserted);
            for (auto k=in.count(65536,1);k;--k) {
                const auto record=in.number();
                const Treasure row{int(in.number()),int(in.number())};
                require(it->second.emplace(record,row).second);
            }
        }
        if (in.pos==bytes.size()) return result;
        extension=in.number();
    }
    if (extension == itemTable) {
        for (auto n = in.count(32768,1); n; --n) {
            InventoryItem item;
            binary::getItem(in,item);
            validateItem(item);
            auto name = item.resource;
            require(result.itemTemplates.emplace(std::move(name),std::move(item)).second);
        }
        if (in.pos == bytes.size()) return result;
        extension = in.number();
    }
    require(extension == perceptionTable);
    auto &rules = result.perception.emplace();
    for (auto &value : rules.ranges) {
        value = in.scalar();
        require(value >= 0);
    }
    rules.stealthIntervalMs = in.scalar();
    require(rules.stealthIntervalMs >= 0);
    for (auto n = in.count(65536,1); n; --n) {
        auto name = in.text();
        require(world::resourceName(name) && (rules.classes.empty() || name > rules.classes.rbegin()->first));
        rules.classes.emplace(std::move(name),std::uint8_t(in.count(255)));
    }
    require(in.pos == bytes.size());
    return result;
}
} // namespace dao::vita::campaign
