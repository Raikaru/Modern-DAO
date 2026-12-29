#include "session.h"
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

float readProperty(const campaign::Snapshot &party, unsigned actor, int id, int mode)
{
    for (const auto &member : party.party) if (member.id==actor)
        for (const auto &p : member.properties) if (p.id==id) {
            switch (mode) {
            case ScriptConst::PROPERTY_VALUE_TOTAL: return p.total;
            case ScriptConst::PROPERTY_VALUE_BASE: return p.base;
            case ScriptConst::PROPERTY_VALUE_MODIFIER: return p.modifier;
            case ScriptConst::PROPERTY_VALUE_CURRENT: return p.current;
            }
        }
    throw campaign::UnsupportedScript("Missing saved property");
}

bool activeAbility(const campaign::Snapshot &party, unsigned actor, int ability)
{
    for (const auto &member : party.party) if (member.id==actor && member.activeModals) {
        const auto &active=*member.activeModals;
        return std::find(active.begin(),active.end(),ability)!=active.end();
    }
    throw campaign::UnsupportedScript("Missing saved modal abilities");
}

bool actionSide(const world::Object &target, Vec3 feet)
{
    // The DAV camera and imported GFF orientation use +Y as forward.
    const float x=feet.x-target.feet.x, y=feet.y-target.feet.y;
    return std::sin(target.yaw)*x + std::cos(target.yaw)*y >= 0;
}
} // namespace

