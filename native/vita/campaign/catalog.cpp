#include "catalog.h"
#include "actor_io.h"
#include <set>
#include <stdexcept>

namespace dao::vita::campaign {
const Actor *Snapshot::findActor(unsigned id) const
{
    for (auto &member : party) if (member.id == id) return &member;
    for (auto &member : reserve) if (member.id == id) return &member;
    return nullptr;
}

Decision Catalog::test(const Equipment &item, unsigned itemId, const Actor &actor, const Actor &hero) const
{
    const Object instance{itemId, item.tag};
    Decision result{true, 0, 0};
    for (const auto id : item.restrictions) {
        const auto verdict = scripts.at(id).run({actor, hero, instance});
        result.instructions += verdict.instructions;
        result.commands += verdict.commands;
        if (!verdict.allowed) {
            result.allowed = false;
            break;
        }
    }
    return result;
}

namespace {
using namespace binary;
constexpr unsigned magic = 0x31495644; // DVI1
constexpr unsigned withModals = 0x32495644; // DVI2
constexpr unsigned withPool = 0x33495644; // DVI3
constexpr unsigned withStats = 0x34495644; // DVI4
constexpr unsigned withIds = 0x35495644; // DVI5
} // namespace

std::vector<std::uint8_t> Replay::encode() const
{
    Writer out;
    const bool modals = !saves.empty() && !saves.front().party.empty() &&
                        saves.front().party.front().activeModals.has_value();
    const bool pool = !saves.empty() && saves.front().pool.has_value();
    const bool stats = !saves.empty() && saves.front().seenLines.has_value();
    const bool ids = !saves.empty() && saves.front().areaId != ~0u;
    require(!ids || stats);
    require(!pool || modals);
    require(!stats || pool);
    // A new campaign needs the installed item rules before a player
    // exists. Only DVI5 permits an empty snapshot list.
    out.number(saves.empty() || ids ? withIds : stats ? withStats : pool ? withPool : modals ? withModals : magic);
    out.count(catalog.scripts);
    for (const auto &[id, rule] : catalog.scripts) {
        out.number(id);
        out.write(rule.name());
        out.write(rule.bytes());
    }
    out.count(catalog.templates);
    for (const auto &item : catalog.templates) {
        out.write(item.resource);
        out.write(item.tag);
        out.count(item.restrictions);
        for (auto id : item.restrictions) out.number(id);
    }
    out.count(saves);
    for (const auto &save : saves) {
        require(save.seenLines.has_value() == stats && (stats || save.reserve.empty()));
        require((save.areaId != ~0u) == ids);
        if (ids) {
            out.number(save.moduleId);
            out.number(save.areaId);
            out.number(save.partyId);
            out.number(bool(save.autoLevelDefault));
            if (save.autoLevelDefault) out.number(*save.autoLevelDefault);
        }
        auto putActor = [&](const Actor &actor) {
            out.number(actor.id);
            out.write(actor.tag);
            out.number(actor.race);
            out.number(actor.followerState);
            out.number(actor.active);
            out.count(actor.abilities);
            for (int ability : actor.abilities) out.number(ability);
            require(modals == actor.activeModals.has_value());
            if (modals) {
                out.count(*actor.activeModals);
                for (int id : *actor.activeModals) out.number(id);
            }
            out.count(actor.properties);
            for (auto p : actor.properties) {
                out.number(p.id);
                out.scalar(p.base);
                out.scalar(p.modifier);
                out.scalar(p.current);
                out.scalar(p.total);
            }
            if (stats) {
                putStats(out, actor.saved);
                out.number(bool(actor.position));
                if (actor.position) for (auto value : *actor.position) out.scalar(value);
                out.number(actor.gender);
                out.number(bool(actor.stealth));
                if (actor.stealth) out.number(*actor.stealth);
                if (ids) putTraits(out, actor);
                else require(!actor.team && !actor.immortal && !actor.appearance && !actor.autoLevel &&
                             !actor.canLevelUp && actor.resource.empty() && !actor.conversation);
            }
        };
        out.count(save.party);
        for (auto &actor : save.party) putActor(actor);
        if (stats) {
            out.write(save.area);
            out.number(bool(save.money));
            if (save.money) out.number(*save.money);
            out.count(save.reserve);
            for (auto &actor : save.reserve) putActor(actor);
            out.count(*save.seenLines);
            for (auto line : *save.seenLines) out.number(line);
        }
        require(save.pool.has_value() == pool);
        if (pool) {
            out.number(save.leader);
            out.number(save.controlled);
            out.count(*save.pool);
            for (auto &member : *save.pool) {
                out.number(member.id);
                out.write(member.tag);
                out.number(member.followerState);
                out.number(member.active);
                out.number(member.summoned);
                out.number(member.membership.group);
                out.number(member.membership.overrideSet);
                out.number(member.membership.overrideValue);
                if (stats) {
                    out.number(member.charType);
                    out.number(member.substate);
                    out.number(member.locked);
                    out.number(member.followLeader);
                    out.number(member.nonPartyFollower);
                }
            }
            out.count(save.hostility.entries());
            for (auto [a,b] : save.hostility.entries()) {
                out.number(a);
                out.number(b);
            }
        }
    }
    require(out.bytes.size() <= maximumSize);
    return std::move(out.bytes);
}

Replay Replay::decode(const Bytes &data)
{
    Reader in{data};
    const auto format = in.number();
    const bool stats = format == withStats || format == withIds;
    require(data.size() <= maximumSize && (format == magic || format == withModals ||
                                          format == withPool || stats));
    Replay pack;
    auto &catalog = pack.catalog;
    for (auto n = in.count(4096, 1); n; --n) {
        const auto id = in.number();
        auto name = in.text();
        require(catalog.scripts.try_emplace(id, std::move(name), in.read<Bytes>(256u << 10)).second);
    }
    for (auto n = in.count(16384); n; --n) {
        Equipment entry{in.text(), in.text(), {}};
        for (auto k = in.count(256, 1); k; --k) {
            const auto id = in.number();
            require(catalog.scripts.count(id));
            entry.restrictions.push_back(id);
        }
        catalog.templates.push_back(std::move(entry));
    }
    for (auto n = in.count(256, format == withIds ? 0 : 1); n; --n) {
        Snapshot save;
        std::set<unsigned> seen;
        if (format == withIds) {
            save.moduleId = in.number();
            save.areaId = in.number();
            save.partyId = in.number();
            const std::set<unsigned> reserved{save.moduleId,save.areaId,save.partyId};
            require(reserved.size() == 3 && !reserved.count(~0u));
            if (in.count(1)) save.autoLevelDefault = int(in.count(255));
        }
        auto getActor = [&] {
            Actor actor;
            actor.id = in.number();
            require(actor.id != ~0u && seen.insert(actor.id).second);
            require(actor.id != save.moduleId && actor.id != save.areaId && actor.id != save.partyId);
            actor.tag = in.text();
            actor.race = int(in.count(255));
            actor.followerState = int(in.count(255));
            actor.active = in.count(1) != 0;
            for (auto j = in.count(65536); j; --j) actor.abilities.push_back(int(in.number()));
            if (format != magic) {
                auto &modals = actor.activeModals.emplace();
                for (auto j = in.count(4096); j; --j) modals.push_back(int(in.number()));
            }
            for (auto j = in.count(4096); j; --j)
                actor.properties.push_back({int(in.number()), in.scalar(), in.scalar(), in.scalar(), in.scalar()});
            if (stats) {
                getStats(in, actor.saved);
                if (in.count(1)) {
                    auto &p = actor.position.emplace();
                    for (auto &value : p) value = in.scalar();
                }
                actor.gender = int(in.number());
                require(actor.gender >= -1 && actor.gender <= 255);
                if (in.count(1)) actor.stealth = int(in.count(255));
                if (format == withIds) getTraits(in, actor);
            }
            return actor;
        };
        for (auto k = in.count(64, 1); k; --k) save.party.push_back(getActor());
        const auto active = seen;
        if (stats) {
            save.area = in.text();
            if (in.count(1)) save.money = int(in.number());
            for (auto k = in.count(255); k; --k) save.reserve.push_back(getActor());
            auto &history = save.seenLines.emplace();
            for (auto k = in.count(262144); k; --k) require(history.insert(in.number()).second);
        }
        if (format == withPool || stats) {
            save.leader = in.number();
            save.controlled = in.number();
            auto &pool = save.pool.emplace();
            std::set<unsigned> ids;
            for (auto k = in.count(256, 1); k; --k) {
                PoolMember member{{in.number(), in.text()}, int(in.count(255)), in.count(1) != 0};
                member.summoned = in.count(1) != 0;
                member.membership = {in.number(), in.count(1) != 0, in.count(1) != 0};
                if (stats) {
                    member.charType = in.number();
                    require(member.charType == ~0u || member.charType < 256);
                    member.substate = int(in.number());
                    member.locked = in.count(1);
                    member.followLeader = in.count(1);
                    member.nonPartyFollower = in.count(1);
                }
                require(member.id != ~0u && ids.insert(member.id).second);
                pool.push_back(std::move(member));
            }
            require(pool.front().id == save.party.front().id);
            for (auto id : seen) require(ids.count(id));
            require(!stats || ids == seen);
            require(save.leader == ~0u || active.count(save.leader));
            require(save.controlled == ~0u || active.count(save.controlled));
            for (auto k = in.count(65536); k; --k) {
                const unsigned a = in.number(), b = in.number();
                require(a > b && save.hostility.set(a, b, 1));
            }
        }
        pack.saves.push_back(std::move(save));
    }
    require(in.pos == data.size());
    return pack;
}
} // namespace dao::vita::campaign
