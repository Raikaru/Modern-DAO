#include "combat_vm.h"
#include "area.h"
#include "location_commands.h"
#include "utf.h"
#include "CVirtualMachine.h"
#include "Game/ScriptConstants.h"
#include "ScriptArray.h"

#include <cmath>
#include <limits>
#include <memory>

namespace dao::vita::campaign::detail {
namespace {
using namespace ScriptConst;
enum OrderCommand {
    Previous = 20, Current = 539, Type = 541, Priority = 730,
    GetInteger = 544, GetFloat = 546, SetFloat = 547,
    GetObject = 550, SetObject = 551, PlayerIssued = 628, EnableWeaponTrail = 185, SwitchWeapons = 162,
    Deathblow = 246, Turn = 327, MoveLocation = 559, MoveObject = 560, MoveAway = 561,
    Attack = 566, PlayAnimation = 569, Wait = 578, JumpLocation = 581,
    UseAbility = 582, ShowSpecialMoveFloaties = 601, MovePoints = 644
};

void check(bool ok)
{
    if (!ok) throw std::runtime_error("Unexpected actor command argument");
}
template <class T> T at(const std::vector<T> &v, int index, T fallback)
{
    return unsigned(index) < v.size() ? v[unsigned(index)] : fallback;
}
} // namespace

int milliseconds(float seconds)
{
    const double ms = seconds * 1000.0;
    check(ms >= std::numeric_limits<int>::min() && ms <= std::numeric_limits<int>::max());
    return int(ms);
}

unsigned commandSequence(const AreaContext &context, AreaEffects &out)
{
    // NewCommand hands out 16-bit sequence IDs before a script chooses
    // whether to enqueue the command. Preserve its wrap-to-one behavior.
    const unsigned sequence = out.nextCommandSequence.value_or(context.nextCommandSequence);
    check(sequence <= 0xffff);
    out.nextCommandSequence = sequence ? (sequence + 1) & 0xffff : 1;
    return sequence ? sequence : 1;
}

void queueCommand(AreaEffects &out, CommandRequest request)
{
    if (out.orders.size() >= 256) throw std::runtime_error("Actor order limit");
    out.commandEdits.emplace_back(true,unsigned(out.orders.size()));
    out.orders.push_back(std::move(request));
}

// CCObject::QueueEffectAnimation avoids a duplicate ExecuteEffect. The
// animation is persistent, so the subaction resolves it from the live
// list and takes no animation ID or priority from its command data.
void queueEffectAnimation(const AreaContext &context, AreaEffects &out, unsigned target)
{
    if (!context.hasExecuteEffect) throw UnsupportedScript("Missing effect command state");
    if (context.hasExecuteEffect(target,out)) return;
    ActorCommand command;
    command.type = 0x20;
    command.isStatic = true;
    command.sequence = commandSequence(context,out);
    queueCommand(out,{target,std::move(command),true,-1});
}

void postureChange(const AreaContext &context, AreaEffects &out, CombatTransition &change)
{
    // EnterCombat and LeaveCombat use the current movement controller,
    // queue and animation state. A replay without those inputs only
    // records the transition for a host to resolve.
    if (!context.combatPose) return;
    const auto pose = context.combatPose(change.actor,out);
    const bool enter = change.state == 1;
    auto enqueue = [&](ActorCommand value, bool front, int mode) {
        value.sequence = commandSequence(context,out);
        queueCommand(out,{change.actor,std::move(value),front,mode});
    };
    if (!change.humanoid) {
        if (!pose.commandRunning) {
            ActorCommand animation;
            animation.type = ScriptConst::COMMAND_TYPE_PLAY_ANIMATION;
            animation.integers = {enter ? 100 : 101,0,0,1};
            animation.isStatic = true;
            enqueue(std::move(animation),true,-1);
            return;
        }
    } else {
        if (!enter && pose.templateWeaponsDrawn) return;
        if (enter != pose.weaponsDrawn) {
            if (enter ? !pose.commandRunning : !pose.moving) {
                // These delays use the original MSVC CRT rand stream.
                // Do not consume a word from script Random or RandomF.
                const auto state = out.nextCombatRandom.value_or(context.combatRandom);
                out.nextCombatRandom = state * 214013u + 2531011u;
                const int word = int((*out.nextCombatRandom >> 16) & 0x7fffu);
                ActorCommand draw;
                draw.type = 0x27;
                draw.integers = {int(enter),enter ? word % 100 : 1000 + word % 2000};
                draw.signalComplete = false;
                enqueue(std::move(draw),false,0);
            } else if (pose.moving) {
                if (!pose.animationActive) throw UnsupportedScript("Missing combat animation lookup");
                if (!pose.animationActive(enter ? 100 : 101) && !pose.animationActive(enter ? 109 : 108)) {
                    if (out.overlays.size() >= 256) throw std::runtime_error("Overlay animation limit");
                    out.overlays.push_back({change.actor,enter ? 108 : 109,false,3.f});
                }
            }
            if (!enter) return;
        }
    }
    change.combatTrees = enter;
}

const ActorCommand *CommandValues::read(CVirtualMachine &vm) const
{
    void *p = nullptr;
    check(vm.StackPopEngineStructure(kind,&p));
    return static_cast<const ActorCommand *>(p);
}

void CommandValues::push(CVirtualMachine &vm, ActorCommand command)
{
    if (values.size() >= 512) throw std::runtime_error("Actor command limit");
    values.push_back(std::move(command));
    check(vm.StackPushEngineStructure(kind,&values.back()));
}

bool CommandValues::execute(CVirtualMachine &vm, const AreaContext &context, AreaEffects &out,
                            const LocationValues &locations, int id, int argc)
{
    auto integer = [&] {
        int value;
        check(vm.StackPopInteger(&value));
        return value;
    };
    auto object = [&] {
        int value;
        check(vm.StackPopObject(&value));
        return unsigned(value);
    };
    auto real = [&] {
        float value;
        check(vm.StackPopFloat(&value) && std::isfinite(value));
        return value;
    };
    ActorCommand command;
    switch (id) {
    case EnableWeaponTrail: {
        check(argc == 2);
        const unsigned actor = object();
        const bool enabled = integer() != 0;
        const auto *target = actor == context.owner.id ? &context.owner :
            context.lookupObject && actor != ~0u ? context.lookupObject(actor) : nullptr;
        if (target && target->type == OBJECT_TYPE_CREATURE) out.actorUpdates[actor].weaponTrail = enabled;
        return true;
    }
    case ShowSpecialMoveFloaties: {
        check(argc == 0);
        // CClientOptions registers this as an enabled boolean by default.
        const auto value = context.readSetting
            ? context.readSetting("GameOptions","ShowSpecialMoveFloaties") : std::string{};
        check(vm.StackPushInteger(value != "0"));
        return true;
    }
    case Previous: case Current: {
        check(argc == 1);
        const auto actor = object();
        std::optional<ActorCommand> value;
        if (actor != ~0u) {
            if (context.actorCommand) value = context.actorCommand(actor,id == Previous);
            else if (context.combat) {
                const auto *state = context.combat->find(actor);
                if (state) {
                    const auto &order = id == Current ? state->current : state->previous;
                    if (order) value = ActorCommand::attack(*order);
                }
            } else throw UnsupportedScript("Missing actor command lookup");
        }
        if (value) push(vm,std::move(*value));
        else check(vm.StackPushEngineStructure(kind,nullptr));
        return true;
    }
    case Type: case Priority: case PlayerIssued: {
        check(argc == 1);
        const auto *value = read(vm);
        int result = 0;
        if (value && id == Type) result = value->type;
        if (value && id == PlayerIssued) result = value->playerIssued;
        check(vm.StackPushInteger(result));
        return true;
    }
    case GetInteger: case GetFloat: case GetObject: {
        check(argc == 2);
        const auto *value = read(vm);
        const int i = integer();
        if (id == GetInteger) check(vm.StackPushInteger(value ? at(value->integers,i,0) : 0));
        if (id == GetFloat) check(vm.StackPushFloat(value ? at(value->floats,i,0.f) : 0.f));
        if (id == GetObject) check(vm.StackPushObject(value ? int(at(value->objects,i,~0u)) : -1));
        return true;
    }
    case SetFloat: case SetObject: {
        check(argc == 3);
        const auto *source = read(vm);
        const auto number = id == SetFloat ? real() : 0.f;
        const auto target = id == SetObject ? object() : ~0u;
        const auto index = unsigned(integer());
        if (!source) {
            check(vm.StackPushEngineStructure(kind,nullptr));
            return true;
        }
        check(index < 4096);
        command = *source;
        if (id == SetFloat) {
            if (index >= command.floats.size()) command.floats.resize(index+1);
            command.floats[index] = number;
        } else {
            if (index >= command.objects.size()) command.objects.resize(index+1);
            command.objects[index] = target;
        }
        push(vm,std::move(command));
        return true;
    }
    case Attack: {
        check(argc == 1 || argc == 2);
        const auto target = object();
        command = ActorCommand::attack({~0u,target,argc == 2 ? integer() : 0,false});
        break;
    }
    case Deathblow: {
        check(argc == 2 || argc == 3);
        const auto actor = object();
        command.type = COMMAND_TYPE_DEATHBLOW;
        command.isStatic = true;
        command.integers = {integer()};
        // The optional scripted partner supersedes the first object.
        command.objects = {argc == 3 ? object() : actor};
        break;
    }
    case SwitchWeapons:
        check(argc == 1);
        command.type = COMMAND_TYPE_SWITCH_WEAPON_SETS;
        command.integers = {integer()};
        break;
    case UseAbility: {
        check(argc == 5);
        command.type = COMMAND_TYPE_USE_ABILITY;
        command.integers = {integer()};
        // Item abilities resolve the optional inventory tag when the
        // command starts. Object 1 is deliberately invalid until then.
        command.objects = {object(),~0u};
        float v[3];
        check(vm.StackPopVector(v) && std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]));
        command.vectors = {{v[0],v[1],v[2]}};
        command.floats = {real()};
        ECBase::ECString argument;
        check(vm.StackPopString(&argument));
        Text text;
        for (const auto c : argument) {
            check(c && unsigned(c) <= 0xffff);
            text.push(unsigned(c));
        }
        command.strings = {text.take()};
        break;
    }
    case MovePoints: {
        check(argc == 4);
        ScriptArray *value = nullptr;
        check(vm.StackPopArray(&value));
        std::unique_ptr<ScriptArray> points(value);
        check(points && points->type == ScriptArray::kStructure + LocationValues::kind);
        const int count = points->Size();
        check(count >= 0 && count <= 4096);
        const auto run = integer(), first = integer(), loop = integer();
        auto *elements = points->GetStructureVector();
        check(!count || elements);
        command.type = COMMAND_TYPE_MOVE_TO_POINTS;
        // Slots 0..4 belong to the movement controller. Null entries
        // retain their original index, like CDataArrays::SetVector.
        for (int i = 0; i < count; ++i) {
            const auto *p = static_cast<const ScriptLocation *>(*elements->At(unsigned(i)));
            if (!p) continue;
            command.vectors.resize(unsigned(i)+6);
            command.vectors[unsigned(i)+5] = p->position;
        }
        const int start = std::min(first,count-1);
        command.integers = {0,0,0,0,count,start,start};
        command.flags.resize(16);
        command.flags[1] = run;
        command.flags[15] = loop;
        break;
    }
    case JumpLocation: {
        check(argc == 1);
        const auto *where = locations.read(vm);
        // COMMANDJUMPTOLOCATION defers both the safe-position search and
        // any party formation adjustment until subaction 33 executes.
        command.type = COMMAND_TYPE_JUMP_TO_LOCATION;
        command.objects = {where->area};
        command.vectors = {where->position,where->direction()};
        command.flags = {1};
        break;
    }
    case MoveLocation: {
        check(argc == 2 || argc == 3);
        const auto *where = locations.read(vm);
        command.type = COMMAND_TYPE_MOVE_TO_LOCATION;
        command.vectors = {where->position,where->direction()};
        command.flags.resize(11);
        command.flags[1] = integer();
        if (argc == 3) command.flags[10] = integer();
        break;
    }
    case MoveAway: {
        check(argc == 3);
        command.type = COMMAND_TYPE_MOVE_TO_OBJECT;
        command.objects.push_back(object());
        command.floats = {.5f,0,0,0,real()};
        command.flags.resize(6);
        command.flags[1] = integer();
        command.flags[5] = 1; // Pick a fixed goal once, even if the target moves.
        break;
    }
    case MoveObject: {
        check(argc == 5);
        command.type = COMMAND_TYPE_MOVE_TO_OBJECT;
        command.objects.push_back(object());
        command.flags.resize(6);
        command.flags[1] = integer();
        const auto minimum = real();
        command.flags[5] = integer();
        command.floats = {std::max(minimum,real()),minimum};
        break;
    }
    case Turn:
        check(argc == 1);
        command.type = 0x29; // COMMANDTURN
        command.vectors.push_back(ScriptVector::fromAngle(real(),true));
        break;
    case Wait:
        check(argc == 1);
        command.type = COMMAND_TYPE_WAIT;
        command.integers.push_back(milliseconds(std::max(0.f,real())));
        break;
    case PlayAnimation:
        check(argc > 0 && argc <= 4);
        command.type = COMMAND_TYPE_PLAY_ANIMATION;
        command.integers.resize(8);
        command.flags.resize(5);
        command.integers[0] = integer();
        if (argc >= 2) command.integers[2] = integer();
        if (argc >= 3) command.flags[4] = integer();
        if (argc == 4 && !integer()) command.integers[7] = 2;
        break;
    default: return false;
    }
    command.sequence = commandSequence(context,out);
    push(vm,std::move(command));
    return true;
}
} // namespace dao::vita::campaign::detail
