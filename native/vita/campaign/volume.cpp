#include "volume.h"
#include "worksheets.h"
#include "Game/ScriptConstants.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace dao::vita::campaign {
namespace {
float parameter(const Worksheets &tables,int row,unsigned column)
{
    const auto value=tables.number(0x60,row,column);
    if (!value) throw UnsupportedScript("Missing area-effect shape parameter");
    float result;
    std::memcpy(&result,&*value,sizeof(result));
    if (!std::isfinite(result) || result<0.f)
        throw UnsupportedScript("Invalid area-effect shape parameter");
    return result;
}
float square(float v) { return v*v; }
float distanceSquared(ScriptVector a,ScriptVector b)
{
    return square(a.x-b.x)+square(a.y-b.y)+square(a.z-b.z);
}
bool meets(ScriptVector p,ScriptVector a,ScriptVector b,float radius)
{
    const ScriptVector edge{b.x-a.x,b.y-a.y,b.z-a.z};
    const float length=distanceSquared(a,b);
    const float along=(p.x-a.x)*edge.x+(p.y-a.y)*edge.y+(p.z-a.z)*edge.z;
    const float t=length>0 ? std::clamp(along/length,0.f,1.f) : 0;
    return distanceSquared(p,{a.x+edge.x*t,a.y+edge.y*t,a.z+edge.z*t})<=square(radius);
}
} // namespace

// FilterOrGetObjectsInShape uses the target's personal space in the XY
// plane. A volume trigger instead uses the 3D position alone.
bool intersectsShape(const ScriptLocation &at,int shape,float angleOrRadius,float reach,
                     ScriptVector point,float space)
{
    const ScriptVector p{point.x-at.position.x,point.y-at.position.y,0};
    if (shape==ScriptConst::SHAPE_SPHERE)
        return square(p.x)+square(p.y)<=square(angleOrRadius+space);
    if (shape!=ScriptConst::SHAPE_CONE || angleOrRadius<0 || angleOrRadius>180 ||
        square(p.x)+square(p.y)>square(reach+space)) return false;
    const auto heading=at.direction().angle();
    auto end=[&](float angle) {
        const auto d=ScriptVector::fromAngle(angle);
        return ScriptVector{reach*d.x,reach*d.y,0};
    };
    const auto left=end(heading+.5f*angleOrRadius),right=end(heading-.5f*angleOrRadius);
    const auto cross=[&](ScriptVector v) { return double(p.x)*v.y-double(p.y)*v.x; };
    return (cross(right)<0 && cross(left)>0) || meets(p,{},left,space) || meets(p,{},right,space);
}

AbilityVolume AbilityVolume::create(const EffectApplication &op,const AreaContext &ctx)
{
    const auto &e=op.effect;
    if (e.type!=5 || e.objects.empty() || e.objects.front()==~0u ||
        e.integers.empty() || !ctx.worksheets)
        throw UnsupportedScript("Missing area-effect definition");
    AbilityVolume volume;
    volume.object.id=e.objects.front();
    volume.object.active=true;
    volume.object.type=ScriptConst::OBJECT_TYPE_AREAOFEFFECTOBJECT;
    volume.effect=e.id;
    volume.holder=op.target;
    volume.creator=e.creator==ctx.area.id ? ~0u : e.creator;
    volume.row=e.integers.front();
    volume.ability=e.ability;
    if (!e.strings.empty()) volume.handler=e.strings.front();
    if (volume.holder==ctx.area.id) {
        if (e.vectors.size()<2) throw UnsupportedScript("Missing fixed area-effect position");
        volume.at={ctx.area.id,e.vectors[0],e.vectors[1]};
    } else {
        auto position=ctx.location ? ctx.location(op.target) : std::nullopt;
        if (!position || position->area!=ctx.area.id)
            throw UnsupportedScript("Missing area-effect carrier");
        volume.at=*position;
    }
    const auto &tables=*ctx.worksheets;
    volume.object.tag=tables.text(0x60,volume.row,0xb49ca166);
    const auto shape=tables.text(0x60,volume.row,0x4de70e62);
    if (shape=="C") volume.radius=parameter(tables,volume.row,0xae283c02);
    else if (shape=="R") {
        volume.rectangular=true;
        volume.width=parameter(tables,volume.row,0xe2a7d62f);
        volume.length=parameter(tables,volume.row,0xf8aa73dd);
        volume.radius=std::sqrt(square(.5f*volume.width)+square(.5f*volume.length));
    } else throw UnsupportedScript("Unknown area-effect shape");
    return volume;
}

bool AbilityVolume::live(const ActiveEffects &effects) const
{
    const auto owner=effects.byOwner.find(holder);
    return owner!=effects.byOwner.end() && std::any_of(owner->second.begin(),owner->second.end(),
        [&](const auto &e) {
            return e.id==effect && e.type==5 && !e.invalid && !e.objects.empty() && e.objects[0]==object.id;
        });
}

bool AbilityVolume::contains(ScriptVector point) const
{
    if (distanceSquared(point,at.position)>square(radius)) return false;
    if (!rectangular) return true;
    // Local X spans length, local Y spans width. Local +Y points along
    // the authored forward vector, not the character's movement delta.
    auto forward=at.direction();
    forward.z=0;
    forward=forward.normalized();
    const float dx=point.x-at.position.x,dy=point.y-at.position.y;
    return std::abs(dx*forward.x+dy*forward.y)<=width*.5f &&
           std::abs(dx*forward.y-dy*forward.x)<=length*.5f;
}

std::vector<AreaEvent> AbilityVolume::update(ScriptLocation destination,
        const std::vector<std::pair<unsigned,ScriptVector>> &actors)
{
    const auto previous=at.position;
    at=destination;
    std::vector<AreaEvent> notifications;
    auto notify=[&](int type,unsigned actor) {
        if (!handler.empty()) notifications.push_back({type,creator,{ability},actor,{object.id}});
    };
    std::vector<unsigned> next;
    for (const auto &[id,position] : actors) {
        const bool inside=contains(position);
        bool present=std::find(members.begin(),members.end(),id)!=members.end();
        // A moving sphere can cross a stationary creature entirely within
        // one tick. PC ScanCreatures emits an enter followed by an exit.
        if (!initial && !rectangular && !present && !inside && !(at.position==previous) &&
            distanceSquared(position,previous)>square(radius) && meets(position,previous,at.position,radius)) {
            notify(ScriptConst::EVENT_TYPE_ENTER,id);
            present=true;
        }
        if (inside) next.push_back(id);
        if (inside!=present) notify(inside ? ScriptConst::EVENT_TYPE_ENTER : ScriptConst::EVENT_TYPE_EXIT,id);
    }
    members.swap(next);
    if (initial) notify(ScriptConst::EVENT_TYPE_AOE_HEARTBEAT,~0u);
    initial=false;
    return notifications;
}
} // namespace dao::vita::campaign
