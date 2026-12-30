#include "orders.h"
#include "campaign/area.h"
#include "campaign/inventory.h"
#include "campaign/worksheets.h"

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

void queues()
{
    Inventory snapshot;
    snapshot.holders[10].orders=SavedOrders{attack(1),{attack(2,true),attack(3)}};
    snapshot.holders[11].orders=SavedOrders{};
    Orders orders;
    orders.restore(snapshot,100);
    AreaContext ctx;
    orders.bind(ctx);
    auto &q=orders.actors.at(10);
    check(!q.start(101) && !orders.find(11) && !ctx.actorCommand(11,false),"Restored a spurious order");
    check(ctx.pendingCommandCount(10)==2 && ctx.actorCommand(10,false)==attack(1) &&
          !ctx.actorCommand(10,true),"The active order was counted as waiting");
    check(!q.action->elapsedMs(99,0) && q.action->elapsedMs(100,0) &&
          !q.action->elapsedMs(100,1) && q.action->elapsedMs(101,1) &&
          q.action->elapsedMs(101,33) && !q.action->elapsedMs(101,34) &&
          !q.action->elapsedMs(129,1000) && q.action->elapsedMs(130,1000),
          "An action ended before its fixed simulation boundary");
    q.action->protectedAction=true;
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
}
} // namespace

int main(int argc,char **argv)
try {
    queues();
    if (argc==2) edits(Worksheets(argv[1]));
    return 0;
} catch (const std::exception &error) {
    std::fprintf(stderr,"%s\n",error.what());
    return 1;
}
