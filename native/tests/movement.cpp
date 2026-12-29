#include "physics/queries.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <stdexcept>

using namespace dao::collision;

int main(int argc, char **argv)
{
    if (argc != 3 && argc != 4) return 2;
    try {
        const World world(Area::load(argv[1]));
        const auto capsule = dao::port::physics::creatureCapsule(0, 0, true);
        std::ifstream control(argv[2]);
        std::string line;
        if (!std::getline(control, line) || line.find("x,y,z,dx,dy,endX,endY,endZ,flags,retry") != 0)
            throw std::runtime_error("missing motion control");
        std::ofstream details;
        if (argc == 4) {
            details.open(argv[3]);
            if (!details) throw std::runtime_error("motion output");
            details << "x,y,z,dx,dy,endX,endY,endZ,flags,retry,bx,by,bz,actualFlags,actualRetry,nx,ny,nz,error\n";
            details.precision(9);
        }
        unsigned samples = 0, ground = 0, sides = 0, retries = 0, near = 0, close = 0, far = 0;
        unsigned severe = 0, steep = 0, clear = 0, clearSevere = 0, lostGround = 0, penetrated = 0;
        unsigned bothPenetrated = 0, blockedGrowth = 0;
        float worst = 0, worstClear = 0;
        QueryFilter filter;
        filter.include = filter.groups = dao::port::physics::movementMask;
        filter.triggers = false;
        const auto slopeLimit = ControllerSettings::campaign().slopeLimit;
        QueryFilter growth;
        growth.include = 0x11024; // CCCreature::UpdateControllerExtents
        auto intersects = [&](Vec3 center, const QueryFilter &layers) {
            Vec3 a = center, b = center;
            a.z -= capsule.height * .5f;
            b.z += capsule.height * .5f;
            const auto contacts = overlap(world, QueryShape::capsule(a, b, capsule.radius), layers);
            return std::any_of(contacts.begin(), contacts.end(),
                               [](const auto &h) { return h.penetration > .00001f; });
        };
        while (std::getline(control, line)) {
            Vec3 p{}, expected{};
            float dx, dy;
            unsigned flags, retry;
            if (std::sscanf(line.c_str(), "%f,%f,%f,%f,%f,%f,%f,%f,%u,%u", &p.x, &p.y, &p.z, &dx, &dy,
                            &expected.x, &expected.y, &expected.z, &flags, &retry) != 10)
                throw std::runtime_error("invalid motion control");
            auto move = world.move(capsule, p, dx, dy);
            auto v = move.center;
            const float error = std::hypot(v.x - expected.x, v.y - expected.y, v.z - expected.z);
            if (!std::isfinite(error)) throw std::runtime_error("nonfinite motion");
            ++samples;
            near += error <= .001f;
            close += error <= .01f;
            far += error > .1f;
            ground += move.ground == bool(flags & 4);
            sides += move.side == bool(flags & 1);
            retries += move.retried == bool(retry);
            worst = std::max(worst, error);
            // The grid includes surfaces on which a full-size capsule
            // cannot be placed. Count those moves in every regression
            // total above and separately track initially clear placements.
            if (error > 1) {
                ++severe;
                const auto surface = raycastClosest(world, p, {0, 0, -2048}, filter);
                steep += surface && surface->normal.z < slopeLimit;
                blockedGrowth += intersects(p, growth);
            }
            if (!intersects(p, filter)) {
                ++clear;
                worstClear = std::max(worstClear, error);
                clearSevere += error > 1;
                lostGround += (flags & 4) && !move.ground;
                if (intersects(v, filter)) {
                    ++penetrated;
                    bothPenetrated += intersects(expected, filter);
                }
            }
            if (argc == 4) {
                const unsigned actual = move.side + 2 * move.ceiling + 4 * move.ground;
                details << line << ',' << v.x << ',' << v.y << ',' << v.z << ',' << actual << ',' << move.retried
                        << ',' << move.normal.x << ',' << move.normal.y << ',' << move.normal.z << ',' << error << '\n';
            }
        }
        std::printf("%s samples=%u within_001=%u within_01=%u over_1=%u ground=%u sides=%u retry=%u "
                    "max_error=%.9g over_1_unit=%u steep_over_1_unit=%u clear=%u clear_over_1_unit=%u "
                    "clear_lost_ground=%u clear_end_overlap=%u both_end_overlap=%u growth_blocked_over_1_unit=%u "
                    "clear_max_error=%.9g\n",
                    argv[1], samples, near, close, far, ground, sides, retries, worst, severe, steep, clear,
                    clearSevere, lostGround, penetrated, bothPenetrated, blockedGrowth, worstClear);
        // Regression bounds for the stress grid, not a gameplay acceptance
        // test. Count each miss, including large falls from scenery.
        return samples > 0 && !control.bad() && close >= .95 * samples &&
               far <= .025 * samples && ground >= .99 * samples ? 0 : 1;
    } catch (const std::exception &e) {
        std::fprintf(stderr, "Motion comparison failed. %s\n", e.what());
        return 1;
    }
}
