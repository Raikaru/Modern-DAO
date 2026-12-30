#include "orders.h"
#include "campaign/area.h"
#include "campaign/inventory.h"
#include "Game/ScriptConstants.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>

namespace dao::vita::adventure {
using campaign::CommandClear;

unsigned conjurationMs(unsigned leadMs,unsigned loopMs,int loops,float requestedSeconds)
{
    if (!std::isfinite(requestedSeconds)) throw campaign::UnsupportedScript("Invalid conjure time");
    const auto max=std::numeric_limits<int>::max();
    if (requestedSeconds<=0 && (!loopMs || loops<=0)) return 0;
    const double extra=requestedSeconds>0 ? std::trunc(double(requestedSeconds)*1000.)
                                           : double(loopMs)*loops;
    if (extra+leadMs>max) throw campaign::UnsupportedScript("Conjure time out of range");
    return leadMs+unsigned(extra);
}

SwingTiming SwingTiming::fromClip(unsigned originalMs,int requestedMs)
{
    // CCCreature::PlayAttackAnimationRow computes the blend from the
    // requested attack duration, even if the source clip is longer.
    if (!originalMs) throw campaign::UnsupportedScript("Attack animation missing");
    if (requestedMs<=0) return {originalMs-originalMs/5,1.f};
    const auto blend=unsigned(requestedMs)/5;
    if (blend>=originalMs) throw campaign::UnsupportedScript("Invalid attack animation speed");
    return {unsigned(requestedMs),float(originalMs-blend)/float(requestedMs)};
}

bool SwingTiming::cueDue(std::uint64_t ticks,double sourceSeconds) const
{
    return std::isfinite(sourceSeconds) && sourceSeconds>=0 &&
           sourceSeconds<=double(ticks)*double(speed)/30.;
}

std::optional<campaign::ActorCommand> ActorOrders::get(bool old) const
{
    if (old) return previous;
    if (action) return action->command;
    return {};
}

bool ActorOrders::start(std::uint64_t tick)
{
    if (action || waiting.empty()) return false;
    action=RunningOrder{std::move(waiting.front()),tick};
    waiting.pop_front();
    return true;
}

void ActorOrders::finish()
{
    if (!action) throw std::logic_error("No running command");
    previous=std::move(action->command);
    action.reset();
}

bool ActorOrders::clear(bool hard,bool includeCurrentStatic)
{
    // ForScript_ClearAllCommands removes only nonstatic waiting actions.
    // Its andStatic argument is forwarded solely to ClearCurrentCommand.
    waiting.erase(std::remove_if(waiting.begin(),waiting.end(),
        [](const auto &order) { return !order.isStatic; }),waiting.end());
    if (!action || (action->command.isStatic && !includeCurrentStatic) ||
        (!hard && action->protectedAction)) return false;
    finish();
    return true;
}

bool ActorOrders::add(const campaign::CommandRequest &request, CommandClear mode)
{
    const bool stopped=mode!=CommandClear::none && clear(mode==CommandClear::hard);
    if (request.front) waiting.push_front(request.command);
    else waiting.push_back(request.command);
    return stopped;
}

std::optional<campaign::Signal> commandComplete(unsigned actor,const campaign::ActorCommand &command,
                                                 int result)
{
    if (!command.signalComplete) return {};
    const auto target=command.objects.empty() ? ~0u : command.objects.front();
    campaign::AreaEvent event;
    event.type=ScriptConst::EVENT_TYPE_COMMAND_COMPLETE;
    event.creator=event.target=actor;
    event.integers={command.type,result};
    event.objects={actor,target};
    if (command.type==ScriptConst::COMMAND_TYPE_USE_ABILITY)
        event.integers.push_back(command.integers.empty() ? 0 : command.integers.front());
    if (result==ScriptConst::COMMAND_FAILED_PATH_ACTION_REQUIRED) event.objects.push_back(~0u);
    return campaign::Signal{actor,actor,std::move(event)};
}

bool deactivatesOnEnd(unsigned actor,const campaign::ActorCommand &command,
                      const std::vector<campaign::Actor> &party)
{
    // MoveToLocationStart sets deactivationPending from flag 10.
    // MoveToLocationEnd consumes it after EndShared regardless of the
    // movement result. CCCreature::SetActive protects active party members.
    return command.type==ScriptConst::COMMAND_TYPE_MOVE_TO_LOCATION &&
           command.flags.size()>10 && command.flags[10] &&
           std::none_of(party.begin(),party.end(),[actor](const auto &p) { return p.id==actor; });
}

void Orders::Update::notifyInterruptions(campaign::AreaEffects &effects,
                                        const std::vector<campaign::Actor> &party) const
{
    // CCObject::ForScript_ClearAllCommands ends only the active command.
    // Commands removed from the waiting list never started. A second
    // clear in the same handler finds no active command and emits nothing.
    for (auto id : interrupted) {
        const auto &command=edited.at(id).previous;
        if (!command) throw std::logic_error("Missing interrupted command");
        if (auto event=commandComplete(id,*command,ScriptConst::COMMAND_FAILED_COMMAND_CLEARED))
            effects.queued.push_back(std::move(*event));
        if (deactivatesOnEnd(id,*command,party))
            effects.activeChanges.emplace_back(id,false);
    }
}

const ActorOrders *Orders::find(unsigned id) const
{
    auto it=actors.find(id);
    return it==actors.end() ? nullptr : &it->second;
}

void Orders::restore(const campaign::Inventory &snapshot,std::uint64_t tick)
{
    if (!actors.empty()) throw std::logic_error("Order state already initialized");
    for (const auto &[id,owner] : snapshot.holders) {
        if (!owner.orders) continue;
        const auto &saved=*owner.orders;
        if (!saved.current && saved.pending.empty()) continue;
        auto &queue=actors[id];
        if (saved.current) {
            auto &action=queue.action.emplace(*saved.current,tick);
            if (saved.subactions) {
                action.subactions=*saved.subactions;
                if (!action.subactions.empty())
                    action.protectedAction=action.subactions.front().uninterruptible;
            }
        }
        queue.waiting.assign(saved.pending.begin(),saved.pending.end());
    }
}

void Orders::bind(campaign::AreaContext &context) const
{
    context.nextCommandSequence=next;
    context.actorCommand=[this](unsigned id,bool previous) -> std::optional<campaign::ActorCommand> {
        if (const auto *entry=find(id)) return entry->get(previous);
        return {};
    };
    context.isConjuring=[this](unsigned id) {
        const auto *queue=find(id);
        if (!queue || !queue->action) return false;
        // ForScript_IsConjuring inspects the front subaction only.
        // A restored command still carries that subaction until resumed.
        const auto &active=*queue->action;
        return active.stage==RunningOrder::Stage::conjuring ||
            (active.stage==RunningOrder::Stage::begin && !active.subactions.empty() &&
             active.subactions.front().type==7);
    };
    context.pendingCommandCount=[this](unsigned id) {
        auto *entry=find(id);
        return entry ? unsigned(entry->waiting.size()) : 0u;
    };
    context.pendingCommand=[this,rules=context.worksheets,state=context.combat]
        (unsigned id,unsigned index,const campaign::AreaEffects &pending) -> std::optional<campaign::ActorCommand> {
        Update preview;
        const ActorOrders *queue=find(id);
        if (!pending.commandEdits.empty()) {
            if (!rules || !state) throw campaign::UnsupportedScript("Missing command preview state");
            preview=prepare(pending,*rules,*state);
            if (auto it=preview.edited.find(id);it!=preview.edited.end()) queue=&it->second;
        }
        if (!queue || index>=queue->waiting.size()) return {};
        return queue->waiting[index];
    };
}

Orders::Update Orders::prepare(const campaign::AreaEffects &effects,const campaign::Worksheets &rules,
                               const campaign::CombatState &state) const
{
    Update update;
    update.sequence=effects.nextCommandSequence;
    if (update.sequence && *update.sequence>0xffffu)
        throw campaign::UnsupportedScript("Invalid command sequence");
    auto touch=[&](unsigned actor) -> ActorOrders & {
        if (actor==~0u) throw campaign::UnsupportedScript("Invalid actor command");
        auto [it,inserted]=update.edited.try_emplace(actor);
        if (inserted)
            if (const auto *old=find(actor)) it->second=*old;
        return it->second;
    };
    unsigned added=0, removed=0;
    auto current=effects.clearIncludingStatic.begin();
    for (auto [add,index] : effects.commandEdits) {
        if (add) {
            if (index!=added++ || index>=effects.orders.size())
                throw campaign::UnsupportedScript("Invalid command order");
            const auto &request=effects.orders[index];
            auto &queue=touch(request.actor);
            const auto *combat=state.find(request.actor);
            const bool repeat=queue.action && queue.action->command.type==request.command.type;
            const auto mode=request.clearMode(rules,repeat,combat ? combat->target : ~0u);
            if (queue.add(request,mode)) update.interrupted.push_back(request.actor);
        } else {
            if (index!=removed++ || index>=effects.clearCommands.size())
                throw campaign::UnsupportedScript("Invalid command clear");
            const auto [actor,hard]=effects.clearCommands[index];
            const bool includeStatic=current!=effects.clearIncludingStatic.end() && *current==index;
            if (includeStatic) ++current;
            if (touch(actor).clear(hard,includeStatic)) update.interrupted.push_back(actor);
        }
    }
    if (added!=effects.orders.size() || removed!=effects.clearCommands.size() ||
        current!=effects.clearIncludingStatic.end())
        throw campaign::UnsupportedScript("Incomplete command ordering");
    return update;
}

void Orders::commit(Update update)
{
    if (update.sequence) next=*update.sequence;
    for (auto &[actor,queue] : update.edited) {
        auto it=actors.find(actor);
        if (it!=actors.end()) it->second=std::move(queue);
    }
    actors.merge(update.edited);
}
} // namespace dao::vita::adventure
