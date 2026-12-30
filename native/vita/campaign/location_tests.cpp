#include "test_program.h"
#include "away_goal.h"
#include "../area/navigation.h"
#include "Game/ScriptConstants.h"
#include <cmath>
#include <cstdio>

namespace {
using namespace dao::vita::campaign;
using test::Program;
namespace tag = Scripting::ScriptType;
namespace op = Scripting::VMOpcode;
namespace aux = Scripting::VMAuxCode;

void check(bool ok, const char *why)
{
    if (!ok) throw std::runtime_error(why);
}
template<class F> void missing(F f)
{
    try { f(); } catch (const UnsupportedScript &) { return; }
    throw std::runtime_error("Expected a missing location binding");
}
void geometry()
{
    auto straight = ScriptLocation::placed(7,{3,4,5},0);
    check(straight.orientation == ScriptVector{0,1,0}, "Authored yaw");
    check(straight == ScriptLocation::rotated(7,{3,4,5},{0,0,0,1}), "Saved rotation");
    check(ScriptLocation::rotated(7,{},{.5f,.5f,.5f,.5f}).orientation == ScriptVector{0,0,1},
          "Saved pitch");
    check(!ScriptLocation{7}.valid(7) && straight.valid(7) && !straight.valid(8), "Area validity");
    auto heading = ScriptVector::fromAngle(90,true);
    check(std::abs(heading.x+1) < .00001f && std::abs(heading.angle(true)-90) < .0001f, "Script angle");
    check(ScriptVector{0,0,.00001f}.normalized() == ScriptVector{1,0,0}, "Short vector");
}
void retreatGoals()
{
    using namespace dao::vita::dpl;
    GridHeader h;
    h.columns=7;
    h.rows=5;
    h.cell=.5f;
    const NavigationGrid flat(h,{{0x61,0},{0x61,0},{0x61,0},{0x61,0},{0x61,0}});
    check(flat.canWalkStraight(.5f,1,2.5f,1,.2f) && flat.canWalkStraight(1,1,1,1,.2f) &&
          !flat.canWalkStraight(.5f,1,4,1,.2f),"Direct retreat checks stay inside the navigation grid");
    const NavigationGrid stairs(h,{{0x61,0},{0x61,0},{0x21,0},{0x41,8},{0x61,17},{0x61,0},{0x61,0}});
    check(stairs.canWalkStraight(.5f,1,1.5f,1,.2f) && !stairs.canWalkStraight(.5f,1,2.5f,1,.2f),
          "Direct paths allow a half metre riser and reject a larger step");
    const NavigationGrid barrier(h,{{0x61,0},{0x61,0},{0x21,0},{0x36,0},{0x61,0},{0x61,0},{0x61,0}});
    check(!barrier.canWalkStraight(.5f,1,2.5f,1,.2f) && barrier.canWalkStraight(.5f,1,2.5f,1,.2f,true),
          "Direct paths honour the normal and ghost cell masks");
    const NavigationGrid hall(h,{{0x61,0},{0x67,0},{0x61,0},{0x67,0},{0x61,0}});
    check(hall.canWalkStraight(.5f,1,2.5f,1,.2f) && !hall.canWalkStraight(.5f,1,2.5f,1,.6f),
          "Wide creatures need clear neighbours in narrow passages");
    unsigned seed=0;
    auto unoccupied=[](float,float) { return std::optional<AwayPoint>{{5,true}}; };
    const auto point=chooseAwayGoal({3,4,2},{3,3,0},4,.35f,seed,unoccupied);
    check(point && point->z==5 && point->x<3 && point->y>6.9f && seed==0x269ec3u,
          "Retreat is relative to the target and consumes one direction jitter");
    seed=0;
    unsigned attempts=0;
    auto blocked=[&](float,float) -> std::optional<AwayPoint> {
        ++attempts;
        if (attempts==1) return AwayPoint{4,false};
        if (attempts==2) return {};
        return AwayPoint{6,true};
    };
    auto next=chooseAwayGoal({3,4,2},{3,3,0},4,.35f,seed,blocked);
    check(next && next->z==6 && attempts==3 && next->x<point->x,
          "Retreat considers both sides before widening the search");
    seed=0;
    attempts=0;
    auto busy=[&](float,float) { return std::optional<AwayPoint>{{float(++attempts),false}}; };
    const auto fallback=chooseAwayGoal({3,4,2},{3,3,0},4,.35f,seed,busy);
    check(fallback && fallback->z==1 && attempts>3,"First traversable retreat point survives crowding");
    seed=0;
    auto absent=[](float,float) { return std::optional<AwayPoint>{}; };
    check(!chooseAwayGoal({},{},4,.35f,seed,absent) && seed==0x1e278e7au,
          "Coincident feet randomize the base angle even if no path is available");
}

void abilityLocation()
{
    CombatState state;
    AreaContext ctx;
    ctx.owner.id=ctx.hero=ctx.controlled=5;
    ctx.owner.type=ScriptConst::OBJECT_TYPE_CREATURE;
    ctx.party={{5,"hero"}};
    ctx.area.id=4;
    ctx.handler="order";
    ctx.combat=&state;
    auto event=AttackOrder::player(5,7).pending();
    auto displays=[&] { return Program().call(601,0).record("floaties").run(ctx,event).locals.at(0).value; };
    check(displays()==1,"Default special move notification");
    ctx.readSetting=[](std::string_view,std::string_view name) {
        return name=="ShowSpecialMoveFloaties" ? "0" : "";
    };
    check(!displays(),"Custom special move notification");
    const auto swap=Program().integer(0).integer(1).integer(-1).call(162,1)
        .self().call(533,4).record("swap").run(ctx,event);
    check(swap.orders.at(0).command.type==ScriptConst::COMMAND_TYPE_SWITCH_WEAPON_SETS &&
          swap.orders.at(0).command.integers.at(0)==-1,"Switch to next weapon set");
    const auto away=Program().integer(0).integer(1)
        .integer(1).scalar(4.5f).eventArg(1).call(561,3)
        .self().call(533,4).record("away").run(ctx,event);
    const auto &retreat=away.orders.at(0).command;
    check(retreat.type==ScriptConst::COMMAND_TYPE_MOVE_TO_OBJECT && retreat.objects.at(0)==7 &&
          retreat.flags.at(1)==1 && retreat.flags.at(5)==1 &&
          retreat.floats==std::vector<float>({.5f,0,0,0,4.5f}),"Move-away command preserves its distance");
    for (const bool partner : {false,true}) {
        auto code=Program().integer(partner).integer(1);
        if (partner) code.eventArg(1);
        const auto queued=code.integer(19).self().call(246,partner ? 3 : 2)
            .self().call(533,4).record("deathblow").run(ctx,event);
        const auto &cmd=queued.orders.at(0).command;
        check(cmd.type==ScriptConst::COMMAND_TYPE_DEATHBLOW && cmd.isStatic==partner &&
              cmd.objects.at(0)==(partner ? 7u : 5u) && cmd.integers.at(0)==19,
              "Deathblow keeps the scripted partner and animation row");
    }
    auto trails=Program().integer(1).self().call(185,2);
    check(trails.run(ctx,event).actorUpdates.at(5).weaponTrail==true,"Enable attack trails");
    check(trails.integer(0).self().call(185,2).run(ctx,event).actorUpdates.at(5).weaponTrail==false,
          "Disable attack trails in the same callback");
    const auto result=Program()
        .integer(0).integer(1).text("staff").scalar(-1)
        .scalar(3).scalar(2).scalar(1).call(41,3).eventArg(1).integer(48).call(582,5)
        .self().call(533,4).record("ok").run(ctx,event);
    const auto &order=result.orders.at(0);
    const auto &data=order.command;
    check(order.actor==5 && data.type==ScriptConst::COMMAND_TYPE_USE_ABILITY &&
          data.integers.at(0)==48 && data.objects==std::vector<unsigned>{7,~0u} &&
          data.vectors.at(0)==ScriptVector{1,2,3} && data.floats.at(0)==-1 &&
          data.strings.at(0)=="staff","Ability command lost its target or location");
}
void scripts()
{
    AreaContext ctx;
    ctx.owner.id = ctx.controlled = 5;
    ctx.area.id = 7;
    ctx.handler = "position";
    AreaEvent event{1,2};
    event.objects = {6,7,8};
    missing([&] { Program().self().call(457,1).run(ctx,event); });
    ctx.location = [](unsigned id) -> std::optional<ScriptLocation> {
        if (id == 5) return ScriptLocation{7,{3,4,0},{0,-1,0}};
        if (id == 6) return ScriptLocation{7,{3,0,3},{},false};
        return std::nullopt;
    };
    auto test = [&](Program code) { return code.record("x").run(ctx,event).locals.at(0).value; };
    check(test(Program().text("hall").call(96,1)) == 4,"Sound tag length");
    auto sight=[] { return Program().eventArg(0).self().call(46,2); };
    missing([&] { sight().run(ctx,event); });
    unsigned rays=0;
    ctx.lineOfSight=[&](ScriptVector a,ScriptVector b) {
        check(a==ScriptVector{3,4,1.8f} && b==ScriptVector{3,0,4.8f},"Sight segment");
        return ++rays==1;
    };
    check(test(sight()) && !test(Program().eventArg(0).call(21,1).self().call(21,1).call(47,2)) &&
          !test(Program().self(false).self().call(46,2)) && rays==2,"Object and position sight");
    auto foreign=ctx;
    foreign.location=[](unsigned id) -> std::optional<ScriptLocation> {
        return ScriptLocation{id==5 ? 7u : 8u,{},{}};
    };
    check(!sight().record("different").run(foreign,event).locals.at(0).value && rays==2,
          "Cross-area sight");
    auto equals = [&](Program code, float expected) {
        return test(code.scalar(expected).op(op::Equal,aux::FloatFloat));
    };
    check(test(Program().self().call(457,1).call(455,1)), "Saved location");
    check(!test(Program().self().call(728,1).call(455,1)), "Leader has no follower target");
    missing([&] { Program().eventArg(0).call(728,1).run(ctx,event); });
    ctx.owner.type = ScriptConst::OBJECT_TYPE_CREATURE;
    ctx.party = {{5,"hero"},{6,"first"},{9,"second"}};
    ctx.formationPosition = [](unsigned actor,unsigned slot,const ScriptLocation &anchor) {
        check(actor == 6 && slot == 0 && anchor.area == 7, "Walking formation slot");
        return ScriptVector{0,12,5};
    };
    check(equals(Program().eventArg(0).call(728,1).call(459,1).call(42,1),13), "Formation target");
    check(equals(Program().eventArg(0).call(728,1).call(464,1).call(42,1),1), "Formation heading");
    ctx.party = {{6,"hero"},{9,"first"},{5,"second"}};
    ctx.formationPosition = [](unsigned actor,unsigned slot,const ScriptLocation &) {
        check(actor == 6 && slot == 1, "Hero takes current leader slot");
        return ScriptVector{0,3,4};
    };
    check(equals(Program().eventArg(0).call(728,1).call(459,1).call(42,1),5), "Switched leader");
    ctx.party.clear();
    ctx.formationPosition = {};
    check(!test(Program().self(false).call(457,1).call(455,1)), "Invalid object");
    check(!test(Program().op(op::ReserveSpace,tag::Location).call(455,1)), "Empty location");
    check(equals(Program().self().call(21,1).call(42,1),5), "Position");
    check(equals(Program().self().call(457,1).call(459,1).call(42,1),5), "Location position");
    check(equals(Program().self().call(656,1).call(42,1),1), "Orientation");
    check(equals(Program().eventArg(0).self().call(37,2),5), "Object distance");
    check(test(Program().eventArg(0).self().call(161,2).call(49,1)) == 323, "Signed 3D target angle");
    check(equals(Program().self(false).self().call(161,2),0), "Missing target angle");
    check(equals(Program().scalar(5).scalar(2).op(op::Div,aux::FloatFloat),2.5f) &&
          equals(Program().integer(5).scalar(2).op(op::Div,aux::IntFloat),2.5f) &&
          equals(Program().scalar(5).integer(2).op(op::Div,aux::FloatInt),2.5f), "Float division");
    missing([&] { Program().self().eventArg(0).call(161,2).run(ctx,event); });
    check(equals(Program().eventArg(0).call(457,1).self().call(457,1).call(38,2),5), "Location distance");
    check(equals(Program().self(false).self().call(37,2),-1), "Missing position");
    check(equals(Program().self().call(457,1).eventArg(2).self().call(457,1).call(462,2).call(38,2),-1),
          "Cross-area distance");
    check(equals(Program().scalar(0).scalar(0).scalar(0).scalar(0).eventArg(1).call(454,3).call(463,1),0),
          "Created location");
    check(equals(Program().scalar(0).eventArg(0).call(457,1).call(658,2).call(463,1),0), "Restored heading");
    check(test(Program().self().call(457,1).self().call(457,1).op(op::Equal,aux::EngineStructure+1)),
          "Location equality");
    check(test(Program().op(op::ReserveSpace,tag::EngineStructureArray+1).call(708,1)) == 0,
          "Location array size");
    check(test(Program().op(op::ReserveSpace,tag::EngineStructureArray+1).self().call(457,1)
                  .writeIndex(0).readIndex(0).call(455,1)), "Location array entry");
    check(test(Program().scalar(0).scalar(1).scalar(2).call(41,3).call(43,1).call(40,1)),
          "Planar vector normalization command");
    check(equals(Program().scalar(0).scalar(0).scalar(0).self().call(457,1).call(465,2)
                  .call(464,1).call(42,1),1), "Setter normalization");
    missing([&] { Program().eventArg(0).call(457,1).call(463,1).run(ctx,event); });
    const auto requests = Program().text("cue").call(484,1).text("cue").call(485,1)
                             .integer(-1).text("wind").call(487,2)
                             .integer(5).text("hall").call(488,2).run(ctx,event).audio;
    check(requests.size() == 2 && requests[0].tag == "wind" && requests[0].area == 7 &&
          requests[0].value == 1 && requests[1].kind == AreaAudioChange::Kind::musicVolume &&
          requests[1].value == 5, "Area audio requests");
    ctx.owner.type = ScriptConst::OBJECT_TYPE_CREATURE;
    ctx.objectName = [](unsigned id) { return id == 5 ? "name" : ""; };
    check(test(Program().self().call(275,1).call(96,1)) == 4,"Name lookup");
    Inventory inventory;
    inventory.holders[5].nameOverride = "Renamed";
    ctx.inventory = &inventory;
    check(test(Program().self().call(275,1).call(96,1)) == 7,"Overridden name");
    auto move = Program().integer(0).scalar(12).scalar(4).scalar(3).call(41,3).self().call(22,3);
    auto result = move.text("door").self().call(477,2).integer(60000).call(702,1)
        .self().call(21,1).call(42,1).scalar(13).op(op::Equal,aux::FloatFloat).record("moved")
        .run(ctx,event);
    check(result.positions.size() == 1 && result.positions[0].first == 5 &&
          result.positionalSounds.size() == 1 && result.positionalSounds[0].name == "door" &&
          result.positionalSounds[0].position == ScriptVector{3,4,12} &&
          result.timeBeforeDecay == 60000 && result.locals.front().value == 1 &&
          ctx.location(5)->position == ScriptVector{3,4,0},"Read staged position and sound source");
    auto safe = Program().integer(1).scalar(0).scalar(4).scalar(3).call(41,3).eventArg(0).call(22,3);
    ctx.party = {{5,"hero"},{6,"member"}};
    missing([&] { safe.run(ctx,event); });
    ctx.safePosition = [](unsigned id, ScriptVector point, bool formation) -> std::optional<ScriptVector> {
        if (id == 6 && point == ScriptVector{3,4,0} && formation) return ScriptVector{3,4,1};
        return std::nullopt;
    };
    check(safe.run(ctx,event).positions.at(0).second == ScriptVector{3,4,1},"Safe formation placement");
    ctx.controlled = 6;
    check(safe.run(ctx,event).positions.empty(),"Failed safe search leaves position unchanged");
    ctx.controlled = ~0u;
    check(Program().integer(1).text("wind").call(487,2).run(ctx,event).audio.empty(), "No controlled actor");
}
} // namespace

int main() try
{
    geometry();
    retreatGoals();
    abilityLocation();
    scripts();
    return 0;
} catch (const std::exception &e) {
    std::fprintf(stderr,"%s\n",e.what());
    return 1;
}