Session::Session(Files input) : files(std::move(input)), random(files.start.stream)
{
    if (files.party.party.empty()) throw std::runtime_error("NO CAMPAIGN HERO");
    module.id=allocate();
    module.type=ScriptConst::OBJECT_TYPE_MODULE;
    module.active=true;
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

unsigned Session::allocate()
{
    for (;;) {
        if (nextId==world::unknown) throw std::overflow_error("OUT OF OBJECT IDS");
        const unsigned id=nextId++;
        if (std::none_of(files.party.party.begin(),files.party.party.end(),
                         [id](const auto &actor) { return actor.id==id; })) return id;
    }
}

std::string Session::name() const
{
    return std::string(active.text(active.objects.front().resource));
}

unsigned Session::live(unsigned index)
{
    auto &worldState=states.at(name());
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
    load->target=world::Area::read(files.directory+"/areas",key);
    if (!tag.empty()) {
        const auto *point=load->target.arrival({key,tag});
        if (!point) throw std::runtime_error("MISSING OR AMBIGUOUS WAYPOINT");
        load->entry=*point;
        load->overrideEntry=true;
    } else if (current) {
        throw std::runtime_error("EMPTY TRANSITION WAYPOINT");
    }
    load->owner=owner;
    load->effects=std::move(effects);
    load->loader=std::make_unique<AreaLoader>(files.directory+"/scenes",key,files.budget);
    pending=std::move(load);
}

bool Session::finish(Renderer &renderer)
{
    if (!pending) throw std::logic_error("NO AREA LOAD");
    auto load=std::move(pending);
    std::unique_ptr<Scene> replacement;
    try {
        auto next=load->loader->take();
        if (load->overrideEntry) {
            const auto &wp=load->entry;
            auto &h=next.header;
            h.spawn[0]=wp.feet.x;
            h.spawn[1]=wp.feet.y;
            h.spawn[2]=wp.feet.z;
            h.yaw=wp.yaw;
        }
        replacement=std::make_unique<Scene>(std::move(next));
    } catch (const std::exception &) {
        // A bad file or blocked spawn does not retire the old graphics,
        // consume random input or partially apply script state.
        if (!current) throw;
        ++totals.refused;
        say("COULD NOT ENTER AREA");
        return false;
    }
    const std::string &destination=replacement->pack().campaignArea;
    auto &state=states[destination];
    if (state.id==world::unknown) state.id=allocate();
    replacement->upload(renderer);
    if (current) {
        apply(load->owner,std::move(load->effects));
        ++totals.arrivals;
    }
    active=std::move(load->target);
    for (auto &o : active.objects)
        if (const auto it=state.states.find(o.record); it!=state.states.end()) o.state=it->second;
    current=std::move(replacement);
    ++totals.loaded;
    messageTicks=0;
    return true;
}

campaign::AreaContext Session::context(unsigned owner)
{
    campaign::AreaContext c;
    const auto &state=states.at(name());
    c.owner.id=owner;
    c.area.id=state.id;
    c.module=module;
    const auto restore=[&](campaign::ScriptObject &object) {
        if (const auto it=state.locals.find(object.id); it!=state.locals.end()) object.locals=it->second;
    };
    restore(c.owner);
    restore(c.area);
    for (const auto &a : files.party.party) c.party.push_back({a.id,a.tag});
    c.hero=c.controlled=c.leader=files.party.party.front().id;
    c.selected.push_back(c.hero);
    c.property=[this](unsigned actor,int id,int mode) {return readProperty(files.party,actor,id,mode);};
    c.modalActive=[this](unsigned actor,int id) {return activeAbility(files.party,actor,id);};
    c.canEnter=[this](const campaign::Transition &t) { return matches(files.rules.areas,t.area); };
    // The VM reports the number of words it actually consumed. The
    // temporary lookahead is discarded when the handler exits or throws.
    auto preview=random;
    c.random.reserve(32);
    for (unsigned n=0; n<32; ++n) c.random.push_back(preview.next());
    return c;
}

void Session::apply(unsigned owner, campaign::AreaEffects effects)
{
    auto &state=states.at(name());
    if (effects.state) {
        auto &o=active.objects.at(owner);
        o.state=unsigned(*effects.state);
        state.states[o.record]=o.state;
    }
    for (const auto &change : effects.locals) {
        auto &vars=change.object==module.id ? module.locals : state.locals[change.object];
        vars.integers[lower(change.name)]=change.value;
    }
    for (auto &event : effects.queued) posted.push_back(std::move(event));
    totals.instructions+=effects.instructions;
    for (unsigned i=0; i<effects.randomConsumed; ++i) random.next();
    totals.randomWords+=effects.randomConsumed;
}

bool Session::offered(const world::Object &object, unsigned slot) const
{
    return object.type==world::Type::placeable && object.active && object.interactive &&
           object.script && files.rules.action(object,slot)!=ScriptConst::PLACEABLE_ACTION_INVALID;
}

Session::Target Session::measure(unsigned index) const
{
    const auto &o=active.objects.at(index);
    const auto &physics=scene().physics();
    const auto feet=physics.feet();
    const Vec3 delta{o.feet.x-feet.x,o.feet.y-feet.y,o.feet.z-feet.z};
    const float xy=std::hypot(delta.x,delta.y);
    const float d=std::hypot(xy,delta.z);
    // CCPlaceable's no-patch ring spot clamps the actor's horizontal
    // distance to 4 * PersonalSpace at the placeable's elevation. Only
    // accept an already reached spot. Do not teleport to a nearby door.
    const auto &hero=scene().pack().header;
    const float ring=std::min(xy,hero.radius*4);
    const bool reached=d<=1.f || d<=ring || (xy<=ring && std::abs(delta.z)<1.e-6f);
    if (!reached) return {index,d,false,false};
    // Static occluders on the floor can immediately hit a feet-to-feet
    // ray. Test the torso segment at each endpoint instead.
    const Vec3 start{feet.x,feet.y,feet.z+hero.height*.5f};
    const auto hit=physics.ray(start,delta);
    return {index,d,true,!hit || hit->distance>=d};
}

std::optional<Session::Target> Session::nearest() const
{
    std::optional<Target> found;
    if (busy() || !current) return found;
    for (unsigned i=1; i<active.objects.size(); ++i) {
        const auto &o=active.objects[i];
        if (!offered(o,0)) continue;
        auto t=measure(i);
        if (!found || (t.visible && !found->visible) ||
            (found->visible==t.visible && t.distance<found->distance)) found=t;
    }
    return found;
}

bool Session::use(unsigned index, unsigned slot)
{
    if (busy() || !current || index>=active.objects.size()) return false;
    const auto &o=active.objects[index];
    if (!offered(o,slot)) return false;
    const auto t=measure(index);
    if (!t.inReach || !t.visible) {
        say(t.inReach ? "VIEW BLOCKED" : "MOVE CLOSER");
        return false;
    }
    try {
        const auto id=live(index);
        const auto order=files.rules.order(o,id,files.party.party.front().id,slot);
        if (order.command!=ScriptConst::COMMAND_TYPE_USE_OBJECT) {
            say("ACTION NEEDS COMBAT");
            return false;
        }
        ++totals.orders;
        auto effects=files.rules.arrive(active,o,context(id),order,actionSide(o,scene().physics().feet()));
        if (!effects) { say("ACTION NO LONGER AVAILABLE"); return false; }
        if (effects->transition) {
            const auto request=*effects->transition;
            if (request.source!=id) throw std::runtime_error("BAD TRANSITION SOURCE");
            stage(lower(request.area),request.waypoint,std::move(*effects),index);
            return true;
        }
        say(effects->queued.empty() ? "INTERACTION" : "CAMPAIGN EVENT PENDING");
        apply(index,std::move(*effects));
        return true;
    } catch (const campaign::UnsupportedScript &) {
        say("SCRIPT COMMAND NOT AVAILABLE");
    } catch (const std::runtime_error &) {
        say("ACTION COULD NOT BE COMPLETED");
    }
    ++totals.refused;
    return false;
}

void Session::tick(Input controls)
{
    if (busy() || !current) return;
    if (messageTicks) --messageTicks;
    const bool interact=controls.inspect;
    controls.inspect=false;
    current->tick(controls);
    if (interact) {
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
