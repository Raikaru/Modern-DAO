#include "effect.h"
#include "indexed_pack.h"
#include "Game/ScriptConstants.h"
#include <algorithm>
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
            out.number(unsigned(e.invalid) | (unsigned(bool(e.engine)) << 1) |
                       (unsigned(!e.vectors.empty()) << 2));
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
            if (!e.vectors.empty()) {
                require(e.vectors.size() <= maxValues);
                out.count(e.vectors);
                for (auto v : e.vectors) { out.scalar(v.x); out.scalar(v.y); out.scalar(v.z); }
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

bool ActiveEffects::startHeldVisual(unsigned owner,unsigned effectId)
{
    auto actor = byOwner.find(owner);
    if (!effectId || actor == byOwner.end()) return false;
    for (auto &effect : actor->second) {
        if (effect.id != effectId || effect.invalid || !effect.engine) continue;
        const auto &params = effect.engine->integers;
        if (params.size() <= 5 || !params[2] || params[5] != 1) continue;
        // The callback releases the hold without clearing HeldVisual.
        // A pending effect or a replay copy may still share the parameters.
        auto started = std::make_shared<EffectEngineData>(*effect.engine);
        started->integers[5] = 0;
        effect.engine = std::move(started);
        return true;
    }
    return false;
}

namespace {
float multiplier(const ActiveEffects &active,unsigned owner,std::initializer_list<int> types)
{
    const auto actor=active.byOwner.find(owner);
    float scale=1;
    if (actor==active.byOwner.end()) return scale;
    for (int type : types)
        for (const auto &effect : actor->second) {
            if (effect.type!=type || effect.invalid) continue;
            // EffectsManager::GetEffectFloatProduct reads private engine
            // float 1. CDataArrays::GetFloat returns zero for absent cells.
            const auto factor=effect.engine && effect.engine->floats.size()>1
                ? effect.engine->floats[1] : 0.f;
            scale*=factor;
        }
    return scale;
}
} // namespace

float ActiveEffects::alpha(unsigned owner) const
{
    return multiplier(*this,owner,{10});
}

float ActiveEffects::movementSpeedMultiplier(unsigned owner) const
{
    // Both effect types share ApplyMovementRate and RemoveMovementRate.
    // Rebuild after expiry, removal or load using the PC's group order.
    return multiplier(*this,owner,{9,11});
}

float ActiveEffects::abilityUpkeepCost(unsigned owner) const
{
    // EffectsManager updates the creature's display field on ApplyEffect
    // and EndEffect. Derive it from the same list so it survives a reload.
    float total = 0;
    auto found = byOwner.find(owner);
    if (found != byOwner.end())
        for (const auto &e : found->second)
            if (e.type == ScriptEffect::abilityUpkeep && !e.invalid && !e.floats.empty())
                total += e.floats[0];
    return total;
}

void ActiveEffects::validateRemovals(const std::vector<EffectRemoval> &changes) const
{
    std::set<std::pair<unsigned,unsigned>> seen;
    for (const auto &op : changes) {
        const auto &list = byOwner.at(op.owner);
        const auto &effect = list.at(op.index);
        const bool protectedRecord = effect.durationType>=4 && effect.durationType<=6;
        const bool allowed = op.equipment ? !op.revival && effect.durationType==ScriptEffect::equipmentDuration &&
                                             effect.creator!=~0u :
            op.revival ? effect.durationType==ScriptConst::EFFECT_DURATION_TYPE_DEATH : !protectedRecord;
        if (effect.invalid || effect.id != op.id || !seen.emplace(op.owner,op.index).second || !allowed)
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

void ActiveEffects::validateChanges(const std::vector<EffectApplication> &applications,
                                   const std::vector<EffectRemoval> &removals) const
{
    validateRemovals(removals);
    if (applications.size() > 256) throw std::runtime_error("Campaign effect application limit");
    std::map<unsigned,std::size_t> counts;
    for (const auto &op : applications) {
        const auto &e = op.effect;
        const bool timed = e.durationType == ScriptConst::EFFECT_DURATION_TYPE_TEMPORARY;
        const bool scripted = (e.durationType == ScriptConst::EFFECT_DURATION_TYPE_INSTANT ||
                               timed ||
                               (e.durationType == ScriptConst::EFFECT_DURATION_TYPE_PERMANENT &&
                                e.persistentStat()) ||
                               (e.durationType == ScriptEffect::equipmentDuration && e.creator != ~0u)) &&
                              e.type >= 12 && e.type != 0x415;
        const bool camera = e.type == 6 && e.durationType == ScriptConst::EFFECT_DURATION_TYPE_TEMPORARY;
        const bool volume = e.type==5 && (timed || e.durationType==ScriptConst::EFFECT_DURATION_TYPE_PERMANENT) &&
                            !e.integers.empty() && !e.objects.empty() && e.objects.front()!=~0u;
        const bool scale = (e.type == 9 || e.type == 10 || e.type == 11) &&
                           (timed || e.durationType == ScriptConst::EFFECT_DURATION_TYPE_PERMANENT);
        const bool visual = e.type == 4 && (e.durationType == ScriptConst::EFFECT_DURATION_TYPE_INSTANT ||
                                            e.durationType == ScriptConst::EFFECT_DURATION_TYPE_TEMPORARY ||
                                            e.durationType == ScriptConst::EFFECT_DURATION_TYPE_PERMANENT);
        const bool death = e.type == 7 && e.durationType == ScriptConst::EFFECT_DURATION_TYPE_DEATH &&
                           (e.invalid || (e.animationPriority == 999 && e.animation != 0 && e.engine));
        const bool paralyze = timed && e.type == ScriptEffect::paralyze &&
            (e.invalid || (e.animationPriority == ScriptEffect::paralyzePriority &&
                           e.flags == ScriptEffect::paralyzeFlags && e.engine));
        const bool animated = scripted && timed && e.animation && e.engine;
        if (!op.dispatched || op.target == ~0u ||
            (!death && !paralyze && (!(scripted || camera || visual || scale || volume) ||
                                     (e.animationPriority > 0 && !animated))))
            throw std::runtime_error("Unresolved campaign effect application");
        auto it = byOwner.find(op.target);
        const auto existing = it == byOwner.end() ? 0 : it->second.size();
        if (++counts[op.target] + existing > maxEffects) throw std::runtime_error("Campaign effect list full");
    }
}

void ActiveEffects::applyChanges(const std::vector<EffectApplication> &applications,
                                const std::vector<EffectRemoval> &removals)
{
    validateChanges(applications,removals);
    for (const auto &op : removals) byOwner.at(op.owner).at(op.index).invalid = true;
    for (const auto &op : applications) {
        auto &list = byOwner[op.target];
        appended.try_emplace(op.target,list.size());
        list.push_back(op.effect);
    }
}

void ActiveEffects::restorePending(const std::map<unsigned,unsigned> &counts)
{
    for (const auto &[owner,start] : counts) {
        const auto found=byOwner.find(owner);
        if (found==byOwner.end() || start>found->second.size())
            throw std::invalid_argument("Bad pending effect range");
    }
    appended.clear();
    appended.insert(counts.begin(),counts.end());
}

void ActiveEffects::discardFinished(unsigned elapsedMs)
{
    advance(elapsedMs);
}

std::vector<EffectRemoval> ActiveEffects::advance(unsigned elapsedMs,
                                                   const std::function<bool(unsigned)> &active)
{
    std::vector<EffectRemoval> due;
    // EffectsManager::Update drops started instant effects without
    // raising REMOVE_EFFECT. Camera shakes and visual effects have native
    // teardown and also raise no script notification.
    for (auto it = appended.begin(); it != appended.end();) {
        const auto [owner,start] = *it;
        auto &list = byOwner.at(owner);
        if (start > list.size()) throw std::runtime_error("Invalid campaign effect suffix");
        // Compact before collecting indices. Removal scripts can query
        // or remove other effects, including other records due this tick.
        auto keep = list.begin()+start;
        for (auto entry = keep; entry != list.end(); ++entry) {
            auto &e = *entry;
            if (e.invalid || e.durationType == ScriptConst::EFFECT_DURATION_TYPE_INSTANT) continue;
            // AgeEffect advances temporary records only. A duration of
            // zero on a death effect does not retire its animation.
            if (e.durationType == ScriptConst::EFFECT_DURATION_TYPE_TEMPORARY &&
                ((e.type<12 && e.type!=5) || !active || active(owner))) {
                const auto elapsed = std::int64_t(e.elapsedMs) + elapsedMs;
                if (elapsed >= e.durationMs) {
                    if (e.type<12) continue;
                    e.elapsedMs = e.durationMs;
                    due.push_back({owner,unsigned(keep-list.begin()),e.id});
                } else e.elapsedMs = int(elapsed);
            }
            if (entry!=keep) *keep=std::move(e);
            ++keep;
        }
        list.erase(keep,list.end());
        if (list.size() == start) it = appended.erase(it);
        else ++it;
    }
    return due;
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
            const auto fields = in.count(7);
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
            if (fields & 4)
                for (auto n = in.count(maxValues); n; --n)
                    e.vectors.push_back({in.scalar(),in.scalar(),in.scalar()});
        }
    }
    require(in.pos == bytes.size());
    return result;
}
} // namespace dao::vita::campaign
