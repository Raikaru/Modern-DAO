#include "perception.h"
#include "test_program.h"
#include "Game/ScriptConstants.h"

#include <cstdio>

namespace {
using namespace dao::vita::campaign;
using namespace ScriptConst;

void check(bool ok, const char *message)
{
    if (!ok) throw std::runtime_error(message);
}

struct Scene {
    AreaContext context;
    Interactions rules;
    PerceptionState state;
    Hostility groups;
    Inventory actors;
    Progression progression;
    std::map<unsigned,ScriptObject> objects;
    std::map<unsigned,ScriptVector> positions;
    float hp{1};
    bool clear{true}, visible{true};
    unsigned rays{};
    SightTest sight;

    Scene()
    {
        auto &metadata = rules.perception.emplace();
        metadata.classes = {{"one",5},{"two",3}};
        metadata.ranges[5] = 5;
        metadata.ranges[3] = 2;
        metadata.stealthIntervalMs = 300;
        context.party.push_back({1,"one"});
        context.controlled = 1;
        context.area.id = 11;
        context.templateInventory = &actors;
        context.perception = &state;
        context.hostility = &groups;
        context.progression = &progression;
        groups.set(1,2,1);
        for (unsigned id : {1u,2u}) {
            auto &actor = actors.templateActors[id];
            actor.id = id;
            actor.resource = id == 1 ? "one" : "two";
            actor.stealth = 0;
            actors.holders[id].combatantType = CREATURE_TYPE_COMBATANT;
            objects[id].active = true;
        }
        positions = {{1,{}},{2,{3,0,4}}};
        context.lookupObject = [this](unsigned id) { return &objects.at(id); };
        context.groupMember = [](unsigned id) { return GroupMember{id}; };
        context.property = [this](unsigned id,int property,int mode) {
            check(property == PROPERTY_DEPLETABLE_HEALTH && mode == PROPERTY_VALUE_CURRENT,"health");
            return id == 1 ? 1.f : hp;
        };
        context.location = [this](unsigned id) { return ScriptLocation{11,positions.at(id)}; };
        context.roomsVisible = [this](unsigned,unsigned) { return visible; };
        sight = [this](unsigned observer,unsigned target,ScriptVector a,ScriptVector b) {
            ++rays;
            check(a.z == positions.at(observer).z + 1.8f && b.z == positions.at(target).z + 1.8f,
                  "sight height");
            return clear;
        };
    }
    std::vector<Signal> tick(unsigned elapsed = 0)
    {
        auto update = updatePerception(rules,context,{1,2,1},sight,elapsed);
        update.apply(state);
        return update.queued;
    }
};

void distance()
{
    Scene scene;
    scene.positions[2].z = 4.001f;
    check(scene.tick().empty() && !scene.rays,"sphere height");
    scene.positions[2].z = 4;
    scene.visible = false;
    check(scene.tick().empty() && !scene.rays,"masked room");
    scene.visible = true;
    scene.clear = false;
    check(scene.tick().empty() && scene.rays == 1 && !scene.state.contains(1,2),"occluded");
    scene.clear = true;
    auto first = updatePerception(scene.rules,scene.context,{1,2,1},scene.sight);
    check(!scene.state.contains(1,2) && first.queued.size() == 1,"staged discovery");
    const auto &signal = first.queued.front();
    check(signal.source == 1 && signal.recipient == 1 && signal.event.creator == ~0u &&
          signal.event.type == EVENT_TYPE_PERCEPTION_APPEAR && signal.event.target == 2 &&
          signal.event.objects == std::vector<unsigned>{2} &&
          signal.event.integers == std::vector<int>{1,0,0,0},"appear payload");
    first.apply(scene.state);
    check(scene.state.contains(1,2) && scene.state.seenByParty.count(2),"party sight");
    scene.positions[2] = {59.99f,0,90};
    scene.clear = false;
    check(scene.tick().empty() && scene.rays == 2 && scene.state.contains(1,2),"retained");
    scene.positions[2].x = 60;
    auto lost = scene.tick();
    check(lost.size() == 1 && lost[0].event.type == EVENT_TYPE_PERCEPTION_DISAPPEAR &&
          lost[0].event.flags == std::vector<int>{1} && lost[0].event.integers.empty() &&
          !scene.state.contains(1,2) && !scene.state.seenByParty.count(2),"loss boundary");
    scene.rules.perception->ranges[5] = 70;
    scene.clear = true;
    scene.positions[2].z = 0;
    check(scene.tick().size() == 1 && scene.tick().size() == 2 && scene.state.contains(1,2),
          "long range reacquisition");
}

void filtering()
{
    Scene scene;
    check(creatureSpawn(scene.context,2)->event.type == EVENT_TYPE_SPAWN,"spawn signal");
    scene.actors.holders[2].disabledEvents = {EVENT_TYPE_SPAWN};
    check(!creatureSpawn(scene.context,2),"disabled spawn");
    scene.actors.holders[2].combatantType = CREATURE_TYPE_NON_COMBATANT;
    scene.groups.set(1,2,0);
    check(scene.tick().empty() && !scene.rays && scene.state.contains(1,2),"civilian suppression");
    scene.objects[2].active = false;
    check(scene.tick().empty() && !scene.state.contains(1,2),"deactivated");
    scene.objects[2].active = true;
    scene.actors.holders[2].combatantType = CREATURE_TYPE_COMBATANT;
    scene.actors.holders[1].disabledEvents = {EVENT_TYPE_PERCEPTION_APPEAR,EVENT_TYPE_PERCEPTION_DISAPPEAR};
    check(scene.tick().empty() && scene.state.contains(1,2),"disabled appearance");
    scene.hp = .5f;
    check(scene.tick().empty() && !scene.state.contains(1,2),"dead target");
    scene.hp = 1;
    scene.actors.holders[1].disabledEvents.clear();
    scene.context.controlled = 2;
    check(scene.tick().size() == 1,"rediscovered");
    scene.visible = false;
    check(scene.tick().size() == 1 && scene.state.seenByParty.count(2),"noncontrolled loss");
}

void stealthAndHostility()
{
    Scene scene;
    scene.actors.templateActors[2].stealth = 1;
    auto first = scene.tick();
    check(first.size() == 1 && first[0].event.integers[1] == 1 &&
          !scene.state.contains(1,2) && scene.state.seenByParty.empty(),"concealed");
    check(scene.tick(299).empty() && scene.tick(1).size() == 1,"stealth delay");
    scene.actors.templateActors[2].stealth = 0;
    check(scene.tick().size() == 1 && scene.state.stealthCountdown.empty(),"revealed");
    AreaEffects changes;
    changes.groupChanges.push_back({1,2,false});
    scene.groups.apply(changes.groupChanges);
    notifyPerception(scene.state,scene.context,changes);
    auto refresh = scene.tick();
    check(refresh.size() == 1 && refresh[0].event.integers == std::vector<int>{0,0,1,0} &&
          scene.tick().empty(),"changed hostility");
    scene.groups.set(1,3,1);
    changes.groupChanges.clear();
    changes.memberships.push_back({2,{2},{3}});
    scene.progression.apply(changes);
    notifyPerception(scene.state,scene.context,changes);
    check(!scene.state.pendingHostility.empty(),"group change");
    scene.state.apply({PerceptionChange::clear(1)});
    check(scene.state.pendingHostility.empty(),"scripted clear removes pending hostility");
    const auto rediscovered = scene.tick();
    check(rediscovered.size() == 1 && rediscovered.front().event.integers[2] == 0,
          "rediscovery after clear");
}

void roaming()
{
    Scene scene;
    auto &ctx = scene.context;
    ctx.owner.id = 2;
    ctx.owner.type = OBJECT_TYPE_CREATURE;
    ctx.handler = "roam";
    auto edit = test::Program{}.scalar(90).scalar(1).scalar(2).scalar(3).self().call(454,3)
        .self().call(824,2).scalar(5).self().call(825,2).self().call(826,1)
        .self().call(824,2).run(ctx);
    auto &actor = scene.actors.holders.at(2);
    check(!actor.roam.radius && edit.actorUpdates.at(2).roam.has_value(),"Staged roam state");
    actor.roam = *edit.actorUpdates.at(2).roam;
    check(actor.roam.center == ScriptVector{1,2,3} && actor.roam.radius == 5,"Roam center and radius");
    const ScriptVector outside{1,2,9}, edge{1,2,8};
    check(!checkRoamDistance(2,actor,outside,2000) && !checkRoamDistance(2,actor,outside,1),
          "Roam timer threshold is strict");
    const auto event = checkRoamDistance(2,actor,outside,2001);
    check(event && event->recipient == 2 && event->event.type == EVENT_TYPE_ROAM_DIST_EXCEEDED &&
          !checkRoamDistance(2,actor,outside,2001),"One roaming event per excursion");
    actor.statue = true;
    check(!checkRoamDistance(2,actor,edge,1) && actor.roam.returning,"Frozen roam state");
    actor.statue = false;
    check(!checkRoamDistance(2,actor,edge,2001) && !actor.roam.returning &&
          checkRoamDistance(2,actor,outside,0),"Returning within range re-arms roaming");
}

void transactional()
{
    Scene scene;
    scene.positions[2] = {1,0,0};
    bool failed = false;
    try {
        updatePerception(scene.rules,scene.context,{1,2},
            [](unsigned source,unsigned,ScriptVector,ScriptVector) {
                if (source == 2) throw UnsupportedScript("unknown room");
                return true;
            });
    } catch (const UnsupportedScript &) { failed = true; }
    check(failed && scene.state.perceived.empty() && scene.state.seenByParty.empty(),
          "failed scan changed perception");
    const auto batch = scene.tick();
    check(batch.size() == 2 && batch[0].recipient == 1 && batch[1].recipient == 2,
          "stable update order");
}
} // namespace

int main() try {
    distance();
    filtering();
    stealthAndHostility();
    transactional();
    roaming();
    return 0;
} catch (const std::exception &e) {
    std::fprintf(stderr,"perception: %s\n",e.what());
    return 1;
}
