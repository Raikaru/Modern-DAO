#pragma once

#include "inventory.h"
#include "pack_io.h"
#include "utf.h"

namespace dao::vita::campaign::binary {
inline std::string getNameOverride(Reader &in)
{
    auto name = in.read<std::string>(4096);
    if (!name.empty()) {
        require(name.find('\0') == std::string::npos);
        std::wstring units;
        detail::appendUtf8(units,name);
    }
    return name;
}

inline void putActionData(Writer &out, const ActionData &value)
{
    require(value.vectors.empty());
    auto put = [&](const auto &array, auto emit) {
        require(array.size() <= 4096);
        out.count(array);
        for (const auto &v : array) emit(v);
    };
    put(value.integers,[&](int n){ out.number(n); });
    put(value.flags,[&](int n){ require(unsigned(n) <= 255); out.number(n); });
    put(value.floats,[&](float f){ out.scalar(f); });
    put(value.objects,[&](unsigned id){ out.number(id); });
    put(value.strings,[&](const auto &s){ out.write(s); });
}
inline void getActionData(Reader &in, ActionData &value)
{
    for (auto i = in.count(4096); i; --i) value.integers.push_back(int(in.number()));
    for (auto i = in.count(4096); i; --i) value.flags.push_back(int(in.count(255)));
    for (auto i = in.count(4096); i; --i) value.floats.push_back(in.scalar());
    for (auto i = in.count(4096); i; --i) value.objects.push_back(in.number());
    for (auto i = in.count(4096); i; --i) {
        auto valueText = in.read<std::string>(65536*4);
        require(valueText.find('\0') == valueText.npos);
        value.strings.push_back(std::move(valueText));
    }
}
inline void putCommand(Writer &out, const ActorCommand &value)
{
    require(unsigned(value.type) < 256 && value.sequence == 0);
    out.number(value.type);
    out.number(unsigned(value.isStatic) | (unsigned(value.playerIssued) << 1) |
               (unsigned(!value.signalComplete) << 2));
    putActionData(out,value);
}
inline ActorCommand getCommand(Reader &in)
{
    ActorCommand value;
    value.type = int(in.count(255));
    const auto flags = in.count(7);
    value.isStatic = flags & 1;
    value.playerIssued = flags & 2;
    value.signalComplete = !(flags & 4);
    getActionData(in,value);
    return value;
}
inline void putSubAction(Writer &out, const SavedSubAction &step)
{
    require(unsigned(step.type) < 256 && step.interruptable < 256);
    out.number(step.type);
    out.number(unsigned(step.uninterruptible) | (step.interruptable << 1));
    out.number(step.elapsedMs);
    out.number(step.lastTimeIndex);
    out.number(step.durationMs);
    out.number(step.startDelayMs);
    putActionData(out,step);
}
inline SavedSubAction getSubAction(Reader &in)
{
    SavedSubAction step;
    step.type = int(in.count(255));
    const auto flags = in.count(511);
    step.uninterruptible = flags & 1;
    step.interruptable = flags >> 1;
    step.elapsedMs = int(in.number());
    step.lastTimeIndex = int(in.number());
    step.durationMs = int(in.number());
    step.startDelayMs = int(in.number());
    getActionData(in,step);
    return step;
}

inline void putItem(Writer &out,const InventoryItem &item)
{
    out.write(item.tag);
    out.write(item.resource);
    out.number(item.nameId);
    out.write(item.nameOverride);
    out.number(item.base);
    out.number(item.stack);
    out.number(item.maximum);
    out.number(item.ability);
    out.number(item.material);
    unsigned flags = unsigned(item.plot) | (unsigned(item.damaged)<<1) |
                     (unsigned(item.droppable)<<2) | (unsigned(item.indestructible)<<3);
    // Earlier collectors did not retain the Unique or Stealable
    // values. Keep missing traits distinct from explicitly cleared ones.
    if (item.traits)
        flags |= 0x10 | (unsigned(item.traits->stealable)<<5) | (unsigned(item.traits->unique)<<8);
    if (item.traits && item.traits->hasRunes)
        flags |= 0x40 | (unsigned(*item.traits->hasRunes) << 7);
    if (item.grouping)
        flags |= 0x10000 | (unsigned(item.grouping->irremovable) << 17) |
                 (unsigned(item.grouping->infinite) << 18);
    if (item.price) flags |= 0x80000;
    out.number(flags);
    if (item.traits) out.number(item.traits->materialProgression);
    if (item.grouping) {
        out.count(item.grouping->properties);
        for (auto [key,power] : item.grouping->properties) {
            out.number(key);
            out.number(power);
        }
    }
    if (item.price) {
        out.number(item.price->base);
        out.number(item.price->current);
    }
}

inline void getItem(Reader &in,InventoryItem &item)
{
    item.tag = in.text();
    item.resource = in.text();
    item.nameId = in.number();
    item.nameOverride = getNameOverride(in);
    item.base = int(in.number());
    item.stack = int(in.number());
    item.maximum = int(in.number());
    item.ability = int(in.number());
    item.material = int(in.number());
    const auto bits = in.number();
    require(bits < 0x100000 && ((bits & 0x10) || (bits & 0xffff) < 16) &&
            (!(bits & 0x80) || (bits & 0x40)) && (!(bits & 0x60000) || (bits & 0x10000)));
    if (bits & 0x10) item.traits = ItemTraits{std::uint8_t(bits>>8), bool(bits & 0x20), int(in.number()),std::nullopt};
    if (bits & 0x40) item.traits->hasRunes = bool(bits & 0x80);
    if (bits & 0x10000) {
        auto &group = item.grouping.emplace();
        group.irremovable = bits & 0x20000;
        group.infinite = bits & 0x40000;
        for (auto i=in.count(1024); i; --i) {
            const int key = int(in.number());
            group.properties.emplace_back(key,int(in.number()));
        }
    }
    if (bits & 0x80000) item.price = InventoryItem::Price{int(in.number()),int(in.number())};
    item.plot = bits & 1;
    item.damaged = bits & 2;
    item.droppable = bits & 4;
    item.indestructible = bits & 8;
}

inline void putInventory(Writer &out, const Inventory &inventory)
{
    inventory.validate();
    out.number(inventory.party);
    out.count(inventory.holders);
    for (const auto &[id,row] : inventory.holders) {
        out.number(id);
        out.number(row.type);
        out.number(row.shared);
        // The original bit-zero weapon set remains readable without
        // the optional script and pose data used for campaign orders.
        const auto fields = row.activeSet | (unsigned(bool(row.eventScript)) << 1) |
                            (unsigned(!row.disabledEvents.empty()) << 2) |
                            (unsigned(bool(row.orientation)) << 3) |
                            (unsigned(bool(row.combatantType)) << 4) |
                            (unsigned(bool(row.rank)) << 5) |
                            (unsigned(bool(row.classRanks)) << 6) |
                            (unsigned(bool(row.orders)) << 7) |
                            (unsigned(row.nameId != ~0u || !row.nameOverride.empty()) << 8) |
                            (unsigned(bool(row.plotObject)) << 9) |
                            (unsigned(row.plotObject.value_or(false)) << 10) |
                            (unsigned(row.orders && row.orders->subactions) << 11) |
                            (unsigned(bool(row.packageAI)) << 12) |
                            (unsigned(bool(row.gore)) << 13) |
                            (unsigned(bool(row.tactics)) << 14) |
                            (unsigned(bool(row.templateWeaponsDrawn)) << 15) |
                            (unsigned(row.templateWeaponsDrawn.value_or(false)) << 16) |
                            (unsigned(row.noPermanentDeath) << 17) |
                            (unsigned(row.pooledCreature) << 18) |
                            (unsigned(row.money != 0) << 19) |
                            (unsigned(row.bodyBagId != ~0u) << 20) |
                            (unsigned(row.itemsScaled) << 21) |
                            (unsigned(row.statue) << 22) |
                            (unsigned(row.roam.radius != 0 || !(row.roam.center == ScriptVector{})) << 23) |
                            (unsigned(row.treasureCategory != 0) << 24) |
                            (unsigned(!row.controllable) << 25) |
                            (unsigned(id == inventory.party && !inventory.approvals.empty()) << 26);
        out.number(fields);
        if (row.money) out.number(row.money);
        if (row.bodyBagId != ~0u) out.number(row.bodyBagId);
        if (fields & (1u << 23)) {
            out.scalar(row.roam.center.x);
            out.scalar(row.roam.center.y);
            out.scalar(row.roam.center.z);
            out.scalar(row.roam.radius);
        }
        if (row.treasureCategory) out.number(row.treasureCategory);
        if (fields & (1u << 26)) {
            out.count(inventory.approvals);
            for (const auto &[actor,entry] : inventory.approvals) {
                out.number(actor);
                out.number(entry.level);
                out.number(entry.description);
                out.write(entry.literal);
            }
        }
        if (row.eventScript) out.write(*row.eventScript);
        if (!row.disabledEvents.empty()) {
            out.count(row.disabledEvents);
            for (auto id : row.disabledEvents) out.number(id);
        }
        if (row.orientation) for (auto value : *row.orientation) out.scalar(value);
        if (row.combatantType) out.number(*row.combatantType);
        if (row.rank) out.number(*row.rank);
        if (row.classRanks) {
            out.count(*row.classRanks);
            for (auto [id,rank] : *row.classRanks) { out.number(id); out.number(rank); }
        }
        if (row.orders) {
            out.number(bool(row.orders->current));
            if (row.orders->current) putCommand(out,*row.orders->current);
            out.count(row.orders->pending);
            for (const auto &cmd : row.orders->pending) putCommand(out,cmd);
            if (row.orders->subactions) {
                out.count(*row.orders->subactions);
                for (const auto &step : *row.orders->subactions) putSubAction(out,step);
            }
        }
        if (fields & 256) {
            out.number(row.nameId);
            out.write(row.nameOverride);
        }
        if (row.packageAI) out.number(*row.packageAI);
        if (row.gore) out.scalar(*row.gore);
        if (row.tactics) {
            out.number(row.tactics->enabled);
            out.count(row.tactics->entries);
            for (const auto &entry : row.tactics->entries) {
                out.number(entry.enabled);
                out.number(entry.target);
                out.number(entry.condition);
                out.number(entry.command);
                out.number(entry.parameter);
                out.number(entry.targetObject);
                out.number(entry.conditionObject);
                out.write(entry.itemTag);
            }
        }
        out.number(row.capacity);
        out.count(row.equipped);
        for (const auto &e : row.equipped) {
            out.number(e.id);
            out.number(e.slot);
            out.number(e.set);
        }
        for (auto bag : {&row.backpack,&row.plot}) {
            out.count(*bag);
            for (auto item : *bag) out.number(item);
        }
    }
    out.count(inventory.items);
    for (const auto &[id,item] : inventory.items) {
        out.number(id);
        putItem(out,item);
    }
}

inline Inventory getInventory(Reader &in, unsigned module, unsigned area)
{
    Inventory inventory;
    inventory.area = area;
    inventory.module = module;
    inventory.party = in.number();
    for (auto n = in.count(32768); n; --n) {
        const auto id = in.number();
        auto [it,added] = inventory.holders.try_emplace(id);
        require(added);
        auto &row = it->second;
        row.type = int(in.number());
        row.shared = in.number();
        const auto fields = in.count((1u << 27)-1);
        // CCCreature starts controllable. Older packs have no override.
        row.controllable = !(fields & (1u << 25));
        row.noPermanentDeath = (fields & (1u << 17)) != 0;
        row.pooledCreature = (fields & (1u << 18)) != 0;
        row.itemsScaled = (fields & (1u << 21)) != 0;
        row.statue = (fields & (1u << 22)) != 0;
        if (fields & (1u << 19)) row.money = int(in.number());
        if (fields & (1u << 20)) row.bodyBagId = in.number();
        if (fields & (1u << 23)) {
            row.roam.center = {in.scalar(),in.scalar(),in.scalar()};
            row.roam.radius = in.scalar();
        }
        if (fields & (1u << 24)) row.treasureCategory = int(in.number());
        if (fields & (1u << 26)) {
            require(id == inventory.party);
            for (auto count = in.count(4096,1); count; --count) {
                const auto actor = in.number();
                FollowerApproval entry{int(in.number()),in.number(),in.read<std::string>(4096)};
                require(inventory.approvals.emplace(actor,std::move(entry)).second);
            }
        }
        require(!(fields & 65536) || (fields & 32768));
        if (fields & 32768) row.templateWeaponsDrawn = bool(fields & 65536);
        require(!(fields & 1024) || (fields & 512));
        require(!(fields & 2048) || (fields & 128));
        if (fields & 512) row.plotObject = bool(fields & 1024);
        row.activeSet = fields & 1;
        if (fields & 2) row.eventScript = in.text();
        if (fields & 4) {
            for (auto i = in.count(4096,1); i; --i) row.disabledEvents.push_back(int(in.number()));
        }
        if (fields & 8) for (auto &value : row.orientation.emplace()) value = in.scalar();
        if (fields & 16) row.combatantType = int(in.number());
        if (fields & 32) row.rank = int(in.number());
        if (fields & 64) {
            auto &classes = row.classRanks.emplace();
            for (auto i = in.count(1024); i; --i) {
                const int key = int(in.number());
                require(classes.emplace(key,int(in.number())).second);
            }
        }
        if (fields & 128) {
            auto &orders = row.orders.emplace();
            if (in.count(1)) orders.current = getCommand(in);
            for (auto i = in.count(1024); i; --i) orders.pending.push_back(getCommand(in));
            if (fields & 2048) {
                auto &actions = orders.subactions.emplace();
                for (auto i = in.count(1024); i; --i) actions.push_back(getSubAction(in));
            }
        }
        if (fields & 256) {
            row.nameId = in.number();
            row.nameOverride = getNameOverride(in);
            require(row.nameId != ~0u || !row.nameOverride.empty());
        }
        if (fields & 4096) row.packageAI = int(in.number());
        if (fields & 8192) row.gore = in.scalar();
        if (fields & 16384) {
            auto &tactics = row.tactics.emplace();
            tactics.enabled = in.count(1) != 0;
            for (auto i = in.count(1024); i; --i)
                tactics.entries.push_back({
                    in.count(1) != 0, int(in.count(255)), int(in.count(65535)),
                    int(in.number()), int(in.number()), in.number(), in.number(), in.text()
                });
        }
        row.capacity = int(in.number());
        for (auto i = in.count(510); i; --i)
            row.equipped.push_back({in.number(),in.count(254),in.count(1)});
        for (auto bag : {&row.backpack,&row.plot})
            for (auto i = in.count(65536); i; --i) bag->push_back(in.number());
    }
    for (auto n = in.count(65536); n; --n) {
        const auto id = in.number();
        auto [it,added] = inventory.items.try_emplace(id);
        require(added);
        auto &item = it->second;
        item.id = id;
        getItem(in,item);
    }
    inventory.validate();
    return inventory;
}
} // namespace dao::vita::campaign::binary
