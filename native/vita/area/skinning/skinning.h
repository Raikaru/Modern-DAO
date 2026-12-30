#pragma once
#include "../format.h"
#include <cstddef>
#include <memory>
#include <vector>

namespace dao::vita::skinning {
struct WalkPhase {
    unsigned a = 0, b = 0;
    float t = 0, blend = 0;
};

// Use validated pack inputs and pre-filled output vertices. Only positions
// and the three signed normal components change. No per-frame heap storage.
void apply(const Vertex *bind, const Skin *weights, Vertex *result, unsigned count,
           const Palette *pose, unsigned boneCount, bool neon);

namespace detail {
// The output keeps color and UV. The immutable input uses that space for
// the four bone indices and weights, preserving position and normal offsets.
struct Point {
    float x, y, z;
    Skin skin;
    std::int8_t nx, ny, nz, unused;
};
static_assert(sizeof(Point) == sizeof(Vertex));
void applyCompiled(const Point *bind, Vertex *out, unsigned count, const Palette *pose,
                   unsigned boneCount, bool neon, const std::vector<std::uint8_t> &used);
#ifdef DAO_AREA_WALK_CACHE_MIB
// The four lanes interpolate different vertices. Keep the normal raw
// until after interpolation, exactly as when skinning a blended palette.
struct WalkBlock { float x[4], y[4], z[4], nx[4], ny[4], nz[4]; };
static_assert(sizeof(WalkBlock)==4*6*sizeof(float));
#endif
} // namespace detail

#ifdef DAO_AREA_WALK_CACHE_MIB
class WalkCache {
public:
    // A zero return leaves the ordinary palette path available.
    std::size_t build(const Vertex *, const Skin *, unsigned count, const Palette *,
                      unsigned frames, unsigned stride, unsigned bones, std::size_t budget);
    bool sample(Vertex *output, WalkPhase phase, bool neon) const;
    unsigned size() const { return vertices; }
    std::size_t bytes() const { return std::size_t(blocks)*frames*sizeof(detail::WalkBlock); }

private:
    std::unique_ptr<detail::WalkBlock[]> poses;
    unsigned vertices = 0, frames = 0, blocks = 0;
};
#endif

// A texture seam can split a vertex without changing the animation.
// Compile the mesh once, then write the complete original vertex order.
class BindPose {
public:
    void assign(const Vertex *bind, const Skin *weights, unsigned count);
    bool empty() const { return vertices.empty(); }
    unsigned transforms() const { return unsigned(vertices.size()); }
    unsigned weightedBones() const { return unsigned(used.size()); }
    std::size_t storageBytes() const {
        return vertices.capacity()*sizeof(detail::Point) + used.capacity() +
               source.capacity()*sizeof(std::uint16_t);
    }
    void update(Vertex *out, const Palette *pose, unsigned boneCount, bool neon) const;

private:
    std::vector<detail::Point> vertices;
    std::vector<std::uint8_t> used;
    std::vector<std::uint16_t> source;
};
} // namespace dao::vita::skinning
