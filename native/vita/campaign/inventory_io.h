#pragma once

#include "inventory.h"
#include "pack_io.h"
#include "utf.h"

namespace dao::vita::campaign::binary {
inline void putInventory(Writer &out, const Inventory &inventory)
{
    inventory.validate();
    out.number(inventory.party);
    out.count(inventory.holders);
    for (const auto &[id,row] : inventory.holders) {
        out.number(id);
        out.number(row.type);
        out.number(row.shared);
        out.number(row.activeSet);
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
        out.number(flags);
        if (item.traits) out.number(item.traits->materialProgression);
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
        row.activeSet = in.count(1);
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
        item.tag = in.text();
        item.resource = in.text();
        item.nameId = in.number();
        item.nameOverride = in.read<std::string>(4096);
        if (!item.nameOverride.empty()) {
            require(item.nameOverride.find('\0') == std::string::npos);
            std::wstring units;
            detail::appendUtf8(units,item.nameOverride);
        }
        item.base = int(in.number());
        item.stack = int(in.number());
        item.maximum = int(in.number());
        item.ability = int(in.number());
        item.material = int(in.number());
        const auto bits = in.number();
        require(!(bits & ~0xff3fu) && ((bits & 0x10) || bits < 16));
        if (bits & 0x10) item.traits = ItemTraits{std::uint8_t(bits>>8), bool(bits & 0x20), int(in.number())};
        item.plot = bits & 1;
        item.damaged = bits & 2;
        item.droppable = bits & 4;
        item.indestructible = bits & 8;
    }
    inventory.validate();
    return inventory;
}
} // namespace dao::vita::campaign::binary
