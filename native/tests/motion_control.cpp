// Run the original character library against NXU's own reading of each
// scene. The candidate backend never supplies the geometry or the answers.
#include "reference.h"
#include "physics/world.h"
#include <fstream>

namespace {
using physics_test::check;
using dao::test::Reference;
void compareWalks(NxScene &scene, const char *areaFile, const char *paths)
{
    using namespace dao::collision;
    const World world(Area::load(areaFile));
    std::ifstream input(paths);
    unsigned routes = 0, frames = 0, close = 0, sameGround = 0, sameSide = 0, sameRetry = 0;
    float worst = 0, endpoint = 0;
    for (std::string line; std::getline(input, line);) {
        NxVec3 base;
        float height, radius, yaw;
        check(std::sscanf(line.c_str(), "%f %f %f %f %f %f", &base.x, &base.y, &base.z,
                          &height, &radius, &yaw) == 6 && base.isFinite() && std::isfinite(yaw) &&
              height > 0 && height <= 1.7f && radius > 0 && radius <= 10, "invalid walk start");
        Reference ref(scene, height, radius);
        base.z += ref.capsule.centerAboveFeet;
        for (int route = 0; route < 8; ++route) {
            ++routes;
            ref.reset(base);
            Vec3 pos{base.x, base.y, base.z};
            float end = 0, peak = 0;
            for (int frame = 0; frame < 240; ++frame) {
                const float angle = yaw + route * 0.785398163f + (frame / 60) * 1.570796327f;
                const float dx = 0.0625f * std::cos(angle), dy = 0.0625f * std::sin(angle);
                NxU32 flags;
                bool retry;
                const NxVec3 expected = ref.walk(dx, dy, flags, retry);
                const Motion step = world.move(ref.capsule, pos, dx, dy);
                pos = step.center;
                end = std::hypot(pos.x - expected.x, pos.y - expected.y, pos.z - expected.z);
                check(std::isfinite(end), "nonfinite walk");
                ++frames;
                close += end <= .01f;
                sameGround += step.ground == bool(flags & NXCC_COLLISION_DOWN);
                sameSide += step.side == bool(flags & NXCC_COLLISION_SIDES);
                sameRetry += step.retried == retry;
                peak = std::max(peak, end);
            }
            std::printf("walk %u peak=%.7g end=%.7g\n", routes, peak, end);
            worst = std::max(worst, peak);
            endpoint = std::max(endpoint, end);
        }
    }
    std::printf("walk routes=%u frames=%u within_01=%u ground=%u sides=%u retry=%u peak=%.7g endpoint=%.7g\n",
                routes, frames, close, sameGround, sameSide, sameRetry, worst, endpoint);
    check(routes > 0, "no walk inputs");
    check(sameGround == frames && worst <= .05f && close >= .95 * frames, "walk regression");
}
} // namespace

static void sampleGrid(NxScene &scene, const char *rayFile)
{
    std::ifstream rays(rayFile);
    std::string line;
    check(bool(std::getline(rays, line)), "motion input");
    const std::string name = std::string(rayFile) + ".motion";
    std::unique_ptr<FILE, decltype(&fclose)> out(std::fopen(name.c_str(), "wb"), fclose);
    check(bool(out), "motion output");
    std::fputs("x,y,z,dx,dy,endX,endY,endZ,flags,retry\n", out.get());
    Reference reference(scene);
    while (std::getline(rays, line)) {
        NxVec3 origin;
        int hit;
        float distance;
        check(std::sscanf(line.c_str(), "%f,%f,%f,%d,%f", &origin.x, &origin.y, &origin.z,
                          &hit, &distance) == 5, "motion ray");
        if (!hit) continue;
        // A uniform start above each sampled surface, including edges and
        // steep surfaces. This deliberately includes non-walkable scenery.
        origin.z += reference.capsule.centerAboveFeet + 0.25f - distance;
        reference.sample(out.get(), origin, 0, 0);
        reference.sample(out.get(), origin, 0.125f, 0);
        reference.sample(out.get(), origin, -0.125f, 0);
        reference.sample(out.get(), origin, 0, 0.125f);
        reference.sample(out.get(), origin, 0, -0.125f);
    }
    check(std::fflush(out.get()) == 0, "motion write");
}

void writeMotionControl(NxScene &scene, const char *rayFile, const char *areaFile)
{
    sampleGrid(scene, rayFile);
    if (const char *paths = std::getenv("DAO_WALK_INPUT"))
        compareWalks(scene, areaFile, paths);
}
