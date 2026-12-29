#pragma once

#include "item.h"
#include "pack_io.h"

namespace dao::vita::campaign::binary {
inline void putStats(Writer &out, const std::vector<SavedStat> &entries)
{
    out.count(entries);
    for (auto &p : entries) {
        out.number(unsigned(p.list));
        out.number(p.id);
        out.number(unsigned(bool(p.base)) | (unsigned(bool(p.modifier)) << 1) |
                   (unsigned(bool(p.current)) << 2));
        if (p.base) out.scalar(*p.base);
        if (p.modifier) out.scalar(*p.modifier);
        if (p.current) {
            out.scalar(*p.current);
            out.number(p.regen);
            out.number(p.combatRegen);
        }
    }
}

inline void getStats(Reader &in, std::vector<SavedStat> &entries)
{
    for (auto n = in.count(65536); n; --n) {
        SavedStat p;
        p.list = SavedStat::List(in.count(2));
        p.id = in.count(65535);
        const unsigned fields = in.count(7);
        if (fields & 1) p.base = in.scalar();
        if (fields & 2) p.modifier = in.scalar();
        if (fields & 4) {
            p.current = in.scalar();
            p.regen = int(in.number());
            p.combatRegen = int(in.number());
        }
        entries.push_back(p);
    }
}

// DVI5 and DVO1 retain the distinction between absent state and false.
inline void putTraits(Writer &out, const Actor &actor)
{
    const auto mask = unsigned(bool(actor.team)) | (unsigned(bool(actor.immortal)) << 1) |
                      (unsigned(bool(actor.appearance)) << 2) | (unsigned(bool(actor.autoLevel)) << 3) |
                      (unsigned(bool(actor.canLevelUp)) << 4) | (unsigned(!actor.resource.empty()) << 5) |
                      (unsigned(bool(actor.conversation)) << 6);
    out.number(mask);
    if (actor.team) out.number(*actor.team);
    if (actor.immortal) out.number(*actor.immortal);
    if (actor.appearance) out.number(*actor.appearance);
    if (actor.autoLevel) {
        // CreatureAbilities::ReadFromSave sign-extends its saved byte.
        require(*actor.autoLevel >= -128 && *actor.autoLevel <= 127);
        out.number(std::uint8_t(*actor.autoLevel));
    }
    if (actor.canLevelUp) out.number(*actor.canLevelUp);
    if (!actor.resource.empty()) out.write(actor.resource);
    if (actor.conversation) out.write(*actor.conversation);
}

inline void getTraits(Reader &in, Actor &actor)
{
    const auto mask = in.count(127);
    if (mask & 1) actor.team = int(in.number());
    if (mask & 2) actor.immortal = bool(in.count(1));
    if (mask & 4) actor.appearance = in.number();
    if (mask & 8) actor.autoLevel = int(std::int8_t(in.count(255)));
    if (mask & 16) actor.canLevelUp = bool(in.count(1));
    if (mask & 32) actor.resource = in.text();
    if (mask & 64) actor.conversation = in.text();
}
} // namespace dao::vita::campaign::binary
