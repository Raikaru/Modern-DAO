#include "effect.h"
#include "indexed_pack.h"
#include <set>

namespace dao::vita::campaign {
namespace {
using binary::require;
constexpr unsigned magic = 0x31455644; // DVE1
constexpr unsigned maxOwners = 32768, maxEffects = 16384, maxValues = 4096;

binary::Bytes put(const ActiveEffects &source)
{
    binary::Writer out;
    out.number(source.module);
    out.number(source.area);
    out.number(source.nextId);
    out.count(source.byOwner);
    for (const auto &[id, list] : source.byOwner) {
        out.number(id);
        out.count(list);
        for (const auto &e : list) {
            out.number(e.id);
            out.number(e.creator);
            out.number(e.type);
            out.number(e.durationType);
            out.number(e.durationMs);
            out.number(e.elapsedMs);
            out.number(e.animation);
            out.number(e.animationPriority);
            out.number(e.flags);
            out.number(e.ability);
            out.number(unsigned(e.invalid) | (unsigned(bool(e.engine)) << 1));
            out.count(e.integers);
            for (auto value : e.integers) out.number(value);
            out.count(e.floats);
            for (auto value : e.floats) out.scalar(value);
            out.count(e.objects);
            for (auto value : e.objects) out.number(value);
            out.count(e.strings);
            for (auto &value : e.strings) out.write(value);
            if (e.engine) {
                require(e.engine->integers.size() <= maxValues && e.engine->flags.size() <= maxValues);
                out.count(e.engine->integers);
                for (auto value : e.engine->integers) out.number(value);
                out.count(e.engine->flags);
                for (auto value : e.engine->flags) out.number(value);
                require(e.engine->floats.size() <= maxValues);
                out.count(e.engine->floats);
                for (auto value : e.engine->floats) out.scalar(value);
            }
            require(out.bytes.size() <= binary::maximumSize);
        }
    }
    return std::move(out.bytes);
}
} // namespace

const ScriptEffect *ActiveEffects::topAnimation(unsigned owner) const
{
    const ScriptEffect *best = nullptr;
    auto it = byOwner.find(owner);
    if (it != byOwner.end())
        for (const auto &effect : it->second) if (effect.outranks(best)) best = &effect;
    return best;
}

void ActiveEffects::validateRemovals(const std::vector<EffectRemoval> &changes) const
{
    std::set<std::pair<unsigned,unsigned>> seen;
    for (const auto &op : changes) {
        const auto &list = byOwner.at(op.owner);
        const auto &effect = list.at(op.index);
        if (effect.invalid || effect.id != op.id || !seen.emplace(op.owner,op.index).second ||
            (effect.durationType >= 4 && effect.durationType <= 6))
            throw std::runtime_error("Invalid campaign effect removal");
    }
}

void ActiveEffects::applyRemovals(const std::vector<EffectRemoval> &changes)
{
    validateRemovals(changes);
    // EndEffect invalidates the record. Preserve indices for later ordered
    // queries and the host's teardown callbacks.
    for (const auto &op : changes) byOwner.at(op.owner).at(op.index).invalid = true;
}

std::vector<std::uint8_t> ActiveEffects::encode(const std::vector<ActiveEffects> &saves)
{
    return binary::pack(magic, saves, put);
}

ActiveEffects ActiveEffects::read(const std::string &path, unsigned slot)
{
    const auto bytes = binary::unpack(magic, path, slot);
    binary::Reader in{bytes};
    ActiveEffects result;
    result.module = in.number();
    result.area = in.number();
    result.nextId = in.number();
    require(result.module != ~0u && result.area != ~0u && result.module != result.area);
    unsigned remaining = maxEffects;
    for (auto i = in.count(maxOwners); i; --i) {
        const auto id = in.number();
        auto [holder, added] = result.byOwner.try_emplace(id);
        require(added && id != ~0u);
        for (auto j = in.count(remaining); j; --j) {
            --remaining;
            auto &e = holder->second.emplace_back();
            e.id = in.number();
            e.creator = in.number();
            e.type = int(in.number());
            e.durationType = int(in.number());
            e.durationMs = int(in.number());
            e.elapsedMs = int(in.number());
            e.animation = int(in.number());
            e.animationPriority = int(in.number());
            e.flags = int(in.number());
            e.ability = int(in.number());
            const auto fields = in.count(3);
            e.invalid = fields & 1;
            for (auto n = in.count(maxValues); n; --n) e.integers.push_back(int(in.number()));
            for (auto n = in.count(maxValues); n; --n) e.floats.push_back(in.scalar());
            for (auto n = in.count(maxValues); n; --n) e.objects.push_back(in.number());
            for (auto n = in.count(maxValues); n; --n) {
                auto text = in.read<std::string>(65536);
                require(text.find('\0') == text.npos);
                e.strings.push_back(std::move(text));
            }
            if (fields & 2) {
                auto engine = std::make_shared<EffectEngineData>();
                for (auto n = in.count(maxValues); n; --n) engine->integers.push_back(int(in.number()));
                for (auto n = in.count(maxValues); n; --n) engine->flags.push_back(std::uint8_t(in.count(255)));
                for (auto n = in.count(maxValues); n; --n) engine->floats.push_back(in.scalar());
                e.engine = std::move(engine);
            }
        }
    }
    require(in.pos == bytes.size());
    return result;
}
} // namespace dao::vita::campaign
