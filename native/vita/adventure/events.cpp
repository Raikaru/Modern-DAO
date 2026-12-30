#include "session.h"
#include "area/actor_bindings.h"
#include "campaign/search.h"
#include "Game/ScriptConstants.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>

namespace dao::vita::adventure {
void Session::createMaps()
{
    auto add=[&](const std::string &tag, int type) {
        const auto id=allocate();
        auto &object=persistent[id];
        object.id=id;
        object.active=true;
        object.tag=tag;
        object.type=type;
        return id;
    };
    if (files.saved) {
        const auto &save=*files.saved;
        campaign::NamedObjects index;
        map=save.restoreTravel(files.definition,index);
        auto restore=[&](const campaign::Object &entry, int type) {
            auto &object=persistent[entry.id];
            object.id=entry.id;
            object.active=true;
            object.tag=entry.tag;
            object.type=type;
            save.overlayLocals(entry.id,object.locals);
        };
        for (const auto &region : save.maps) {
            const auto &list=files.definition.maps;
            const auto it=std::find_if(list.begin(),list.end(),[&](const auto &m) { return m.tag==region.tag; });
            if (it==list.end()) throw std::runtime_error("MISSING SAVED REGION");
            mapDefinitions.emplace(region.id,unsigned(it-list.begin()));
            restore(region,ScriptConst::OBJECT_TYPE_MAP);
            for (const auto &pin : region.pins) restore(pin,ScriptConst::OBJECT_TYPE_MAPPATCH);
        }
        if (save.inventory)
            for (const auto &entry : save.inventory->items)
                restore(entry.second,ScriptConst::OBJECT_TYPE_ITEM);
    } else for (const auto &source : files.definition.maps) {
        const auto id=add(source.tag,ScriptConst::OBJECT_TYPE_MAP);
        mapDefinitions.emplace(id,mapDefinitions.size());
        std::vector<unsigned> pins;
        for (const auto &p : source.pins) pins.push_back(add(p.tag,ScriptConst::OBJECT_TYPE_MAPPATCH));
        map.add(source,id,pins);
    }
    auto addMember=[this](const auto &member) {
        auto &actor=persistent[member.id];
        actor.id=member.id;
        actor.active=member.active;
        actor.tag=member.tag;
        actor.type=ScriptConst::OBJECT_TYPE_CREATURE;
        if (files.saved) files.saved->overlayLocals(member.id,actor.locals);
    };
    if (files.party.pool) {
        for (const auto &member : *files.party.pool) addMember(member);
    } else {
        for (const auto &member : files.party.party) addMember(member);
    }
}

void Session::activate()
{
    tags={};
    for (const auto &[id,object] : persistent) tags.add(object.tag,id);
    liveObjects.clear();
    instances.clear();
    zones.clear();
    residents.clear();
    companionIndex=world::unknown;
    auto &state=states.at(name());
    // A placement recruited into the party keeps its saved object ID.
    // Match once per area, before allocating any instance IDs. The tag
    // index already contains the party so this must not add a duplicate.
    if (scene().hasCompanion() && files.party.party.size()>1) {
        const auto &member=files.party.party[1];
        for (unsigned i=1; i<active.objects.size(); ++i) {
            const auto it=state.ids.find(active.objects[i].record);
            if (it!=state.ids.end() && it->second==member.id) { companionIndex=i; break; }
        }
        if (companionIndex==world::unknown) {
            const auto i=activeActorFor(active,member.tag);
            if (i!=world::unknown && state.ids.emplace(active.objects.at(i).record,member.id).second)
                companionIndex=i;
        }
    }
    for (unsigned i=0; i<active.objects.size(); ++i) {
        const auto &o=active.objects[i];
        if (o.type==world::Type::reverb || o.type==world::Type::stage) continue;
        const auto id=i ? live(i) : state.id;
        instances.emplace(id,i);
        if (i && !state.registered) {
            const auto *row=active.behavior(i);
            state.teams.add(id,unsigned(campaign::instanceType(o.type)),row ? int(row->team) : -1);
            if (statistics && o.type==world::Type::creature && !persistent.count(id) && row &&
                o.resource && !active.text(o.resource).empty()) {
                const auto *npc=actor(id);
                if (!npc || npc->saved.empty()) statistics->useTemplate(id);
            }
        }
        if (!persistent.count(id)) tags.add(active.text(o.tag),id);
        if (o.type==world::Type::creature && files.start.placedActors && i!=companionIndex) {
            const auto slot=placedResidentFor(active,i,scene().pack().population);
            if (slot!=world::unknown) residents.emplace(i,slot);
        }
        if (o.type!=world::Type::trigger || o.points<3 || !o.script) continue;
        // CCTrigger::ContainsPoint tests the translated outline in XY.
        // A conservative rectangle avoids testing every edge on each step.
        const auto inf=std::numeric_limits<float>::infinity();
        Trigger bounds{i,inf,inf,-inf,-inf,false};
        for (unsigned k=0; k<o.points; ++k) {
            const auto &p=active.points[o.firstPoint+k];
            const float x=p.x+o.feet.x, y=p.y+o.feet.y;
            bounds.minX=std::min(bounds.minX,x);
            bounds.maxX=std::max(bounds.maxX,x);
            bounds.minY=std::min(bounds.minY,y);
            bounds.maxY=std::max(bounds.maxY,y);
        }
        zones.push_back(bounds);
    }
    if (!state.registered) {
        for (const auto &member : files.party.party)
            if (!instances.count(member.id)) state.teams.add(member.id,ScriptConst::OBJECT_TYPE_CREATURE,-1);
        state.registered=true;
    }
}

const campaign::ScriptObject *Session::lookup(unsigned id)
{
    if (id==module.id) return &module;
    const auto record=instances.find(id);
    const auto saved=persistent.find(id);
    if (record==instances.end()) return saved==persistent.end() ? nullptr : &saved->second;
    // Most placed objects only need an ID. Expand locals on first access.
    auto [it,added]=liveObjects.try_emplace(id);
    if (added) {
        auto &object=it->second;
        object.id=id;
        if (saved!=persistent.end()) object.locals=saved->second.locals;
        const auto &locals=states.at(name()).locals;
        if (const auto row=locals.find(id); row!=locals.end()) object.locals=row->second;
        campaign::bindInstance(object,active,active.objects.at(record->second));
    }
    return &it->second;
}

std::vector<unsigned> Session::effectOwners(unsigned creator) const
{
    // CCArea's object list is sorted on the X coordinate. Consultation
    // happens on demand because live party positions can change each tick.
    const auto areaId=states.at(name()).id;
    std::map<unsigned,float> x;
    for (const auto &[id,index] : instances) {
        if (!index) continue;
        const auto point=speakerPosition(index);
        x[id]=point ? point->x : active.objects[index].feet.x;
    }
    x[files.party.party.front().id]=scene().physics().feet().x;
    if (files.party.party.size()>1 && scene().hasCompanion())
        x[files.party.party[1].id]=scene().companion().feet().x;
    if (creator!=areaId && !x.count(creator)) return {};
    std::vector<unsigned> owners;
    owners.reserve(x.size()+1);
    for (const auto &entry : x) owners.push_back(entry.first);
    // Insertion order at an exact coordinate tie is absent from the save.
    std::stable_sort(owners.begin(),owners.end(),[&](unsigned a,unsigned b){ return x.at(a)<x.at(b); });
    owners.push_back(areaId);
    return owners;
}

std::optional<bool> Session::alive(const campaign::AreaContext &read, unsigned id) const
{
    const int hp=ScriptConst::PROPERTY_DEPLETABLE_HEALTH;
    if (statistics) {
        try {
            return statistics->get(read,{},id,hp,ScriptConst::PROPERTY_VALUE_CURRENT)>=1.f;
        } catch (const campaign::UnsupportedScript &) {
            // Legacy DVI records can expose current HP without stat inputs.
        }
    }
    if (const auto *source=actor(id)) {
        for (const auto &p : source->properties) if (p.id==hp) return p.current>=1.f;
        for (const auto &r : source->saved)
            if (r.list==campaign::SavedStat::List::ordinary && r.id==unsigned(hp) && r.current)
                return *r.current>=1.f;
    }
    return {};
}

std::vector<unsigned> Session::search(const campaign::NearestQuery &query) const
{
    std::vector<campaign::SearchObject> candidates;
    candidates.reserve(instances.size()+files.party.party.size());
    // Keep every object in the X-sorted list. Removing nonmatches here
    // would change the alternating order used to break distance ties.
    std::optional<campaign::AreaContext> read;
    if (query.living && (query.types&ScriptConst::OBJECT_TYPE_CREATURE)) {
        read.emplace().savedActor=[this](unsigned id) { return actor(id); };
    }
    auto health=[&](unsigned id,std::string_view tag,bool active) -> std::optional<bool> {
        if (!read || (query.tag.empty() ? !active : !world::equal(tag,query.tag))) return {};
        return alive(*read,id);
    };
    const auto actor=[&](unsigned index,Vec3 feet) {
        const auto &member=files.party.party.at(index);
        candidates.push_back({member.id,ScriptConst::OBJECT_TYPE_CREATURE,member.tag,
            {feet.x,feet.y,feet.z},member.active,health(member.id,member.tag,member.active)});
    };
    actor(0,scene().physics().feet());
    if (files.party.party.size()>1 && scene().hasCompanion()) actor(1,scene().companion().feet());
    for (const auto &[id,index] : instances) {
        if (index==companionIndex) continue;
        const auto &o=active.objects.at(index);
        unsigned type;
        switch (o.type) {
        case world::Type::creature: type=ScriptConst::OBJECT_TYPE_CREATURE; break;
        case world::Type::placeable: type=ScriptConst::OBJECT_TYPE_PLACEABLE; break;
        case world::Type::trigger: type=ScriptConst::OBJECT_TYPE_TRIGGER; break;
        case world::Type::waypoint: type=ScriptConst::OBJECT_TYPE_WAYPOINT; break;
        case world::Type::sound: type=ScriptConst::OBJECT_TYPE_SOUND; break;
        case world::Type::store: type=ScriptConst::OBJECT_TYPE_STORE; break;
        default: continue;
        }
        std::optional<bool> living;
        // CCObject::GetHealth defaults to -1. Creature and placeable
        // subclasses supply their own health via the live rules system.
        if (o.type==world::Type::creature) living=health(id,active.text(o.tag),bool(o.active));
        else if (o.type!=world::Type::placeable) living=false;
        auto point=o.feet;
        if (const auto p=speakerPosition(index)) point={p->x,p->y,p->z};
        candidates.push_back({id,type,active.text(o.tag),point,bool(o.active),living});
    }
    return campaign::areaSearch(std::move(candidates),query);
}

std::optional<campaign::ScriptLocation> Session::location(unsigned id) const
{
    if (!current || id==world::unknown) return {};
    const auto areaId=states.at(name()).id;
    auto point=[areaId](Vec3 p,float yaw) {
        return campaign::ScriptLocation::placed(areaId,{p.x,p.y,p.z},yaw);
    };
    if (id==leaderId()) return point(scene().physics().feet(),scene().leaderFacing());
    if (scene().hasCompanion() && files.party.party.size()>1 && id==files.party.party[1].id)
        return point(scene().companion().feet(),scene().companion().yaw());
    const auto instance=instances.find(id);
    if (instance==instances.end() || !instance->second) return {};
    const auto index=instance->second;
    const auto &o=active.objects.at(index);
    // A spawn may have been moved by the navigation grid and Box3D.
    // Dormant instances still have an authored position for scripts.
    if (auto p=speakerPosition(index)) return point(*p,o.yaw);
    return point({o.feet.x,o.feet.y,o.feet.z},o.yaw);
}

void Session::populate(campaign::AreaContext &c)
{
    c.location=[this](unsigned id) { return location(id); };
    c.byTag=[this](std::string_view tag,int offset) { return tags.find(tag,offset); };
    c.nearest=[this](const auto &query) { return search(query); };
    c.interactive=[this](unsigned id) {
        const auto it=instances.find(id);
        if (it==instances.end()) throw campaign::UnsupportedScript("Unknown interactive object");
        return active.objects.at(it->second).interactive!=0;
    };
    c.localized=[this](unsigned id){ return label(id,{}); };
    c.defaultDialog=[this](unsigned id) {
        if (auto it=instances.find(id); it!=instances.end())
            if (const auto *b=active.behavior(it->second))
                return std::string(active.text(b->conversation));
        if (auto *saved=actor(id); saved && saved->conversation) return *saved->conversation;
        return std::string{};
    };
    if (files.dialogs) c.dialog=[this](const auto &name) { return files.dialogs->load(name); };
    c.livePlots=&livePlots;
    c.floatSeed=floatSeed;
    c.nextEffectId=nextEffectId;
    if (files.effects) {
        c.effects=&*files.effects;
        c.effectOwners=[this](unsigned creator) { return effectOwners(creator); };
    }
    c.lookupObject=[this](unsigned id) { return lookup(id); };
    c.plots=&files.plots;
    c.plotSnapshot=files.start.snapshot;
    c.bank=files.programs.get();
    c.worksheets=files.tables.get();
    c.hostility=&hostility;
    c.progression=&progression;
    if (files.saved && files.saved->inventory) c.inventory=&*files.saved->inventory;
    c.statistics=statistics ? &*statistics : nullptr;
    c.teams=&states.at(name()).teams;
    c.appearance=[this](unsigned id) {
        if (auto *a=actor(id); a && a->appearance) return *a->appearance;
        const auto it=instances.find(id);
        if (it==instances.end() || active.objects.at(it->second).appearance==world::unknown)
            throw campaign::UnsupportedScript("Missing actor appearance");
        return active.objects.at(it->second).appearance;
    };
    // Use the portable profile's defaults. Scripts cannot select paths.
    c.readSetting=[](std::string_view,std::string_view) { return std::string{}; };
    c.rowIds=[this](int table,std::string_view) -> const std::vector<int> & {
        if (files.tables && files.tables->contains(table)) return files.tables->rowIds(table);
        auto it=files.rules.rowIds.find(table);
        if (it==files.rules.rowIds.end()) throw campaign::UnsupportedScript("Missing area table");
        return it->second;
    };
}

Scene::ResidentChanges Session::actorsToChange(const campaign::AreaEffects &effects) const
{
    Scene::ResidentChanges changes;
    for (const auto &[id,enabled] : effects.activeChanges) {
        const auto it=residents.find(instances.at(id));
        if (it!=residents.end()) changes.emplace_back(it->second,enabled);
    }
    return changes;
}

Scene::PlaceableChanges Session::objectsToChange(unsigned index, const campaign::AreaEffects &effects) const
{
    Scene::PlaceableChanges changes;
    if (effects.state) {
        const auto record=active.objects.at(index).record;
        if (scene().hasPlaceable(record)) changes.push_back({record,unsigned(*effects.state),{}});
    }
    for (const auto &[id,enabled] : effects.activeChanges) {
        const auto &o=active.objects.at(instances.at(id));
        if (o.type==world::Type::placeable && scene().hasPlaceable(o.record))
            changes.push_back({o.record,{},enabled});
    }
    return changes;
}

void Session::validate(unsigned index, campaign::AreaEffects &effects)
{
    if ((effects.state || effects.interactive) &&
        (index>=active.objects.size() || active.objects[index].type!=world::Type::placeable))
        throw campaign::UnsupportedScript("Missing placeable for state update");
    if (effects.cutscene || effects.preloadCharacterCreation || effects.stage)
        throw campaign::UnsupportedScript("Character stage or movie host required");
    if (effects.beginDialog && (effects.transition || requestedDialog || !effects.beginDialog->graph ||
        (!instances.count(effects.beginDialog->speaker) && !persistent.count(effects.beginDialog->speaker))))
        throw campaign::UnsupportedScript("Invalid concurrent dialogue");
    if (!effects.applications.empty())
        throw campaign::UnsupportedScript("Missing effect handler "+
            std::to_string(effects.applications.front().effect.type));
    for (const auto &op : effects.moneyChanges)
        if (!op.shared || !files.party.money || !files.party.findActor(op.actor))
            throw campaign::UnsupportedScript("Missing inventory balance");
    if (!effects.indestructible.empty() || !effects.capacities.empty()) {
        if (!inventory()) throw campaign::UnsupportedScript("Missing inventory");
        inventory()->validateChanges(effects.indestructible,effects.capacities);
    }
    if (effects.queued.size()+posted.size()>4096 || effects.popups.size()+requests.size()>64)
        throw campaign::UnsupportedScript("Campaign event queue full");
    for (const auto &event : effects.queued) {
        if (!std::isfinite(event.delay) || event.delay<0 ||
            double(event.delay)*30.0>=double(std::numeric_limits<std::uint64_t>::max()-ticks))
            throw campaign::UnsupportedScript("Invalid campaign delay");
    }
    auto valid=[&](unsigned id) {
        return id==module.id || instances.count(id) || persistent.count(id);
    };
    for (const auto &op : effects.locals)
        if (!valid(op.object)) throw campaign::UnsupportedScript("Unknown local owner");
    for (const auto &op : effects.strings)
        if (!valid(op.object)) throw campaign::UnsupportedScript("Unknown string owner");
    for (const auto &op : effects.interactionChanges)
        if (!instances.count(op.first)) throw campaign::UnsupportedScript("Object unavailable for update");
    // Resolve conversation actor switches before changing a plot, wallet,
    // or visible line. A rejected placement must leave the whole turn intact.
    if (!effects.actorSwitches.empty()) {
        const auto id=index==world::unknown ? module.id : live(index);
        auto ctx=context(id);
        ctx.owner=*lookup(id);
        auto nearby=dialogLookup();
        std::vector<std::pair<unsigned,bool>> changes;
        for (const auto &change : effects.actorSwitches) {
            const auto target=campaign::dialogActor(ctx,change.tag,true,nearby);
            auto it=instances.find(target);
            if (it!=instances.end() && active.objects.at(it->second).type==world::Type::creature)
                changes.emplace_back(target,change.active);
        }
        effects.activeChanges.insert(effects.activeChanges.begin(),changes.begin(),changes.end());
        effects.actorSwitches.clear();
    }
    for (const auto &op : effects.activeChanges)
        if (!instances.count(op.first)) throw campaign::UnsupportedScript("Missing activation target");
    if ((effects.state || !effects.activeChanges.empty()) &&
        !scene().canApplyChanges(actorsToChange(effects),objectsToChange(index,effects)))
        throw campaign::UnsupportedScript("Occupied or unsupported actor or door placement");
}

bool Session::dispatch(unsigned index,campaign::AreaEffects effects)
{
    validate(index,effects);
    if (effects.transition) {
        const auto request=*effects.transition;
        const auto owner=index==world::unknown ? module.id : live(index);
        if (request.source!=owner) throw std::runtime_error("BAD TRANSITION SOURCE");
        std::string key=request.area;
        for (auto &c : key) if (c>='A' && c<='Z') c+='a'-'A';
        stage(key,request.waypoint,std::move(effects),index);
    } else {
        apply(index,std::move(effects));
    }
    return true;
}

void Session::deliver()
{
    // Extract one event at a time. All undelivered signals still count
    // against the bound, even when the handler schedules further events.
    while (!busy() && !paused() && !requestedDialog && !posted.empty() && posted.begin()->first<=ticks) {
        auto entry=posted.extract(posted.begin());
        const auto &signal=entry.mapped();
        try {
            if (signal.recipient==module.id) {
                auto effects=files.definition.receive(context(module.id),signal);
                dispatch(world::unknown,std::move(effects));
                ++totals.moduleEvents;
            } else if (const auto it=instances.find(signal.recipient); it!=instances.end()) {
                const auto index=it->second;
                auto effects=files.rules.receive(active,active.objects.at(index),
                                                 context(signal.recipient),signal);
                dispatch(index,std::move(effects));
                ++totals.objectEvents;
            } else {
                ++totals.pendingReceivers;
                say("EVENT RECEIVER UNAVAILABLE");
                continue;
            }
            if (map.visible) say("WORLD MAP");
            else if (picker) say("CHOOSE PARTY");
            else say("CAMPAIGN EVENT");
        } catch (const std::runtime_error &error) {
            failure=error.what();
            ++totals.eventErrors;
            say("CAMPAIGN EVENT UNSUPPORTED");
        }
    }
}

void Session::crossings()
{
    if (zones.empty()) return;
    const auto p=scene().physics().feet();
    // CCCreature::UpdateTriggerSet reports all departures before arrivals.
    for (const bool entering : {false,true}) {
        for (auto &zone : zones) {
            if (zone.inside==entering) continue;
            const auto &o=active.objects.at(zone.index);
            const bool now=o.active && p.x>=zone.minX && p.x<=zone.maxX &&
                p.y>=zone.minY && p.y<=zone.maxY && active.containsXY(o,{p.x,p.y,p.z});
            if (now==zone.inside) continue;
            zone.inside=now;
            if (now) ++totals.triggerEntries;
            else ++totals.triggerExits;
            try {
                auto c=context(live(zone.index));
                const auto actor=c.controlled;
                auto effects=files.rules.crossing(active,o,std::move(c),actor,now);
                dispatch(zone.index,std::move(effects));
                if (busy() || paused() || requestedDialog) return;
            } catch (const std::runtime_error &error) {
                failure=error.what();
                ++totals.triggerErrors;
                say("AREA EVENT UNSUPPORTED");
            }
        }
    }
}
} // namespace dao::vita::adventure
