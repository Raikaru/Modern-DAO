#include "orders.h"
#include "departure.h"
#include "paths.h"
#include "projectile.h"
#include "Game/ScriptConstants.h"
#include "campaign/area.h"
#include "campaign/selection.h"
#include "campaign/inventory.h"
#include "campaign/worksheets.h"

#include <cmath>
#include <cstdio>
#include <stdexcept>

namespace {
using namespace dao::vita::adventure;
using namespace dao::vita::campaign;
void check(bool ok,const char *reason)
{
    if (!ok) throw std::runtime_error(reason);
}

ActorCommand attack(unsigned target,bool fixed=false)
{
    auto result=ActorCommand::attack(AttackOrder::player(10,target));
    result.isStatic=fixed;
    return result;
}

void partySelection()
{
    const std::vector<Object> roster{{5,"hero"},{~0u,{}},{7,"blocked"},{9,"ally"}};
    const auto active=[](unsigned id) { return id!=7; };
    PartySelection choice{{5}};
    check(!choice.single(5) && !choice.toggle(5),"Keep the only selected creature");
    check(choice.cycle(roster,1,active) && choice.ids.front()==9,"Skip unavailable party slots");
    check(choice.cycle(roster,1,active) && choice.ids.front()==5,"Wrap selection forward");
    check(choice.cycle(roster,-1,active) && choice.ids.front()==9,"Wrap selection backward");
    check(!choice.cycle(roster,0,active),"Reject invalid cycle direction");
    check(choice.toggle(5) && choice.ids==std::vector<unsigned>{9,5},"Add to group");
    check(choice.deselect(9,roster,active) && choice.ids==std::vector<unsigned>{5},
          "Promote remaining group member");
    check(choice.deselect(5,roster,active) && choice.ids==std::vector<unsigned>{9},
          "Switch on death");
    check(!choice.deselect(9,roster,[](unsigned) { return false; }) && choice.ids.front()==9,
          "Keep final selection through party wipe");
}

void departureSignals()
{
    std::multimap<std::uint64_t,Signal> posts;
    const auto local=[](unsigned id) { return id==17 || id==21; };
    auto post=[&](unsigned due,unsigned target,int type,float delay=0) {
        Signal signal{3,target,{},delay};
        signal.event.type=type;
        signal.event.creator=signal.source;
        posts.emplace(due,std::move(signal));
    };
    post(90,17,1,.2f);
    post(91,3,2);
    post(91,21,3);
    post(91,17,4);
    post(92,21,5);
    std::vector<int> delivered;
    while (true) {
        auto it=departureSignal(posts,90,local);
        if (it==posts.end()) break;
        const auto event=posts.extract(it);
        delivered.push_back(event.mapped().event.type);
        if (delivered.size()==1) post(91,17,6);
    }
    check(delivered==std::vector<int>({3,4,6}),"Lost or repeated source-area signal");
    std::vector<int> remaining;
    for (const auto &row : posts) remaining.push_back(row.second.event.type);
    check(remaining==std::vector<int>({1,2,5}),"Departure consumed delayed or persistent signals");
}

void waypointOrders()
{
    SavedSubAction step;
    step.type=PathStep::subaction;
    step.integers={0,0,2,0,2,0,0};
    step.vectors.resize(7);
    step.vectors[5]={3,0,2};
    step.vectors[6]={6,0,2};
    int calls=0;
    auto project=[&](ScriptVector p,float search) {
        ++calls;
        check(search==.5f,"Minimum safe position search radius");
        p.z=3;
        return p;
    };
    auto plan=updatePath(step,{},project);
    check(plan.status==PathStep::moving && plan.gap==3 && plan.goal.z==3 && calls==2,
          "Project each waypoint once");
    auto restored=step;
    plan=updatePath(restored,{1.46f,0,0},project);
    check(plan.status==PathStep::reached && plan.index==0 && plan.count==2 &&
          restored.integers[5]==1 && restored.integers[6]==1 && calls==2,
          "Resumed waypoints preserve projected goals and advance within the intermediate band");
    plan=updatePath(restored,{5,0,3},project);
    check(plan.status==PathStep::moving && plan.gap==1 && plan.index==1,
          "Last point uses the final tolerance");
    auto loop=restored;
    check(updatePath(restored,{5.96f,0,3},project).status==PathStep::complete,
          "No extra waypoint callback for a completed command");
    loop.flags[15]=1;
    plan=updatePath(loop,{5,0,3},project);
    check(plan.status==PathStep::reached && plan.index==1 && loop.integers[5]==0 &&
          loop.integers[6]==0 && calls==2,"Loop reports the last index and restarts");
    step.flags[0]=0;
    step.floats={1.25f,1.f};
    plan=updatePath(step,{},project);
    check(plan.goal.x==2 && plan.gap==1.75f && step.vectors[6].x==5,
          "Offset goals from the original actor position and preserve the approach band");
    step.integers[5]=-1;
    check(updatePath(step,{},project).status==PathStep::invalid,"Invalid point index");
    step.integers[5]=0;
    step.vectors.pop_back();
    check(updatePath(step,{},project).status==PathStep::invalid,"Truncated point list");
}

void arrows()
{
    using namespace ScriptConst;
    VisualRandom random;
    Arrow held;
    held.owner=10;
    held.record={COMBAT_RESULT_HIT,20,71};
    held.profile={27,1,60,0,60,60,true};
    auto invalid=held;
    invalid.record.target=~0u;
    bool rejected=false;
    try { invalid.fire({},{6,0,0},.3f,random); }
    catch (const UnsupportedScript &) { rejected=true; }
    check(rejected && invalid.phase==Arrow::Phase::held && random.state==1,
          "Invalid target consumed an arrow or visual random word");
    auto hit=held;
    auto talent=held;
    talent.record={};
    talent.cast=CastRecord{42,3,1,20,~0u,{6,0,0}};
    talent.fire({},{6,0,0},.3f,random);
    check(talent.tracking && random.state==1,"Cast result treated as an attack miss");
    talent.advance({3,0,0},true);
    const auto packet=talent.impact(301);
    const auto &impact=packet.event;
    check(impact.creator==301 && impact.target==10 && packet.recipient==10 &&
          impact.type==EVENT_TYPE_ABILITY_CAST_IMPACT && impact.script=="ability_core" &&
          impact.objects==std::vector<unsigned>{10,~0u,20} && impact.integers==std::vector<int>{42,3} &&
          impact.vectors.size()==2 && impact.vectors[0]==ScriptVector{3,0,0},
          "Lost ability data at projectile contact");
    hit.fire({},{6,0,0},.3f,random);
    check(random.state==1 && hit.tracking,"Normal shot scattered");
    hit.advance(hit.segment({}),false);
    check(std::abs(hit.position.x-2.f)<1.e-5f && hit.phase==Arrow::Phase::flying,
          "Arrow did not travel at 60 metres per second");
    rejected=false;
    try { (void)hit.impact(33); }
    catch (const std::logic_error &) { rejected=true; }
    check(rejected,"Early projectile impact");
    auto blocked=hit;
    blocked.advance({2.25f,0,0},true);
    check(blocked.phase==Arrow::Phase::arrived &&
          blocked.impact(34).event.integers.front()==COMBAT_RESULT_BLOCKED,
          "World contact did not stop a hit");
    hit.advance(hit.segment(ScriptVector{5,0,0}),false);
    check(hit.phase==Arrow::Phase::flying,"Moving target was struck too early");
    hit.advance(hit.segment({}),false);
    const auto signal=hit.impact(33);
    const auto &e=signal.event;
    check(e.type==EVENT_TYPE_ATTACK_IMPACT && e.creator==33 && e.target==20 &&
          signal.source==10 && signal.recipient==10 && e.objects==std::vector<unsigned>{10,20} &&
          e.integers==std::vector<int>{COMBAT_RESULT_HIT,71,27} && e.vectors.size()==2 &&
          e.vectors.front().x==5.f && e.vectors.back().x==1.f,
          "Impact lost creator, effect, target or final projectile transform");
    rejected=false;
    try { (void)hit.impact(10); }
    catch (const std::logic_error &) { rejected=true; }
    check(rejected,"Projectile reused the attacker's ID");
    auto miss=held;
    miss.record.result=COMBAT_RESULT_MISS;
    miss.fire({},{0,10,0},.3f,random);
    VisualRandom expected;
    expected.next();
    expected.next();
    check(!miss.tracking && random.state==expected.state &&
          std::abs(miss.destination.magnitude()-1000.f)<.01f,
          "Miss failed to consume exactly two independent visual words");
    const auto direction=miss.direction;
    miss.advance(miss.segment(ScriptVector{0,-10,0}),true);
    check(miss.direction.y>0 && std::abs(direction.y-miss.direction.y)<1.e-5f &&
          miss.impact(35).event.integers.front()==COMBAT_RESULT_MISS,
          "Scattered miss tracked its victim or dealt damage on contact");
}

void queues()
{
    const auto normal=SwingTiming::fromClip(1003,0);
    const auto slow=SwingTiming::fromClip(1000,1250);
    check(normal.durationMs==803 && normal.speed==1.f && slow.durationMs==1250 &&
          slow.speed==.6f && !slow.cueDue(24,.5) && slow.cueDue(25,.5),
          "Attack blend and authored cue time diverged");
    bool invalid=false;
    try { (void)SwingTiming::fromClip(430,2500); }
    catch (const UnsupportedScript &) { invalid=true; }
    check(invalid,"Zero or negative playback speed accepted");
    check(conjurationMs(467,3400,0,0)==0 && conjurationMs(467,0,2,0)==0 &&
          conjurationMs(467,3400,2,0)==7267 && conjurationMs(467,3400,2,.5f)==967 &&
          conjurationMs(467,0,0,.25f)==717,"Conjure loop timing and command hold override");
    invalid=false;
    try { (void)conjurationMs(467,3400,1000000,0); }
    catch (const UnsupportedScript &) { invalid=true; }
    check(invalid,"Conjure loop time overflow");
    Inventory snapshot;
    snapshot.holders[10].orders=SavedOrders{attack(1),{attack(2,true),attack(3)}};
    auto &saved=snapshot.holders[10].orders->subactions.emplace().emplace_back();
    saved.uninterruptible=true;
    saved.elapsedMs=120;
    snapshot.holders[11].orders=SavedOrders{};
    Orders orders;
    orders.restore(snapshot,100);
    AreaContext ctx;
    orders.bind(ctx);
    auto &q=orders.actors.at(10);
    check(!q.start(101) && !orders.find(11) && !ctx.actorCommand(11,false),"Restored a spurious order");
    check(!ctx.isConjuring(10) && !ctx.isConjuring(11),"Idle or unrelated command was conjuring");
    q.action->subactions.front().type=7;
    check(ctx.isConjuring(10),"Saved front conjuration subaction");
    q.action->stage=RunningOrder::Stage::casting;
    check(!ctx.isConjuring(10),"Impact still reported as conjuration");
    q.action->subactions.front().type=0;
    q.action->stage=RunningOrder::Stage::conjuring;
    check(ctx.isConjuring(10),"Live conjuration stage");
    q.action->stage=RunningOrder::Stage::begin;
    check(ctx.pendingCommandCount(10)==2 && ctx.actorCommand(10,false)==attack(1) &&
          !ctx.actorCommand(10,true),"The active order was counted as waiting");
    check(ctx.pendingCommand(10,0,{})==q.waiting.front() && ctx.pendingCommand(10,1,{})==q.waiting.back() &&
          !ctx.pendingCommand(10,2,{}) && !ctx.pendingCommand(11,0,{}),"Saved pending command indexing");
    check(!q.action->elapsedMs(99,0) && q.action->elapsedMs(100,0) &&
          !q.action->elapsedMs(100,1) && q.action->elapsedMs(101,1) &&
          q.action->elapsedMs(101,33) && !q.action->elapsedMs(101,34) &&
          !q.action->elapsedMs(129,1000) && q.action->elapsedMs(130,1000),
          "An action ended before its fixed simulation boundary");
    check(q.action->protectedAction && q.action->subactions.at(0).elapsedMs==120,
          "Saved subaction state discarded");
    check(!q.clear(false) && ctx.pendingCommandCount(10)==1,"Soft clear interrupted a protected order");
    check(q.clear(true) && ctx.actorCommand(10,true)==attack(1),"Hard clear lost the previous order");
    check(q.start(200) && !q.clear(true) && ctx.actorCommand(10,false)==attack(2,true),
          "Hard clear interrupted a static command");
    q.finish();
    check(!q.start(201) && ctx.pendingCommandCount(10)==0 && ctx.actorCommand(10,true)==attack(2,true),
          "Unexpected command after finishing the static order");
    check(snapshot.holders.at(10).orders->pending.size()==2,"Live queue changed the snapshot");
}

void edits(const Worksheets &rules)
{
    Orders orders;
    auto &q=orders.actors[10];
    q.waiting.push_back(attack(1));
    q.start(1);
    q.action->protectedAction=true;
    CombatState combat;
    combat.begin(AttackOrder::player(10,1));
    AreaEffects edits;
    edits.orders={{10,attack(2),false,0},{10,attack(3),false,0},{10,attack(4),true,0}};
    edits.clearCommands={{10,false}};
    edits.commandEdits={{true,0},{false,0},{true,1},{true,2}};
    edits.nextCommandSequence=0xffff;
    AreaContext ctx;
    ctx.combat=&combat;
    ctx.worksheets=&rules;
    orders.bind(ctx);
    check(ctx.pendingCommand(10,0,edits)==attack(4) && ctx.pendingCommand(10,1,edits)==attack(3) &&
          !ctx.pendingCommand(10,2,edits) && q.waiting.empty(),"Staged pending command order");
    auto plan=orders.prepare(edits,rules,combat);
    check(plan.interrupted.empty() && q.waiting.empty() && orders.sequence()==1,
          "Validation changed a live queue");
    orders.commit(std::move(plan));
    check(q.waiting.size()==2 && q.waiting.front()==attack(4) && q.waiting.back()==attack(3) &&
          orders.sequence()==0xffff,"Command edits were reordered");
    edits.commandEdits.pop_back();
    bool rejected=false;
    try { orders.prepare(edits,rules,combat); }
    catch (const UnsupportedScript &) { rejected=true; }
    check(rejected && q.waiting.size()==2 && q.get(false)==attack(1),
          "Truncated edits changed the current command");
    AreaEffects repeat;
    repeat.orders={{10,attack(1),true,3}};
    repeat.commandEdits={{true,0}};
    check(orders.prepare(repeat,rules,combat).interrupted.empty(),"Same target lost protection");
    repeat.orders.front().command=attack(6);
    const auto change=orders.prepare(repeat,rules,combat);
    check(change.interrupted==std::vector<unsigned>{10} && !change.edited.at(10).action,
          "Target change did not interrupt the previous command");
    change.notifyInterruptions(repeat,{});
    check(repeat.queued.size()==1 && repeat.queued.front().source==10 &&
          repeat.queued.front().recipient==10 && repeat.queued.front().delay==0,
          "Target change lost the cancellation callback");
    const auto &event=repeat.queued.front().event;
    check(event.type==ScriptConst::EVENT_TYPE_COMMAND_COMPLETE && event.creator==10 && event.target==10 &&
          event.objects==std::vector<unsigned>({10,1}) &&
          event.integers==std::vector<int>({ScriptConst::COMMAND_TYPE_ATTACK,
                                            ScriptConst::COMMAND_FAILED_COMMAND_CLEARED}),
          "Cancellation reported the new command instead of the interrupted action");
    q.action->command.isStatic=true;
    q.waiting.push_back(attack(9,true));
    AreaEffects clear;
    clear.commandEdits={{false,0}};
    clear.clearCommands={{10,true}};
    check(orders.prepare(clear,rules,combat).interrupted.empty(),"Ordinary clear stopped a static command");
    clear.clearIncludingStatic={0};
    auto frozen=orders.prepare(clear,rules,combat);
    const auto &next=frozen.edited.at(10);
    check(frozen.interrupted==std::vector<unsigned>{10} && !next.action &&
          next.waiting.size()==1 && next.waiting.front()==attack(9,true) &&
          next.previous==attack(1,true),"Statue must interrupt current but retain waiting static commands");
    clear.clearIncludingStatic={0,0};
    rejected=false;
    try { orders.prepare(clear,rules,combat); }
    catch (const UnsupportedScript &) { rejected=true; }
    check(rejected && q.action && q.action->command.isStatic,"Duplicate static clear changed live state");
}

void cancellations(const Worksheets &rules)
{
    Orders orders;
    auto &queue=orders.actors[10];
    auto command=attack(17);
    command.type=ScriptConst::COMMAND_TYPE_USE_ABILITY;
    command.integers={803};
    queue.waiting={command,attack(31),attack(32)};
    queue.start(1);
    AreaEffects changes;
    changes.clearCommands={{10,true},{10,true}};
    changes.orders={{10,attack(19),true,3}};
    changes.commandEdits={{false,0},{true,0},{false,1}};
    CombatState combat;
    auto prepared=orders.prepare(changes,rules,combat);
    prepared.notifyInterruptions(changes,{});
    check(changes.queued.size()==1 && prepared.edited.at(10).waiting.empty(),
          "Multiple clears or waiting orders duplicated cancellation");
    const auto &cancelled=changes.queued.front().event;
    check(cancelled.integers==std::vector<int>({ScriptConst::COMMAND_TYPE_USE_ABILITY,
                                                ScriptConst::COMMAND_FAILED_COMMAND_CLEARED,803}) &&
          cancelled.objects==std::vector<unsigned>({10,17}),"Interrupted ability lost its ID or target");
    orders.commit(std::move(prepared));
    changes.queued.clear();
    orders.prepare(changes,rules,combat).notifyInterruptions(changes,{});
    check(changes.queued.empty(),"Repeated cancellation of an already finished command");
    command.signalComplete=false;
    queue.waiting.push_back(command);
    queue.start(2);
    auto silent=orders.prepare(changes,rules,combat);
    silent.notifyInterruptions(changes,{});
    check(silent.interrupted.size()==1 && changes.queued.empty(),"A silent order sent a callback");
    auto blocked=commandComplete(10,attack(22),ScriptConst::COMMAND_FAILED_PATH_ACTION_REQUIRED);
    check(blocked && blocked->event.objects==std::vector<unsigned>({10,22,~0u}),
          "Missing path blocker placeholder");
}

void movementDeactivation()
{
    ActorCommand move;
    move.type=ScriptConst::COMMAND_TYPE_MOVE_TO_LOCATION;
    check(!deactivatesOnEnd(10,move,{}),"Unflagged movement deactivated its owner");
    move.flags.resize(11);
    move.flags[10]=1;
    move.signalComplete=false;
    Actor member;
    member.id=10;
    check(deactivatesOnEnd(10,move,{}) && !deactivatesOnEnd(10,move,{member}),
          "Only non-party actors may deactivate on arrival");
    Orders::Update interrupted;
    interrupted.interrupted.push_back(10);
    interrupted.edited[10].previous=move;
    AreaEffects effects;
    interrupted.notifyInterruptions(effects,{member});
    check(effects.activeChanges.empty(),"Interrupted movement deactivated a party member");
    interrupted.notifyInterruptions(effects,{});
    check(effects.activeChanges==std::vector<std::pair<unsigned,bool>>{{10,false}} &&
          effects.queued.empty(),"A silent interrupted departure failed to deactivate");
    move.type=ScriptConst::COMMAND_TYPE_MOVE_TO_OBJECT;
    check(!deactivatesOnEnd(10,move,{}),"Location flag leaked into another command");
}
} // namespace

int main(int argc,char **argv)
try {
    partySelection();
    departureSignals();
    waypointOrders();
    arrows();
    queues();
    movementDeactivation();
    if (argc==2) {
        Worksheets rules(argv[1]);
        edits(rules);
        cancellations(rules);
    }
    return 0;
} catch (const std::exception &error) {
    std::fprintf(stderr,"%s\n",error.what());
    return 1;
}
