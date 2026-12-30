#include "effect_stage.h"
#include "area.h"
#include "worksheets.h"
#include "Game/ScriptConstants.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace dao::vita::campaign {
namespace {
constexpr int executeEffect = 0x20, executeStep = 0x33;

template<class T> T at(const std::vector<T> &values, unsigned index, T fallback = {})
{
    return index < values.size() ? values[index] : fallback;
}

template<class T> void put(std::vector<T> &values, unsigned index, T value, T fallback = {})
{
    if (index >= values.size()) values.resize(index+1,fallback);
    values[index] = value;
}

int addLength(int elapsed, int ms)
{
    if (ms < 0 || elapsed > std::numeric_limits<int>::max() - ms)
        throw UnsupportedScript("Invalid effect clip length");
    return elapsed + ms;
}
}

bool synchronizedEffect(const ScriptEffect &effect,const Worksheets *rules)
{
    // CGameEffect::IsSync and the distance gate read two distinct cells.
    if (effect.type == 7) return at(effect.integers,0) > 0;
    if (!effect.ability || effect.animationPriority <= 0 || !effect.animation) return false;
    if (!rules) throw UnsupportedScript("Missing effect ability worksheet");
    const unsigned bits = rules->number(0x65,effect.ability,0x414a699c).value_or(0);
    float value;
    std::memcpy(&value,&bits,sizeof(value));
    return value > 0;
}

int defaultEffectFlags(const AreaContext &context, unsigned owner)
{
    if (!context.worksheets || !context.appearance)
        throw UnsupportedScript("Missing creature effect defaults");
    return int(context.worksheets->number(2,int(context.appearance(owner)),0x88d2a3e7).value_or(0));
}

int ActiveEffects::flags(unsigned owner) const
{
    int result = 0;
    auto it = byOwner.find(owner);
    if (it != byOwner.end())
        for (const auto &effect : it->second) if (!effect.invalid) result |= effect.flags;
    return result;
}

int effectFlags(const AreaContext &context, unsigned owner)
{
    if (!context.effects) throw UnsupportedScript("Missing active effects");
    return defaultEffectFlags(context,owner) | context.effects->flags(owner);
}

SavedSubAction beginEffect(const ActorCommand &command)
{
    if (command.type != executeEffect) throw UnsupportedScript("Expected ExecuteEffect command");
    SavedSubAction result;
    result.type = executeStep;
    static_cast<ActionData &>(result) = command;
    put(result.integers,0,0);
    return result;
}

// Mirrors CSSubActionHandler::ExecuteEffect. Saved integer 0 holds a
// type, never an effect ID. The priority test is repeated on every step.
class EffectResolver {
    const SavedSubAction &source;
    const EffectPlayback &input;
    const ScriptEffect *top;
    EffectStage result;

