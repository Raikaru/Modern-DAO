#include "catalog.h"
#include "pack_io.h"
#include <set>
#include <stdexcept>

namespace dao::vita::campaign {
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
} // namespace

std::vector<std::uint8_t> Replay::encode() const
{
    Writer out;
    const bool modals = !saves.empty() && !saves.front().party.empty() &&
                        saves.front().party.front().activeModals.has_value();
    out.number(modals ? withModals : magic);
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
        out.count(save.party);
        for (const auto &actor : save.party) {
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
        }
    }
    require(out.bytes.size() <= maximumSize);
    return std::move(out.bytes);
}

Replay Replay::decode(const Bytes &data)
{
    Reader in{data};
    const auto format = in.number();
    require(data.size() <= maximumSize && (format == magic || format == withModals));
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
    for (auto n = in.count(256, 1); n; --n) {
        Snapshot save;
        std::set<unsigned> seen;
        for (auto k = in.count(64, 1); k; --k) {
            Actor actor;
            actor.id = in.number();
            require(actor.id != ~0u && seen.insert(actor.id).second);
            actor.tag = in.text();
            actor.race = int(in.count(255));
            actor.followerState = int(in.count(255));
            actor.active = in.count(1) != 0;
            for (auto j = in.count(65536); j; --j) actor.abilities.push_back(int(in.number()));
            if (format == withModals) {
                auto &modals = actor.activeModals.emplace();
                for (auto j = in.count(4096); j; --j) modals.push_back(int(in.number()));
            }
            for (auto j = in.count(4096); j; --j)
                actor.properties.push_back({int(in.number()), in.scalar(), in.scalar(), in.scalar(), in.scalar()});
            save.party.push_back(std::move(actor));
        }
        pack.saves.push_back(std::move(save));
    }
    require(in.pos == data.size());
    return pack;
}
} // namespace dao::vita::campaign
