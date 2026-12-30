#include "orders.h"
#include "projectile.h"
#include "Game/ScriptConstants.h"
#include "campaign/area.h"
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
} // namespace

int main(int argc,char **argv)
try {
    arrows();
    queues();
    if (argc==2) edits(Worksheets(argv[1]));
    return 0;
} catch (const std::exception &error) {
    std::fprintf(stderr,"%s\n",error.what());
    return 1;
}
