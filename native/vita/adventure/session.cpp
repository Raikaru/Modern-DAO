#include "session.h"
#include "checkpoint/entry.h"
#include "area/actor_bindings.h"
#include "campaign/actor_templates.h"
#include "campaign/object_ids.h"
#include "campaign/party.h"
#include "campaign/perception.h"
#include "Game/ScriptConstants.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <utility>

namespace dao::vita::adventure {
namespace {
std::string lower(std::string_view name)
{
    std::string out(name);
    for (char &c : out) if (c>='A' && c<='Z') c+=('a'-'A');
    return out;
}

bool matches(const std::vector<std::string> &names, std::string_view key)
{
    return std::binary_search(names.begin(),names.end(),lower(key));
}

// A script can change the party in the same dispatch that requests a new
// area. Stage the destination with that roster without changing the live
// party or its inventory until the new scene has loaded successfully.
struct ArrivalParty {
    const campaign::Snapshot &source;
    const campaign::AreaEffects &changes;
    std::size_t size() const
    {
        return changes.partyUpdate ? changes.partyUpdate->active.size() : source.party.size();
    }
    const campaign::Object &operator[](unsigned slot) const
    {
        if (changes.partyUpdate) return changes.partyUpdate->active.at(slot);
        return source.party.at(slot);
    }
};

bool actionSide(const world::Object &target, Vec3 feet)
{
    // The DAV camera and imported GFF orientation use +Y as forward.
    const float x=feet.x-target.feet.x, y=feet.y-target.feet.y;
    return std::sin(target.yaw)*x + std::cos(target.yaw)*y >= 0;
}
} // namespace

Session::Session(Files input) : files(std::move(input)), random(files.start.stream)
{
    if (files.party.party.empty() && !files.templates) throw std::runtime_error("NO CAMPAIGN HERO");
    if (files.party.seenLines) seen=std::move(*files.party.seenLines);
    if (files.tables) statistics.emplace(*files.tables);
    hostility=files.party.hostility;
    reserveSavedIds();
    if (files.effects) nextEffectId=files.effects->nextId;
    const auto id=files.saved ? files.saved->module :
        (files.createdInventory ? files.createdInventory->module : allocate());
    module=files.definition.instantiate(id);
    if (files.saved) files.saved->overlayLocals(module.id,module.locals);
    createMaps();
    if (files.templates) {
        beginGame();
        return;
    }
    if (inventory()) commands.restore(*inventory(),ticks);
    stage(files.start.resource,files.start.waypoint,{},world::unknown);
}

const Scene &Session::scene() const
{
    if (!current) throw std::logic_error("NO ACTIVE AREA");
    return *current;
}

void Session::say(const char *text)
{
    std::snprintf(notice,sizeof(notice),"%s",text);
    messageTicks=75;
}

void Session::reserveSavedIds()
{
    auto take=[&](unsigned id) {
        if (id==world::unknown || !reserved.insert(id).second)
            throw std::runtime_error("DUPLICATE SAVED OBJECT");
    };
    if (files.party.pool) {
        for (const auto &row : *files.party.pool) take(row.id);
    } else {
        for (const auto &row : files.party.party) take(row.id);
    }
    if (files.createdInventory) {
        if (files.saved) throw std::runtime_error("MIXED HERO SOURCES");
        const auto &items=*files.createdInventory;
        items.validateParty(files.party);
        take(items.module);
        take(items.area);
        take(items.party);
        for (const auto &entry : items.items) take(entry.first);
    }
    if (!files.saved) return;
    const auto &save=*files.saved;
    take(save.module);
    take(save.area);
    for (const auto &row : save.objects) take(row.id);
    for (const auto &region : save.maps) {
        take(region.id);
        for (const auto &pin : region.pins) take(pin.id);
    }
    if (save.inventory) {
        save.inventory->validateParty(files.party);
        // The party inventory has a live ID outside the area's saved
        // object list. Placed creatures in other areas must never reuse it.
        take(save.inventory->party);
        for (const auto &entry : save.inventory->items) take(entry.first);
        // A saved creature can refer to a loot placeable omitted from the
        // current area object list. Its handle must stay out of the free range.
        for (const auto &entry : save.inventory->holders)
            if (entry.second.bodyBagId!=world::unknown) reserved.insert(entry.second.bodyBagId);
    }
}

const campaign::Actor *Session::actor(unsigned id) const
{
    if (const auto *a=files.party.findActor(id)) return a;
    if (files.saved) if (const auto *a=files.saved->findActor(id)) return a;
    if (const auto *items=placedInventory()) {
        const auto row=items->templateActors.find(id);
        if (row!=items->templateActors.end()) return &row->second;
    }
    return nullptr;
}

const campaign::Inventory *Session::placedInventory() const
{
    if (!current) return nullptr;
    const auto &items=states.at(name()).equipment;
    return items ? &*items : nullptr;
}

const campaign::Inventory *Session::equipmentFor(unsigned id) const
{
    if (const auto *items=inventory(); items && items->holders.count(id)) return items;
    const auto *placed=placedInventory();
    return placed && placed->holders.count(id) ? placed : nullptr;
}

unsigned Session::allocate()
{
    nextId=campaign::previewObjectId(nextId,reserved);
    return nextId++;
}

std::string Session::name() const
{
    return std::string(active.text(active.objects.front().resource));
}

unsigned Session::live(unsigned index)
{
    auto &worldState=states.at(name());
    if (index==0) return worldState.id;
    const auto record=active.objects.at(index).record;
    if (const auto it=worldState.ids.find(record); it!=worldState.ids.end()) return it->second;
    const unsigned id=allocate();
    worldState.ids.emplace(record,id);
    return id;
}

void Session::stage(const std::string &key, const std::string &tag,
                    campaign::AreaEffects effects, unsigned owner)
{
    if (busy() || !world::resourceName(key) || !matches(files.rules.areas,key))
        throw std::runtime_error("UNKNOWN AREA");
    auto load=std::make_unique<Staging>();
    load->target=world::Area::read(files.areas(),key);
    if (!tag.empty()) {
        const auto *point=load->target.arrival({key,tag});
        if (!point) throw std::runtime_error("MISSING OR AMBIGUOUS WAYPOINT");
        load->entry=*point;
        load->waypoint=tag;
        load->overrideEntry=true;
    } else if (current) {
        throw std::runtime_error("EMPTY TRANSITION WAYPOINT");
    }
    load->owner=owner;
    load->effects=std::move(effects);
    auto selection=avatar;
    if (files.templates) {
        const auto &area=load->target;
        const ArrivalParty arrivals{files.party,load->effects};
        for (unsigned slot=1;slot<arrivals.size();++slot) {
            const auto &member=arrivals[slot];
            const auto rig=templateActorResource(member.tag);
            if (!files.hasScene(rig)) throw std::runtime_error("MISSING TRAVELING PARTY MODEL");
            const auto source=activeActorFor(area,member.tag);
            const auto record=source==world::unknown ? world::unknown : area.objects.at(source).record;
            selection.companions.push_back({files.scenes(rig),rig,record});
        }
        for (unsigned i=1;i<area.objects.size();++i) {
            const auto &o=area.objects[i];
            if (o.type!=world::Type::creature) continue;
            const auto local=placedActorResource(key,o.record);
            if (!local.empty() && files.hasScene(local)) {
                if (auto guest=placedEncounter(area,i,files.scenes(local),key))
                    selection.encounters.push_back(std::move(*guest));
                continue;
            }
            const auto rig=templateActorResource(area.text(o.tag));
            if (!files.hasScene(rig)) continue;
            if (auto guest=placedEncounter(area,i,files.scenes(rig)))
                selection.encounters.push_back(std::move(*guest));
        }
    }
    load->loader=std::make_unique<AreaLoader>(files.scenes(key),key,files.budget,std::move(selection));
    pending=std::move(load);
}

void Session::prepareActors(Staging &load,const std::string &resource,unsigned partySize)
{
    if (states.count(resource)) return;
    if (!current && files.createdInventory) load.savedArea=files.createdInventory->area;
    const auto raw=files.areaActors(resource);
    if (raw.empty()) return;
    const auto *items=inventory();
    if (!items) throw std::runtime_error("CREATURE TEMPLATES REQUIRE A PARTY INVENTORY");
    if (load.savedArea==world::unknown) load.savedArea=allocate();
    const auto &area=load.target;
    // The save's placement matches and already recruited members take
    // precedence. Never give a party member another copy of its gear.
    const ArrivalParty arrivals{files.party,load.effects};
    for (unsigned slot=1;slot<std::min<unsigned>(partySize,arrivals.size());++slot) {
        const auto &member=arrivals[slot];
        const auto i=activeActorFor(area,member.tag);
        if (i==world::unknown) continue;
        const auto found=std::find_if(load.savedIds.begin(),load.savedIds.end(),
            [&](const auto &entry) { return entry.second==member.id; });
        if (found==load.savedIds.end()) load.savedIds.emplace(area.objects[i].record,member.id);
    }
    const auto object=[&](unsigned index) {
        const auto record=area.objects.at(index).record;
        if (load.savedIds.count(record)) return world::unknown;
        const auto id=allocate();
        load.savedIds.emplace(record,id);
        return id;
    };
    load.equipment=campaign::templateInventory(raw,area,module.id,load.savedArea,items->party,
                                                object,[this] { return allocate(); });
}

bool Session::finish(Renderer &renderer)
{
    return finishTransition(&renderer);
}

void Session::refuseTransition()
{
    // Dropping the stage joins its loader. Keep the original conversation
    // and all of the source area's inventory, scripts and party bindings.
    pending.reset();
    ++totals.refused;
    say("COULD NOT ENTER AREA");
    refreshMenu();
}

bool Session::finishTransition(Renderer *renderer,checkpoint::Arrival *capture)
{
    if (!pending) throw std::logic_error("NO AREA LOAD");
    auto load=std::move(pending);
    std::unique_ptr<Scene> replacement;
    const auto allocationStart=nextId;
    try {
        // Reserve every ID staged in the source event before assigning
        // destination actors. The rejection path restores allocationStart.
        campaign::commitIssuedIds(load->effects,nextId);
        auto next=load->loader->take();
        // Bound rosters carry the exact party order and both weapon sets.
        // Verify before uploading anything or retiring the current scene.
        if (next.partyIdentity(0)) {
            const auto *items=inventory();
            const ArrivalParty arrivals{files.party,load->effects};
            if (!items || next.partySize()!=arrivals.size())
                throw std::runtime_error("SCENE PARTY SIZE OR INVENTORY MISMATCH");
            for (unsigned slot=0;slot<next.partySize();++slot) {
                const auto id=arrivals[slot].id;
                const auto holder=items->holders.find(id);
                const auto *identity=next.partyIdentity(slot);
                if (!identity || holder==items->holders.end() ||
                    !identity->matches(id,holder->second.activeSet,holder->second.equipped))
                    throw std::runtime_error("SCENE PARTY OR EQUIPMENT MISMATCH");
            }
        }
        if (const auto *title=files.rules.displayName(next.campaignArea,load->target.objects.front().record))
            next.campaignTitle=title->literal.empty() ? label(title->ref,{}) : title->literal;
        if (load->overrideEntry) {
            const auto &wp=load->entry;
            next.arrive({wp.feet.x,wp.feet.y,wp.feet.z},wp.yaw);
        }
        auto &area=load->target;
        if (files.saved && world::equal(area.text(area.objects.front().tag),files.saved->areaTag)) {
            const auto &stored=*files.saved;
            const auto matches=stored.match(area);
            const auto party=stored.partyPlacements(area,files.party,matches);
            load->savedArea=stored.area;
            // The scene converter used original placement coordinates. Bind
            // these before a live save changes a position or orientation.
            std::map<unsigned,unsigned> slots;
            for (unsigned i=1; i<area.objects.size(); ++i) {
                if (matches[i]!=world::unknown || party[i]!=world::unknown) {
                    const auto id=party[i]!=world::unknown ? party[i] : stored.objects.at(matches[i]).id;
                    if (!load->savedIds.emplace(area.objects[i].record,id).second)
                        throw std::runtime_error("DUPLICATE SAVED PLACEMENT");
                }
                if (files.start.placedActors) {
                    const auto slot=placedResidentFor(area,i,next.population);
                    if (slot!=world::unknown) slots.emplace(i,slot);
                }
            }
            // The template validator must see the installed, unmodified
            // ARE records, before saved script and appearance overrides.
            prepareActors(*load,next.campaignArea,next.arrivalPartySize());
            stored.applyPlacements(area,matches);
            for (const auto &[i,slot] : slots) {
                const auto &o=area.objects.at(i);
                auto &a=next.population.residents[slot].actor;
                a.spawn[0]=o.feet.x;
                a.spawn[1]=o.feet.y;
                a.spawn[2]=o.feet.z;
                a.yaw=o.yaw;
            }
        } else prepareActors(*load,next.campaignArea,next.arrivalPartySize());
        const auto found=states.find(next.campaignArea);
        if (found!=states.end()) {
            const auto &saved=found->second;
            for (auto &o : load->target.objects) {
                if (const auto it=saved.active.find(o.record); it!=saved.active.end()) o.active=it->second;
                if (const auto it=saved.states.find(o.record); it!=saved.states.end()) o.state=it->second;
                if (const auto it=saved.interactive.find(o.record); it!=saved.interactive.end()) o.interactive=it->second;
            }
        }
        std::vector<unsigned> nonBlocking;
        if (found!=states.end()) {
            for (const auto &[record,hp] : found->second.placeableHealth)
                if (hp.clearCollision) nonBlocking.push_back(record);
        }
        replacement=std::make_unique<Scene>(std::move(next),files.maxActors,
            files.start.placedActors ? &load->target : nullptr,nonBlocking);
        if (found!=states.end() && (!found->second.positions.empty() || !found->second.awakened.empty())) {
            Scene::ResidentPositions restore;
            Scene::ResidentWakes wakes;
            for (unsigned i=1;i<area.objects.size();++i) {
                const auto pos=found->second.positions.find(area.objects[i].record);
                const bool wake=found->second.awakened.count(area.objects[i].record);
                if (pos==found->second.positions.end() && !wake) continue;
                const auto slot=placedResidentFor(area,i,replacement->pack().population);
                if (slot==world::unknown) throw std::runtime_error("Missing returning actor");
                if (wake) wakes.push_back(slot);
                if (pos!=found->second.positions.end()) restore.push_back({slot,pos->second});
            }
            if (!replacement->applyChanges({},{},nullptr,nullptr,restore,wakes))
                throw std::runtime_error("Blocked returning actor");
        }
    } catch (const std::exception &) {
        // A bad file or blocked spawn does not retire the old graphics,
        // consume random input or partially apply script state.
        nextId=allocationStart;
        if (!current) throw;
        refuseTransition();
        return false;
    }
    const std::string &destination=replacement->pack().campaignArea;
    auto &state=states[destination];
    if (state.id==world::unknown) {
        state.id=load->savedArea==world::unknown ? allocate() : load->savedArea;
        state.ids=std::move(load->savedIds);
        state.equipment=std::move(load->equipment);
        if (files.saved && state.id==files.saved->area) {
            const auto &stored=*files.saved;
            for (const auto &[id,values] : stored.locals)
                if (id!=module.id && !persistent.count(id)) state.locals.emplace(id,values);
        }
    }
    // Replay retains the final staging buffers until all state checks
    // pass. Scene::upload consumes those buffers and must run only once.
    if (renderer) replacement->upload(*renderer);
    if (current) {
        talking.reset();
        // A transition may remove a follower from the pool and signal it
        // in the same script. Its inventory and locals now belong to the
        // area we are about to retire. Run those immediate callbacks here
        // after committing the roster, while the receiver is still bound.
        std::vector<campaign::Signal> departures;
        if (const auto &party=load->effects.partyUpdate) {
            auto &signals=load->effects.queued;
            for (auto it=signals.begin(); it!=signals.end();) {
                const auto stays=[&](const auto &m) { return m.id==it->recipient; };
                if (!it->delay && partySlot(it->recipient) &&
                    std::none_of(party->pool.begin(),party->pool.end(),stays)) {
                    departures.push_back(std::move(*it));
                    it=signals.erase(it);
                } else ++it;
            }
        }
        apply(load->owner,std::move(load->effects),std::move(load->commands));
        for (auto &signal : departures) {
            try {
                actorEvent(signal.recipient,std::move(signal.event));
            } catch (const std::runtime_error &error) {
                failure=error.what();
                ++totals.eventErrors;
            }
        }
        if (profile) leaveArea();
        ++totals.arrivals;
    }
    active=std::move(load->target);
    current=std::move(replacement);
    leaderDirection={};
    if (files.createdInventory && totals.loaded) {
        files.party.area=destination;
        files.createdInventory->area=files.party.areaId=state.id;
        for (unsigned slot=0;slot<renderedPartySize();++slot) {
            const auto foot=scene().partyFeet(slot);
            files.party.party[slot].position={foot.x,foot.y,foot.z};
        }
    }
    if (capture && profile && totals.loaded)
        checkpoint::captureEntry(*this,load->waypoint,*capture);
    activate();
    // Re-entering an area reconstructs its scene from the installed pack.
    // Weapon choice and statue changes belong to the actor across maps.
    auto restoreActor=[this](unsigned id) {
        if (files.effects && files.effects->byOwner.count(id)) refreshDeathController(id);
        const auto *items=equipmentFor(id);
        if (!items) return;
        const auto &holder=items->holders.at(id);
        if (const auto rig=animationActor(id)) {
            if (holder.statue) current->setStatue(*rig,true);
            if (holder.activeSet==1) current->setWeaponSet(*rig,1);
        }
    };
    for (const auto &[id,index] : instances) restoreActor(id);
    for (const auto &member : files.party.party) restoreActor(member.id);
    ++totals.loaded;
    messageTicks=0;
    if (profile) arrive();
    refreshMenu();
    return true;
}

campaign::AreaContext Session::context(unsigned owner)
{
    campaign::AreaContext c;
    const auto &state=states.at(name());
    c.owner.id=owner;
    c.area.id=state.id;
    c.module=module;
    populate(c);
    const auto restore=[&](campaign::ScriptObject &object) {
        if (auto it=persistent.find(object.id); it!=persistent.end()) object.locals=it->second.locals;
        if (const auto it=state.locals.find(object.id); it!=state.locals.end()) object.locals=it->second;
    };
    restore(c.owner);
    restore(c.area);
    campaign::bindInstance(c.area,active,active.objects.front());
    campaign::bindParty(c,files.party,[this](unsigned id) -> campaign::GroupMember {
        const auto it=instances.find(id);
        if (it!=instances.end()) {
            if (const auto *b=active.behavior(it->second))
                return {b->group,bool(b->overrideSet),bool(b->overrideValue)};
        }
        throw campaign::UnsupportedScript("No group for object");
    });
    c.savedActor=[this](unsigned id) { return actor(id); };
    if (selection) c.selected=*selection;
    c.immortal=[this](unsigned id) -> std::optional<bool> {
        if (auto *a=actor(id)) return a->immortal;
        return {};
    };
    if (files.saved || files.createdInventory || state.equipment) {
        c.hasAbility=[this](unsigned id, int ability) {
            const auto *a=actor(id);
            const auto *placed=placedInventory();
            if (!a || (a->saved.empty() && !files.templates &&
                       !(placed && placed->templateActors.count(id))))
                throw campaign::UnsupportedScript("Missing actor abilities");
            return std::find(a->abilities.begin(),a->abilities.end(),ability)!=a->abilities.end();
        };
        c.modalActive=[this](unsigned id, int ability) {
            const auto *a=actor(id);
            if (!a || !a->activeModals) throw campaign::UnsupportedScript("Missing saved modals");
            const auto &list=*a->activeModals;
            return std::find(list.begin(),list.end(),ability)!=list.end();
        };
    }
    c.canEnter=[this](const campaign::Transition &t) { return matches(files.rules.areas,t.area); };
    // The VM reports the number of words it actually consumed. The
    // temporary lookahead is discarded when the handler exits or throws.
    auto preview=random;
    c.random.reserve(32);
    for (unsigned n=0; n<32; ++n) c.random.push_back(preview.next());
    return c;
}

void Session::apply(unsigned owner, campaign::AreaEffects effects, Orders::Update edits)
{
    auto &state=states.at(name());
    if (effects.partyUpdate) moveFollowers(*effects.partyUpdate);
    const auto wakes=wakesToChange(effects);
    if ((!wakes.empty() || effects.state || !effects.placeableStates.empty() || !effects.placeableHealth.empty() ||
         !effects.activeChanges.empty() || !effects.positions.empty()) &&
        !current->applyChanges(actorsToChange(effects),objectsToChange(owner,effects),
                               nullptr,nullptr,positionsToChange(effects),wakes))
        throw std::logic_error("ACTIVATION CHANGED AFTER VALIDATION");
    for (const auto slot : wakes)
        for (const auto &[i,resident] : residents)
            if (resident==slot) state.awakened.insert(active.objects.at(i).record);
    for (const auto &[id,pos] : effects.positions)
        state.positions[active.objects.at(instances.at(id)).record]={pos.x,pos.y,pos.z};
    auto set=[&](unsigned index,int value) {
        auto &o=active.objects.at(index);
        state.states[o.record]=o.state=unsigned(value);
        ++totals.placeableChanges;
    };
    if (effects.placeableStates.empty() && effects.state) set(owner,*effects.state);
    for (const auto &[id,value] : effects.placeableStates) set(instances.at(id),value);
    for (const auto &[id,change] : effects.placeableHealth) {
        const auto record=active.objects.at(instances.at(id)).record;
        state.placeableHealth[record].merge(change);
    }
    for (const auto &[id,value] : effects.trapDetections) {
        const auto record=active.objects.at(instances.at(id)).record;
        if (value) state.trapDetections[record]=value;
        else state.trapDetections.erase(record);
    }
    if (effects.interactive) {
        auto &o=active.objects.at(owner);
        state.interactive[o.record]=o.interactive=unsigned(*effects.interactive);
    }
    campaign::commitIssuedIds(effects,nextId);
    auto update=[&](campaign::Inventory &items,const auto &flags,const auto &limits,
                    const campaign::InventoryChanges &changes,bool global) {
        for (auto id : changes.removedItems()) {
            tags.remove(items.items.at(id).tag,id);
            liveObjects.erase(id);
            if (global) persistent.erase(id);
            else state.locals.erase(id);
        }
        items.apply(flags,limits,changes);
        for (auto id : changes.addedItems()) {
            const auto &item=items.items.at(id);
            tags.add(item.tag,id);
            if (global) {
                auto &object=persistent[id];
                object.id=id;
                object.tag=item.tag;
                object.type=ScriptConst::OBJECT_TYPE_ITEM;
                object.active=true;
            }
        }
    };
    if (!effects.indestructible.empty() || !effects.capacities.empty() || !effects.inventoryChanges.empty()) {
        auto &items=files.saved ? files.saved->inventory.value() : files.createdInventory.value();
        update(items,effects.indestructible,effects.capacities,effects.inventoryChanges,true);
    }
    if (!effects.templateIndestructible.empty() || !effects.templateCapacities.empty() ||
        !effects.templateInventoryChanges.empty())
        update(state.equipment.value(),effects.templateIndestructible,effects.templateCapacities,
               effects.templateInventoryChanges,false);
    auto variables=[&](unsigned id) -> campaign::Locals & {
        if (id==module.id) return module.locals;
        liveObjects.erase(id);
        if (auto it=persistent.find(id); it!=persistent.end()) return it->second.locals;
        return state.locals[id];
    };
    for (const auto &op : effects.locals) variables(op.object).integers[lower(op.name)]=op.value;
    for (const auto &op : effects.objectLocals) variables(op.object).objects[lower(op.name)]=op.value;
    for (const auto &op : effects.reals) variables(op.object).reals[lower(op.name)]=op.value;
    for (const auto &op : effects.strings) variables(op.object).strings[lower(op.name)]=op.value;
    // JoinPartyInventory may transfer a personal balance. Apply it to the
    // original owner before moving the actor and equipment to the party.
    for (const auto &op : effects.moneyChanges) {
        if (op.shared) files.party.money=op.apply(*files.party.money);
        else {
            auto &global=files.saved ? files.saved->inventory.value() : files.createdInventory.value();
            auto &items=global.holders.count(op.actor) ? global : state.equipment.value();
            auto &gold=items.holders.at(op.actor).money;
            gold=op.apply(gold);
        }
    }
    for (const auto &[id,pos] : effects.bodyBags) state.bodyBags[id]=pos;
    for (const auto &[id,change] : effects.actorUpdates)
        if (change.decayDelayMs) state.decayDelays[id]=*change.decayDelayMs;
    if (effects.partyUpdate || !effects.actorUpdates.empty()) updateFollowers(effects);
    if (effects.requestAutoSave) ++totals.autosaveRequests;
    map.apply(effects.map,active.text(active.objects.front().tag));
    if (effects.hint) hint=effects.hint;
    hostility.apply(effects.groupChanges);
    progression.apply(effects);
    state.teams.apply(effects.teamChanges);
    if (files.rules.perception && (!effects.memberships.empty() || !effects.groupChanges.empty()))
        campaign::notifyPerception(state.perception,context(leaderId()),effects);
    state.perception.apply(effects.perception);
    // Keep area sound switch state separate from one-shot requests. No
    // playback device is opened by the portable campaign interpreter.
    for (const auto &change : effects.audio) state.audio[{change.kind,change.tag}]=change.value;
    state.atmosphere.apply(effects.atmosphere,effects.resetAtmosphere);
    totals.soundRequests+=unsigned(effects.soundSets.size()+effects.positionalSounds.size());
    if (effects.timeBeforeDecay) decayMs=effects.timeBeforeDecay;
    if (!effects.applications.empty() || !effects.removals.empty()) {
        files.effects->applyChanges(effects.applications,effects.removals);
        applyVolumes(effects);
        totals.effectApplications+=unsigned(effects.applications.size());
        totals.effectRemovals+=unsigned(effects.removals.size());
    }
    totals.damageIndicators+=unsigned(effects.damageIndicators.size());
    combat.apply(effects.combat);
    totals.combatTransitions+=unsigned(effects.combatTransitions.size());
    for (auto id : edits.interrupted) {
        releaseHeld(id,true);
        if (const auto *attack=combat.find(id); attack && attack->current) combat.finish(id);
        if (const auto actor=animationActor(id)) {
            // A hard command clear can interrupt ExecuteEffect without
            // advancing its recovery stage. Preserve any script statue.
            current->pauseMotion(*actor,false);
            current->stopMotion(*actor);
        }
    }
    commands.commit(std::move(edits));
    applyProjectiles(effects);
    updatePostures(effects);
    if (effects.requestedGameMode) nextMode=effects.requestedGameMode;
    for (int request : effects.queuedGameModes) modeRequests.push_back(request);
    applyDeath(effects);
    for (unsigned store : effects.openStores) storeRequests.push_back(store);
    totals.storeRequests+=unsigned(effects.openStores.size());
    if (effects.pause) {
        if (*effects.pause) pause();
        else if (menu==Menu::pause) {
            panel.close();
            menu=Menu::none;
        }
    }
    // A level-up can temporarily reset health to the worksheet minimum.
    // Only the committed change is a drop, never the intermediate writes.
    std::map<unsigned,std::pair<float,float>> health;
    for (const auto &op : effects.propertyChanges)
        if (op.id==ScriptConst::PROPERTY_DEPLETABLE_HEALTH)
            health.try_emplace(op.owner,op.previous.current,op.next.current).first->second.second=op.next.current;
    for (const auto &entry : health) {
        const auto [before,after]=entry.second;
        if (before>after) {
            ++totals.healthDrops;
            totals.healthLost+=before-after;
        }
    }
    if (statistics) statistics->apply(effects.propertyChanges);
    for (const auto &[id,value] : effects.plotGivers) state.plotGivers[id]=value;
    livePlots.apply(effects.plotChanges,&files.plots);
    totals.plotChanges+=unsigned(effects.plotChanges.size());
    seen.insert(effects.seenLines.begin(),effects.seenLines.end());
    if (talking && talking->cursor.ambient()) {
        const auto actor=talking->speaker;
        for (auto id : effects.clearAmbient)
            if (id==~0u || id==actor) { talking.reset(); break; }
    }
    if (effects.beginDialog) requestedDialog=std::move(effects.beginDialog);
    for (const auto &[id,value] : effects.interactionChanges) {
        if (files.party.findActor(id)) partyInteraction[id]=value;
        if (!instances.count(id)) continue;
        auto &o=active.objects.at(instances.at(id));
        state.interactive[o.record]=o.interactive=value;
    }
    for (const auto &[id,value] : effects.activeChanges) {
        const auto found=instances.find(id);
        if (found==instances.end()) {
            // The party edit already parked this travelling actor and its
            // equipment. Preserve deactivation on any previous area visit
            // that registered its original placement under the same ID.
            for (auto &[area,history] : states)
                for (const auto &[record,object] : history.ids)
                    if (object==id) history.active[record]=value;
            continue;
        }
        auto &o=active.objects.at(found->second);
        state.active[o.record]=o.active=value;
        liveObjects.erase(id);
    }
    if (effects.floatSeed) floatSeed=*effects.floatSeed;
    if (effects.nextEffectId) nextEffectId=*effects.nextEffectId;
    for (auto &link : effects.minimapLinks) minimapLinks.push_back(std::move(link));
    if (effects.nextCombatRandom) visual.state=*effects.nextCombatRandom;
    if (effects.partyPickerStatus) pickerStatus=*effects.partyPickerStatus;
    picker=picker || effects.showPartyPicker;
    for (auto &request : effects.popups) requests.push_back(std::move(request));
    for (const auto &caption : effects.floating)
        if (caption.object==controlled() && !caption.text.empty()) say(caption.text.c_str());
    for (auto &event : effects.queued) {
        const auto delta=std::uint64_t(std::ceil(double(event.delay)*30.0));
        posted.emplace(ticks+std::max<std::uint64_t>(1,delta),std::move(event));
    }
    totals.instructions+=effects.instructions;
    totals.skippedCutscenes+=unsigned(effects.skippedCutscenes.size());
    for (unsigned i=0; i<effects.randomConsumed; ++i) random.next();
    totals.randomWords+=effects.randomConsumed;
    if (!requestedDialog) refreshMenu();
}

bool Session::offered(const world::Object &object, unsigned slot) const
{
    return object.type==world::Type::placeable && object.active && object.interactive &&
           object.script && files.rules.action(object,slot)!=ScriptConst::PLACEABLE_ACTION_INVALID;
}

Session::Target Session::measure(unsigned index) const
{
    const auto &o=active.objects.at(index);
    const auto source=body(controlled());
    if (!source) return {index,0,false,false};
    const auto feet=source->feet;
    auto location=lootPosition(index);
    if (!location) location=speakerPosition(index);
    const auto target=location.value_or(Vec3{o.feet.x,o.feet.y,o.feet.z});
    const Vec3 delta{target.x-feet.x,target.y-feet.y,target.z-feet.z};
    const float xy=std::hypot(delta.x,delta.y);
    const float d=std::hypot(xy,delta.z);
    // CCPlaceable's no-patch ring spot clamps the actor's horizontal
    // distance to 4 * PersonalSpace at the placeable's elevation. Only
    // accept an already reached spot. Do not teleport to a nearby door.
    const float ring=std::min(xy,source->radius*4);
    const bool reached=d<=1.f || d<=ring || (xy<=ring && std::abs(delta.z)<1.e-6f);
    if (!reached) return {index,d,false,false};
    // Static occluders on the floor can immediately hit a feet-to-feet
    // ray. Test the torso segment at each endpoint instead.
    const Vec3 start{feet.x,feet.y,feet.z+source->height*.5f};
    const auto resident=residents.find(index);
    const auto slot=resident==residents.end() ? world::unknown : resident->second;
    return {index,d,true,scene().interactionVisible(start,delta,o.record,slot,source->placement())};
}

std::optional<Session::Target> Session::nearest() const
{
    std::optional<Target> found;
    if (busy() || !current) return found;
    for (unsigned i=1; i<active.objects.size(); ++i) {
        const auto &o=active.objects[i];
        if (!offered(o,0) && !lootPosition(i) && !talks(i)) continue;
        auto t=measure(i);
        if (!found || (t.visible && !found->visible) ||
            (found->visible==t.visible && t.distance<found->distance)) found=t;
    }
    return found;
}

bool Session::use(unsigned index, unsigned slot)
{
    if (busy() || paused() || !current || index>=active.objects.size()) return false;
    const auto &o=active.objects[index];
    const bool loot=slot==0 && lootPosition(index).has_value();
    const bool speak=slot==0 && !loot && talks(index);
    if (!loot && !speak && !offered(o,slot)) return false;
    const auto t=measure(index);
    if (!t.inReach || !t.visible) {
        say(t.inReach ? "VIEW BLOCKED" : "MOVE CLOSER");
        return false;
    }
    try {
        if (loot) return takeLoot(index);
        if (speak) return startConversation(index);
        const auto id=live(index);
        auto input=context(id);
        const auto order=files.rules.order(o,id,input.controlled,slot);
        if (order.command!=ScriptConst::COMMAND_TYPE_USE_OBJECT) {
            say("ACTION NEEDS COMBAT");
            return false;
        }
        ++totals.orders;
        const auto feet=scene().partyFeet(partySlot(input.controlled).value_or(0));
        auto effects=files.rules.arrive(active,o,std::move(input),order,actionSide(o,feet));
        if (!effects) { say("ACTION NO LONGER AVAILABLE"); return false; }
        if (!effects->transition) say(effects->queued.empty() ? "INTERACTION" : "CAMPAIGN EVENT PENDING");
        return dispatch(index,std::move(*effects));
    } catch (const campaign::UnsupportedScript &error) {
        failure=error.what();
        say("SCRIPT COMMAND NOT AVAILABLE");
    } catch (const std::runtime_error &error) {
        failure=error.what();
        say("ACTION COULD NOT BE COMPLETED");
    }
    ++totals.refused;
    return false;
}

void Session::tick(Input controls, Physics::Clock clock)
{
    if (busy() || paused() || !current) return;
    if (messageTicks) --messageTicks;
    ++ticks;
    // The VM sees the pre-request mode for the rest of the current frame.
    if (nextMode || !modeRequests.empty()) {
        const int requested=nextMode ? *nextMode : modeRequests.front();
        if (nextMode) nextMode.reset();
        else modeRequests.pop_front();
        if (requested!=ScriptConst::GM_INVALID && requested!=gameMode) {
            // GameModeController::SwitchMode delivers the module callback
            // synchronously before any creature advances in the new mode.
            try {
                setAreaMode(requested);
            } catch (const std::runtime_error &error) {
                failure=error.what();
                ++totals.eventErrors;
                say("CAMPAIGN MODE CHANGE UNAVAILABLE");
            }
            if (busy() || paused()) return;
        }
    }
    if (gameMode==ScriptConst::GM_DEAD) {
        // Capture can resume via the module's DEATH_RES_PARTY handler.
        // No free movement, AI or regeneration while choosing a save.
        deliver();
        refreshMenu();
        return;
    }
    combat.tickCooldowns(1.f/30);
    // Adjacent floor differences of the 30 Hz clock sum to exactly
    // 1000 ms per second, including when frames are skipped.
    if (files.effects) {
        try {
            const auto due=files.effects->advance(ticks%3==0 ? 34 : 33,[&](unsigned id) {
                return instances.count(id) || files.party.findActor(id) || id==states.at(name()).id;
            });
            updateVolumes();
            if (!due.empty()) {
                dispatch(world::unknown,files.rules.scripts.expire(context(leaderId()),due));
                if (busy() || paused() || requestedDialog) return;
            }
        } catch (const std::runtime_error &error) {
            failure=error.what();
            ++totals.eventErrors;
            say("CAMPAIGN EFFECT UNAVAILABLE");
        }
    }
    if (requestedDialog) {
        // The original mode change takes effect after the calling
        // script returns. Keep the new turn out of that transaction.
        auto request=std::exchange(requestedDialog,std::nullopt);
        try {
            converse({request->speaker,request->target,campaign::Conversation(request->graph)},{});
            ++totals.conversations;
        } catch (const std::runtime_error &error) {
            failure=error.what();
            ++totals.eventErrors;
            say("COULD NOT START DIALOGUE");
        }
        refreshMenu();
        if (busy() || paused() || requestedDialog) return;
    }
    deliver();
    if (busy() || paused() || requestedDialog) return;
    // The scene's lead capsule stays in slot zero. Commands for that
    // actor must not consume the selected companion's stick movement.
    const auto direct=controlled();
    const auto member=partySlot(direct).value_or(0);
    if (files.effects && (files.effects->flags(direct)&ScriptConst::EFFECT_FLAG_DISABLE_INPUT)) {
        // Keep camera and party-selection input while the actor is disabled.
        // A stick deflection must not cancel an earlier queued command.
        controls.right=controls.forward=0;
        controls.inspect=controls.reset=controls.order=false;
        controls.face.reset();
    }
    Input autonomous;
    advanceCommands(controls,member?autonomous:controls);
    if (busy() || paused() || requestedDialog) return;
    if (member) {
        const auto found=commands.actors.find(direct);
        const auto *order=found!=commands.actors.end() && found->second.action ?
            &*found->second.action : nullptr;
        if (canSelectParty(direct) && direct==controlled() && member<current->partySize()) {
            const float speed=std::hypot(controls.right,controls.forward);
            if (speed>.001f && (!order || (!order->protectedAction && !order->command.isStatic))) {
                const float angle=std::atan2(controls.right,controls.forward)+scene().heading();
                const float rate=files.effects ? files.effects->movementSpeedMultiplier(direct) : 1.f;
                const float stride=std::min(1.f,speed)*Scene::stepDistance*std::max(0.f,rate);
                current->movePartyMember(member,std::sin(angle)*stride,std::cos(angle)*stride);
            } else if (!order || !order->moving) current->movePartyMember(member,0,0);
        }
        controls.right=autonomous.right;
        controls.forward=autonomous.forward;
        controls.face=autonomous.face;
    }
    current->focusParty(partySlot(controlled()).value_or(0));
    if (incapacitated(leaderId())) {
        // A downed actor may finish a scripted sequence, but cannot walk,
        // issue formation orders or interact through the direct controls.
        controls.right=controls.forward=0;
        if (direct==leaderId()) controls.inspect=controls.order=false;
        controls.reset=false;
        controls.face.reset();
        leaderTurn.reset();
    } else if (leaderTurn) {
        if (!controls.face) controls.face=leaderTurn;
        if (std::abs(std::remainder(*leaderTurn-scene().leaderFacing(),6.28318530718f))<.001f ||
            std::hypot(controls.forward,controls.right)>.001f)
            leaderTurn.reset();
    }
    const bool interact=controls.inspect;
    controls.inspect=false;
    const auto start=current->physics().feet();
    const float rate=files.effects ? files.effects->movementSpeedMultiplier(leaderId()) : 1.f;
    current->tick(controls,clock,rate);
    const auto finish=current->physics().feet();
    const auto dx=finish.x-start.x, dy=finish.y-start.y;
    const auto step=std::hypot(dx,dy);
    leaderDirection=step>.0001f ? Vec3{dx/step,dy/step,0} : Vec3{};
    advanceMissiles();
    advanceHeartbeats();
    advancePerception();
    advanceRegeneration();
    crossings();
    if (interact && !busy() && !paused() && !requestedDialog) {
        if (const auto t=nearest()) use(t->index);
        else say("NO INTERACTIVE OBJECT HERE");
    }
}

void Session::prepare(Frame &frame,unsigned width,unsigned height,float fraction)
{
    if (!current) throw std::logic_error("NO ACTIVE AREA");
    current->prepare(frame,width,height,fraction);
}
} // namespace dao::vita::adventure
