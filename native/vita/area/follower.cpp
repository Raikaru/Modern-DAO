#include "follower.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace dao::vita {
namespace {
float planar(Vec3 a, Vec3 b) { return std::hypot(a.x-b.x,a.y-b.y); }
bool close(Vec3 a, Vec3 b, float range)
{
    return std::abs(a.z-b.z) <= port::physics::stepOffset && planar(a,b) <= range;
}

// A transition rotates the saved formation into a different room. Test
// the preferred side first, then alternate around it. A clear floor behind
// a wall is not a valid spawn. Sweep the same capsule that will walk there.
std::optional<Vec3> arrival(const Physics &world, Vec3 preferred,
                            const port::physics::Capsule &cap, float separation)
{
    namespace settings = port::physics;
    const auto leader = world.feet();
    const auto origin = world.standAt(leader,cap);
    if (!origin || !close(*origin,leader,settings::controllerSkin)) return {};
    const auto start = std::atan2(preferred.y-leader.y,preferred.x-leader.x);
    const auto minimum = separation + 2*settings::controllerSkin;
    const auto distance = std::clamp(planar(preferred,leader),minimum,separation+.65f);
    constexpr int samples = 16;
    for (int i=0; i<samples; ++i) {
        const int turn = ((i+1)/2) * (i%2 ? 1 : -1);
        const auto angle = start + turn*(6.28318530718f/samples);
        const auto x = std::cos(angle), y = std::sin(angle);
        const int steps = int(std::ceil(distance/(cap.radius+settings::controllerSkin)));
        auto foot = *origin;
        std::optional<Vec3> clear;
        for (int j=1; j<=steps; ++j) {
            const float radius = distance*j/steps;
            const Vec3 goal{leader.x+x*radius,leader.y+y*radius,foot.z};
            const auto step = world.stepFrom(foot,cap,goal.x-foot.x,goal.y-foot.y);
            if (!step.accepted || !close(step.feet,goal,settings::controllerSkin) ||
                std::abs(step.feet.z-leader.z)>settings::stepOffset) break;
            foot = step.feet;
            if (planar(foot,leader)<separation+settings::controllerSkin) continue;
            const auto settled = world.standAt(foot,cap);
            if (settled && close(*settled,foot,settings::controllerSkin) &&
                planar(*settled,leader)>=separation) clear = settled;
        }
        if (clear) return clear;
    }
    return {};
}
} // namespace

void Follower::reset(const Physics &world, const PartyMember &record, float leaderRadius,
                     float leaderYaw, bool waypointArrival)
{
    namespace settings = port::physics;
    capsule = settings::creatureCapsule(record.height,record.radius,true);
    separation = std::max(leaderRadius,settings::partyMinRadius) +
                 std::max(record.radius,settings::partyMinRadius);
    const Vec3 saved{record.spawn[0],record.spawn[1],record.spawn[2]};
    const auto settled = waypointArrival ? arrival(world,saved,capsule,separation) :
                                           world.standAt(saved,capsule);
    if (!settled) throw std::runtime_error("NO SUPPORT AT PARTY START");
    position = *settled;
    facing = record.yaw;
    start = count = 0;
    hold = following = false;
    const auto leader = world.feet();
    side = {std::cos(leaderYaw),-std::sin(leaderYaw),0};
    if ((position.x-leader.x)*side.x + (position.y-leader.y)*side.y < 0)
        side = {-side.x,-side.y,0};
    remember(world);
}

void Follower::remember(const Physics &world)
{
    const auto next = world.feet();
    if (count) {
        const auto prev = trail[(start+count-1)%capacity].leader;
        if (close(prev,next,.24f)) return;
        // Keep the saved side of the formation through reversals. Camera
        // rotation alone must not drag a party member around the player.
        const float step = planar(next,prev);
        if (step > .001f) {
            Vec3 perpendicular{(next.y-prev.y)/step,(prev.x-next.x)/step,0};
            if (side.x*perpendicular.x+side.y*perpendicular.y < 0)
                perpendicular = {-perpendicular.x,-perpendicular.y,0};
            const float x = side.x+perpendicular.x, y = side.y+perpendicular.y;
            const float inv = 1.f/std::hypot(x,y);
            side = {x*inv,y*inv,0};
        }
    }
    // Prefer a parallel track. In a narrow passage return to the leader's
    // track. All actual advances still sweep the full character capsule.
    const float offset = separation+.2f;
    const Vec3 aim{next.x+offset*side.x,next.y+offset*side.y,next.z};
    Vec3 goal = next;
    const auto height = capsule.centerAboveFeet;
    if (!world.ray({next.x,next.y,next.z+height},{aim.x-next.x,aim.y-next.y,0})) {
        if (const auto clear = world.standAt(aim,capsule);
            clear && std::abs(clear->z-next.z) <= port::physics::stepOffset)
            goal = *clear;
    }
    if (count == capacity) {
        start = (start+1)%capacity;
        --count;
    }
    trail[(start+count++)%capacity] = {next,goal};
}

Follower::Update Follower::tick(const Physics &world)
{
    const auto leader = world.feet();
    remember(world);
    if (hold) return {};

    // Allow a little extra space before starting again, so a stationary
    // party doesn't oscillate. Allow the leader to move past a waiting ally.
    const float gap = planar(position,leader);
    const bool level = std::abs(leader.z-position.z) <= port::physics::stepOffset;
    const bool yield = level && gap < separation;
    const float trailing = separation+.65f;
    if (level && gap <= trailing + (following ? .01f : .35f)) {
        following = false;
        if (!yield) return {};
    }
    while (count > 1 && close(position,trail[start].goal,.25f)) {
        start = (start+1)%capacity;
        --count;
    }
    auto target = trail[start].goal;
    if (count == 1 && close(target,position,.25f)) target = leader;
    float dx = target.x-position.x, dy = target.y-position.y;
    if (yield) {
        dx = position.x-leader.x;
        dy = position.y-leader.y;
        if (gap < .001f) { dx = std::cos(facing); dy = -std::sin(facing); }
    } else {
        following = true;
    }
    const float length = std::hypot(dx,dy);
    if (length < .001f) return {};
    const float space = yield ? separation-gap : (level ? gap-trailing : length);
    const float stride = std::min({length,space,3.15f/30});
    if (stride < .001f) return {};
    // Reuse the player's collision and drop checks. Never replace a
    // rejected move by a direct write of the desired position.
    const unsigned steps = stride > .0625f ? 2u : 1u;
    const float scale = stride / (steps*length);
    const auto begin = position;
    Update out;
    for (unsigned i = 0; i < steps; ++i) {
        const auto step = world.stepFrom(position,capsule,dx*scale,dy*scale);
        ++out.moves;
        out.blocked += !step.accepted || step.side;
        if (!step.accepted) break;
        out.travelled += planar(step.feet,position);
        position = step.feet;
    }
    if (out.travelled > .001f) {
        const float angle = std::atan2(position.x-begin.x, position.y-begin.y);
        facing += std::clamp(std::remainder(angle-facing,6.28318531f),-.48f,.48f);
    } else if (!yield && out.blocked) {
        // A corner can be clear at its endpoint while the straight line
        // to the offset slot crosses a wall.
        trail[start].goal = trail[start].leader;
    }
    return out;
}
} // namespace dao::vita
