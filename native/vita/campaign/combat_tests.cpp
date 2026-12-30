#include "area.h"
#include "regeneration.h"
#include "volume.h"
#include "combat.h"
#include "combat_vm.h"
#include "effect_stage.h"
#include "inventory.h"
#include "party.h"
#include "weapon_action.h"
#include "test_program.h"
#include "Game/ScriptConstants.h"
#include "worksheet_writer.h"
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>

namespace {
using namespace dao::vita::campaign;
using namespace ScriptConst;
using test::Program;

void check(bool ok, const char *message)
{
    if (!ok) throw std::runtime_error(message);
}
template<class F> void reject(F f)
{
    try { f(); } catch (const std::runtime_error &) { return; }
    throw std::runtime_error("Unexpected campaign attack acceptance");
}
AreaContext fixture(const CombatState &state)
{
    AreaContext ctx;
    ctx.owner.id = ctx.hero = ctx.controlled = 5;
    ctx.owner.type = OBJECT_TYPE_CREATURE;
    ctx.party = {{5,"hero"}};
    ctx.area.id = 4;
    ctx.combat = &state;
    ctx.handler = "attack";
    ctx.location = [](unsigned id) -> std::optional<ScriptLocation> {
        if (id != 5) return std::nullopt;
        return ScriptLocation{4,{1,2,3},{1,0,0}};
    };
    return ctx;
}
void scriptedProjectiles()
{
    CombatState combat;
    auto ctx=fixture(combat);
    Inventory inventory;
    ctx.inventory=&inventory;
    ctx.allocateItem=[](unsigned i) { return 50u+i; };
    auto launch=[](Program &p,int row) -> Program & {
        return p.self().integer(12).self().scalar(3).scalar(4).scalar(5).integer(row).call(370,5);
    };
    Program code;
    code.integer(83).call(106,1);
    launch(code,9).call(371,2);
    launch(code,9).call(207,1).record("kind");
    launch(code,0).call(206,1).record("empty");
    const auto result=code.run(ctx);
    const auto &shot=result.projectiles.at(50);
    check(result.projectiles.size()==2 && result.issuedIds==std::vector<unsigned>{50,51} &&
          shot.row==9 && shot.attachedVisual==12 && shot.target==5 && shot.receiver==5 &&
          shot.source.x==3 && shot.source.y==4 && shot.source.z==5 &&
          result.projectileEvents.at(50).type==83 && result.locals.size()==2 &&
          result.locals[0].value==OBJECT_TYPE_PROJECTILE && !result.locals[1].value,
          "Scripted projectile ID, source, target, event and empty row");
}

void events()
{
    const auto order = AttackOrder::player(5,7);
    const auto added = order.added(), received = order.received(), pending = order.pending();
    check(added.type == 94 && added.creator == 5 && added.target == 5 &&
          added.objects == std::vector<unsigned>{5} && added.integers == std::vector<int>{1},
          "Player command event");
    check(received.type == 90 && received.creator == 5 && received.target == 7 &&
          received.objects.empty() && received.integers.empty(), "Order receipt event");
    check(pending.type == 35 && pending.creator == 5 && pending.target == 5 &&
          pending.integers == std::vector<int>{1,1} && pending.objects == std::vector<unsigned>{5,7},
          "Attack pending event");
    auto done = order.complete(COMMAND_FAILED_PATH_ACTION_REQUIRED,27);
    check(done.type == 36 && done.objects == std::vector<unsigned>{5,7,27} &&
          done.integers == std::vector<int>{1,-9} && order.complete(1).objects.size() == 2,
          "Command completion event");
    CombatState state;
    auto ctx = fixture(state);
    auto modes = Program().integer(GM_COMBAT).call(530,1).call(529,0).record("during")
        .integer(GM_DIALOG).call(530,1).integer(GM_FIXED).call(530,1).integer(GM_DEAD).call(530,1).run(ctx);
    check(modes.locals[0].value == GM_EXPLORE && modes.requestedGameMode == GM_FIXED &&
          modes.queuedGameModes == std::vector<int>{GM_DIALOG,GM_DEAD},"Deferred base and queued game modes");
    ctx.previousGameMode = GM_COMBAT;
    ctx.gameMode = GM_FLYCAM;
    check(Program().call(529,0).record("camera").run(ctx).locals[0].value == GM_COMBAT,
          "Previous mode during fly camera");
    ctx.gameMode = GM_EXPLORE;
    auto projectile = added;
    projectile.creator = 12;
    projectile.vectors = {{3,4,0},{0,0,1}};
    auto location = ctx.location;
    ctx.location = [location](unsigned id) -> std::optional<ScriptLocation> {
        if (id == 12) return ScriptLocation{6,{5,5,1},{}};
        return location(id);
    };
    const auto positions = Program()
        .integer(0).call(108,0).call(131,2).call(459,1).call(42,1).call(49,1).record("impact")
        .integer(1).call(108,0).call(131,2).call(459,1).call(42,1).call(49,1).record("direction")
        .integer(0).self().call(457,1).integer(0).call(108,0).call(132,3).call(131,2)
            .call(461,1).call(54,1).call(51,1).record("creatorarea")
        .integer(2).self().call(457,1).integer(2).call(108,0).call(132,3).call(131,2)
            .call(459,1).call(42,1).call(49,1).record("copy")
        .integer(2).call(108,0).call(131,2).call(459,1).call(42,1).call(49,1).record("original")
        .run(ctx,projectile);
    check(positions.locals[0].value == 5 && positions.locals[1].value == 1 &&
          positions.locals[2].value == 6 && positions.locals[3].value == 3 &&
          !positions.locals[4].value,"Event location position, area and immutable values");
    Inventory inventory;
    inventory.holders[5].eventScript = "saved";
    inventory.holders[5].disabledEvents.push_back(90);
    ctx.inventory = &inventory;
    auto explicitScript = added;
    explicitScript.script = "override";
    check(eventHandler(ctx,added) == "saved" && eventHandler(ctx,received).empty() &&
          eventHandler(ctx,added,"placed") == "placed" && eventHandler(ctx,explicitScript) == "override",
          "Actor event selection");
    AttackSetup bow;
    bow.ranged=true;
    bow.reach=42;
    check(bow.approach(1)==43.f && AttackSetup::inStrikingReach(1,{},{3.2f,0,5}) &&
          !AttackSetup::inStrikingReach(1,{},{3.21f,0,0}),
          "A ranged weapon must not extend a melee talent's striking reach");
}

void threat()
{
    CombatState state;
    auto ctx = fixture(state);
    auto added = Program()
        .scalar(25).eventArg(1).self().call(204,3)
        .scalar(-5).eventArg(1).self().call(204,3)
        .eventArg(1).self().call(198,2).call(49,1).record("value")
        .integer(0).self().call(199,2).call(49,1).record("index")
        .integer(0).self().call(200,2).call(54,1).call(51,1).record("enemy")
        .self().call(201,1).record("size")
        .eventArg(1).self().call(203,2).self().call(201,1).record("removed")
        .run(ctx,AttackOrder::player(5,7).pending());
    check(added.locals.size() == 5 && added.locals[0].value == 20 && added.locals[1].value == 20 &&
          added.locals[2].value == 7 && added.locals[3].value == 1 && !added.locals[4].value &&
          !state.find(5), "Staged threat reads");
    state.apply(added.combat);
    auto &table = state.actors.at(5).threat;
    for (unsigned i = 1; i <= 5; ++i) table.adjust(i,float(i));
    table.adjust(6,0);
    check(table.entries.size() == 5 && !table.find(6),"Discard low threat");
    table.adjust(6,7);
    check(table.entries.size() == 6 && table.entries.front().enemy == 6,"Sixth threat");
    table.adjust(6,-10);
    check(table.entries.size() == 5 && !table.find(6),"Threat reordering");
    table.tick(-3,{},[](unsigned id) -> std::optional<ScriptVector> {
        if (id == 1) return ScriptVector{18,24,100};
        if (id == 2) return ScriptVector{0,60,0};
        return std::nullopt;
    });
    check(table.entries.front().enemy == 1 && table.find(1)->total() == 50 &&
          table.find(2)->total() == 0 && table.find(5)->total() == 2,"Planar threat and decay");
    state.apply(Program().self().call(202,1).run(ctx).combat);
    check(table.entries.empty(),"Clear threat");
}

void tacticsAndAppearance()
{
    CombatState state;
    auto ctx = fixture(state);
    Inventory inventory;
    ctx.inventory = &inventory;
    auto &holder = inventory.holders[5];
    holder.gore = 1;
    auto &table = holder.tactics.emplace();
    table.enabled = true;
    table.entries = {{true,3,271,-4,12,7,5,"test"},{true,0,5,2}};
    auto read = Program()
        .self().call(787,1).record("enabled")
        .self().call(772,1).record("count")
        .integer(1).self().call(774,2).record("valid")
        .integer(2).self().call(774,2).record("invalid")
        .integer(1).self().call(775,2).record("target")
        .integer(1).self().call(776,2).record("condition")
        .integer(1).self().call(777,2).record("command")
        .integer(1).self().call(778,2).record("param")
        .integer(1).self().call(372,2).call(54,1).call(51,1).record("object")
        .integer(1).self().call(373,2).call(54,1).call(51,1).record("other")
        .text("test").integer(1).self().call(374,2)
            .op(Scripting::VMOpcode::Equal,Scripting::VMAuxCode::StringString).record("tag")
        .integer(0).self().call(774,2).record("zero");
    const auto out = read.run(ctx);
    const std::vector<int> expected{1,2,1,0,3,271,-4,12,7,5,1,0};
    check(out.locals.size() == expected.size(),"Party tactic reads");
    for (unsigned i=0; i<expected.size(); ++i)
        check(out.locals[i].value == expected[i],"Party tactic field");
    table.enabled = false;
    const auto disabled = read.run(ctx);
    check(!disabled.locals[0].value && !disabled.locals[1].value && disabled.locals[2].value,
          "Disabled table still exposes individual rows");
    const auto levels = Program()
        .self().call(719,1).call(49,1).record("start")
        .scalar(-2).self().call(720,2).self().call(719,1).call(49,1).record("zero")
        .scalar(3).self().call(720,2).self().call(719,1).call(49,1).record("one")
        .run(ctx);
    check(levels.locals[0].value && !levels.locals[1].value && levels.locals[2].value &&
          levels.combat.at(5).gore == 1 && !state.find(5),"Staged appearance clamp");
    state.apply(levels.combat);
    ctx.showGore = false;
    check(!Program().self().call(719,1).call(49,1).record("hidden").run(ctx).locals[0].value,
          "Hidden appearance option");
    ctx.party.push_back({7,"other"});
    ctx.location = [](unsigned id) -> std::optional<ScriptLocation> {
        return ScriptLocation{4,{1,id == 5 ? 2.f : 6.f,3},{}};
    };
    const auto turned = Program()
        .eventArg(1).self().call(24,2)
        .integer(0).eventArg(1).self().call(24,3)
        .scalar(3).scalar(2).scalar(4).call(41,3).self().call(23,2)
        .scalar(0).self().call(18,2)
        .run(ctx,AttackOrder::player(5,7).pending());
    check(turned.facings.size() == 4 && turned.facings[0].first == 5 &&
          turned.facings[0].second == ScriptVector{0,1,0} &&
          turned.facings[1].second == ScriptVector{0,-1,0} &&
          turned.facings[2].second == ScriptVector{1,0,0} &&
          turned.facings[3].second == ScriptVector::fromAngle(0,true),"Desired facing requests");
    const auto directed = Program()
        .scalar(8).scalar(0).scalar(0).call(41,3).self().call(657,2)
        .self().call(656,1).eventArg(1).call(657,2)
        .scalar(0).scalar(0).scalar(0).call(41,3).self().call(657,2)
        .scalar(0).scalar(1).scalar(0).call(41,3).self(false).call(657,2)
        .run(ctx,AttackOrder::player(5,7).pending());
    check(directed.facings==std::vector<std::pair<unsigned,ScriptVector>>{
              {5,{0,0,1}},{7,{0,0,1}},{5,{1,0,0}}},
          "World orientation, immediate read and zero-vector fallback");
}

void cooldowns()
{
    CombatState state;
    auto ctx = fixture(state);
    check(!Program().call(189,0).record("default").run(ctx).locals[0].value,
          "Default combat auto-pause option");
    ctx.autoPauseCombat = true;
    const auto pause = Program().call(189,0).call(188,1).call(188,0).run(ctx);
    check(pause.pause == false && !ctx.paused,"Toggle staged combat pause");
    ctx.paused = true;
    check(Program().call(188,0).run(ctx).pause == false,"Toggle live pause");
    Inventory inventory;
    ctx.inventory = &inventory;
    auto &holder = inventory.holders[5];
    holder.type = OBJECT_TYPE_CREATURE;
    holder.backpack = {7};
    auto &potion = inventory.items[7];
    holder.nameId = 509;
    holder.nameOverride = "Player";
    potion.nameId = 512;
    AreaEvent names{1019,5};
    names.objects = {7};
    const auto references = Program()
        .self().call(838,1).record("owner")
        .eventArg(0).call(838,1).record("item")
        .self(false).call(838,1).record("missing").run(ctx,names);
    check(references.locals.at(0).value == 509 && references.locals.at(1).value == 512 &&
          references.locals.at(2).value == 0,"Original name references and absent object");
    potion.tag = "Heal";
    potion.ability = 9;
    ctx.hasAbility = [](unsigned id,int ability){ return id == 5 && ability == 9; };
    auto result = Program()
        .scalar(4).integer(9).self().call(194,3)
        .text("heal").scalar(2).integer(9).self().call(194,4)
        .scalar(8).integer(10).self().call(194,3)
        .integer(9).self().call(195,2).call(49,1).record("base")
        .text("HEAL").integer(9).self().call(195,3).call(49,1).record("item")
        .integer(10).self().call(195,2).call(49,1).record("unknown")
        .run(ctx);
    check(result.locals[0].value == 4 && result.locals[1].value == 2 && !result.locals[2].value &&
          !state.find(5),"Independent staged cooldowns");
    state.apply(result.combat);
    state.tickCooldowns(1.5f);
    check(state.find(5)->remainingCooldown(9,"heal") == .5f &&
          state.find(5)->remainingCooldown(9,{}) == 2.5f,"Cooldown fixed step");
    state.tickCooldowns(.5f);
    check(state.find(5)->cooldowns.size() == 1 && !state.find(5)->remainingCooldown(9,"Heal"),
          "Cooldown expiry");
    state.apply(Program().scalar(-2).integer(9).self().call(194,3).run(ctx).combat);
    check(state.find(5)->cooldowns.empty(),"Cooldown cancellation");
}

void posture()
{
    CombatState combat;
    auto ctx = fixture(combat);
    CombatPose pose;
    int animation = -1;
    pose.animationActive = [&](int id){ return id == animation; };
    ctx.combatPose = [&](unsigned id,const AreaEffects &) {
        check(id == 5,"Posture actor");
        return pose;
    };
    auto test = [&](int next,bool humanoid = true) {
        AreaEffects out;
        out.combatTransitions.push_back({5,!next,next,humanoid});
        detail::postureChange(ctx,out,out.combatTransitions.front());
        return out;
    };
    auto draw = test(1);
    const auto &order = draw.orders.at(0);
    check(order.command.type == 39 && !order.command.signalComplete && !order.front && order.mode == 0 &&
          order.command.integers == std::vector<int>{1,41} && draw.nextCommandSequence == 2 &&
          draw.nextCombatRandom == 2745024 && !draw.randomConsumed &&
          draw.combatTransitions.front().combatTrees == true,"Original draw delay and independent stream");
    pose.weaponsDrawn = true;
    auto sheathe = test(0);
    check(sheathe.orders.at(0).command.integers == std::vector<int>{0,1041} &&
          !sheathe.combatTransitions.front().combatTrees,"Sheathe when stationary");
    pose.templateWeaponsDrawn = true;
    check(test(0).orders.empty(),"Template posture persists");
    pose.templateWeaponsDrawn = false;
    pose.moving = pose.commandRunning = true;
    check(test(0).overlays.at(0).animation == 109,"Moving sheathe");
    pose.weaponsDrawn = false;
    check(test(1).overlays.at(0).animation == 108,"Moving draw");
    animation = 109;
    check(test(1).overlays.empty(),"Opposing animation suppresses draw");
    pose.commandRunning = false;
    auto animal = test(0,false);
    const auto &action = animal.orders.at(0);
    check(action.front && action.command.isStatic && action.command.signalComplete &&
          action.command.type == COMMAND_TYPE_PLAY_ANIMATION &&
          action.command.integers == std::vector<int>{101,0,0,1} &&
          !animal.nextCombatRandom && !animal.combatTransitions[0].combatTrees,
          "Nonhumanoid exit posture");
}

void weaponActions()
{
    HandPosture hands;
    AttackSetup gear;
    gear.style = WEAPONSTYLE_SINGLE;
    check(!hands.event(1) && !hands.drawn(gear) && hands.event(3) && hands.drawn(gear),
          "Main-hand draw cue");
    gear.offHand = 7;
    check(!hands.drawn(gear) && hands.event(4) && hands.drawn(gear) &&
          hands.event(6) && !hands.drawn(gear),"Shield requires both hands");
    gear.style = WEAPONSTYLE_TWOHANDED;
    check(hands.drawn(gear) && hands.event(5) && !hands.drawn(gear),"Two-handed draw cue");
    ActorCommand command;
    command.type = 39;
    command.integers = {1,75};
    auto steps = beginWeaponAction(command);
    check(steps.size() == 2 && steps[0].type == 36 && !steps[0].uninterruptible &&
          steps[0].integers[0] == 75 && steps[1].type == 48 && steps[1].uninterruptible &&
          steps[1].integers == command.integers,"Weapon delay and draw stages");
    auto &step = steps[1];
    WeaponPlayback view;
    view.hasAnimation = [](int id){ return id == 177 || id == 110; };
    view.combatState = 1;
    auto draw = resolveWeaponAction(step,view);
    check(draw.play && draw.play->type == 37 && draw.play->integers[0] == 177 &&
          draw.play->flags[3] && draw.play->uninterruptible && draw.clearTemporaryTrees &&
          !draw.drawn && !draw.combatTrees,"Primary combat draw awaits cues");
    step.flags = {1};
    check(!resolveWeaponAction(step,view).play,"Skip combat draw");
    view.combatState = 0;
    auto fallback = resolveWeaponAction(step,view);
    check(fallback.play && fallback.play->integers[0] == 110 && fallback.drawn == true &&
          !fallback.clearTemporaryTrees,"Missing normal clip uses fallback");
    view.drawing = true;
    check(!resolveWeaponAction(step,view).play,"Suppress duplicate overlay");
    view.drawing = false;
    view.drawn = true;
    step.integers[0] = 2;
    auto toggle = resolveWeaponAction(step,view);
    check(toggle.drawn == false && toggle.combatTrees == false && !toggle.play,
          "Immediate unanimated sheathe");
    view.combatState = 2;
    view.drawn = false;
    view.hasAnimation = [](int id){ return id == 110; };
    auto combatFallback = resolveWeaponAction(step,view);
    check(combatFallback.drawn == true && combatFallback.combatTrees == true &&
          !combatFallback.play,"Combat draw skips normal fallback");
    reject([&]{ resolveWeaponAction(steps[0],view); });
}

void effectInputs()
{
    CombatState combat;
    combat.begin(AttackOrder::player(5,7)).combatState = 1;
    auto ctx = fixture(combat);
    Inventory inventory;
    inventory.holders[5].plotObject = true;
    inventory.holders[5].packageAI = 8;
    ctx.inventory = &inventory;
    ActiveEffects state;
    ctx.effects = &state;
    auto &list = state.byOwner[5];
    auto &dying = list.emplace_back();
    dying.type = 17;
    dying.animationPriority = 6;
    dying.durationType = EFFECT_DURATION_TYPE_DEATH;
    auto engine = std::make_shared<EffectEngineData>();
    engine->flags = {0,0,0,1};
    dying.engine = engine;
    const std::vector<std::string> packages{"test"};
    ctx.packages = &packages;
    ctx.worldSeconds = 120;
    const auto event = effectEvent(5,dying,false);
    check(event.creator == ~0u && event.target == 5 && event.type == EVENT_TYPE_APPLY_EFFECT &&
          effectEvent(5,dying,true).type == EVENT_TYPE_REMOVE_EFFECT, "Effect event routing");
    auto out = Program()
        .call(681,0).call(604,1).record("effect")
        .integer(1).self().call(326,2).record("death")
        .text("TEST").call(862,1).record("package")
        .self().call(217,1).record("plot")
        .integer(-17).call(26,1).record("absolute")
        .call(705,0).record("elapsed")
        .integer(2).integer(3).scalar(13.25f).call(52,3).call(51,1).record("formatted")
        .run(ctx,event);
    check(out.locals.size() == 7 && out.locals[0].value == 17 && out.locals[1].value &&
          out.locals[2].value && out.locals[3].value && out.locals[4].value == 17 &&
          out.locals[5].value == 120 && out.locals[6].value == 13, "Host effect script inputs");
    const auto numbers = Program()
        .text("  -1.25e2xp").call(53,1).call(49,1).record("amount")
        .text("none").call(53,1).call(49,1).record("empty").run(ctx);
    check(numbers.locals.at(0).value==-125 && numbers.locals.at(1).value==0,
          "Decimal, exponent and non-number text conversion");
    auto data = Program()
        .integer(2).scalar(19.5f).integer(2).call(108,0).call(116,3).call(115,2).call(49,1).record("copy")
        .integer(2).call(108,0).call(115,2).call(49,1).record("source")
        .self().call(318,1).record("package_ai")
        .self().call(526,1).record("combat")
        .run(ctx,event);
    check(data.locals.size() == 4 && data.locals[0].value == 19 && data.locals[1].value == 0 &&
          data.locals[2].value == 8 && data.locals[3].value == 1,"Typed events and combat reads");
    ctx.scriptEffects = true;
    ctx.owner.active = true;
    ctx.modelLod = [](unsigned){ return 2u; };
    ctx.areaAbilities = [](unsigned){ return std::vector<int>{0,19,19}; };
    auto visual = [&] {
        return Program()
            .integer(1).integer(27).self().call(196,3)
            .self().call(389,1).call(708,1).record("areas")
            .integer(18).scalar(0).integer(1).integer(17).self().self().call(635,6)
            .integer(0).integer(4).self().call(177,3).record("effect").run(ctx);
    };
    auto shown = visual();
    check(shown.overlays.size() == 1 && shown.overlays[0].animation == 27 &&
          shown.overlays[0].flag && shown.overlays[0].blend == 5 &&
          shown.locals[0].value == 2 && shown.locals[1].value == 1 &&
          shown.applications.at(0).effect.engine->integers.at(2) == 17 &&
          shown.applications.at(0).effect.objects.at(0) == 5,"Visual request and trigger abilities");
    ctx.modelLod = [](unsigned){ return 3u; };
    auto hidden = visual();
    check(hidden.applications.at(0).effect.invalid && !hidden.locals.at(1).value,"Instant effect LOD");
    ActiveEffects permanent;
    ctx.effects = &permanent;
    auto persistent = Program().integer(18).scalar(0).integer(EFFECT_DURATION_TYPE_PERMANENT)
                               .integer(17).self().self().call(635,6).run(ctx);
    permanent.applyChanges(persistent.applications,{});
    permanent.discardFinished(1000);
    check(permanent.byOwner.at(5).size() == 1 && permanent.byOwner.at(5).front().engine,
          "Permanent visual survives elapsed time and distant LOD");
    auto clear = Program().self().integer(18).integer(4).self().call(593,4).run(ctx);
    permanent.applyChanges({},clear.removals);
    permanent.discardFinished(0);
    check(permanent.byOwner.at(5).empty(),"Permanent visual removed without scripted effect event");
    ActiveEffects protectedList;
    ctx.effects=&protectedList;
    auto protect=[&] {
        return Program().integer(18).scalar(0).integer(5).integer(17).self().self().call(635,6).run(ctx);
    };
    const auto attached=protect();
    protectedList.applyChanges(attached.applications,{});
    protectedList.discardFinished(60000);
    const auto remove=Program().self().integer(18).integer(4).self().call(593,4).run(ctx);
    check(protectedList.byOwner.at(5).at(0).engine && remove.removals.empty(),
          "Protected visual survived elapsed time and ordinary script removal");
    ScriptEffect death;
    death.type=7;
    death.durationType=EFFECT_DURATION_TYPE_DEATH;
    death.animationPriority=15;
    protectedList.byOwner[5].push_back(death);
    const auto suppressed=protect();
    check(suppressed.applications.size()==1 && !suppressed.applications[0].effect.engine &&
          !suppressed.applications[0].effect.invalid,"Death suppresses protected visual without invalidation");
    ctx.effects=&permanent;
    ctx.effectOwners = [](unsigned creator) {
        check(creator == 5,"Creator area lookup");
        return std::vector<unsigned>{7,5};
    };
    auto owned = persistent.applications.front().effect;
    owned.id = 42;
    owned.creator = 5;
    owned.ability = 19;
    auto other = owned;
    other.creator = 6;
    auto protectedEffect = owned;
    protectedEffect.durationType = EFFECT_DURATION_TYPE_DEATH;
    auto alternate = owned;
    alternate.ability = 23;
    permanent.byOwner[7] = {other,owned,alternate};
    permanent.byOwner[5] = {protectedEffect,owned};
    permanent.byOwner[9] = {owned};
    const auto byCreator = Program()
        .integer(19).self().call(139,2)
        .integer(0).self().call(139,2)
        .integer(0).self(false).call(139,2).run(ctx);
    check(byCreator.removals.size() == 3 &&
          byCreator.removals[0].owner == 7 && byCreator.removals[0].index == 1 &&
          byCreator.removals[1].owner == 5 && byCreator.removals[1].index == 1 &&
          byCreator.removals[2].owner == 7 && byCreator.removals[2].index == 2,
          "Area creator removal honors ability, order, protection and previous removals");
    ScriptObject partner;
    partner.id = 7;
    partner.type = OBJECT_TYPE_CREATURE;
    ctx.lookupObject = [&](unsigned id) { return id == partner.id ? &partner : nullptr; };
    ctx.scriptEffects = true;
    owned.ability = 0;
    permanent.byOwner[7].push_back(owned);
    permanent.byOwner[5].push_back(owned);
    const auto release = Scripts{}.releaseEffectPair(ctx,7,5,0);
    check(release.removals.size() == 2 && release.removals[0].owner == 7 &&
          release.removals[0].index == 3 && release.removals[1].owner == 5 &&
          release.removals[1].index == 2,"Pair release matches zero ability exactly, partner first");
    ctx.scriptEffects = false;
    ctx.effects = &state;
    list.push_back(dying);
    check(state.topAnimation(5) == &list.back(),"Latest top animation");
    list.back().invalid = true;
    check(state.topAnimation(5) == &list.front() && !state.topAnimation(7), "Invalid effect skipped");
    list.front().engine.reset();
    reject([&] { Program().integer(1).self().call(326,2).record("death").run(ctx); });
}

struct EffectFixture {
    std::filesystem::path path;
    EffectFixture(const char *extension,const std::vector<std::uint8_t> &bytes)
    {
        const auto suffix = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
        path = std::filesystem::temp_directory_path()/("dao-effect-"+suffix+extension);
        std::ofstream file(path,std::ios::binary);
        check(bool(file.write(reinterpret_cast<const char *>(bytes.data()),std::streamsize(bytes.size()))),
              "Effect fixture");
    }
    ~EffectFixture() { std::error_code ec; std::filesystem::remove(path,ec); }
};

void castAndModalAbilities()
{
    CombatState state;
    auto ctx = fixture(state);
    ActorCommand cast;
    cast.type = COMMAND_TYPE_USE_ABILITY;
    cast.integers = {42};
    cast.objects = {8,99};
    cast.vectors = {{1,2,3}};
    ctx.actorCommand = [&](unsigned actor,bool previous) -> std::optional<ActorCommand> {
        check(actor == 5 && !previous,"SetAbilityResult requires current caster command");
        return cast;
    };
    auto result = Program().integer(3).integer(-7).self().call(715,3).run(ctx);
    const auto &record = result.combat.at(5).cast.value();
    check(!state.find(5) && record.ability == 42 && record.result == -7 && record.targetHook == 3 &&
          record.item == 99 && record.target == 8 && record.location == ScriptVector{1,2,3},
          "Staged cast result, hook, item, target and aim");
    state.apply(result.combat);
    cast.objects.clear();
    cast.vectors.clear();
    auto sparse = Program().integer(1).self().call(715,2).run(ctx);
    const auto &again = sparse.combat.at(5).cast.value();
    check(again.result == 1 && !again.targetHook && again.location == ScriptVector{} &&
          again.target == ~0u && again.item == ~0u && state.find(5)->cast->target == 8,
          "A cast without target data never reuses the previous actor target");
    ctx.actorCommand = {};
    reject([&] { Program().integer(1).self().call(715,2).run(ctx); });

    worksheet::Book book;
    book[1] = {"Ability",{{worksheetHash("id"),false},{0x70f463fa,true},{0xb1caee1d,false},
                           {0xc7e5bb24,false},{0x07342ea2,false}},
               {{42,{42u,"stance",4u,0u,0u}},{43,{43u,"",2u,0u,0u}},
                {44,{44u,"",0x80u,0u,0u}},{45,{45u,"",0x100u,4u,0u}},
                {46,{46u,"",0x400u,0u,0u}},{47,{47u,"",0x10u,0u,42u}},
                {48,{48u,"",0x40u,0u,0u}},{49,{49u,"",6u,0u,0u}}}};
    book[2] = {"Appearance",{{worksheetHash("id"),false},{0x9274062d,false}},{{9,{9u,4u}}}};
    book[6] = {"Base",{{worksheetHash("id"),false},{0x074dc804,false},{0x12a02374,false},
                        {0xd5b0ae22,false}},
               {{1,{1u,2u,2u,3u}},{2,{2u,2u,6u,1u}},{3,{3u,2u,2u,1u}},{4,{4u,2u,3u,2u}}}};
    const EffectFixture fixtureFile(".dvg",worksheet::encode(book));
    Worksheets tables(fixtureFile.path.string());
    ctx.worksheets = &tables;
    Snapshot snapshot;
    auto &actor = snapshot.party.emplace_back();
    actor.id = 5;
    actor.activeModals.emplace();
    bindParty(ctx,snapshot);
    Inventory inventory;
    auto &holder = inventory.holders[5];
    holder.type = OBJECT_TYPE_CREATURE;
    ctx.inventory = &inventory;
    ctx.nextCommandSequence = 4;
    auto activate = Program().integer(1).integer(42).self().call(725,3)
        .integer(42).self().call(726,2).record("active")
        .integer(0x10).integer(47).self().call(819,3).record("supported")
        .integer(4).self().call(816,2).call(708,1).record("invalid_equipment")
        .integer(1).self().call(816,2).call(708,1).record("ignored_equipment")
        .integer(1).integer(42).self().call(725,3).run(ctx);
    check(activate.locals.at(1).value && activate.locals.at(2).value == 1 &&
          !activate.locals.at(3).value,"Staged modal conditions and masked ability cancellation list");
    const auto &request = activate.orders.at(0);
    check(actor.activeModals->empty() && activate.locals[0].value && activate.orders.size() == 1 &&
          request.front && request.mode == -1 && request.command.type == COMMAND_TYPE_PLAY_ANIMATION &&
          request.command.isStatic && request.command.sequence == 4 &&
          request.command.integers == std::vector<int>{0x88,1,0,0,0,0,0,1} &&
          request.command.strings.at(0) == "stance" && request.command.floats.at(3) == 1,
          "Modal activation is idempotent and queues the authored stance tree");
    applyParty(activate,snapshot,inventory,nullptr);
    check(*actor.activeModals == std::vector<int>{42},"Modal list committed to actor");
    auto deactivate = Program().integer(0).integer(42).self().call(725,3)
        .integer(42).self().call(726,2).record("active").run(ctx);
    const auto &off = deactivate.orders.at(0);
    check(!deactivate.locals[0].value && off.mode == 0 && off.command.integers.at(0) == 0x89 &&
          off.command.integers.at(1) == 2,"Modal deactivation clears and queues the exit tree");
    applyParty(deactivate,snapshot,inventory,nullptr);
    holder.equipped = {{50,INVENTORY_SLOT_MAIN,0},{51,INVENTORY_SLOT_OFFHAND,0}};
    inventory.items[50].base = inventory.items[51].base = 1;
    auto blocked = Program().integer(1).integer(42).self().call(725,3).run(ctx);
    check(blocked.orders.empty() && blocked.actorUpdates.at(5).activeModals->size() == 1,
          "Both hands suppress the animation without suppressing the modal");
    int reason{};
    auto usable = [&](int ability) {
        return canUseConditionedAbility(ctx,5,ability,0x7fffffff,nullptr,&reason);
    };
    check(usable(48) && !usable(42) && reason == 0x364d9 && !usable(44) && reason == 0x5c674,
          "Dual melee, ranged and two-handed requirements differ");
    holder.equipped.push_back({52,INVENTORY_SLOT_BITE,0});
    inventory.items[52].base = 2;
    check(!usable(42),"Bite slot cannot replace a bow for a conditioned ability");
    inventory.items[50].base = 2;
    check(usable(49) && !usable(43) && !usable(48),"Ranged branch takes precedence over shield test");
    inventory.items[50].base = 3;
    inventory.items[51].base = 4;
    check(usable(44) && usable(43),"Main-hand-only melee mask and shield");
    actor.appearance = 9;
    ctx.property = [](unsigned,int stat,int mode) {
        check(stat == 0x1b && mode == PROPERTY_VALUE_BASE,"Class condition uses class base");
        return 3.f;
    };
    check(usable(45) && usable(46) && !usable(47) && reason == 0x4be85,
          "Appearance group, class and disabled modal condition");
}

void areaEffect()
{
    CombatState combat;
    auto ctx = fixture(combat);
    ctx.area.type = OBJECT_TYPE_AREA;
    ctx.area.active = true;
    ActiveEffects state;
    state.module = 1;
    state.area = ctx.area.id;
    ctx.effects = &state;
    ctx.scriptEffects = true;
    const auto prior = ctx.location;
    ctx.location = [prior](unsigned id) -> std::optional<ScriptLocation> {
        if (id == 7) return ScriptLocation{9,{1,2,3},{1,0,0}};
        return prior(id);
    };
    AreaEvent event{1019,5};
    event.objects = {7,ctx.area.id};
    // Apply to the current area with implicit, local, and explicit area
    // creators. A creator or destination in a different area is ignored.
    const auto out = Program()
        .self(false).scalar(2.25f).self().call(457,1)
            .integer(4).call(19,1).integer(EFFECT_DURATION_TYPE_TEMPORARY).call(596,5)
        .integer(27).self().scalar(1).self().call(457,1)
            .integer(4).call(19,1).integer(EFFECT_DURATION_TYPE_TEMPORARY).call(596,6)
        .eventArg(1).scalar(1).self().call(457,1)
            .integer(4).call(19,1).integer(EFFECT_DURATION_TYPE_TEMPORARY).call(596,5)
        .eventArg(0).scalar(1).self().call(457,1)
            .integer(4).call(19,1).integer(EFFECT_DURATION_TYPE_TEMPORARY).call(596,5)
        .self(false).scalar(1).eventArg(0).call(457,1)
            .integer(4).call(19,1).integer(EFFECT_DURATION_TYPE_TEMPORARY).call(596,5)
        .run(ctx,event);
    check(out.applications.size()==3 && out.applications[0].target==4 &&
          out.applications[0].effect.durationMs==2250 && out.applications[0].effect.creator==4 &&
          out.applications[1].effect.creator==5 && out.applications[1].effect.ability==27 &&
          out.applications[2].effect.creator==4, "Area effect ownership");
    const std::vector<ScriptVector> vectors{{1,2,3},{1,0,0}};
    for (const auto &op : out.applications)
        check(op.effect.vectors==vectors && op.effect.objects.at(0)==4,
              "Area effect transform or owner");
    state.applyChanges(out.applications,{});
    auto legacy = state;
    for (auto &entry : legacy.byOwner.at(4)) entry.vectors.clear();
    const auto bytes = ActiveEffects::encode({legacy,state});
    const EffectFixture fixtureFile(".dve",bytes);
    const auto path = fixtureFile.path.string();
    const auto old = ActiveEffects::read(path,0), restored = ActiveEffects::read(path,1);
    check(old.byOwner.at(4).at(0).vectors.empty() && restored.byOwner.at(4).at(0).vectors==vectors &&
          ActiveEffects::encode({old,restored})==bytes,"Area effect pack compatibility");
    state.discardFinished(1000);
    check(state.byOwner.at(4).size()==1,"Area effect expiry");
    state.discardFinished(1250);
    check(state.byOwner.at(4).empty(),"Area effect final expiry");
}

void linkedImpact()
{
    CombatState combat;
    const auto order = AttackOrder::player(5,7);
    auto &actor = combat.begin(order);
    auto &impact = actor.impacts.emplace_back();
    impact.id = 42;
    impact.type = 1013;
    impact.floats = {21.25f};
    auto ctx = fixture(combat);
    ctx.scriptEffects = true;
    Inventory inventory;
    inventory.holders[7].eventScript = "target";
    ctx.inventory = &inventory;
    ScriptObject target;
    target.id = 7;
    target.type = OBJECT_TYPE_CREATURE;
    target.active = true;
    ctx.lookupObject = [&](unsigned id) { return id == 7 ? &target : nullptr; };
    ActiveEffects state;
    auto &list = state.byOwner[7];
    auto &saved = list.emplace_back();
    saved.type = 4;
    saved.id = 31;
    saved.durationType = 3;
    ctx.effects = &state;

    auto dispatch = [&](const Program &targetScript) {
        Scripts rules;
        rules.add("target",targetScript.bytes());
        rules.add("attack",Program()
            .integer(0).self().scalar(0).eventArg(1).integer(42).self().call(695,2).integer(1).call(597,6)
            .integer(0).integer(1013).eventArg(1).call(177,3).record("after")
            .text("source").eventArg(1).call(72,2).call(54,1).call(51,1).record("source")
            .bytes());
        return rules.dispatch(ctx,order.pending());
    };
    auto out = dispatch(Program()
        .integer(0).integer(1013).self().call(177,3).record("before")
        .integer(0).call(681,0).call(685,2).call(49,1).record("amount")
        .call(681,0).call(612,1).text("SOURCE").self().call(73,3)
        .call(681,0).call(612,1).self().call(359,2));
    check(out.locals.size() == 4 && out.locals[0].object == 7 && out.locals[0].value == 0 &&
          out.locals[1].object == 7 && out.locals[1].value == 21 &&
          out.locals[2].object == 5 && out.locals[2].value == 1 && out.locals[3].value == 5,
          "Synchronous effect callback, source and visibility order");
    check(out.damageIndicators == std::vector<std::pair<unsigned,unsigned>>{{7,5}},
          "Damage indicator routing");
    Locals committed;
    out.applyLocals(7,committed);
    check(committed.objects.at("source") == 5 && target.locals.objects.empty() &&
          out.applications.size() == 1 && out.applications.front().dispatched &&
          out.applications.front().effect.id == 42 && list.size() == 1 &&
          actor.impacts.size() == 1 && out.combat.at(5).impacts.empty(),"Staged impact writes");
    auto canceled = dispatch(Program().integer(0).call(682,1));
    check(canceled.applications.at(0).effect.invalid && canceled.locals.at(0).value == 0 &&
          !canceled.currentEffectValid,"Effect handler cancellation");
    auto bad = out.applications;
    bad.front().dispatched = false;
    reject([&]{ state.applyChanges(bad,{{7,0,31}}); });
    check(!list.front().invalid && list.size() == 1,"Invalid application transaction");
    state.applyChanges(out.applications,{{7,0,31}});
    state.applyChanges(canceled.applications,{});
    check(list.size() == 3 && list[0].invalid && !list[1].invalid && list[2].invalid,
          "Appended effect ordering");
    state.discardFinished();
    state.discardFinished();
    check(list.size() == 1 && list[0].id == 31 && list[0].invalid,"Saved effect indices changed");
    ScriptEffect shake;
    shake.type = 6;
    shake.durationType = EFFECT_DURATION_TYPE_TEMPORARY;
    shake.durationMs = 50;
    state.applyChanges({EffectApplication{7,shake,true}},{});
    state.applyChanges(out.applications,{});
    state.discardFinished(33);
    check(list.size() == 2 && list[1].elapsedMs == 33 && list[1].type == 6,"Timed camera cue");
    state.discardFinished(17);
    check(list.size() == 1 && list[0].id == 31,"Timed camera expiry");
    impact.durationType = 2;
    impact.type = 7;
    reject([&] { dispatch(Program()); });
}

void bodyBags(const Worksheets &tables)
{
    CombatState combat;
    auto ctx = fixture(combat);
    ctx.party.clear();
    Inventory inventory;
    auto &holder = inventory.holders[5];
    holder.type = OBJECT_TYPE_CREATURE;
    holder.equipped.push_back({6,0,0});
    inventory.items[6].id = 6;
    ctx.templateInventory = &inventory;
    ctx.worksheets = &tables;
    float health = 10;
    unsigned appearance = 2;
    ctx.appearance = [&](unsigned) { return appearance; };
    ctx.property = [&](unsigned actor,int stat,int mode) {
        check(actor == 5 && stat == PROPERTY_DEPLETABLE_HEALTH && mode == PROPERTY_VALUE_CURRENT,
              "Incorrect body bag death test");
        return health;
    };
    auto spawn = [&]() { return Program().self().call(672,1).run(ctx); };
    auto live = spawn();
    check(live.bodyBags.empty() && live.actorUpdates.at(5).decayDelayMs == 1000,
          "Appearance decay delay precedes the death test");
    auto forced = Program().integer(1).self().call(672,2).run(ctx);
    check(forced.bodyBags.at(5) == *ctx.location(5),"Forced body bag placement");
    auto absent = Program().self().call(827,1).call(206,1).record("absent")
        .integer(77).self().call(698,2).run(ctx);
    check(!absent.locals.at(0).value && absent.actorUpdates.empty() && absent.issuedIds.empty(),
          "Missing body bag or non-placeable decay target");
    ctx.allocateItem = [](unsigned ordinal) { return 70u+ordinal; };
    auto staged = Program().integer(1).self().call(672,2)
        .self().call(827,1).call(206,1).record("exists")
        .self().call(827,1).call(207,1).record("kind")
        .self().call(827,1).call(209,1).text("proxy").self().call(70,3)
        .integer(301).self().call(827,1).call(698,2).run(ctx);
    check(staged.locals.at(0).value && staged.locals.at(1).value == OBJECT_TYPE_PLACEABLE &&
          staged.strings.at(0).value=="gen_ip_bodybag" &&
          staged.issuedIds == std::vector<unsigned>{70} && staged.actorUpdates.at(5).bodyBagId == 70 &&
          staged.actorUpdates.at(5).decayDelayMs == 301 && holder.bodyBagId == ~0u,
          "Staged body bag identity or decay redirection");
    health = 0;
    appearance = 1;
    check(spawn().bodyBags.empty(),"Empty corpse gained loot");
    holder.money = 13;
    check(spawn().bodyBags.size() == 1,"Coin-only corpse");
    holder.pooledCreature = true;
    check(spawn().bodyBags.empty(),"Recycled encounter creature gained a body bag");
    holder.pooledCreature = false;
    holder.money = 0;
    holder.bodyBagId = 97;
    check(spawn().bodyBags.size() == 1,"Missing saved body bag");
    auto label=Program().self().call(827,1).call(209,1).text("proxy").self().call(70,3).run(ctx);
    check(label.strings.at(0).value=="gen_ip_bodybag","Existing loot proxy tag");
    auto saved = Program().self().call(827,1).call(698,1).run(ctx);
    check(saved.actorUpdates.at(5).decayDelayMs == 0 && saved.issuedIds.empty(),
          "Saved body bag ignored default decay delay");
    holder.bodyBagId = ~0u;
    ctx.hasBodyBag = [](unsigned actor) { return actor == 5; };
    check(spawn().bodyBags.size() == 1,"Missing live body bag");
    auto current = Program().self().call(827,1).call(206,1).record("bag").run(ctx);
    Snapshot party;
    Inventory global;
    applyParty(current,party,global,&inventory);
    check(current.locals.at(0).value && holder.bodyBagId == 70 &&
          Program().self().call(827,1).call(698,1).run(ctx).issuedIds.empty(),
          "Live body bag handle was not retained");
    holder.bodyBagId = ~0u;
    ctx.hasBodyBag = {};
    AreaEvent event{1,5};
    event.objects = {6};
    auto drop = Program().integer(1).eventArg(0).call(296,2)
        .self().call(672,1).self().call(672,1).run(ctx,event);
    check(drop.bodyBags.size() == 1 && !inventory.items.at(6).droppable,
          "Staged equipment drop or duplicate body bag");
    auto gold = Program().integer(0).self().integer(8).call(409,3)
        .self().call(408,1).record("money").self().call(672,1).run(ctx);
    check(gold.bodyBags.size() == 1 && gold.locals.at(0).value == 8 && !holder.money,
          "Staged corpse money");
}

void areaVolumes()
{
    CombatState combat;
    auto ctx=fixture(combat);
    ctx.area.type=OBJECT_TYPE_AREA;
    worksheet::Book book;
    book[2]={"appearance",{{worksheetHash("id"),false},{0xb04db298,false}},
             {{3,{3u,0x3f000000u}}}}; // 0.5 m personal space
    book[96]={"area",{{worksheetHash("id"),false},{0xb49ca166,true},{0x4de70e62,true},
                      {0xae283c02,false},{0xe2a7d62f,false},{0xf8aa73dd,false}},
              {{22,{22u,std::string("fixture"),std::string("C"),0x40000000u,0u,0u}},
               {23,{23u,std::string("lane"),std::string("R"),0u,0x40800000u,0x40000000u}}}};
    const EffectFixture file(".dvg",worksheet::encode(book));
    Worksheets tables(file.path.string());
    ActiveEffects effects;
    Inventory inventory;
    ctx.inventory=&inventory;
    ctx.worksheets=&tables;
    ctx.effects=&effects;
    ctx.scriptEffects=true;
    ctx.owner.active=true;
    ctx.allocateItem=[](unsigned index) { return 30u+index; };
    const auto staged=Program()
        .integer(54).self().scalar(.5f).self().integer(7).text("PuLse.NCS",true)
        .integer(22).call(634,3).integer(EFFECT_DURATION_TYPE_TEMPORARY).call(597,6)
        .integer(55).self().scalar(0).self().call(457,1).text("line",true)
        .integer(23).call(634,2).integer(EFFECT_DURATION_TYPE_PERMANENT).call(596,6)
        .run(ctx);
    check(staged.applications.size()==2 && effects.byOwner.empty() &&
          staged.issuedIds==std::vector<unsigned>{30,31},"Volume ID preview");
    effects.applyChanges(staged.applications,{});
    auto circle=AbilityVolume::create(staged.applications.at(0),ctx);
    auto lane=AbilityVolume::create(staged.applications.at(1),ctx);
    check(staged.applications[0].effect.engine->integers.at(2)==7 && circle.live(effects) &&
          circle.object.id==30 && circle.handler=="pulse" && circle.at.position==ScriptVector{1,2,3} &&
          circle.contains({1,4,3}) && !circle.contains({1,4,3.01f}),"Attached spherical volume");
    check(lane.holder==ctx.area.id && lane.rectangular && lane.contains({3,2,3}) &&
          !lane.contains({1,3.01f,3}),"Fixed rectangle uses authored orientation");
    auto first=circle.update(circle.at,{{5,{1,2,3}},{7,{6,2,3}}});
    check(first.size()==2 && first[0].type==EVENT_TYPE_ENTER && first[0].creator==5 &&
          first[0].target==5 && first[0].objects.at(0)==30 && first[0].integers.at(0)==54 &&
          first[1].type==EVENT_TYPE_AOE_HEARTBEAT && first[1].creator==5 &&
          circle.update(circle.at,{{5,{1,2,3}}}).empty(),"Initial membership and one heartbeat");
    auto moved=circle.at;
    moved.position.x=10;
    const auto changes=circle.update(moved,{{5,{1,2,3}},{7,{6,2,3}}});
    check(changes.size()==3 && changes[0].type==EVENT_TYPE_EXIT && changes[0].target==5 &&
          changes[1].type==EVENT_TYPE_ENTER && changes[1].target==7 &&
          changes[2].type==EVENT_TYPE_EXIT && circle.members.empty(),"Swept volume membership");
    check(effects.advance(500).empty() && !circle.live(effects) && lane.live(effects),
          "Retiring one volume left its sibling active");
    ctx.effectOwners=[](unsigned) { return std::vector<unsigned>{5,7,4}; };
    ctx.appearance=[](unsigned) { return 3u; };
    auto other=ctx.owner;
    other.id=7;
    ctx.lookupObject=[&](unsigned id) { return id==5 ? &ctx.owner : id==7 ? &other : nullptr; };
    ctx.location=[](unsigned id) -> std::optional<ScriptLocation> {
        return ScriptLocation{4,{id==5 ? 1.f : 3.5f,2,id==5 ? 3.f : 13.f},{1,0,0}};
    };
    const auto found=Program().integer(0).scalar(0).scalar(0).scalar(2).self().call(457,1)
        .integer(SHAPE_SPHERE).integer(OBJECT_TYPE_CREATURE).call(673,7)
        .call(708,1).record("count").run(ctx);
    check(found.locals.at(0).value==2 && intersectsShape(lane.at,SHAPE_CONE,45,5,{4,2,3},0) &&
          !intersectsShape(lane.at,SHAPE_CONE,45,5,{1,5,3},0),"Planar search and facing");
}

void alphaEffects()
{
    CombatState combat;
    auto ctx=fixture(combat);
    ActiveEffects effects;
    ctx.effects=&effects;
    ctx.scriptEffects=true;
    ctx.owner.active=true;
    const auto add=Program()
        .integer(25).self().scalar(0).self().scalar(.5f).integer(1).integer(10).call(19,1)
        .call(761,3).integer(EFFECT_DURATION_TYPE_PERMANENT).call(597,6)
        .integer(27).self().scalar(.25f).self().scalar(.25f).integer(1).integer(10).call(19,1)
        .call(761,3).integer(EFFECT_DURATION_TYPE_TEMPORARY).call(597,6).run(ctx);
    check(add.applications.size()==2 && add.orders.empty() && effects.alpha(5)==1,
          "Staging alpha leaves the live actor untouched");
    effects.applyChanges(add.applications,{});
    check(effects.alpha(5)==.125f && effects.alpha(7)==1,"Independent fade scales multiply by owner");
    check(effects.advance(249).empty() && effects.alpha(5)==.125f &&
          effects.advance(1).empty() && effects.alpha(5)==.5f,"A temporary alpha expires without a script");
    const auto erase=Program().self().integer(25).integer(10).self().call(593,4).run(ctx);
    check(erase.removals.size()==1 && effects.alpha(5)==.5f,"Scripted alpha removal is staged");
    effects.applyChanges({},erase.removals);
    check(effects.alpha(5)==1,"Removing the last alpha restores the original fade scale");
}

void movementEffects()
{
    CombatState combat;
    auto ctx=fixture(combat);
    ActiveEffects effects;
    ctx.effects=&effects;
    ctx.scriptEffects=true;
    ctx.owner.active=true;
    const auto add=Program()
        .integer(25).self().scalar(0).self().scalar(1.5f).integer(1).integer(9).call(19,1)
        .call(761,3).integer(EFFECT_DURATION_TYPE_PERMANENT).call(597,6)
        .integer(27).self().scalar(.25f).self().scalar(.5f).integer(1).integer(11).call(19,1)
        .call(761,3).integer(EFFECT_DURATION_TYPE_TEMPORARY).call(597,6).run(ctx);
    check(add.applications.size()==2 && add.orders.empty() && effects.movementSpeedMultiplier(5)==1,
          "Staged movement modifiers changed actor speed");
    effects.applyChanges(add.applications,{});
    check(effects.movementSpeedMultiplier(5)==.75f && effects.movementSpeedMultiplier(7)==1 &&
          effects.alpha(5)==1,"Movement effects must stack separately per actor");
    check(effects.advance(249).empty() && effects.movementSpeedMultiplier(5)==.75f &&
          effects.advance(1).empty() && effects.movementSpeedMultiplier(5)==1.5f,
          "Expiring the slow should leave the permanent rate in place");
    const auto erase=Program().self().integer(25).integer(9).self().call(593,4).run(ctx);
    effects.applyChanges({},erase.removals);
    check(effects.movementSpeedMultiplier(5)==1,"Removing movement modifiers restores ordinary speed");
}

void conjuration()
{
    {
        CombatState combat;
        auto ctx=fixture(combat);
        ctx.isConjuring=[](unsigned id) { return id==5; };
        const auto checks=Program().self().call(731,1).record("owner")
            .self(false).call(731,1).record("invalid").run(ctx);
        check(checks.locals.at(0).value && !checks.locals.at(1).value,"Conjuration subaction query");
    }
    worksheet::Book book;
    book[1] = {"Ability",{{worksheetHash("id"),false},{0x2b6bdc9f,false}},
               {{42,{42u,200u}},{43,{43u,200u}},{44,{44u,0u}}}};
    EffectFixture file(".dvg",worksheet::encode(book));
    Worksheets tables(file.path.string());
    CombatState combat;
    auto ctx = fixture(combat);
    ctx.worksheets = &tables;
    ActiveEffects effects;
    ctx.effects = &effects;
    ctx.scriptEffects = true;
    ctx.owner.active = true;
    ctx.nextEffectId = 17;
    Scripts scripts;
    auto held = scripts.conjuration(ctx,42,200,500);
    const auto &effect = held.applications.at(0).effect;
    check(held.applications.size() == 1 && held.applications[0].target == 5 && effect.id == 17 &&
          held.nextEffectId == 18 && effect.creator == 5 && effect.ability == 42 && effect.type == 4 &&
          effect.durationType == EFFECT_DURATION_TYPE_TEMPORARY && effect.durationMs == 500 &&
          effect.integers.at(0) == 200 && effect.objects.at(0) == 5 &&
          effect.engine->integers.at(2) == 200 && effect.engine->integers.at(5) == 1 &&
          effect.engine->flag(5),"Conjure creates a held temporary visual");
    effects.applyChanges(held.applications,{});
    check(!effects.startHeldVisual(7,17) && !effects.startHeldVisual(5,16) &&
          effects.startHeldVisual(5,17) && !effects.startHeldVisual(5,17),
          "Only a matching held effect can start once");
    auto &list = effects.byOwner.at(5);
    check(list[0].engine->flag(5) && !list[0].engine->integers.at(5) &&
          effect.engine->integers.at(5) == 1,"Starting a visual preserves immutable request data");
    ctx.nextEffectId = 18;
    effects.applyChanges(scripts.conjuration(ctx,43,200,500).applications,{});
    ctx.nextEffectId = 19;
    effects.applyChanges(scripts.conjuration(ctx,42,201,500).applications,{});
    auto cancel = scripts.interruptConjuration(ctx,42);
    check(cancel.removals.size() == 1 && cancel.removals[0].id == 17 && !list[0].invalid &&
          scripts.interruptConjuration(ctx,44).removals.empty(),
          "Interruption matches both the ability and its conjure visual");
    effects.applyChanges({},cancel.removals);
    check(effects.advance(499).empty() && list.size() == 2 && list[0].id == 18 &&
          list[1].id == 19 && effects.advance(1).empty() && list.empty(),
          "Timed visuals expire without issuing a script callback");
    reject([&]{ scripts.conjuration(ctx,42,200,-1); });
}

void paralyze()
{
    worksheet::Book book;
    book[2]={"Appearance",{{worksheetHash("id"),false},{0x88d2a3e7,false}},{{10,{10u,512u}}}};
    EffectFixture data(".dvg",worksheet::encode(book));
    Worksheets tables(data.path.string());
    CombatState combat;
    auto ctx=fixture(combat);
    ActiveEffects state;
    Inventory inventory;
    inventory.holders[5].eventScript="actor";
    ctx.inventory=&inventory;
    ctx.worksheets=&tables;
    ctx.appearance=[](unsigned) { return 10u; };
    ctx.effects=&state;
    ctx.scriptEffects=true;
    ctx.hasExecuteEffect=[](unsigned id,const AreaEffects &pending) { return id==5 && !pending.orders.empty(); };
    Scripts scripts;
    scripts.add("actor",Program().integer(1).record("unexpected").bytes());
    scripts.add("attack",Program()
        .integer(25).self().scalar(.25f).self().integer(8).call(19,1)
        .integer(EFFECT_DURATION_TYPE_TEMPORARY).call(597,6)
        .self().call(192,1).record("disabled")
        .integer(25).self().scalar(.5f).self().integer(8).call(19,1)
        .integer(EFFECT_DURATION_TYPE_TEMPORARY).call(597,6).bytes());
    const auto edits=scripts.dispatch(ctx,AttackOrder::player(5,7).pending());
    const auto &effect=edits.applications.at(0).effect;
    const int blocked=EFFECT_FLAG_DISABLE_MOVEMENT|EFFECT_FLAG_DISABLE_TURNING|EFFECT_FLAG_DISABLE_COMBAT|
        EFFECT_FLAG_DISABLE_TALENTS|EFFECT_FLAG_DISABLE_SPELLS|EFFECT_FLAG_DISABLE_SKILLS|
        EFFECT_FLAG_DISABLE_ITEMS|EFFECT_FLAG_DISABLE_INPUT;
    check(edits.applications.size()==2 && edits.orders.size()==1 && edits.locals.size()==1 &&
          edits.locals[0].value==(blocked|512) && effect.flags==blocked && effect.animationPriority==998 &&
          !effect.animation && effect.durationMs==250,"Native paralyze mask, queue and duration");
    auto invalid=edits.applications;
    invalid[1].effect.flags=0;
    reject([&]{state.applyChanges(invalid,{});});
    check(!state.topAnimation(5),"Incomplete paralyze application changed actor");
    state.applyChanges(edits.applications,{});
    auto step=beginEffect(edits.orders.front().command);
    EffectPlayback playback;
    playback.next=playback.playing=1;
    playback.clip=[](int row) { check(row==1,"Unexpected paralysis clip"); return EffectClip{0,true,{}}; };
    const auto start=resolveEffect(5,step,state,playback);
    check(start.pause==true && start.play && start.play->animation==1,"Freeze pose at ExecuteEffect");
    start.commit(step,state);
    check(state.advance(250).empty() && state.topAnimation(5) &&
          effectFlags(ctx,5)==(blocked|512) && !resolveEffect(5,step,state,playback).pause,
          "Overlapping paralysis resumed or notified a script");
    check(state.advance(250).empty() && !state.topAnimation(5) && effectFlags(ctx,5)==512,
          "Native paralyze teardown preserves defaults");
    const auto end=resolveEffect(5,step,state,playback);
    check(end.pause==false && end.status==EffectStage::complete,"Resume on final paralyze expiry");
}

void temporaryEffects()
{
    worksheet::Book book;
    book[0]={"Animation",{{worksheetHash("id"),false},{0x12a02374,false}},
             {{286,{286u,1u}}, {2019,{2019u,4096u}}}};
    book[0x65]={"Ability",{{worksheetHash("id"),false},{0x414a699c,false},{0x909085da,false}},
                {{401,{401u,0x3f800000u,0x40000000u}}}};
    book[0x88]={"Effects",{{worksheetHash("id"),false},{0x76e5bbcb,false},
                            {0x43c8d895,false},{0xd97c90c5,false}},
                {{1003,{1003u,980u,286u,769u}}, {1043,{1043u,10u,2019u,0u}}}};
    EffectFixture data(".dvg",worksheet::encode(book));
    Worksheets tables(data.path.string());
    CombatState combat;
    auto ctx=fixture(combat);
    ActiveEffects state;
    Inventory inventory;
    inventory.holders[5].eventScript="actor";
    ctx.inventory=&inventory;
    ctx.worksheets=&tables;
    ctx.effects=&state;
    ctx.scriptEffects=true;
    ctx.hasExecuteEffect=[](unsigned id,const AreaEffects &out) { return id==5 && !out.orders.empty(); };
    Scripts apply;
    apply.add("actor",Program().integer(1).record("applied").bytes());
    apply.add("attack",Program()
        .integer(803).self().scalar(.25f).self()
        .scalar(1.25f).integer(1).integer(47).integer(2).integer(1003).call(19,1)
        .call(655,3).call(761,3)
        .integer(EFFECT_DURATION_TYPE_TEMPORARY).call(597,6)
        .integer(803).self().scalar(.5f).self().integer(1003).call(19,1)
        .integer(EFFECT_DURATION_TYPE_TEMPORARY).call(597,6).bytes());
    auto edits=apply.dispatch(ctx,AttackOrder::player(5,7).pending());
    check(edits.applications.size()==2 && edits.orders.size()==1 &&
          edits.orders.front().command.type==0x20 && edits.orders.front().front &&
          edits.orders.front().command.isStatic && edits.locals.size()==2,
          "Looping abilities signal the target and share an ExecuteEffect command");
    const auto &effect=edits.applications.front().effect;
    check(effect.engine && effect.engine->integers==std::vector<int>({0,0,47}) &&
          effect.engine->floats==std::vector<float>({0.f,1.25f}) &&
          effect.integers.empty() && effect.floats.empty(),
          "Engine parameters must not replace ability script parameters");
    check(edits.applications.back().effect.engine->integers.empty(),
          "Independent effects shared engine parameters");
    // An earlier instant effect should retire without changing the
    // callback's index. Identical effect IDs can belong to separate rows.
    ScriptEffect instant;
    instant.type=1013;
    instant.durationType=EFFECT_DURATION_TYPE_INSTANT;
    state.applyChanges({{5,instant,true}},{});
    edits.applications[1].effect.id=edits.applications.front().effect.id;
    state.applyChanges(edits.applications,{});
    check(state.advance(249).empty() && state.topAnimation(5) && state.topAnimation(5)->engine &&
          state.topAnimation(5)->animation==286,"Temporary reaction stays active before expiry");
    check(state.advance(100,[](unsigned) { return false; }).empty() &&
          state.topAnimation(5)->elapsedMs==249,"Suspended actor timer");
    auto copy=*state.topAnimation(5);
    copy.ability=12;
    Scripts removal;
    removal.add("attack",Program().call(681,0).self().call(598,2).bytes());
    removal.add("actor",Program().integer(1).record("removed").bytes());
    auto remove=removal.dispatch(ctx,effectEvent(5,copy,false));
    check(remove.removals.size()==2 && remove.removals[0].index==0 && remove.removals[1].index==1,
          "RemoveEffect selects each record with the copied effect ID, regardless of ability");
    copy.durationType=EFFECT_DURATION_TYPE_DEATH;
    check(removal.dispatch(ctx,effectEvent(5,copy,false)).removals.empty(),
          "Protected effect arguments cannot select removable records");
    Scripts expire;
    expire.add("actor",Program()
        .integer(0).integer(1003).self().call(177,3).record("remaining").bytes());
    auto due=state.advance(1);
    check(due.size()==1 && due.front().index==0,"Expired record index after instant cleanup");
    const auto retired=expire.expire(ctx,due);
    check(retired.removals.size()==1 && retired.locals.size()==1 && retired.locals[0].value==1,
          "Removal callback sees the surviving effect and excludes only the ending record");
    state.applyChanges({},retired.removals);
    due=state.advance(250);
    const auto last=expire.expire(ctx,due);
    check(last.removals.size()==1 && last.locals[0].value==0,"Final removal hides the expired effect");
    state.applyChanges({},last.removals);
    state.discardFinished();
    check(!state.topAnimation(5) && state.byOwner.at(5).empty(),"Retire the last reaction");

    // A one-shot extends a temporary effect and supplies the entire
    // duration of an instant effect. Looping uses the actor's clip flags.
    const auto reaction = [&](int type) {
        Scripts rules;
        rules.add("actor",Program().integer(1).record("applied").bytes());
        rules.add("attack",Program()
            .integer(803).self().scalar(.25f).self().integer(1043).call(19,1)
            .integer(type).call(597,6).bytes());
        return rules.dispatch(ctx,{1,2});
    };
    reject([&] { reaction(EFFECT_DURATION_TYPE_TEMPORARY); });
    bool loop = false;
    ctx.effectClip = [&](unsigned actor,int row,unsigned partner) {
        check(actor==5 && row==2019 && partner==~0u,"Look up clip on the affected actor");
        return EffectClip{3600,loop,{}};
    };
    const auto timed = reaction(EFFECT_DURATION_TYPE_TEMPORARY);
    check(timed.applications.at(0).effect.durationMs==3850,"Include one-shot reaction time");
    loop = true;
    check(reaction(EFFECT_DURATION_TYPE_TEMPORARY).applications.at(0).effect.durationMs==250,
          "Model loop overrides worksheet default");
    const auto immediate = reaction(EFFECT_DURATION_TYPE_INSTANT);
    const auto &single = immediate.applications.at(0).effect;
    check(single.durationType==EFFECT_DURATION_TYPE_TEMPORARY && single.durationMs==3600,
          "Instant effect becomes a one-clip temporary effect");
    state.applyChanges(immediate.applications,{});
    const auto repeat = reaction(EFFECT_DURATION_TYPE_INSTANT);
    check(repeat.applications.at(0).effect.invalid && repeat.orders.empty(),
          "Duplicate instant reaction cannot restart animation");

    ScriptObject receiver;
    receiver.id = 7;
    receiver.type = OBJECT_TYPE_CREATURE;
    inventory.holders[7].eventScript = "actor";
    ctx.lookupObject = [&](unsigned id) { return id==7 ? &receiver : nullptr; };
    float height = 3;
    ctx.location = [&](unsigned id) -> std::optional<ScriptLocation> {
        return ScriptLocation{4,{0,0,id==5 ? 0.f : height},{1,0,0}};
    };
    ctx.effectClip = [](unsigned actor,int row,unsigned partner) {
        check(actor==7 && row==2019 && partner==5,"Resolve target motion against its initiator");
        return EffectClip{120,false,{}};
    };
    ActiveEffects pair;
    auto &initiator = pair.byOwner[5].emplace_back();
    initiator.id = 605;
    initiator.type = 4;
    initiator.creator = 5;
    initiator.ability = 401;
    initiator.durationType = EFFECT_DURATION_TYPE_TEMPORARY;
    ctx.effects = &pair;
    Scripts impose;
    impose.add("actor",Program().integer(1).record("applied").bytes());
    impose.add("attack",Program()
        .integer(401).self().scalar(.5f).eventArg(0).integer(1043).call(19,1)
        .integer(EFFECT_DURATION_TYPE_TEMPORARY).call(597,6).bytes());
    AreaEvent hit{1,5};
    hit.objects={7};
    const auto accepted = impose.dispatch(ctx,hit);
    check(!accepted.applications.at(0).effect.invalid && accepted.locals.size()==1 &&
          accepted.removals.empty(),"Exactly the permitted sync distance is accepted");
    height = 3.01f;
    const auto missed = impose.dispatch(ctx,hit);
    check(missed.applications.at(0).effect.invalid && missed.locals.empty() && missed.orders.empty() &&
          missed.removals.at(0).id==605,"Out-of-range pair cancels the other side before scripts");
    height = 1;
    pair.byOwner[7].push_back(accepted.applications[0].effect);
    const auto blocked = impose.dispatch(ctx,hit);
    check(blocked.applications.at(0).effect.invalid && blocked.locals.empty() &&
          blocked.removals.at(0).owner==5,"Equal active priority prevents synchronized takeover");
}

void propertyEffects(const Worksheets &tables)
{
    CombatState combat;
    auto ctx = fixture(combat);
    PropertyState stats(std::vector<PropertyDefinition>{
        {1,1,0,0,100},{2,1,0,0,100},{3,1,0,0,100},
        {4,1,0,0,100},{5,1,0,0,100},{6,1,0,0,100}});
    ctx.statistics = &stats;
    ctx.property = [](unsigned,int,int mode){ return mode == PROPERTY_VALUE_BASE ? 10.f : 0.f; };
    ctx.worksheets = &tables;
    auto apply = Program()
        .scalar(3).integer(6).scalar(-1).integer(2).scalar(.5f).integer(-1000)
        .call(835,6).call(854,1).run(ctx);
    check(apply.propertyChanges.size() == 8 &&
          stats.get(ctx,apply.propertyChanges,5,1,PROPERTY_VALUE_MODIFIER) == .5f &&
          stats.get(ctx,apply.propertyChanges,5,2,PROPERTY_VALUE_MODIFIER) == -.5f &&
          stats.get(ctx,apply.propertyChanges,5,6,PROPERTY_VALUE_MODIFIER) == 3.5f &&
          stats.get(ctx,{},5,2,PROPERTY_VALUE_MODIFIER) == 0,
          "ModifyProperty stages all six primary modifiers before individual deltas");
    stats.apply(apply.propertyChanges);
    auto remove = Program()
        .scalar(3).integer(6).scalar(-1).integer(2).scalar(.5f).integer(-1000)
        .call(847,6).call(855,1).run(ctx);
    for (int id=1; id<=6; ++id)
        check(stats.get(ctx,remove.propertyChanges,5,id,PROPERTY_VALUE_MODIFIER) == 0,
              "Hostile ModifyProperty removal reverses each signed amount");
    auto one = Program()
        .scalar(7).integer(5).scalar(8).integer(0).scalar(1).integer(4)
        .call(835,6).call(854,1).integer(4).call(19,1).call(854,1).run(ctx);
    check(one.propertyChanges.size() == 1 && one.propertyChanges[0].id == 4,
          "Missing secondary property terminates the modifier list and unrelated effects are ignored");

    // A sustained talent applies a permanent modifier through the actor's
    // normal effect handler. Its inverse arrives only on explicit removal.
    stats.apply(remove.propertyChanges);
    ActiveEffects effects;
    Inventory inventory;
    inventory.holders[5].eventScript = "actor";
    ctx.inventory = &inventory;
    ctx.effects = &effects;
    ctx.scriptEffects = true;
    auto dispatch = [&](const Program &command,int callback) {
        Scripts scripts;
        scripts.add("attack",command.bytes());
        scripts.add("actor",Program().call(681,0).call(callback,1).bytes());
        return scripts.dispatch(ctx,AttackOrder::player(5,7).pending());
    };
    auto active = dispatch(Program().integer(0).self().scalar(0).self()
        .scalar(0).integer(0).scalar(0).integer(0).scalar(.5f).integer(1).call(835,6)
        .integer(EFFECT_DURATION_TYPE_PERMANENT).call(597,6),854);
    stats.apply(active.propertyChanges);
    effects.applyChanges(active.applications,{});
    effects.discardFinished(30000);
    check(effects.byOwner.at(5).size()==1 && stats.get(ctx,{},5,1,PROPERTY_VALUE_MODIFIER)==.5f,
          "Permanent modifier survives simulation time");
    auto clear = dispatch(Program().self().integer(0).integer(1012).self().call(593,4),855);
    stats.apply(clear.propertyChanges);
    effects.applyChanges({},clear.removals);
    effects.discardFinished();
    check(effects.byOwner.at(5).empty() && stats.get(ctx,{},5,1,PROPERTY_VALUE_MODIFIER)==0,
          "Removing the permanent effect restores the affected property");

    ScriptEffect upkeep;
    upkeep.id = 41;
    upkeep.type = ScriptEffect::abilityUpkeep;
    upkeep.durationType = EFFECT_DURATION_TYPE_PERMANENT;
    upkeep.floats = {12.5f};
    effects.applyChanges({{5,upkeep,true}},{});
    upkeep.id = 42;
    upkeep.floats = {20};
    effects.applyChanges({{5,upkeep,true}},{});
    check(effects.abilityUpkeepCost(5)==32.5f && effects.abilityUpkeepCost(7)==0,
          "Ability upkeep is the sum of the actor's sustained effects");
    effects.applyChanges({},{{5,0,41}});
    check(effects.abilityUpkeepCost(5)==20,"Removed effects no longer contribute upkeep");
}

void healthCommands(const Worksheets &tables)
{
    CombatState combat;
    auto ctx=fixture(combat);
    Inventory inventory;
    ctx.inventory=&inventory;
    ctx.worksheets=&tables;
    ctx.appearance=[](unsigned id) { return id==9 ? 1u : 2u; };
    ScriptObject door,box;
    door.id=9;
    box.id=10;
    door.type=box.type=OBJECT_TYPE_PLACEABLE;
    ctx.lookupObject=[&](unsigned id) { return id==9 ? &door : id==10 ? &box : nullptr; };
    ctx.lookupPlaceable=[](unsigned) {
        Placeable p;
        p.health=19;
        p.maxHealth=50;
        return p;
    };
    auto &holder=inventory.holders[10];
    holder.type=OBJECT_TYPE_PLACEABLE;
    holder.backpack={77};
    inventory.items[77].id=77;
    AreaEvent trigger{1019,5};
    trigger.objects={9,10};
    const auto changes=Program()
        .integer(65537).eventArg(0).call(236,2)
        .eventArg(0).call(233,1).record("current")
        .eventArg(0).call(235,1).record("maximum")
        .integer(65535).eventArg(0).call(234,2)
        .eventArg(0).call(237,1).record("dead")
        .eventArg(0).call(677,1).record("disabled")
        .integer(0).eventArg(1).call(234,2)
        .eventArg(1).call(233,1).record("zero")
        .integer(7).self(false).call(236,2)
        .run(ctx,trigger);
    check(changes.locals.size()==5 && changes.locals[0].value==19 && changes.locals[1].value==1 &&
          changes.locals[2].value && !changes.locals[3].value && changes.locals[4].value==0,
          "Staged placeable health reads");
    const auto &hp=changes.placeableHealth.at(9);
    check(changes.placeableHealth.size()==2 && hp.current==-1 && hp.maximum==1 && hp.clearCollision &&
          !changes.placeableHealth.at(10).clearCollision && changes.interactionChanges.size()==1 &&
          changes.interactionChanges.front()==std::make_pair(9u,false),"Placeable health side effects");
    PlaceableHealth merged=hp;
    merged.merge(changes.placeableHealth.at(10));
    Placeable overlay;
    merged.apply(overlay);
    check(overlay.health==0 && overlay.maxHealth==1 && merged.clearCollision,
          "Retained maximum and collision across current-only update");

    PropertyState stats(std::vector<PropertyDefinition>{{7,PROPERTY_TYPE_DEPLETABLE,0,0,100}});
    ctx.statistics=&stats;
    ctx.property=[](unsigned,int,int mode) { return mode==PROPERTY_VALUE_MODIFIER ? 0.f : 30.f; };
    const auto actor=Program().integer(10).self().call(236,2)
        .self().call(233,1).record("health")
        .self().call(235,1).record("maximum")
        .integer(8).self().call(234,2)
        .self().call(233,1).record("current").run(ctx);
    check(actor.placeableHealth.empty() && actor.locals[0].value==10 &&
          actor.locals[1].value==30 && actor.locals[2].value==8,
          "Creature health setter updates current property only");
}

void healthCrossings(const Worksheets &tables)
{
    CombatState combat;
    auto ctx = fixture(combat);
    ScriptObject target;
    target.id = 7;
    target.type = OBJECT_TYPE_CREATURE;
    target.active = true;
    ctx.lookupObject = [&](unsigned id) { return id == 7 ? &target : nullptr; };
    Inventory inventory;
    inventory.holders[7].eventScript = "victim";
    ctx.inventory = &inventory;
    ActiveEffects state;
    ctx.effects = &state;
    ctx.scriptEffects = true;
    ctx.worksheets = &tables;
    ctx.nextEffectId = 37;
    ctx.hasExecuteEffect = [](unsigned,const AreaEffects &) { return false; };
    PropertyState stats(std::vector<PropertyDefinition>{{7,PROPERTY_TYPE_DEPLETABLE,0,0,100}});
    ctx.statistics = &stats;
    ctx.property = [](unsigned,int,int mode) { return mode==PROPERTY_VALUE_MODIFIER ? 0.f : 30.f; };
    bool immortal = false;
    ctx.immortal = [&](unsigned) { return immortal; };

    auto change = [&](float amount,int command) {
        Scripts scripts;
        scripts.add("victim",Program().call(108,0).call(111,1).record("callback")
            .self().call(237,1).record("dead").bytes());
        scripts.add("attack",Program().integer(PROPERTY_VALUE_CURRENT).scalar(amount).integer(7)
            .eventArg(1).call(command,4).eventArg(1).call(326,1).record("death").bytes());
        return scripts.dispatch(ctx,AttackOrder::player(5,7).pending());
    };
    immortal = true;
    const auto clamped = change(-35,741);
    check(clamped.propertyChanges.at(0).next.current==1 && clamped.orders.empty() &&
          clamped.applications.empty() && clamped.perception.empty(),"Immortal death guard");
    immortal = false;
    const auto fractional = change(.5f,740);
    check(fractional.applications.size()==1 && fractional.locals.at(1).value,
          "GetHealth classifies sub-unit HP as dead");
    const auto death = change(-35,741);
    const auto &effect = death.applications.at(0).effect;
    check(death.applications.size()==1 && effect.id==37 && effect.creator==7 &&
          effect.durationType==EFFECT_DURATION_TYPE_DEATH && effect.integers.at(0)==1 &&
          effect.animation==81 && death.orders.at(0).actor==7 &&
          death.perception.at(0).observer==7 && death.perception[0].clears(),"Native health death");
    check(death.locals.at(0).value==EVENT_TYPE_APPLY_EFFECT && death.locals.at(1).value &&
          death.locals.at(2).value && !state.topAnimation(7),"Pending death script order");
    state.applyChanges(death.applications,death.removals);
    stats.apply(death.propertyChanges);
    check(change(-35,741).applications.empty(),"Repeated damage on dead actor");
    reject([&] { state.validateRemovals({{7,0,37}}); });
    const auto revive = change(10,740);
    check(revive.removals.size()==1 && revive.removals[0].revival &&
          revive.clearCommands==std::vector<std::pair<unsigned,bool>>{{7,true}} &&
          revive.clearIncludingStatic.empty() && revive.locals.at(0).value==EVENT_TYPE_REMOVE_EFFECT &&
          !revive.locals.at(1).value && !revive.locals.at(2).value,"Revival callbacks and queue");
    state.applyChanges(revive.applications,revive.removals);
    stats.apply(revive.propertyChanges);
    check(!state.topAnimation(7) && stats.get(ctx,{},7,7,PROPERTY_VALUE_CURRENT)==10,
          "Restored health or persistent effect");
}

void regeneration(const Worksheets &tables)
{
    unsigned elapsed = 0;
    check(!regenerationPulses(elapsed,3000,false) && regenerationPulses(elapsed,1,false) == 1 &&
          elapsed == 1,"Strict exploration threshold");
    check(!regenerationPulses(elapsed,1999,true) && regenerationPulses(elapsed,34,true) == 1 &&
          elapsed == 34,"Strict combat threshold");
    check(!regenerationPulses(elapsed,2400,false) && regenerationPulses(elapsed,33,true) == 1 &&
          elapsed == 467,"Combat transition keeps elapsed time");
    check(regenerationPulses(elapsed,6000,false) == 2 && elapsed == 467,"Delayed update catch-up");

    CombatState combat;
    auto ctx = fixture(combat);
    Inventory inventory;
    auto &holder = inventory.holders[5];
    holder.type = OBJECT_TYPE_CREATURE;
    holder.plotObject = false;
    ctx.inventory = &inventory;
    ctx.worksheets = &tables;
    std::vector<PropertyDefinition> rows;
    rows.push_back({7,PROPERTY_TYPE_DEPLETABLE,0,0,100,14,28});
    rows.push_back({8,PROPERTY_TYPE_DEPLETABLE,0,0,100,29,30});
    for (int id : {14,28,29,30}) rows.push_back({id,PROPERTY_TYPE_ATTRIBUTE,0,-100,100});
    PropertyState stats(rows);
    ctx.statistics = &stats;
    ctx.immortal = [](unsigned) { return false; };
    Actor restored;
    restored.saved.push_back({SavedStat::List::ordinary,7,100,0,20,0,14});
    check(!stats.regenerationRate(7,false,&restored) && stats.regenerationRate(7,true,&restored) == 14 &&
          stats.regenerationRate(8,true,&restored) == 30,"Saved rate links take precedence over worksheet");
    float health = 20, mana = 97, rate = 9;
    ctx.property = [&](unsigned,int id,int mode) -> float {
        if (mode == PROPERTY_VALUE_MODIFIER) return id == 14 ? 2 : 0;
        if (mode == PROPERTY_VALUE_CURRENT) return id == 7 ? health : mana;
        if (id == 7 || id == 8) return 100;
        if (id == 14) return rate;
        if (id == 28) return 1;
        if (id == 29) return 6;
        if (id == 30) return -3;
        throw std::runtime_error("Unexpected regeneration property");
    };
    ActiveEffects effects;
    ctx.effects = &effects;
    ctx.scriptEffects = true;
    Scripts scripts;
    auto tick = [&] { return scripts.regenerate(ctx,{5}); };
    const auto outside = tick();
    check(outside.propertyChanges.size() == 2 && outside.propertyChanges[0].next.current == 31 &&
          outside.propertyChanges[1].next.current == 100,"Exploration rate, modifier and maximum");
    combat.actors[5].combatState = 1;
    mana = 2;
    const auto inside = tick();
    check(inside.propertyChanges.size() == 2 && inside.propertyChanges[0].next.current == 21 &&
          inside.propertyChanges[1].next.current == 0 && inside.queued.size() == 1 &&
          inside.queued[0].event.type == EVENT_TYPE_MANA_STAM_DEPLETED &&
          inside.queued[0].recipient == 5,"Combat drain and depleted event");
    holder.plotObject = true;
    holder.disabledEvents = {EVENT_TYPE_MANA_STAM_DEPLETED};
    const auto plot = tick();
    check(plot.propertyChanges.size() == 1 && plot.propertyChanges[0].id == 8 && plot.queued.empty(),
          "Plot only suppresses health, disabled stamina event");
    holder.plotObject = false;
    health = 0;
    check(tick().propertyChanges.empty(),"Cannot regenerate while dead");
    health = 20;
    rate = -32;
    combat.actors[5].combatState = 0;
    ctx.hasExecuteEffect = [](unsigned,const AreaEffects &) { return false; };
    holder.eventScript = "attack";
    scripts.add("attack",Program().call(108,0).call(111,1).record("callback").bytes());
    const auto fatal = tick();
    check(fatal.propertyChanges.at(0).next.current == 0 && fatal.applications.size() == 1 &&
          fatal.applications[0].effect.durationType == EFFECT_DURATION_TYPE_DEATH &&
          fatal.locals.at(0).value == EVENT_TYPE_APPLY_EFFECT,"Lethal regeneration uses normal health callbacks");
}

void defeat(const Worksheets &tables)
{
    CombatState state;
    auto ctx = fixture(state);
    ctx.worksheets = &tables;
    const auto lost = Program()
        .integer(11).call(321,1)
        .integer(17).call(321,1)
        .integer(0).call(771,1).call(529,0).record("prior").run(ctx);
    check(lost.capturedOnDeath == false && lost.deathHint == 53 && lost.locals.at(0).value == GM_EXPLORE &&
          !lost.requestedGameMode && lost.queuedGameModes == std::vector<int>{GM_DEAD},
          "Uncaptured defeat or preserved hint after unknown row");
    const auto captured = Program()
        .integer(GM_DIALOG).call(530,1)
        .integer(0x77).integer(17).call(321,2)
        .integer(1).call(771,1).run(ctx);
    check(captured.capturedOnDeath == true && captured.deathHint == 91 &&
          captured.queuedGameModes == std::vector<int>{GM_DIALOG,GM_DEAD},
          "Captured defeat, alternate hint table and mode order");
    const auto unknown = Program().integer(0x88).integer(11).call(321,2).run(ctx);
    check(!unknown.deathHint && !unknown.capturedOnDeath,"Missing hint table has no effect");
    reject([&] { Program().call(321,0).run(ctx); });
}

void applyDeath()
{
    // Distinguish the two original target-animation columns and default
    // fallback without depending on an installation.
    worksheet::Book book;
    book[2] = {"Appearance",{{worksheetHash("id"),false},{0x98bfb469,false}},
               {{1,{1u,0u}},{2,{2u,3u}}}};
    book[0x5d] = {"Placeables",{{worksheetHash("id"),false},{0x1deaa1ea,false}},
                  {{1,{1u,1u}},{2,{2u,0u}}}};
    book[0xcd] = {"DeathHints",{{worksheetHash("id"),false},{0x406341be,false}},{{11,{11u,53u}}}};
    book[0x77] = {"OtherHints",{{worksheetHash("id"),false},{0x406341be,false}},{{17,{17u,91u}}}};
    for (const auto id : {0x66,0x67}) {
        auto &sheet = book[id];
        sheet.name = id == 0x66 ? "Paired" : "Unpaired";
        sheet.columns = {{worksheetHash("id"),false},{0x2855abec,false}};
        sheet.rows[1] = {1u,id == 0x66 ? 99u : 81u};
    }
    const auto bytes = worksheet::encode(book);
    const EffectFixture fixtureFile(".dvg",bytes);
    Worksheets tables(fixtureFile.path.string());
    bodyBags(tables);
    propertyEffects(tables);
    healthCommands(tables);
    healthCrossings(tables);
    defeat(tables);
    regeneration(tables);
    CombatState combat;
    auto ctx = fixture(combat);
    ScriptObject target;
    target.id = 7;
    target.type = OBJECT_TYPE_CREATURE;
    target.active = true;
    ctx.lookupObject = [&](unsigned id) { return id == 7 ? &target : nullptr; };
    Inventory inventory;
    inventory.holders[7].eventScript = "target";
    ActiveEffects state;
    ctx.inventory = &inventory;
    ctx.worksheets = &tables;
    ctx.scriptEffects = true;
    ctx.effects = &state;
    ctx.nextCommandSequence = 11;
    bool executing = false;
    ctx.hasExecuteEffect = [&](unsigned id,const AreaEffects &e) {
        check(id == 7 && e.orders.empty(),"Wrong ExecuteEffect owner");
        return executing;
    };
    Scripts native;
    native.add("target",Program().call(681,0).call(607,1).record("animation").bytes());
    const auto selected = native.deathblow(ctx,7,1,true);
    check(selected.applications.size() == 1 && selected.applications[0].target == 7 &&
          selected.applications[0].effect.creator == ctx.owner.id && selected.locals[0].value == 99 &&
          selected.applications[0].effect.integers == std::vector<int>({1,1}) &&
          selected.applications[0].effect.engine->integers == std::vector<int>({0,0,0,1}) &&
          selected.orders.size() == 1 && selected.orders[0].command.type == 0x20,
          "Deathblow command applies paired target effect with placement");
    const auto unpaired = native.deathblow(ctx,7,0,false);
    check(unpaired.locals[0].value == 81 &&
          unpaired.applications[0].effect.integers == std::vector<int>({1,0}),
          "Deathblow command falls back to unpaired row one");
    reject([&] { native.deathblow(ctx,ctx.area.id,1,true); });
    auto dispatch = [&](int row,int paired,bool cancel = false) {
        Scripts scripts;
        Program handler;
        handler.call(681,0).call(607,1).record("animation")
               .self().call(326,1).record("before");
        if (cancel) handler.integer(0).call(682,1);
        scripts.add("target",handler.bytes());
        scripts.add("attack",Program().integer(0).self().scalar(0).eventArg(1)
            .integer(paired).integer(1).integer(row).integer(0).integer(7)
            .call(19,1).call(684,3).call(684,3).integer(EFFECT_DURATION_TYPE_DEATH).call(597,6)
            .eventArg(1).call(326,1).record("after")
            .integer(1).eventArg(1).call(326,2).record("marked").bytes());
        return scripts.dispatch(ctx,AttackOrder::player(5,7).pending());
    };

    auto canceled = dispatch(1,0,true);
    check(canceled.applications.at(0).effect.invalid && canceled.orders.empty() &&
          !canceled.locals.at(2).value && !canceled.nextCommandSequence,"Cancelled actor death");
    executing = true;
    auto paired = dispatch(1,1);
    check(paired.applications.at(0).effect.animation == 99 && paired.orders.empty() &&
          !paired.nextCommandSequence,"Reused ExecuteEffect or incorrect paired animation");
    check(dispatch(2,0).applications.at(0).effect.animation == 250,"Missing death row fallback");
    executing = false;
    auto out = dispatch(1,0);
    check(out.locals.size() == 4 && out.locals[0].value == 81 && !out.locals[1].value &&
          out.locals[2].value && !out.locals[3].value,"Staged death callback visibility");
    check(out.orders.size() == 1 && out.orders[0].front && out.orders[0].mode == -1 &&
          out.orders[0].actor == 7 && out.nextCommandSequence == 12,"Queued death clip");
    const auto &command = out.orders[0].command;
    check(command.type == 32 && command.sequence == 11 && command.isStatic &&
          !command.playerIssued && command.signalComplete && command.integers.empty(),
          "Persistent ExecuteEffect arguments");
    const auto &effect = out.applications.at(0).effect;
    check(effect.animationPriority == 999 && effect.engine && effect.engine->integers.at(3) == 1 &&
          !effect.engine->flag(3) && !state.topAnimation(7),"Premature death side effects");
    state.applyChanges(out.applications,{});
    auto duplicate = dispatch(1,0);
    check(duplicate.applications.at(0).effect.invalid && duplicate.orders.empty() &&
          duplicate.locals.size() == 2,"Duplicate death callback");
    state.applyChanges(duplicate.applications,{});
    state.discardFinished(33);
    check(state.byOwner.at(7).size() == 1 && !state.topAnimation(7)->elapsedMs,
          "Persistent death expired on the next tick");

    auto step = beginEffect(command);
    EffectPlayback input;
    input.health = 25;
    input.clip = [](int id) -> std::optional<EffectClip> {
        if (id == 81) return EffectClip{120,false};
        return {};
    };
    const auto start = resolveEffect(7,step,state,input);
    check(start.zeroHealth && start.play && start.play->animation == 81 && !start.death,
          "Unpaired death playback");
    start.commit(step,state);
    check(step.durationMs == 120 && step.flags.at(3) && step.objects.at(2) == 5,
          "Death partner and timer");
    step.elapsedMs = 120;
    auto end = resolveEffect(7,step,state,input);
    check(end.death && end.death->type == EVENT_TYPE_DEATH && end.death->creator == 5,
          "Death event attribution");
    end.commit(step,state);
    check(!resolveEffect(7,step,state,input).death,"Repeated death event");
}

void effectStages()
{
    ActiveEffects active;
    ActorCommand command;
    command.type = 32;
    command.integers = {89,71,15};
    command.objects = {~0u,9};
    auto step = beginEffect(command);
    check(step.type == 51 && step.integers[0] == 0 && command.integers[0] == 89,
          "ExecuteEffectStart rewrites the copied type");
    EffectPlayback input;
    input.clip = [](int n) -> std::optional<EffectClip> {
        if (n == 71) return EffectClip{125,false};
        if (n == 72) return EffectClip{250,false,50};
        if (n == 0x107) return EffectClip{170,false};
        if (n == 1 || n == 3) return EffectClip{500,true};
        return {};
    };
    auto &effect = active.byOwner[7].emplace_back();
    effect.id = 51;
    effect.type = 1045;
    effect.creator = 7;
    effect.animation = 72;
    effect.animationPriority = 14;
    auto engine = std::make_shared<EffectEngineData>();
    engine->integers = {1};
    effect.engine = engine;
    step.elapsedMs = 40;
    auto once = resolveEffect(7,step,active,input);
    check(once.status == EffectStage::running && once.play && once.play->animation == 71 &&
          once.play->creator == 9 && !step.durationMs,"Instant fallback priority");
    once.commit(step,active);
    step.elapsedMs = 164;
    auto wait = resolveEffect(7,step,active,input);
    check(step.durationMs == 165 && !wait.play && wait.status == EffectStage::running,
          "One-shot fallback elapsed clock");
    step.elapsedMs = 165;
    check(resolveEffect(7,step,active,input).status == EffectStage::complete,"One-shot completion");

    effect.animationPriority = 15;
    auto restart = resolveEffect(7,step,active,input);
    check(restart.play && restart.play->animation == 72 && restart.manual == true,"Effect priority tie");
    restart.commit(step,active);
    auto hold = resolveEffect(7,step,active,input);
    check(step.durationMs == 465 && step.integers[0] == 1045 && !step.integers[2] &&
          !hold.play && hold.status == EffectStage::running,"Resuming a saved hold");
    effect.invalid = true;
    auto finish = resolveEffect(7,step,active,input);
    check(finish.status == EffectStage::complete && finish.manual == false &&
          finish.play && finish.play->animation == 1,"Release effect placement");
    reject([&] { hold.commit(step,active); });
    effect.invalid = false;
    effect.type = 7;
    effect.durationType = EFFECT_DURATION_TYPE_DEATH;
    step.integers[0] = 7;
    input.health = 18;
    input.visible = false;
    step.elapsedMs = 464;
    auto falling = resolveEffect(7,step,active,input);
    check(falling.zeroHealth && !falling.death && falling.play && falling.play->animation == 3,
          "Death animation loop and timing");
    step.elapsedMs = 465;
    auto dead = resolveEffect(7,step,active,input);
    check(dead.death && dead.death->type == EVENT_TYPE_DEATH && dead.death->creator == 7 &&
          !effect.engine->flag(3) && !step.flags[1],"Death callback preflight");
    dead.commit(step,active);
    check(effect.engine->flag(3) && step.flags[1] && !resolveEffect(7,step,active,input).death,
          "Duplicate death callback");
    reject([&] { dead.commit(step,active); });
    step = beginEffect(command);
    effect.integers = {1};
    effect.objects = {~0u,8};
    input.visible = true;
    const auto newPair = resolveEffect(7,step,active,input);
    check(newPair.partner == 8 && newPair.play && newPair.play->partner == 8 &&
          !newPair.stopSync && !newPair.release && effect.partnerFor(8)==7,
          "Resolve the partner for each side of a new pair");
    newPair.commit(step,active);
    check(step.flags.at(3) && step.objects.at(2) == 8 && step.objects.at(3) == 7,
          "Save synchronization role and partner on the subaction");
    effect.type = 1045;
    effect.durationType = EFFECT_DURATION_TYPE_TEMPORARY;
    auto replacement = resolveEffect(7,step,active,input);
    check(replacement.release && replacement.release->partner == 8 &&
          replacement.release->creator == 7 && replacement.release->partnerAnimation == 0x107 &&
          replacement.stopSync && !replacement.partner,"Interrupt an initiating pair");
    step.objects[2] = step.objects[3];
    auto receiver = resolveEffect(7,step,active,input);
    check(receiver.release && receiver.release->partnerAnimation == 1,"Restore interrupted initiator to idle");

    effect.invalid = true;
    const auto stopped = resolveEffect(7,step,active,input);
    check(stopped.play && stopped.play->animation == 0x107 &&
          stopped.status == EffectStage::running,"Stopped synchronized pair recovery");
    auto saved = step;
    stopped.commit(saved,active);
    check(!saved.flags.at(3) && saved.durationMs == 170,"Clear sync at recovery start");
    worksheet::Book book;
    book[0] = {"Animation", {{worksheetHash("id"),false},{0xffc372e7,false}},
               {{72,{72u,71u}},{71,{71u,1u}}}};
    const EffectFixture transitions(".dvg",worksheet::encode(book));
    const Worksheets rules(transitions.path.string());
    input.rules = &rules;
    input.playing = 72;
    input.bothRatesStopped = false;
    auto exiting = resolveEffect(7,step,active,input);
    check(exiting.play && exiting.play->animation == 71,"Follow the current transition while alignment moves");
    exiting.commit(step,active);
    check(step.flags.at(3) && step.integers.at(4) == 2,"Remaining alignment rechecks");
    step.elapsedMs = 33;
    input.bothRatesStopped = true;
    auto redirect = resolveEffect(7,step,active,input);
    check(redirect.play && redirect.play->animation == 0x107,"Alignment stopped during recovery");
    redirect.commit(step,active);
    check(!step.flags.at(3) && step.durationMs == 203,"Restart the new clip from the current step time");
}

void meleeRing()
{
    worksheet::Book book;
    book[2] = {"Appearance",{{worksheetHash("id"),false},{0xb04db298,false},
                              {0x7acd13ee,false},{0xed58b0c9,false}},
               {{1,{1u,0x3f000000u,1u,0u}}, {2,{2u,0x3f000000u,0u,0u}},
                {3,{3u,0x3f000000u,1u,0x3f800000u}}}};
    EffectFixture file(".dvg",worksheet::encode(book));
    Worksheets tables(file.path.string());
    CombatState combat;
    auto ctx = fixture(combat);
    ctx.worksheets = &tables;
    Inventory inventory;
    ctx.inventory = &inventory;
    std::map<unsigned,ScriptObject> actors;
    for (auto id : {7u,8u,9u,10u}) {
        actors[id].id = id;
        actors[id].type = inventory.holders[id].type = OBJECT_TYPE_CREATURE;
    }
    ctx.lookupObject = [&](unsigned id){ return actors.count(id) ? &actors.at(id) : nullptr; };
    unsigned appearance = 1;
    ctx.appearance = [&](unsigned id){ return id == 5 ? appearance : 1u; };
    std::map<unsigned,ScriptVector> positions{
        {5,{}}, {7,{0,2,0}}, {8,{0,1,10}}, {9,{2,0,0}}, {10,{0,2.5f,0}}};
    ctx.location = [&](unsigned id) { return ScriptLocation{4,positions.at(id),{0,1,0}}; };
    PerceptionState seen;
    seen.perceived[5] = {7,8,9,10};
    ctx.perception = &seen;
    Hostility groups;
    groups.set(5,7,1);
    groups.set(5,9,1);
    ctx.hostility = &groups;
    ctx.groupMember = [](unsigned id){ return GroupMember{id}; };
    auto query = [&](float start, float end) {
        return meleeBodiesInArc(ctx,{},5,seen.perceived[5],start,end,0);
    };
    check(query(0,360)==std::vector<unsigned>({8,9}) &&
          query(60,30)==std::vector<unsigned>({9,8}),"Melee body occlusion and wrapped arc order");
    check(query(5,5).empty() && query(18,27).empty() && query(9,18)==std::vector<unsigned>{8},
          "Melee sector coverage and duplicate removal");
    const auto arc = Program()
        .integer(0).scalar(135).scalar(-45).self().call(205,4).call(708,1).record("all")
        .integer(0).integer(1).scalar(135).scalar(-45).self().call(205,5).call(708,1).record("enemy")
        .integer(1).integer(0).scalar(135).scalar(-45).self().call(205,5).call(708,1).record("absent")
        .self().call(446,1)
        .integer(0).scalar(135).scalar(-45).self().call(205,4).call(708,1).record("clear")
        .run(ctx);
    check(arc.locals.at(0).value == 2 && arc.locals.at(1).value == 1 &&
          !arc.locals.at(2).value && !arc.locals.at(3).value,"Melee hostility filter follows occupancy");
    seen.perceived[5] = {10};
    check(query(0,360).empty(),"Outside the combined radii");
    appearance = 3;
    check(query(0,360)==std::vector<unsigned>{10},"Forward ring offset from the appearance");
    appearance = 2;
    seen.perceived[5] = {7,9};
    check(query(0,360).empty(),"An idle ring has no claimants");
    combat.begin(AttackOrder::player(9,5));
    check(query(0,360)==std::vector<unsigned>({7,9}),"A melee order activates the ring");
    AreaEffects turn;
    turn.facings.push_back({5,{1,0,0}});
    check(meleeBodiesInArc(ctx,turn,5,seen.perceived[5],-10,10,0)==std::vector<unsigned>{9},
          "Melee arc follows staged actor facing");
}

void perception()
{
    CombatState combat;
    auto ctx = fixture(combat);
    Inventory inventory;
    inventory.holders[5].combatantType = CREATURE_TYPE_COMBATANT;
    inventory.holders[7].combatantType = CREATURE_TYPE_COMBATANT;
    ctx.inventory = &inventory;
    PerceptionState seen;
    ctx.perception = &seen;
    ScriptObject target;
    target.id = 7;
    target.type = OBJECT_TYPE_CREATURE;
    target.active = true;
    ctx.lookupObject = [&](unsigned id){ return id == 7 ? &target : nullptr; };
    Actor saved;
    saved.stealth = 0;
    ctx.savedActor = [&](unsigned id){ return id == 7 ? &saved : nullptr; };
    float distance = 60;
    ctx.location = [&](unsigned id) {
        return ScriptLocation{4,{id == 7 ? distance : 0,0,id == 7 ? 70.f : 0.f},{1,0,0}};
    };
    bool visible = true;
    ctx.roomsVisible = [&](unsigned,unsigned){ return visible; };
    ctx.property = [](unsigned,int,int){ return 20.f; };
    Hostility groups;
    groups.set(5,7,1);
    ctx.hostility = &groups;
    ctx.groupMember = [](unsigned id){ return GroupMember{id}; };
    auto test = [&]() {
        return Program().eventArg(1).self().call(166,2).record("result")
                        .run(ctx,AttackOrder::player(5,7).pending());
    };
    check(!test().locals[0].value,"Sixty metre exclusion");
    visible = false;
    distance = 59;
    check(!test().locals[0].value,"Occluded target");
    visible = true;
    saved.stealth = 1;
    auto hidden = test();
    seen.apply(hidden.perception);
    check(hidden.locals[0].value && !seen.contains(5,7) && seen.seenByParty.count(7),
          "Stealthed hostile perception");
    saved.stealth = 0;
    const auto result = test();
    seen.apply(result.perception);
    check(result.queued.size() == 1 && result.queued[0].event.type == EVENT_TYPE_PERCEPTION_APPEAR &&
          result.queued[0].event.integers == std::vector<int>{1,0,0,0} &&
          seen.contains(5,7) && !test().locals[0].value,"Ordered perception event");
    ctx.nearest = [&](const NearestQuery &query) {
        check(query.relation && query.seen && query.perceived && query.living && query.source == 5 &&
              query.count == 10 && query.types == OBJECT_TYPE_CREATURE,"Nearest object arguments");
        std::vector<unsigned> result;
        if (query.relation(7) && query.seen(7)) result.push_back(7);
        return result;
    };
    const auto nearby = Program()
        .eventArg(1).self().call(170,2).record("seen")
        .integer(1).integer(1).integer(10).integer(OBJECT_TYPE_CREATURE).integer(7).self()
            .call(436,6).call(708,1).record("group")
        .integer(1).integer(1).integer(10).integer(OBJECT_TYPE_CREATURE).integer(5).self()
            .call(436,6).call(708,1).record("other")
        .integer(1).integer(1).integer(10).integer(OBJECT_TYPE_CREATURE).integer(1).self()
            .call(127,6).call(708,1).record("hostile")
        .run(ctx,AttackOrder::player(5,7).pending());
    check(nearby.locals[0].value && nearby.locals[1].value && !nearby.locals[2].value &&
          nearby.locals[3].value,"Perceived group and hostility filters");
    seen.perceived[7].insert(5);
    const auto listed = Program()
        .integer(0).self().call(169,2).call(708,1).record("all")
        .integer(1).self().call(169,2).call(708,1).record("enemies")
        .integer(2).self().call(169,2).call(708,1).record("unused")
        .self().call(446,1)
        .integer(0).self().call(169,2).call(708,1).record("none")
        .eventArg(1).self().call(166,2).record("refresh")
        .integer(1).self().call(169,2).call(708,1).record("again")
        .run(ctx,AttackOrder::player(5,7).pending());
    check(listed.locals[0].value==1 && listed.locals[1].value==1 && !listed.locals[2].value &&
          !listed.locals[3].value && listed.locals[4].value && listed.locals[5].value==1,
          "Perceived creature lists must reflect the current script's changes");
    const auto cleared = Program()
        .self().call(446,1)
        .eventArg(1).self().call(170,2).record("old")
        .self().call(164,1).record("hostile")
        .eventArg(1).self().call(166,2).record("rediscover")
        .self().call(164,1).record("visible")
        .self().call(446,1)
        .eventArg(1).self().call(170,2).record("cleared")
        .run(ctx,AttackOrder::player(5,7).pending());
    check(!cleared.locals[0].value && !cleared.locals[1].value && cleared.locals[2].value &&
          cleared.locals[3].value && !cleared.locals[4].value && cleared.queued.size() == 1 &&
          seen.contains(5,7),"Staged perception clear and rediscovery");
    seen.apply(cleared.perception);
    check(!seen.contains(5,7) && seen.contains(7,5) && seen.seenByParty.count(7),
          "Perception clear scope");
}

void pointOrders()
{
    CombatState state;
    auto ctx = fixture(state);
    ctx.location = [](unsigned actor) -> std::optional<ScriptLocation> {
        if (actor == 7) return ScriptLocation{4,{5,6,7},{0,1,0}};
        if (actor == 5) return ScriptLocation{4,{1,2,3},{1,0,0}};
        return {};
    };
    const auto event = AttackOrder::player(5,7).pending();
    constexpr auto locations = Scripting::ScriptType::EngineStructureArray +
        Scripting::ScriptType::Location - Scripting::ScriptType::EngineStructure;
    auto out = Program().integer(1).integer(0).integer(1).integer(9).integer(1)
        .op(Scripting::VMOpcode::ReserveSpace,locations)
        .self().call(457,1).writeIndex(0)
        .eventArg(1).call(457,1).writeIndex(1)
        .call(644,4).self().call(533,4).record("path").run(ctx,event);
    const auto &command = out.orders.at(0).command;
    check(command.type == COMMAND_TYPE_MOVE_TO_POINTS && command.isStatic &&
          command.integers == std::vector<int>{0,0,0,0,2,1,1} &&
          command.flags.at(1) == 1 && command.flags.at(15) == 1 &&
          command.vectors.size() == 7 && command.vectors[5] == ScriptVector{1,2,3} &&
          command.vectors[6] == ScriptVector{5,6,7},"Indexed route points and clamped start");
    auto empty = Program().integer(0).integer(0).integer(0).integer(0).integer(0)
        .op(Scripting::VMOpcode::ReserveSpace,locations).call(644,4)
        .self().call(533,4).record("empty").run(ctx);
    check(empty.orders.at(0).command.integers.at(5) == -1,"Empty route preserves invalid start");
    reject([&] { Program().integer(0).integer(0).integer(0)
        .op(Scripting::VMOpcode::ReserveSpace,Scripting::ScriptType::ObjectArray)
        .call(644,4).run(ctx); });
}

void orders()
{
    CombatState state;
    auto ctx = fixture(state);
    ctx.nextCommandSequence = 0xffff;
    auto event = AttackOrder::player(5,7).pending();
    auto out = Program()
        .integer(0).integer(1).integer(2).eventArg(1).call(566,2).self().call(533,4).record("attack")
        .integer(0).integer(0).integer(0).integer(1).self().call(457,1).call(559,3)
        .self().call(533,4).record("move")
        .integer(2).integer(1).integer(0).scalar(1).integer(1).scalar(2).integer(0).eventArg(1)
        .call(560,5).self().call(533,5).record("follow")
        .integer(1).integer(1).scalar(.75f).call(578,1).self().call(533,4).record("wait")
        .integer(1).integer(0).integer(0).integer(1).integer(2).integer(3).call(569,4)
        .self().call(533,4).record("animation").run(ctx,event);
    check(out.orders.size() == 5 && out.locals.size() == 5, "Missing orders");
    for (const auto &local : out.locals) check(local.value == 1,"AddCommand result");
    const auto &first = out.orders[0];
    check(first.actor == 5 && first.command.sequence == 0xffff && first.front &&
          !first.command.isStatic && first.mode == -1 && first.attack().target == 7 &&
          first.attack().forcedResult == 2 && !first.attack().playerIssued, "Attack command");
    const auto &move = out.orders[1].command;
    check(move.sequence == 1 && move.type == COMMAND_TYPE_MOVE_TO_LOCATION &&
          move.vectors.at(0) == ScriptVector{1,2,3} && move.vectors.at(1) == ScriptVector{1,0,0} &&
          move.flags.at(1) && !move.flags.at(10), "Move-to-location arguments");
    const auto &follow = out.orders[2];
    check(follow.mode == 2 && follow.command.isStatic && follow.command.type == COMMAND_TYPE_MOVE_TO_OBJECT &&
          follow.command.floats == std::vector<float>{2,2} && follow.command.objects.at(0) == 7 &&
          follow.command.flags.at(5) && !follow.command.flags.at(1), "Move-to-object arguments");
    check(out.orders[3].command.integers.at(0) == 750 && out.orders[4].command.integers.at(7) == 2 &&
          out.orders[4].command.flags.at(4) == 1, "Wait and animation arguments");
    reject([&] { Program().scalar(1e25f).call(578,1).run(ctx); });
    auto jump = Program().integer(0).integer(1).self().call(457,1).call(581,1)
        .self().call(533,4).record("jump").run(ctx,event);
    const auto &teleport = jump.orders.at(0).command;
    check(teleport.type == COMMAND_TYPE_JUMP_TO_LOCATION && teleport.objects.at(0) == ctx.area.id &&
          teleport.vectors.size() == 2 && teleport.vectors[0] == ScriptVector{1,2,3} &&
          teleport.vectors[1] == ScriptVector{1,0,0} && teleport.flags.at(0) == 1 &&
          jump.positions.empty(), "Queued jump destination");
    auto turn = Program().integer(0).integer(1).scalar(0).call(327,1)
        .self().call(533,4).record("turn").run(ctx,event);
    check(turn.orders.at(0).command.type == 0x29 &&
          turn.orders.front().command.vectors.at(0) == ScriptVector{0,-1,0}, "Turn command orientation");
    ctx.pendingCommandCount = [](unsigned id) { return id == 5 ? 3u : 0u; };
    auto ordered = Program()
        .self().call(724,1).record("pending")
        .integer(0).self().call(538,2).record("soft")
        .integer(0).integer(0).scalar(.25f).call(578,1).self().call(533,4).record("wait")
        .integer(1).self().call(538,2).record("hard")
        .run(ctx);
    check(ordered.locals.front().value == 3 && ordered.clearCommands.size() == 2 &&
          ordered.commandEdits == std::vector<std::pair<bool,unsigned>>{{false,0},{true,0},{false,1}},
          "Interleaved script commands");
    reject([&] { Program().integer(0).self().call(538,2).record("clear")
        .self().call(724,1).record("after").run(ctx); });
    ctx.previewPendingCount = [](unsigned actor, const AreaEffects &pending) {
        check(actor == 5 && pending.commandEdits.size() == 2 && !pending.commandEdits[0].first &&
              pending.commandEdits[1].first,"Pending count requires ordered edits");
        return 1u;
    };
    auto after = Program().integer(0).self().call(538,2).record("clear")
        .integer(0).integer(0).scalar(.25f).call(578,1).self().call(533,4).record("wait")
        .self().call(724,1).record("after").run(ctx);
    check(after.locals.back().value == 1,"Preview pending count");
    reject([&] { Program().integer(1).self().call(536,2).call(541,1).record("missing").run(ctx); });
    ctx.pendingCommand = [](unsigned actor,unsigned index,const AreaEffects &pending) -> std::optional<ActorCommand> {
        check(actor==5 && pending.commandEdits.size()==2,"Staged pending command lookup");
        if (index) return {};
        return pending.orders.at(0).command;
    };
    auto byIndex = Program()
        .integer(0).self().call(538,2).record("clear")
        .integer(0).integer(0).scalar(.25f).call(578,1).self().call(533,4).record("wait")
        .integer(0).self().call(536,2).call(541,1).record("first")
        .integer(0).integer(65536).self().call(536,2).call(544,2).record("wrapped")
        .integer(-1).self().call(536,2).call(541,1).record("outside")
        .integer(0).self(false).call(536,2).call(541,1).record("invalid").run(ctx);
    check(byIndex.locals.at(2).value==COMMAND_TYPE_WAIT && byIndex.locals.at(3).value==250 &&
          !byIndex.locals.at(4).value && !byIndex.locals.at(5).value,"Pending command reads");
    const auto modified = Program()
        .integer(0).integer(0).integer(1).self().integer(3).scalar(.75f).eventArg(1)
            .call(566,1).call(547,3).call(551,3).self().call(533,4).record("modified")
        .run(ctx,event);
    const auto &command = modified.orders.at(0).command;
    check(command.objects == std::vector<unsigned>{7,5} &&
          command.floats == std::vector<float>{0,0,0,.75f} &&
          modified.nextCommandSequence == 0,"Command setters preserve sequence");
}

void actorInputs()
{
    CombatState state;
    auto ctx = fixture(state);
    auto event = AttackOrder::player(5,7).pending();
    Inventory inventory;
    ctx.inventory = &inventory;
    reject([&] { Program().self().call(763,1).record("combatant").run(ctx); });
    inventory.holders[5].combatantType = CREATURE_TYPE_NON_COMBATANT;
    ctx.location = [](unsigned id) -> std::optional<ScriptLocation> {
        if (id != 5 && id != 7) return std::nullopt;
        return ScriptLocation{4,{1,2,3},{1,0,0}};
    };
    const auto out = Program()
        .self().call(763,1).record("combatant")
        .self().call(223,1).eventArg(1).call(223,1)
        .op(Scripting::VMOpcode::Equal,Scripting::VMAuxCode::ObjectObject).record("local")
        .self(false).call(223,1).self(false)
        .op(Scripting::VMOpcode::Equal,Scripting::VMAuxCode::ObjectObject).record("absent")
        .scalar(.25f).integer(7).self().call(479,3)
        .integer(9).self().call(479,2)
        .integer(7).self(false).call(479,2)
        .scalar(3.5f).text("Rate").self().call(67,3)
        .scalar(4.5f).text("rate").self().call(67,3)
        .scalar(-42.f).text("rate").self(false).call(67,3)
        .text("RATE").self().call(66,2).call(49,1).record("rate")
        .run(ctx,event);
    check(out.locals.at(0).value == CREATURE_TYPE_NON_COMBATANT && out.locals.at(1).value == 1 &&
          out.locals.at(2).value == 1 && out.locals.at(3).value == 4, "Actor parameter reads");
    check(out.soundSets.size() == 2 && out.soundSets[0].actor == 5 && out.soundSets[0].soundSet == 7 &&
          out.soundSets[0].volume == .25f && out.soundSets[1].volume == 0, "Sound set requests");
    Locals applied;
    out.applyLocals(5,applied);
    check(ctx.owner.locals.reals.empty() && out.reals.size() == 2 && applied.reals.at("rate") == 4.5f,
          "Float local effects");
}

void activation()
{
    CombatState state;
    auto ctx = fixture(state);
    ctx.party.clear();
    ctx.owner.type = OBJECT_TYPE_PLACEABLE;
    ctx.owner.active = true;
    ActiveEffects active;
    ctx.effects = &active;
    const auto hide = Program().integer(9).integer(6).integer(0).self().call(140,4).run(ctx);
    check(hide.activeChanges.empty() && hide.interactive == false && hide.activationAnimations.size() == 1 &&
          hide.activationAnimations[0].animation == 6 && hide.activationAnimations[0].visual == 9 &&
          !hide.activationAnimations[0].enabling, "Deferred animated deactivation");
    ctx.owner.active = false;
    const auto show = Program().integer(6).integer(1).self().call(140,3)
        .integer(6).integer(1).self().call(140,3).run(ctx);
    check(show.activeChanges.size() == 1 && show.activeChanges.front().second &&
          show.activationAnimations.size() == 1 && show.activationAnimations[0].enabling &&
          show.activationAnimations[0].waitMs(953) == 763, "Enable before blending");
    auto &list = active.byOwner[5];
    for (unsigned i = 0; i < 6; ++i) {
        auto &effect = list.emplace_back();
        effect.id = 30+i;
        effect.type = 7;
        effect.flags = 1 << i;
        effect.creator = 5;
        effect.durationType = int(i+1);
    }
    list[0].invalid = true;
    list[1].ability = 12;
    list[1].animationPriority = 10;
    auto immediate = Program().integer(6).integer(1).self().call(140,3).run(ctx);
    check(immediate.activationAnimations.empty() && immediate.activeChanges.size() == 1,
          "Skip animation under higher priority effect");
    auto removed = Program()
        .self().integer(12).integer(7).self().call(593,4)
        .self(false).integer(-1).integer(0).self().call(593,4)
        .integer(12).integer(7).self().call(177,3).record("remaining")
        .self().call(192,1).record("flags")
        .integer(6).integer(1).self().call(140,3).run(ctx);
    check(removed.removals.size() == 2 && removed.removals.front().index == 1 &&
          removed.removals.back().index == 2 && !list[1].invalid && removed.activationAnimations.size() == 1 &&
          removed.locals.at(0).value == 0 && removed.locals.at(1).value == 56,
          "Pending removals visible to queries");
    reject([&] { active.applyRemovals({{5,1,31},{5,1,31}}); });
    reject([&] { active.applyRemovals({{5,1,31},{5,2,33}}); });
    reject([&] { active.applyRemovals({{5,3,33}}); });
    check(!list[1].invalid && !list[2].invalid, "Atomic removal validation");
    active.applyRemovals(removed.removals);
    check(list[1].invalid && list[2].invalid && !list[3].invalid, "Commit removal effects");
    reject([&] { active.applyRemovals(removed.removals); });
}

void combat()
{
    CombatState state;
    auto ctx = fixture(state);
    const auto order = AttackOrder::player(5,7);
    auto &actor = state.begin(order);
    reject([&] { state.begin(order); });
    check(!actor.impact(0) && !actor.swing(WEAPONSTYLE_DUAL), "Premature strike");
    auto staged = Program()
        .self().call(539,1).call(541,1).record("command")
        .self().call(539,1).call(628,1).record("player")
        .integer(2).self().call(539,1).call(544,2).record("forced")
        .self().call(522,1).eventArg(1).op(Scripting::VMOpcode::Equal,Scripting::VMAuxCode::ObjectObject)
        .record("target")
        .integer(1).self().call(716,2)
        .scalar(.5f).self().call(353,2)
        .scalar(1.25f).self().call(394,2)
        .integer(4).call(19,1).integer(COMBAT_RESULT_MISS)
        .integer(1).call(19,1).integer(COMBAT_RESULT_CRITICALHIT).self().call(691,5)
        .run(ctx,order.pending());
    check(staged.locals.at(0).value == 1 && staged.locals.at(1).value == 1 &&
          staged.locals.at(2).value == 0 && staged.locals.at(3).value == 1, "Current command");
    check(actor.impacts.empty() && actor.attackDurationMs == 0,"Uncommitted result");
    state.apply(staged.combat);
    check(actor.impacts.size() == 1 && actor.attackDurationMs == 500 && actor.aimLoopMs == 1250 &&
          actor.commandResult == 1, "Attack commit");
    const auto swing = actor.swing(WEAPONSTYLE_DUAL);
    check(swing && swing->animationResult == 1 && swing->wieldMask == 3, "Dual wield swing");
    auto hit = actor.impact(0), miss = actor.impact(1);
    check(hit && miss && hit->source == 5 && hit->recipient == 5 && hit->event.type == 29 &&
          hit->event.target == 7 && hit->event.objects == std::vector<unsigned>{5,7} &&
          hit->event.integers == std::vector<int>{2,2} && miss->event.integers == std::vector<int>{3,-1},
          "Self-directed impact delivery");
    state.finish(5);
    check(!actor.current && actor.previous && actor.target == 7 && !actor.impact(0) &&
          actor.impacts.size() == 1 && actor.aimLoopMs == 0, "Late projectile state");
    reject([&] { state.apply(staged.combat); });
    const auto retrieved = Program()
        .integer(2).self().call(695,2).call(604,1).record("type")
        .integer(2).self().call(695,2).call(595,1).record("again")
        .self().call(20,1).call(541,1).record("prior")
        .self().call(539,1).call(541,1).record("current")
        .run(ctx,hit->event);
    check(retrieved.locals.at(0).value == 1 && retrieved.locals.at(1).value == 0 &&
          retrieved.locals.at(2).value == 1 && retrieved.locals.at(3).value == 0 &&
          actor.impacts.size() == 1, "One-shot impact retrieval");
    state.apply(retrieved.combat);
    check(actor.impacts.empty(),"Impact consumption");
    state.begin(order);
    for (unsigned id=10; id<16; ++id) {
        ScriptEffect effect;
        effect.id = id;
        effect.type = 17;
        actor.setHand(0,1,&effect);
    }
    check(actor.impacts.size() == 5 && !actor.takeImpact(10) && actor.takeImpact(11)->id == 11,
          "Impact history limit");
    ctx.combat = nullptr;
    reject([&] { Program().integer(1).self().call(716,2).run(ctx); });
}
} // namespace

int main() try
{
    scriptedProjectiles();
    events();
    tacticsAndAppearance();
    cooldowns();
    posture();
    weaponActions();
    threat();
    effectInputs();
    castAndModalAbilities();
    areaEffect();
    linkedImpact();
    alphaEffects();
    areaVolumes();
    movementEffects();
    conjuration();
    paralyze();
    temporaryEffects();
    applyDeath();
    effectStages();
    meleeRing();
    perception();
    pointOrders();
    orders();
    actorInputs();
    activation();
    combat();
    return 0;
} catch (const std::exception &e) {
    std::fprintf(stderr,"%s\n",e.what());
    return 1;
}