    const SavedSubAction &step() const { return result.updated ? *result.updated : source; }
    SavedSubAction &edit()
    {
        if (!result.updated) result.updated = source;
        return *result.updated;
    }
    int number(unsigned i) const { return at(step().integers,i); }
    bool flag(unsigned i) const { return at(step().flags,i) == 1; }
    void flag(unsigned i, bool value)
    {
        if (flag(i) != value) put(edit().flags,i,int(value));
    }
    const EffectEngineData &params() const
    {
        if (!top->engine) throw UnsupportedScript("Missing saved effect engine parameters");
        return result.engine ? *result.engine : *top->engine;
    }
    void engineFlag(unsigned i, bool value)
    {
        if (params().flag(i) == value) return;
        if (!result.engine) result.engine = std::make_shared<EffectEngineData>(*top->engine);
        put(result.engine->flags,i,std::uint8_t(value));
    }
    std::optional<EffectClip> lookup(int id) const
    {
        if (!id) return {};
        if (!input.clip) throw UnsupportedScript("Missing effect clip lookup");
        return input.clip(id);
    }
    EffectClip clip(int id) const
    {
        if (const auto value = lookup(id)) return *value;
        throw UnsupportedScript("Missing effect animation clip");
    }
    int state(int id) const
    {
        if (!input.rules || !id) return -1;
        return int(input.rules->number(0,id,0xe991bd51).value_or(~0u));
    }
    int transition(int id) const
    {
        if (!input.rules || !id) return 0;
        return int(input.rules->number(0,id,0xffc372e7).value_or(0));
    }
    int skipToLoop(int id) const
    {
        if (!id || !input.next) return id;
        const int previous = state(input.next);
        if (previous && previous == state(id) && !clip(id).looping) {
            for (int i = 0; i < 5 && id; ++i) {
                id = transition(id);
                if (id && clip(id).looping) break;
            }
        }
        return id;
    }
    int length(int id) const
    {
        int duration = 0;
        for (int i = 0; i < 5 && id; ++i) {
            const auto info = clip(id);
            if (info.looping && i) break;
            duration = addLength(duration,info.milliseconds);
            if (info.looping) break;
            if (!i && info.partnerMs) return addLength(duration,*info.partnerMs);
            id = transition(id);
        }
        return duration;
    }
    void once(int animation, unsigned creator, bool ground)
    {
        if (!flag(0)) {
            flag(0,true);
            edit().durationMs = addLength(source.elapsedMs,length(animation));
            if (animation) result.play = EffectPlay{animation,3.f,false,creator,ground,creator};
        }
        if (step().durationMs <= step().elapsedMs) result.status = EffectStage::complete;
    }
    void start()
    {
        const bool sync = synchronizedEffect(*top,input.rules);
        const bool alreadyPlaying = params().flag(0);
        int animation = alreadyPlaying ? top->animation : skipToLoop(top->animation);
        const auto partner = top->partnerFor(result.owner);
        int next = input.next;
        if (flag(3)) {
            const auto prior = at(step().objects,2,~0u);
            const auto creator = at(step().objects,3,~0u);
            result.release = EffectRelease{prior,creator,number(5),prior == creator ? 1 : 0x107};
            next = prior == creator ? 0x107 : 1;
        }
        result.stopSync = !sync;
        auto &action = edit();
        put(action.integers,2,0);
        put(action.integers,1,0);
        put(action.objects,1,~0u,~0u);
        put(action.objects,0,~0u,~0u);
        for (unsigned i : {0u,1u,2u}) flag(i,false);
        flag(3,sync);
        put(action.integers,5,top->ability);
        put(action.objects,2,partner,~0u);
        put(action.objects,3,top->creator,~0u);
        const bool manual = at(params().integers,0) == 1;
        if (flag(5) && !manual) {
            result.manual = false;
            flag(5,false);
        }
        if (number(0) == ScriptEffect::paralyze) result.pause = false;
        put(action.integers,0,top->type);
        if (top->type == ScriptEffect::paralyze) {
            result.pause = true;
            result.play = EffectPlay{next,2.5f,false};
            return;
        }
        if (!animation) {
            result.status = EffectStage::failed;
            return;
        }
        if (!sync && (input.effectFlags & 5) && state(input.next) == 1) animation = 3;
        if (sync) result.partner = partner;
        engineFlag(1,false);
        if (clip(animation).looping) {
            action.durationMs = 0;
            result.play = EffectPlay{animation,-2.f,true,top->creator};
            return;
        }
        if (alreadyPlaying) {
            engineFlag(0,false);
        } else if (at(params().integers,3)) {
            result.play = EffectPlay{animation,input.appearance == 0x4e29 ? -3.f : 2.5f,false,top->creator};
        } else {
            // PlayEffectOneShotPlaced requests the original clip, even
            // after SkipToStateLoop selected another animation above.
            animation = top->animation;
            result.play = EffectPlay{animation,3.f,false,top->creator,false,partner,top->ability};
        }
        action.durationMs = addLength(source.elapsedMs,length(animation));
        if (params().flag(2)) {
            engineFlag(2,false);
            flag(5,true);
        } else if (manual && !flag(5)) {
            result.manual = true;
            flag(5,true);
        }
    }
    void death()
    {
        result.zeroHealth = input.health > 0;
        if ((!input.visible && input.playing != 3) ||
            (input.playing && clip(input.playing).looping && state(input.playing) != 1))
            result.play = EffectPlay{3,-2.f,true,top->creator};
        if (params().flag(3)) flag(1,true);
        const bool expired = step().durationMs <= 0 || step().elapsedMs >= step().durationMs;
        if (!flag(1) && expired) {
            flag(1,true);
            result.death = AreaEvent{ScriptConst::EVENT_TYPE_DEATH,top->creator,{},result.owner};
        }
        if (flag(1)) engineFlag(3,true);
    }
    void recover()
    {
        int animation = 0;
        const bool paused = number(0) == ScriptEffect::paralyze;
        const bool stopped = flag(3) && input.bothRatesStopped;
        if (paused) result.pause = false;
        if (!flag(0)) {
            if (paused) animation = input.playing;
            else if (stopped) {
                animation = 0x107;
                flag(3,false);
            }
            else {
                put(edit().integers,4,3);
                animation = transition(input.playing);
                auto info = lookup(animation);
                if (info && info->looping) animation = transition(animation);
                if (!lookup(animation)) animation = 1;
            }
        } else if (number(4) > 0 && stopped) {
            // For three updates the original handler can switch an exit
            // already in progress when alignment finishes on both actors.
            animation = 0x107;
            flag(3,false);
            flag(0,false);
        }
        if (number(4) != 0) put(edit().integers,4,number(4) > 0 ? number(4)-1 : 0);
        if (animation && clip(animation).looping) {
            result.play = EffectPlay{animation,-2.f,true};
            result.status = EffectStage::complete;
        } else once(animation,~0u,true);
        if (result.status == EffectStage::complete && flag(5)) {
            flag(5,false);
            result.manual = false;
        }
    }
public:
    EffectResolver(unsigned owner, const SavedSubAction &action, const ActiveEffects &active,
                   const EffectPlayback &playback)
        : source(action), input(playback), top(active.topAnimation(owner))
    {
        if (owner == ~0u || source.type != executeStep) throw UnsupportedScript("Invalid ExecuteEffect stage");
        result.owner = owner;
        if (top) {
            result.effectId = top->id;
            result.original = top->engine;
        }
    }
    EffectStage run()
    {
        const auto threshold = number(2);
        if (top && top->animationPriority >= threshold) {
            if (number(0) != top->type || flag(0)) start();
            if (top->durationType == ScriptConst::EFFECT_DURATION_TYPE_DEATH) death();
        } else if (threshold > 0) once(number(1),at(source.objects,1,~0u),false);
        else if (number(0)) recover();
        else result.status = EffectStage::complete;
        return std::move(result);
    }
};

EffectStage resolveEffect(unsigned owner, const SavedSubAction &step, const ActiveEffects &active,
                          const EffectPlayback &input)
{
    return EffectResolver(owner,step,active,input).run();
}

void EffectStage::commit(SavedSubAction &step, ActiveEffects &active) const
{
    const auto *top = active.topAnimation(owner);
    if (step.type != executeStep || (top ? top->id : ~0u) != effectId || (top && top->engine != original))
        throw UnsupportedScript("Stale ExecuteEffect plan");
    if (updated) step = *updated;
    if (engine) {
        auto &list = active.byOwner.at(owner);
        auto index = std::size_t(top - list.data());
        list[index].engine = engine;
    }
}
} // namespace dao::vita::campaign
