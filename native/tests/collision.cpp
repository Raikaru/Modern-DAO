#include "physics/world.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <stdexcept>

using namespace dao::collision;

int main(int argc, char **argv)
{
    if (argc != 3) return 2;
    try {
        const Area area = Area::load(argv[1]);
        const World world(area);
        std::ifstream control(argv[2]);
        std::string line;
        if (!std::getline(control, line) || line.find("x,y,z,hit,distance,type") != 0)
            throw std::runtime_error("missing control rays");
        unsigned rays = 0, hits = 0, masks = 0, types = 0, outliers = 0, blocked = 0, beyondTolerance = 0;
        float worst = 0;
        while (std::getline(control, line)) {
            Vec3 p{};
            int picked, type;
            float distance;
            if (std::sscanf(line.c_str(), "%f,%f,%f,%d,%f,%d", &p.x, &p.y, &p.z,
                            &picked, &distance, &type) != 6 || !std::isfinite(distance))
                throw std::runtime_error("invalid control ray");
            const auto hit = world.ray(p, {0, 0, -2048});
            ++rays;
            hits += bool(hit);
            if (world.ray(p, {0, 0, -2048}, true)) ++blocked;
            const float error = hit && picked ? std::abs(hit->distance - distance) : 0;
            worst = std::max(worst, error);
            if (bool(hit) != bool(picked)) ++masks;
            else if (hit && int(hit->kind) != type) ++types;
            if (error > 0.001f || !std::isfinite(error)) ++outliers;
            // Preserve the strict count above. On long casts, allow a further
            // one part per million for different single-precision solvers.
            if (error > 0.001f + 1.e-6f * distance || !std::isfinite(error)) ++beyondTolerance;
            if (bool(hit) != bool(picked) || (hit && int(hit->kind) != type) || error > 0.001f) {
                if (masks + types + outliers <= 8)
                    std::fprintf(stderr, "ray %u at %g %g %g expected %d %g actual %d %g\n",
                                 rays, p.x, p.y, p.z, type, distance, hit ? int(hit->kind) : -1,
                                 hit ? hit->distance : 0.f);
            }
        }
        std::printf("%s actors=%zu shapes=%zu meshes=%zu rays=%u hits=%u masks=%u types=%u "
                    "outliers=%u max_error=%.9g creature_hits=%u\n", argv[1], area.actors.size(),
                    world.shapeCount(), area.meshes.size(), rays, hits, masks, types, outliers, worst, blocked);
        return rays == 1024 && !masks && !types && !beyondTolerance ? 0 : 1;
    } catch (const std::exception &e) {
        std::fprintf(stderr, "Area comparison failed. %s\n", e.what());
        return 1;
    }
}
