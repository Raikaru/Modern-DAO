#include "location_commands.h"
#include "area.h"
#include "CVirtualMachine.h"

#include <cmath>

namespace dao::vita::campaign {
std::optional<ScriptLocation> AreaContext::currentLocation(unsigned id, const AreaEffects &pending) const
{
    if (id == ~0u) return std::nullopt;
    if (!location) throw UnsupportedScript("Missing object location lookup");
    auto result = location(id);
    if (!result) return std::nullopt;
    for (auto it=pending.positions.rbegin();it!=pending.positions.rend();++it)
        if (it->first == id) { result->position = it->second; break; }
    for (auto it=pending.facings.rbegin();it!=pending.facings.rend();++it)
        if (it->first == id) {
            result->orientation = it->second;
            result->orientationKnown = true;
            break;
        }
    return result;
}

float ScriptVector::magnitude() const { return std::sqrt(x*x + y*y + z*z); }

ScriptVector ScriptVector::normalized() const
{
    // Same short-vector fallback as NormalizeXYZ in the PC engine.
    const float square = x*x + y*y + z*z;
    if (square <= 0.000001f) return {1,0,0};
    const float scale = 1.f / std::sqrt(square);
    return {x*scale,y*scale,z*scale};
}

float ScriptVector::angle(bool flipY) const
{
    return std::atan2(-x,flipY ? -y : y) * (180.f / 3.14159f);
}

ScriptVector ScriptVector::fromAngle(float degrees, bool flipY)
{
    // Vector3::FromAngle and the script LOCATION commands use the
    // same degrees-to-radians constant but opposite Y conventions.
    const float radians = float(-degrees * 0.017453279346227646);
    const float y = std::cos(radians);
    return {std::sin(radians),flipY ? -y : y,0};
}

ScriptLocation ScriptLocation::placed(unsigned area, ScriptVector position, float yaw)
{
    return {area,position,{std::sin(yaw),std::cos(yaw),0}};
}

ScriptLocation ScriptLocation::rotated(unsigned area, ScriptVector position, std::array<float,4> q)
{
    // CCObject loads Quaternion::GetYAxis. Keep pitch for sloped objects.
    auto [x,y,z,w] = q;
    return {area,position,{2.f*(x*y - w*z),1.f - 2.f*(x*x + z*z),2.f*(z*y + x*w)}};
}

ScriptVector ScriptLocation::direction() const
{
    if (!orientationKnown) throw UnsupportedScript("Missing object orientation");
    return orientation;
}

bool ScriptLocation::valid(unsigned loadedArea) const
{
    return area != ~0u && area == loadedArea &&
           (!(position == ScriptVector{}) || direction().magnitude() != 0.f);
}

bool ScriptLocation::operator==(const ScriptLocation &other) const
{
    return this == &other || (area == other.area && position == other.position && direction() == other.direction());
}

namespace detail {
namespace {
enum LocationCommand {
    GetFacing = 17, GetPosition = 21, GetOrientation = 656,
    ObjectDistance = 37, LocationDistance = 38, IsVectorEmpty = 40, ObjectAngle = 161,
    Vector = 41, VectorMagnitude = 42, VectorNormalize = 43, AngleToVector = 44, VectorToAngle = 45,
    ObjectSight = 46, PositionSight = 47,
    Location = 454, IsLocationValid = 455, GetLocation = 457,
    LocationPosition = 459, SetLocationPosition = 460,
    LocationArea = 461, SetLocationArea = 462,
    LocationFacing = 463, SetLocationFacing = 658,
    LocationOrientation = 464, SetLocationOrientation = 465, FollowerLocation = 728
};
void check(bool ok)
{
    if (!ok) throw std::runtime_error("Unexpected location argument");
}
float distance(ScriptVector a, ScriptVector b)
{
    return ScriptVector{b.x-a.x,b.y-a.y,b.z-a.z}.magnitude();
}
} // namespace

const ScriptLocation *LocationValues::read(CVirtualMachine &vm, bool nullable) const
{
    void *p = nullptr;
    check(vm.StackPopEngineStructure(kind,&p) && (p || nullable));
    return static_cast<const ScriptLocation *>(p);
}

void LocationValues::push(CVirtualMachine &vm, ScriptLocation value)
{
    if (values.size() >= 512) throw std::runtime_error("Script location limit");
    values.push_back(value);
    check(vm.StackPushEngineStructure(kind,&values.back()));
}

bool LocationValues::execute(CVirtualMachine &vm, const AreaContext &context,
                             const AreaEffects &pending, int command, int argc)
{
    auto arity = [&](int count) { check(count == argc); };
    auto object = [&] {
        int id;
        check(vm.StackPopObject(&id));
        return unsigned(id);
    };
    auto lookup = [&](unsigned id) { return context.currentLocation(id,pending); };
    auto number = [&] {
        float f;
        check(vm.StackPopFloat(&f) && std::isfinite(f));
        return f;
    };
    auto vector = [&] {
        float v[3];
        check(vm.StackPopVector(v) && std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]));
        return ScriptVector{v[0],v[1],v[2]};
    };
    auto send = [&](ScriptVector v) {
        const float f[]{v.x,v.y,v.z};
        check(vm.StackPushVector(f));
    };
    switch (command) {
    case ObjectSight: case PositionSight: {
        arity(2);
        ScriptVector from,to;
        bool valid=false;
        if (command==ObjectSight) {
            const auto a=lookup(object());
            const auto b=lookup(object());
            valid=a && b && a->area!=~0u && a->area==b->area && a->area==context.area.id;
            if (valid) { from=a->position; to=b->position; }
        } else {
            from=vector();
            to=vector();
            const auto owner=lookup(context.owner.id);
            valid=owner && owner->area!=~0u && owner->area==context.area.id;
        }
        // The command tests the segment itself. Unlike creature perception
        // it has no team, range, visibility-mask or stealth prerequisite.
        if (valid) {
            if (!context.lineOfSight) throw UnsupportedScript("Missing script sight query");
            from.z+=1.8f;
            to.z+=1.8f;
            valid=context.lineOfSight(from,to);
        }
        check(vm.StackPushInteger(valid));
        break;
    }
    case FollowerLocation: {
        arity(1);
        const auto follower = object();
        const auto controlled = pending.partyUpdate ? pending.partyUpdate->controlled : context.controlled;
        if (follower == controlled || follower == ~0u || controlled == ~0u) {
            push(vm,{});
            break;
        }
        const auto &party = pending.partyUpdate ? pending.partyUpdate->active : context.party;
        auto index = [&](unsigned id) {
            for (unsigned i=0; i<party.size(); ++i)
                if (party[i].id == id) return i;
            return ~0u;
        };
        const auto source = index(follower);
        // When a companion leads, the protagonist takes that companion's
        // ordinary slot. Other party members keep their relative slots.
        const auto offset = source == 0 ? index(controlled) : source;
        const auto slot = offset && offset != ~0u ? offset - 1 : ~0u;
        auto anchor = lookup(controlled);
        if (!anchor || !context.formationPosition)
            throw UnsupportedScript("Missing formation query");
        anchor->position = context.formationPosition(follower,slot,*anchor);
        push(vm,*anchor);
        break;
    }
    case GetFacing: {
        check(argc == 1 || argc == 2);
        const auto value = lookup(object());
        int flip = 1;
        if (argc == 2) check(vm.StackPopInteger(&flip));
        check(vm.StackPushFloat(value ? value->direction().angle(flip == 1) : -1.f));
        break;
    }
    case GetPosition: case GetOrientation: case GetLocation: {
        arity(1);
        const auto value = lookup(object()).value_or(ScriptLocation{});
        if (command == GetLocation) push(vm,value);
        else send(command == GetPosition ? value.position : value.direction());
        break;
    }
    case ObjectDistance: {
        arity(2);
        const auto a = lookup(object()), b = lookup(object());
        check(vm.StackPushFloat(a && b ? distance(a->position,b->position) : -1.f));
        break;
    }
    case ObjectAngle: {
        arity(2);
        const auto first = lookup(object()), second = lookup(object());
        float angle = 0.f;
        if (first && second) {
            // GETANGLEBETWEENOBJECTS normalizes first minus second in
            // three dimensions. Only the sign comes from the XY plane.
            const auto a = first->direction(), p = first->position, q = second->position;
            const auto b = ScriptVector{p.x-q.x,p.y-q.y,p.z-q.z}.normalized();
            const float dot = a.y*b.y + a.x*b.x + a.z*b.z;
            const float radians = std::abs(dot) < 1.f ? std::acos(dot) : dot < 0.f ? 3.1415927f : 0.f;
            const float degrees = float((b.y*a.x - a.y*b.x < 0.f ? -radians : radians) * 57.29582595825195);
            angle = degrees + 180.f;
        }
        check(vm.StackPushFloat(angle));
        break;
    }
    case LocationDistance: {
        arity(2);
        const auto *a = read(vm), *b = read(vm);
        check(vm.StackPushFloat(a->area == b->area ? distance(a->position,b->position) : -1.f));
        break;
    }
    case IsVectorEmpty: arity(1); check(vm.StackPushInteger(vector() == ScriptVector{})); break;
    case Vector: arity(3); send({number(),number(),number()}); break;
    case VectorMagnitude: arity(1); check(vm.StackPushFloat(vector().magnitude())); break;
    case VectorNormalize: {
        arity(1);
        const auto v = vector();
        // GETVECTORNORMALIZE checks all three components before normalizing.
        send(v.x != 0.f && v.y != 0.f && v.z != 0.f ? v.normalized() : ScriptVector{});
        break;
    }
    case AngleToVector: arity(1); send(ScriptVector::fromAngle(number())); break;
    case VectorToAngle: arity(1); check(vm.StackPushFloat(vector().normalized().angle())); break;
    case Location:
        arity(3);
        push(vm,{object(),vector(),ScriptVector::fromAngle(number(),true)});
        break;
    case IsLocationValid: {
        arity(1);
        const auto *value = read(vm,true);
        check(vm.StackPushInteger(value && value->valid(context.area.id)));
        break;
    }
    case LocationPosition: arity(1); send(read(vm)->position); break;
    case LocationArea: arity(1); check(vm.StackPushObject(int(read(vm)->area))); break;
    case LocationFacing: arity(1); check(vm.StackPushFloat(read(vm)->direction().normalized().angle(true))); break;
    case LocationOrientation: arity(1); send(read(vm)->direction()); break;
    case SetLocationPosition: case SetLocationArea: case SetLocationFacing: case SetLocationOrientation: {
        arity(2);
        auto value = *read(vm);
        if (command == SetLocationPosition) value.position = vector();
        else if (command == SetLocationArea) value.area = object();
        else {
            value.orientation = command == SetLocationFacing ? ScriptVector::fromAngle(number(),true)
                                                             : vector().normalized();
            value.orientationKnown = true;
        }
        push(vm,value);
        break;
    }
    default: return false;
    }
    return true;
}
} // namespace detail
} // namespace dao::vita::campaign
