#include "session.h"
#include "departure.h"
#include "area/actor_bindings.h"
#include "campaign/object_ids.h"
#include "campaign/search.h"
#include "campaign/startup.h"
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
    registerParty();
}

void Session::registerParty()
{
    if (files.createdInventory) for (const auto &[id,item] : files.createdInventory->items) {
        auto &object=persistent[id];
        object.id=id;
        object.active=true;
        object.tag=item.tag;
        object.type=ScriptConst::OBJECT_TYPE_ITEM;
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

unsigned Session::renderedPartySize() const
{
    return current ? std::min(scene().partySize(),unsigned(files.party.party.size())) : 0;
}

std::optional<unsigned> Session::partySlot(unsigned id) const
{
    for (unsigned slot=0;slot<renderedPartySize();++slot)
        if (files.party.party[slot].id==id) return slot;
    return {};
}

void Session::activate()
{
    tags={};
    for (const auto &[id,object] : persistent) tags.add(object.tag,id);
    liveObjects.clear();
    instances.clear();
    zones.clear();
    residents.clear();
    partyPlacements.clear();
    auto &state=states.at(name());
    for (const auto &[id,volume] : state.volumes) tags.add(volume.object.tag,id);
    if (state.equipment)
        for (const auto &[id,item] : state.equipment->items) tags.add(item.tag,id);
    // A placement recruited into the party keeps its saved object ID.
    // Match once per area, before allocating any instance IDs. The tag
    // index already contains the party so this must not add a duplicate.
    for (unsigned slot=1;slot<renderedPartySize();++slot) {
        const auto &member=files.party.party[slot];
        unsigned index=world::unknown;
        for (unsigned i=1; i<active.objects.size(); ++i) {
            const auto it=state.ids.find(active.objects[i].record);
            if (it!=state.ids.end() && it->second==member.id) { index=i; break; }
        }
        if (index==world::unknown) {
            const auto i=activeActorFor(active,member.tag);
            if (i!=world::unknown && state.ids.emplace(active.objects.at(i).record,member.id).second)
                index=i;
        }
        if (index!=world::unknown) partyPlacements.emplace(index,slot);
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
        if (o.type==world::Type::creature && files.start.placedActors && !partyPlacements.count(i)) {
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
    if (const auto it=missiles.find(id); it!=missiles.end()) return &it->second.object;
    const auto record=instances.find(id);
    const auto saved=persistent.find(id);
    if (record==instances.end()) {
        if (saved!=persistent.end()) return &saved->second;
        if (current && !active.objects.empty()) {
            const auto &volumes=states.at(name()).volumes;
            if (const auto it=volumes.find(id);it!=volumes.end()) return &it->second.object;
        }
        const auto *placed=placedInventory();
        if (!placed) return nullptr;
        const auto item=placed->items.find(id);
        // A travelling companion dismissed here can have no local ARE
        // record. The placed inventory still owns the actor and its script.
        const auto actor=placed->templateActors.find(id);
        if (item==placed->items.end() && actor==placed->templateActors.end()) return nullptr;
        auto [row,added]=liveObjects.try_emplace(id);
        if (added) {
            auto &o=row->second;
            o.id=id;
            if (actor!=placed->templateActors.end()) {
                o.tag=actor->second.tag;
                o.type=ScriptConst::OBJECT_TYPE_CREATURE;
                o.active=actor->second.active;
            } else {
                o.tag=item->second.tag;
                o.type=ScriptConst::OBJECT_TYPE_ITEM;
                o.active=true;
            }
            const auto &locals=states.at(name()).locals;
            if (auto it=locals.find(id); it!=locals.end()) o.locals=it->second;
        }
        return &row->second;
    }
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
    for (unsigned slot=0;slot<renderedPartySize();++slot)
        x[files.party.party[slot].id]=scene().partyFeet(slot).x;
    for (const auto &[id,volume] : states.at(name()).volumes) x[id]=volume.at.position.x;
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
    if (const auto hp=currentHealth(read,id)) return *hp>=1.f;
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
    for (unsigned slot=0;slot<renderedPartySize();++slot) actor(slot,scene().partyFeet(slot));
    for (const auto &[id,index] : instances) {
        if (partyPlacements.count(index)) continue;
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
    if (auto it=missiles.find(id); it!=missiles.end()) {
        const auto &m=it->second;
        return campaign::ScriptLocation{m.area,m.arrow.position,m.arrow.direction};
    }
    if (const auto slot=partySlot(id)) return point(scene().partyFeet(*slot),scene().partyYaw(*slot));
    const auto instance=instances.find(id);
    if (instance==instances.end()) {
        const auto &volumes=states.at(name()).volumes;
        const auto it=volumes.find(id);
        if (it!=volumes.end()) return it->second.at;
        return {};
    }
    if (!instance->second) return {};
    const auto index=instance->second;
    const auto &o=active.objects.at(index);
    // A spawn may have been moved by the navigation grid and Box3D.
    // Dormant instances still have an authored position for scripts.
    if (const auto slot=residents.find(index);slot!=residents.end()) {
        if (auto p=scene().residentFeet(slot->second))
            return point(*p,scene().residentYaw(slot->second).value_or(o.yaw));
    }
    return point({o.feet.x,o.feet.y,o.feet.z},o.yaw);
}

bool Session::roomsVisible(unsigned observer,unsigned target) const
{
    const auto a=location(observer), b=location(target);
    if (!a || !b || a->area!=b->area)
        throw campaign::UnsupportedScript("Missing perception position");
    if (files.definition.chunkLayouts.count(active.text(active.layout))) return true;
    // Use each actor's contact room. The current camera can be in a
    // different room and its visibility mask is presentation-only.
    const auto &rooms=scene().pack().rooms;
    auto room=[&](campaign::ScriptVector p) -> unsigned {
        if (const auto floor=scene().physics().terrain({p.x,p.y,p.z}))
            for (unsigned i=0;i<rooms.size();++i)
                if (rooms[i].id==int(floor->roomId)) return i;
        throw campaign::UnsupportedScript("Unknown perception room");
    };
    const auto from=room(a->position), to=room(b->position);
    if (to>=32) throw campaign::UnsupportedScript("Unsupported room mask");
    return (rooms[from].visibleMask&(1u<<to))!=0;
}

std::optional<MotionActor> Session::animationActor(unsigned id) const
{
    if (const auto slot=partySlot(id)) return MotionActor::party(*slot);
    if (auto it=instances.find(id); it!=instances.end()) {
        const auto found=residents.find(it->second);
        if (found!=residents.end() && scene().residentFeet(found->second))
            return MotionActor::resident(found->second);
    }
    return {};
}

void Session::actorEvent(unsigned id,campaign::AreaEvent event)
{
    auto ctx=context(id);
    const auto *owner=lookup(id);
    if (!owner || owner->type!=ScriptConst::OBJECT_TYPE_CREATURE)
        throw campaign::UnsupportedScript("Missing event actor");
    ctx.owner=*owner;
    if (event.target==world::unknown) event.target=id;
    const auto found=instances.find(id);
    const auto index=found==instances.end() ? world::unknown : found->second;
    std::string_view fallback;
    if (index!=world::unknown && !changedScripts.count(id))
        fallback=active.text(active.objects.at(index).script);
    ctx.handler=campaign::eventHandler(ctx,event,fallback);
    if (ctx.handler.empty()) {
        if (event.type==ScriptConst::EVENT_TYPE_DEATH && partySlot(id) && incapacitated(id))
            deselectParty(id);
        return;
    }
    // Record the actor's allegiance before the death handler can remove or
    // retag it. Damage indicators and zero health alone are not death events.
    const bool died=event.type==ScriptConst::EVENT_TYPE_DEATH;
    const bool member=died && partySlot(id).has_value();
    const bool enemy=died && !member && gameMode==ScriptConst::GM_COMBAT &&
        hostility.hostile(membership(ctx,id),membership(ctx,leaderId()));
    auto effects=files.rules.scripts.dispatch(ctx,event);
    dispatch(index,std::move(effects));
    // The death subaction finishes the creature script before handing
    // control to another member. A zero-health hit alone is too early.
    if (member && partySlot(id) && incapacitated(id)) deselectParty(id);
    totals.partyDeaths+=unsigned(member);
    totals.hostileDeaths+=unsigned(enemy);
    totals.casts+=unsigned(event.type==ScriptConst::EVENT_TYPE_ABILITY_CAST_START);
    totals.castImpacts+=unsigned(event.type==ScriptConst::EVENT_TYPE_ABILITY_CAST_IMPACT);
    ++totals.actorEvents;
}

unsigned Session::appearanceOf(unsigned id) const
{
    if (auto *a=actor(id); a && a->appearance) return *a->appearance;
    const auto it=instances.find(id);
    if (it==instances.end() || active.objects.at(it->second).appearance==world::unknown)
        throw campaign::UnsupportedScript("Missing actor appearance");
    return active.objects.at(it->second).appearance;
}

void Session::populate(campaign::AreaContext &c)
{
    c.combat=&combat;
    c.effectClip=[this](unsigned id,int row,unsigned other) { return effectClip(id,row,other); };
    c.worksheets=files.tables.get();
    commands.bind(c);
    c.previewPendingCount=[this](unsigned id,const campaign::AreaEffects &pending) {
        if (!files.tables) throw campaign::UnsupportedScript("Missing command worksheet");
        const auto changes=commands.prepare(pending,*files.tables,combat);
        if (auto it=changes.edited.find(id); it!=changes.edited.end()) return unsigned(it->second.waiting.size());
        const auto *queue=commands.find(id);
        return queue ? unsigned(queue->waiting.size()) : 0u;
    };
    c.hasExecuteEffect=[this](unsigned id,const campaign::AreaEffects &pending) {
        if (!files.tables) throw campaign::UnsupportedScript("Missing effect command worksheet");
        const auto changes=commands.prepare(pending,*files.tables,combat);
        const auto staged=changes.edited.find(id);
        const auto *queue=staged!=changes.edited.end() ? &staged->second : commands.find(id);
        if (!queue) return false;
        constexpr int executeEffect=0x20;
        return (queue->action && queue->action->command.type==executeEffect) ||
            std::any_of(queue->waiting.begin(),queue->waiting.end(),[](const auto &command) {
                return command.type==executeEffect;
            });
    };
    c.combatRandom=visual.state;
    c.gameMode=gameMode;
    c.previousGameMode=previousMode;
    c.paused=paused();
    c.combatPose=[this](unsigned id,const campaign::AreaEffects &pending) {
        return combatPose(id,pending);
    };
    c.perception=&states.at(name()).perception;
    c.hasBodyBag=[this](unsigned id) { return states.at(name()).bodyBags.count(id)!=0; };
    c.roomsVisible=[this](unsigned first,unsigned second) { return roomsVisible(first,second); };
    c.lineOfSight=[this](campaign::ScriptVector from,campaign::ScriptVector to) {
        const Vec3 delta{to.x-from.x,to.y-from.y,to.z-from.z};
        const auto hit=scene().physics().ray({from.x,from.y,from.z},delta,0x24);
        if (!hit) return true;
        if (!(hit->mask&4)) return false;
        // DPL door bodies use actor group 8 without a live object ID.
        // Other placement hits follow CCArea::LineOfSight's ignore-ID
        // and CCPlaceable::BlocksSight checks on the closest hit only.
        if (hit->info.actorGroup==8 && hit->info.type==collision::BodyType::kinematic) return false;
        if (hit->objectId==-1) return true;
        const auto source=instances.find(unsigned(hit->objectId));
        if (source==instances.end()) return false;
        const auto row=files.rules.describePlaceable(active,active.objects.at(source->second));
        return row && row->baseType!=ScriptConst::PLACEABLE_TYPE_DOOR && row->baseType!=8;
    };
    c.modelLod=[this](unsigned id) {
        const auto actor=animationActor(id);
        return actor ? scene().modelLod(*actor) : 3u;
    };
    // CCCreature's trigger set includes spell volumes and map triggers.
    // The controlled actor has a tracked crossing set. Other creatures
    // use the same translated polygon test at their live position.
    c.inTrigger=[this](unsigned actor,unsigned trigger) {
        const auto &volumes=states.at(name()).volumes;
        if (auto it=volumes.find(trigger);it!=volumes.end()) {
            const auto &members=it->second.members;
            return std::find(members.begin(),members.end(),actor)!=members.end();
        }
        const auto it=instances.find(trigger);
        if (it==instances.end()) return false;
        const auto &o=active.objects.at(it->second);
        if (o.type!=world::Type::trigger || !o.active) return false;
        const auto *who=lookup(actor);
        if (!who || !who->active || incapacitated(actor)) return false;
        if (actor==controlled())
            for (const auto &zone : zones)
                if (zone.index==it->second) return zone.inside;
        const auto at=location(actor);
        if (!at) return false;
        const auto p=at->position;
        return active.containsXY(o,{p.x,p.y,p.z});
    };
    if (files.createdInventory || (files.saved && !files.saved->needsAreaAbilityTriggers()))
        c.areaAbilities=[this](unsigned actor) {
            std::vector<int> abilities;
            for (const auto &entry : states.at(name()).volumes) {
                const auto &v=entry.second;
                if (std::find(v.members.begin(),v.members.end(),actor)!=v.members.end())
                    abilities.push_back(v.ability);
            }
            return abilities;
        };
    c.areaEffectCreator=[this](unsigned id) {
        const auto &volumes=states.at(name()).volumes;
        const auto it=volumes.find(id);
        if (it==volumes.end()) throw campaign::UnsupportedScript("Unknown area-effect creator");
        return it->second.creator;
    };
    if (files.definition.packages) c.packages=&*files.definition.packages;
    c.worldSeconds=int(ticks/30);
    c.location=[this](unsigned id) { return location(id); };
    c.formationPosition=[this](unsigned id,unsigned slot,const campaign::ScriptLocation &at) {
        return formationPosition(id,slot,at);
    };
    c.lookupPlaceable=[this](unsigned id) -> std::optional<campaign::Placeable> {
        const auto where=instances.find(id);
        if (where==instances.end()) return {};
        auto info=files.rules.describePlaceable(active,active.objects.at(where->second));
        if (info && files.saved) {
            // A saved object's current HP can differ from its template.
            // Start with the template maximum until a live script overrides it.
            const auto &rows=files.saved->objects;
            const auto row=std::find_if(rows.begin(),rows.end(),
                                        [id](const auto &o){ return o.id==id; });
            if (row!=rows.end() && row->health) {
                const auto health=double(*row->health);
                if (!std::isfinite(health) || health<std::numeric_limits<int>::min() ||
                    health>std::numeric_limits<int>::max())
                    throw campaign::UnsupportedScript("Invalid saved placeable health");
                info->health=int(health);
            }
        }
        if (info) {
            const auto &changes=states.at(name()).placeableHealth;
            const auto found=changes.find(active.objects.at(where->second).record);
            if (found!=changes.end()) found->second.apply(*info);
        }
        return info;
    };
    c.safePosition=[this](unsigned id,campaign::ScriptVector requested,bool formation)
        -> std::optional<campaign::ScriptVector> {
        const auto model=positionModel(id);
        if (model==world::unknown)
            throw campaign::UnsupportedScript("Position search needs a resident actor");
        if (formation && controlled()!=leaderId())
            throw campaign::UnsupportedScript("Formation needs the controlled companion's facing");
        const Vec3 desired{requested.x,requested.y,requested.z};
        const auto pos=scene().resolveResidentPosition({model,desired,{},true});
        if (!pos) return {};
        return campaign::ScriptVector{pos->x,pos->y,pos->z};
    };
    c.byTag=[this](std::string_view tag,int offset) { return tags.find(tag,offset); };
    c.nearest=[this](const auto &query) { return search(query); };
    c.interactive=[this](unsigned id) {
        const auto party=partyInteraction.find(id);
        if (party!=partyInteraction.end()) return party->second;
        const auto it=instances.find(id);
        if (it==instances.end()) throw campaign::UnsupportedScript("Unknown interactive object");
        return active.objects.at(it->second).interactive!=0;
    };
    c.localized=[this](unsigned id){ return label(id,{}); };
    c.objectName=[this](unsigned id){ return displayName(id,{}); };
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
        c.scriptEffects=true;
        c.effectOwners=[this](unsigned creator) { return effectOwners(creator); };
    }
    c.lookupObject=[this](unsigned id) { return lookup(id); };
    c.plots=&files.plots;
    c.plotSnapshot=files.templates ? world::unknown : files.start.snapshot;
    c.bank=files.programs.get();
    files.definition.bindCutscenes(c);
    c.skipCutscenes=true;
    c.hostility=&hostility;
    c.progression=&progression;
    c.inventory=inventory();
    c.templateInventory=placedInventory();
    files.rules.bindItems(c);
    c.allocateItem=[this](unsigned ordinal) {
        return campaign::previewObjectId(nextId,reserved,ordinal);
    };
    c.statistics=statistics ? &*statistics : nullptr;
    c.teams=&states.at(name()).teams;
    c.charType=[this](unsigned id) {
        if (auto it=instances.find(id);it!=instances.end())
            if (auto *b=active.behavior(it->second);b && b->charType!=world::unknown)
                return b->charType;
        return 0u;
    };
    c.package=[this](unsigned id) {
        if (auto it=packages.find(id);it!=packages.end()) return it->second;
        if (auto it=instances.find(id);it!=instances.end())
            if (auto *b=active.behavior(it->second);b && b->package!=world::unknown)
                return int(b->package);
        throw campaign::UnsupportedScript("Missing creature package");
    };
    c.appearance=[this](unsigned id) { return appearanceOf(id); };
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
        const auto source=instances.find(id);
        if (source==instances.end()) continue;
        const auto it=residents.find(source->second);
        if (it!=residents.end()) changes.emplace_back(it->second,enabled);
    }
    return changes;
}

Scene::ResidentWakes Session::wakesToChange(const campaign::AreaEffects &effects) const
{
    // A simulated corpse is a living creature. The authored wake script clears
    // its spawn state and removes the effect that held it on the floor.
    Scene::ResidentWakes result;
    for (auto it=effects.locals.rbegin();it!=effects.locals.rend();++it) {
        if (!world::equal(it->name,"CREATURE_SPAWN_DEAD")) continue;
        const auto found=instances.find(it->object);
        if (found==instances.end() || !simulatesDeath(active,active.objects.at(found->second)))
            continue;
        const auto later=[&](const auto &op) {
            return op.object==it->object && world::equal(op.name,it->name);
        };
        if (it->value || std::any_of(effects.locals.rbegin(),it,later)) continue;
        const auto slot=residents.find(found->second);
        if (slot==residents.end()) throw campaign::UnsupportedScript("Missing standing actor");
        if (scene().isResidentProne(slot->second)) result.push_back(slot->second);
    }
    return result;
}

unsigned Session::positionModel(unsigned id) const
{
    const auto actor=instances.find(id);
    if (actor==instances.end()) return world::unknown;
    const auto index=actor->second;
    if (const auto it=residents.find(index); it!=residents.end()) return it->second;
    // A recruit returning to their original area can be dismissed and moved
    // by one conversation. The party and area bindings change at dismissal,
    // but the same resident owns the capsule during search and commit.
    if (const auto it=partyPlacements.find(index); it!=partyPlacements.end())
        return scene().partyResident(it->second);
    return world::unknown;
}

Scene::ResidentPositions Session::positionsToChange(const campaign::AreaEffects &effects) const
{
    Scene::ResidentPositions changes;
    for (const auto &[id,target] : effects.positions) {
        const auto model=positionModel(id);
        if (model==world::unknown)
            throw campaign::UnsupportedScript("Missing position actor");
        changes.push_back({model,{target.x,target.y,target.z}});
    }
    return changes;
}

Scene::PlaceableChanges Session::objectsToChange(unsigned index, const campaign::AreaEffects &effects) const
{
    Scene::PlaceableChanges changes;
    auto set=[&](unsigned target,int next) {
        const auto record=active.objects.at(target).record;
        if (scene().hasPlaceable(record)) changes.push_back({record,unsigned(next),{}});
    };
    if (effects.placeableStates.empty() && effects.state) set(index,*effects.state);
    for (const auto &[id,next] : effects.placeableStates) set(instances.at(id),next);
    for (const auto &[id,hp] : effects.placeableHealth) if (hp.clearCollision) {
        const auto record=active.objects.at(instances.at(id)).record;
        if (scene().hasPlaceable(record)) changes.push_back({record,{},{},true});
    }
    for (const auto &[id,enabled] : effects.activeChanges) {
        const auto source=instances.find(id);
        if (source==instances.end()) continue;
        const auto &o=active.objects.at(source->second);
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
    for (const auto &[id,value] : effects.placeableStates) {
        const auto target=instances.find(id);
        if (target==instances.end() || value<0 ||
            active.objects.at(target->second).type!=world::Type::placeable)
            throw campaign::UnsupportedScript("Invalid placeable state target");
    }
    for (const auto &[id,hp] : effects.placeableHealth) {
        const auto target=instances.find(id);
        if (target==instances.end() || active.objects.at(target->second).type!=world::Type::placeable ||
            (!hp.current && !hp.maximum) || (hp.clearCollision && !hp.current))
            throw campaign::UnsupportedScript("Invalid placeable health change");
    }
    for (const auto &change : effects.trapDetections) {
        const auto target=instances.find(change.first);
        if (target==instances.end() || active.objects.at(target->second).type!=world::Type::placeable)
            throw campaign::UnsupportedScript("Invalid trap detection target");
    }
    if (effects.cutscene || effects.preloadCharacterCreation || effects.stage)
        throw campaign::UnsupportedScript("Character stage or movie host required");
    if (leaving && (effects.transition || effects.partyUpdate || effects.beginDialog))
        throw campaign::UnsupportedScript("Cannot replace a committed area arrival");
    if (effects.beginDialog && (effects.transition || requestedDialog || !effects.beginDialog->graph ||
        (!instances.count(effects.beginDialog->speaker) && !persistent.count(effects.beginDialog->speaker))))
        throw campaign::UnsupportedScript("Invalid concurrent dialogue");
    for (const auto &op : effects.moneyChanges) {
        if (op.shared ? (!files.party.money || !files.party.findActor(op.actor)) : !equipmentFor(op.actor))
            throw campaign::UnsupportedScript("Missing inventory balance");
    }
    for (const auto &[owner,where] : effects.bodyBags)
        if (!equipmentFor(owner) || where.area!=states.at(name()).id)
            throw campaign::UnsupportedScript("Missing loot owner or area");
    if (!effects.indestructible.empty() || !effects.capacities.empty() || !effects.inventoryChanges.empty()) {
        if (!inventory()) throw campaign::UnsupportedScript("Missing inventory");
        inventory()->validateChanges(effects.indestructible,effects.capacities,effects.inventoryChanges);
    }
    if (!effects.templateIndestructible.empty() || !effects.templateCapacities.empty() ||
        !effects.templateInventoryChanges.empty()) {
        const auto *placed=placedInventory();
        if (!placed) throw campaign::UnsupportedScript("Missing creature inventory");
        placed->validateChanges(effects.templateIndestructible,effects.templateCapacities,
                                effects.templateInventoryChanges);
    }
    if (effects.queued.size()+posted.size()>4096 || effects.popups.size()+requests.size()>64 ||
        effects.queuedGameModes.size()+modeRequests.size()>64 || effects.openStores.size()+storeRequests.size()>64)
        throw campaign::UnsupportedScript("Campaign event queue full");
    for (const auto &event : effects.queued) {
        if (!std::isfinite(event.delay) || event.delay<0 ||
            double(event.delay)*30.0>=double(std::numeric_limits<std::uint64_t>::max()-ticks))
            throw campaign::UnsupportedScript("Invalid campaign delay");
    }
    campaign::validateIssuedIds(effects,nextId,reserved);
    std::set<unsigned> granted;
    for (const auto &[id,request] : effects.projectiles) {
        if (!files.tables || !current || missiles.count(id) ||
            !std::binary_search(effects.issuedIds.begin(),effects.issuedIds.end(),id) ||
            !granted.insert(id).second || !std::isfinite(request.source.magnitude()))
            throw campaign::UnsupportedScript("Invalid scripted missile");
        ArrowProfile::scripted(*files.tables,request.row);
    }
    for (const auto &[owner,change] : effects.actorUpdates) {
        if (!change.bodyBagId) continue;
        const auto id=*change.bodyBagId;
        if (!equipmentFor(owner) || (!effects.bodyBags.count(owner) &&
            !states.at(name()).bodyBags.count(owner)) ||
            !std::binary_search(effects.issuedIds.begin(),effects.issuedIds.end(),id) ||
            !granted.insert(id).second)
            throw campaign::UnsupportedScript("Conflicting loot container ID");
    }
    for (auto *edits : {&effects.inventoryChanges,&effects.templateInventoryChanges})
        for (auto id : edits->addedItems())
            if (!std::binary_search(effects.issuedIds.begin(),effects.issuedIds.end(),id) ||
                !granted.insert(id).second)
                throw campaign::UnsupportedScript("Conflicting new item ID");
    auto valid=[&](unsigned id) {
        return id==module.id || instances.count(id) || persistent.count(id) || granted.count(id) ||
               states.at(name()).volumes.count(id) ||
               (placedInventory() && (placedInventory()->items.count(id) ||
                                      placedInventory()->templateActors.count(id)));
    };
    for (const auto &op : effects.locals)
        if (!valid(op.object)) throw campaign::UnsupportedScript("Unknown local owner");
    for (const auto &op : effects.objectLocals)
        if (!valid(op.object)) throw campaign::UnsupportedScript("Unknown object local owner");
    for (const auto &op : effects.reals)
        if (!valid(op.object) || !std::isfinite(op.value))
            throw campaign::UnsupportedScript("Invalid real local");
    combat.validate(effects.combat);
    if (!effects.applications.empty() || !effects.removals.empty()) {
        if (!files.effects) throw campaign::UnsupportedScript("Missing saved effect list");
        files.effects->validateChanges(effects.applications,effects.removals);
        validateVolumes(effects);
    }
    for (const auto &op : effects.orders)
        if (!valid(op.actor)) throw campaign::UnsupportedScript("Missing command actor");
    for (const auto &[actor,hard] : effects.clearCommands)
        if (!valid(actor)) throw campaign::UnsupportedScript("Missing command queue");
    for (const auto &op : effects.strings)
        if (!valid(op.object)) throw campaign::UnsupportedScript("Unknown string owner");
    for (const auto &op : effects.interactionChanges)
        if (!instances.count(op.first) && !files.party.findActor(op.first))
            throw campaign::UnsupportedScript("Object unavailable for update");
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
    for (const auto &[id,enabled] : effects.activeChanges) {
        if (instances.count(id)) continue;
        // Travelling recruits have a party rig but may have no local ARE
        // record. Only a validated departure on this transition can consume
        // their deactivation without a resident placement.
        if (enabled || !effects.transition || !effects.partyUpdate || !partySlot(id) ||
            !persistent.count(id) ||
            std::any_of(effects.partyUpdate->active.begin(),effects.partyUpdate->active.end(),
                        [member=id](const auto &row) { return row.id==member; }))
            throw campaign::UnsupportedScript("Missing activation target");
    }
    const auto wakes=wakesToChange(effects);
    if ((!wakes.empty() || effects.state || !effects.placeableStates.empty() || !effects.placeableHealth.empty() ||
         !effects.activeChanges.empty() || !effects.positions.empty()) &&
        !scene().canApplyChanges(actorsToChange(effects),objectsToChange(index,effects),
                                 nullptr,nullptr,positionsToChange(effects),wakes))
        throw campaign::UnsupportedScript("Occupied or unsupported actor or door placement");
    checkFollowers(effects);
}

bool Session::dispatch(unsigned index,campaign::AreaEffects effects)
{
    return dispatch(index,std::move(effects),world::unknown);
}

bool Session::dispatch(unsigned index,campaign::AreaEffects &&effects,unsigned dialogOwner)
{
    Orders::Update edits;
    if (effects.nextCommandSequence || !effects.commandEdits.empty() ||
        !effects.orders.empty() || !effects.clearCommands.empty()) {
        if (!files.tables) throw campaign::UnsupportedScript("Missing command worksheet");
        edits=commands.prepare(effects,*files.tables,combat);
        edits.notifyInterruptions(effects,files.party.party);
    }
    // Include command cancellation signals in the same bounded commit.
    validate(index,effects);
    if (effects.transition) {
        const auto request=*effects.transition;
        // A dialogue speaker may be a travelling companion with no ARE
        // index. Nested plot scripts execute as the controlled creature.
        const auto owner=dialogOwner!=world::unknown ? dialogOwner :
                         index==world::unknown ? module.id : live(index);
        if (request.source!=owner && !(dialogOwner!=world::unknown && request.source==controlled()))
            throw std::runtime_error("BAD TRANSITION SOURCE");
        std::string key=request.area;
        for (auto &c : key) if (c>='A' && c<='Z') c+='a'-'A';
        stage(key,request.waypoint,std::move(effects),index);
        pending->commands=std::move(edits);
    } else {
        apply(index,std::move(effects),std::move(edits));
    }
    return true;
}

campaign::AreaEvent Session::modeEvent(int next,int previous) const
{
    campaign::AreaEvent event;
    event.type=ScriptConst::EVENT_TYPE_GAMEMODE_CHANGE;
    event.creator=module.id;
    event.integers={next,previous};
    event.objects={module.id};
    return event;
}

void Session::setAreaMode(int next)
{
    if (gameMode==next) return;
    previousMode=gameMode;
    gameMode=next;
    ++totals.modeChanges;
    reply(modeEvent(gameMode,previousMode));
}

void Session::sendArea(const campaign::Signal &signal)
{
    const auto id=states.at(name()).id;
    if (signal.recipient!=id) throw std::logic_error("WRONG AREA EVENT DESTINATION");
    auto effects=files.rules.receive(active,active.objects.front(),context(id),signal);
    dispatch(0,std::move(effects));
    ++totals.objectEvents;
    using namespace ScriptConst;
    switch (signal.event.type) {
    case EVENT_TYPE_ENTER: ++totals.areaEnter; break;
    case EVENT_TYPE_EXIT: ++totals.areaExit; break;
    case EVENT_TYPE_AREALOAD_SPECIAL: ++totals.areaSpecial; break;
    case EVENT_TYPE_AREALOAD_PRELOADEXIT: ++totals.areaPreExit; break;
    case EVENT_TYPE_AREALOAD_POSTLOADEXIT: ++totals.areaPostExit; break;
    default: break;
    }
}

void Session::leaveArea()
{
    // ClientAIMaster drains due object events while the old scene is
    // still bound. A dialogue can post a signal and start loading without
    // allowing another regular gameplay tick between the two operations.
    struct Reset {
        bool &flag;
        ~Reset() { flag=false; }
    } reset{leaving};
    leaving=true;
    deliver();
    const auto hero=controlled();
    if (alive(context(hero),hero).value_or(false))
        sendArea(campaign::areaDeparture(states.at(name()).id,hero));
    deliver();
}

void Session::arrive()
{
    // The game places the actor before SPECIAL but drains the queued
    // ENTER only afterwards. A conversation started by PRELOADEXIT
    // holds POSTLOADEXIT until control returns to the campaign.
    const auto id=states.at(name()).id;
    const auto actor=controlled();
    const auto events=campaign::areaArrival(playerId,id,actor);
    setAreaMode(ScriptConst::GM_LOADING);
    spawnAreaCreatures();
    posted.emplace(ticks,events.enter);
    setAreaMode(ScriptConst::GM_EXPLORE);
    sendArea(events.special);
    posted.emplace(ticks,events.preExit);
    deliver();
    if (!busy() && !paused() && !requestedDialog) {
        crossings();
        deliver();
    }
    posted.emplace(ticks,events.postExit);
    deliver();
}

void Session::deliver()
{
    // Extract one event at a time. All undelivered signals still count
    // against the bound, even when the handler schedules further events.
    unsigned drained=0;
    while (!posted.empty()) {
        auto next=posted.begin();
        if (leaving) {
            const auto &area=states.at(name());
            next=departureSignal(posted,ticks,[&](unsigned id) {
                if (persistent.count(id)) return false;
                return id==area.id || instances.count(id) || area.volumes.count(id) ||
                       (area.equipment && area.equipment->templateActors.count(id));
            });
            if (next==posted.end()) break;
            if (++drained>4096) {
                failure="Recursive departure event queue";
                ++totals.eventErrors;
                break;
            }
        } else if (busy() || paused() || requestedDialog || next->first>ticks) break;
        auto entry=posted.extract(next);
        const auto &signal=entry.mapped();
        try {
            if (signal.recipient==module.id) {
                auto effects=files.definition.receive(context(module.id),signal);
                dispatch(world::unknown,std::move(effects));
                ++totals.moduleEvents;
            } else if (signal.recipient==states.at(name()).id) {
                sendArea(signal);
            } else if (states.at(name()).volumes.count(signal.recipient)) {
                volumeEvent(signal.recipient,signal.event);
            } else if (const auto *object=lookup(signal.recipient);
                       object && object->type==ScriptConst::OBJECT_TYPE_CREATURE) {
                actorEvent(signal.recipient,signal.event);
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
        const auto shot=missiles.find(signal.event.creator);
        if (shot!=missiles.end() && shot->second.arrow.phase==Arrow::Phase::arrived &&
            (shot->second.impact || signal.event.type==ScriptConst::EVENT_TYPE_ATTACK_IMPACT ||
             signal.event.type==ScriptConst::EVENT_TYPE_ABILITY_CAST_IMPACT))
            missiles.erase(shot);
    }
}

void Session::crossings()
{
    if (zones.empty()) return;
    const auto p=scene().partyFeet(partySlot(controlled()).value_or(0));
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
