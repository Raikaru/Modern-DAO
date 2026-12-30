#include "combat.h"
#include "area.h"
#include "worksheets.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace dao::vita::campaign {
namespace {
constexpr unsigned count = 40; // MeleeRing::BuildPlaces
constexpr float width = 360.f/count;
constexpr unsigned spaceColumn = 0xb04db298, alwaysColumn = 0x7acd13ee;

float value(const Worksheets &tables, int row, unsigned column, float fallback)
{
    auto word = tables.number(2,row,column);
    if (!word) return fallback;
    float result;
    std::memcpy(&result,&*word,sizeof(result));
    if (!std::isfinite(result)) throw UnsupportedScript("Invalid melee ring dimension");
    return result;
}

// Angle::Wrap preserves 360. A 0 -> 360 query at zero facing covers
// every place, whereas an arc whose endpoints coincide covers none.
float wrap(float angle)
{
    if (angle >= 0 && angle <= 360) return angle;
    const float rem = std::fmod(angle,360.f);
    if (rem < 0) return rem + 360.f;
    return rem == 0 && angle > 0 ? 360.f : rem;
}
float signedFromNorth(ScriptVector direction)
{
    const auto radians = std::acos(std::clamp(direction.y,-1.f,1.f));
    return float((direction.x < 0 ? -radians : radians) * 57.29582595825195);
}

struct Point { float x, y; };
Point operator-(Point a, Point b) { return {a.x-b.x,a.y-b.y}; }
Point operator*(Point p, float scale) { return {p.x*scale,p.y*scale}; }
float dot(Point a, Point b) { return a.x*b.x+a.y*b.y; }
float cross(Point a, Point b) { return a.x*b.y-a.y*b.x; }
bool meets(Point a, Point b, Point centre, float radiusSquared)
{
    const Point edge = b-a, offset = centre-a;
    const float fraction = std::clamp(dot(offset,edge)/dot(edge,edge),0.f,1.f);
    const Point gap = offset-edge*fraction;
    return dot(gap,gap) <= radiusSquared;
}

// The PC projects bodies inside the circle out to its edge. Adjacent
// places are included only where the body overlaps the triangular sector.
struct Ring {
    struct Slot { unsigned id{~0u}; float distance{}; };
    std::array<Slot,count> slots{};
    float radius;
    Point centre;

    Point corner(unsigned i) const
    {
        static const auto directions = [] {
            std::array<Point,count> result{};
            for (unsigned i=0;i<count;++i) {
                const auto unit = ScriptVector::fromAngle(-float(i)*width);
                result[i] = {unit.x,unit.y};
            }
            return result;
        }();
        return directions[i%count]*radius;
    }
    bool overlaps(unsigned i, Point p, float square) const
    {
        const Point a = corner(i), b = corner(i+1);
        if (dot(a,p)+dot(b,p)<0) return false;
        return meets({},a,p,square) || meets(a,b,p,square) || meets(b,{},p,square) ||
               (cross(a,p)<=0 && cross(b-a,p-a)<=0 && cross(p,b)<=0);
    }
    void mark(unsigned id, ScriptVector position, float space)
    {
        const Point p = Point{position.x,position.y}-centre;
        const auto distanceSquared = dot(p,p);
        if (distanceSquared > (radius+space)*(radius+space)) return;
        const auto distance = std::sqrt(distanceSquared);
        const auto unit = ScriptVector{p.x,p.y,0}.normalized();
        const Point projected = distance < radius && distanceSquared > 1e-6f
            ? Point{unit.x,unit.y}*radius : p;
        const unsigned first = unsigned(wrap(signedFromNorth(unit))/width)%count;
        auto assign = [&](unsigned i) {
            auto &slot = slots[i];
            if (slot.id == ~0u || distance < slot.distance) slot = {id,distance};
        };
        assign(first);
        for (auto step : {1u,count-1}) {
            for (unsigned n=1;n<count;++n) {
                const auto i = (first+n*step)%count;
                if (!overlaps(i,projected,space*space)) break;
                assign(i);
            }
        }
    }
    std::vector<unsigned> query(float start, float end) const
    {
        const auto first = unsigned(start/width);
        const auto span = end < start ? (360.f-start)+end : end-start;
        const auto size = unsigned(std::ceil(span/width));
        std::vector<unsigned> ids;
        for (unsigned i=0;i<size;++i) {
            const auto id = slots[(first+i)%count].id;
            if (id != ~0u && std::find(ids.begin(),ids.end(),id)==ids.end()) ids.push_back(id);
        }
        return ids;
    }
};

// RefreshMeleeRing clears unclaimed slots unless this appearance keeps
// them live. The campaign's approach and strike share an active attack
// order, while ranged orders never request a melee place.
bool claimed(const AreaContext &context, const AreaEffects &out, unsigned observer)
{
    if (!context.combat) throw UnsupportedScript("Missing melee combat state");
    const auto attacking = [&](unsigned id, const AttackState &state) {
        return state.current && state.current->target == observer && !AttackSetup::load(context,id).ranged;
    };
    for (const auto &[id,state] : out.combat)
        if (attacking(id,state)) return true;
    for (const auto &[id,state] : context.combat->actors)
        if (!out.combat.count(id) && attacking(id,state)) return true;
    return false;
}
} // namespace

std::vector<unsigned> meleeBodiesInArc(const AreaContext &context, const AreaEffects &out,
    unsigned observer, const std::set<unsigned> &contacts, float start, float end, unsigned index)
{
    if (contacts.empty() || index > 9) return {};
    if (!context.worksheets || !context.appearance) throw UnsupportedScript("Missing melee appearance data");
    const auto &tables = *context.worksheets;
    const auto row = int(context.appearance(observer));
    if (index) {
        if (!tables.number(124+int(index),row,0x0cc54d0c)) return {};
        throw UnsupportedScript("Melee ring requires a skeletal hook");
    }
    if (!tables.number(2,row,alwaysColumn).value_or(0) && !claimed(context,out,observer)) return {};
    const auto location = context.currentLocation(observer,out);
    if (!location) return {};
    const auto direction = location->direction();
    const float angle = signedFromNorth(direction);
    const float offset = std::clamp(value(tables,row,0xed58b0c9,0),-.5f,.5f)*.6f;
    const float radius = std::max(1e-6f,value(tables,row,spaceColumn,.6f)+1.2f)+.1f;
    Ring ring{{},radius,{location->position.x+direction.x*offset,location->position.y+direction.y*offset}};
    for (auto id : contacts) {
        const auto other = context.currentLocation(id,out);
        if (!other || other->area != location->area) continue;
        ring.mark(id,other->position,value(tables,int(context.appearance(id)),spaceColumn,.6f));
    }
    return ring.query(wrap(angle+start),wrap(angle+end));
}
} // namespace dao::vita::campaign
