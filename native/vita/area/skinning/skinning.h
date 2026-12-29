#pragma once
#include "../format.h"
#include <vector>

namespace dao::vita::skinning {
// Use validated pack inputs and pre-filled output vertices. Only positions
// and the three signed normal components change. No per-frame heap storage.
void apply(const Vertex *bind, const Skin *weights, Vertex *result, unsigned count,
           const Palette *pose, unsigned boneCount, bool neon);

// A texture seam can split a vertex without changing the animation.
// Compile the mesh once, then write the complete original vertex order.
class BindPose {
public:
    void assign(const Vertex *bind, const Skin *weights, unsigned count);
    bool empty() const { return vertices.empty(); }
    unsigned transforms() const { return unsigned(vertices.size()); }
    void update(const Skin *weights, Vertex *out, const Palette *pose,
                unsigned boneCount, bool neon) const;

private:
    std::vector<Vertex> vertices;
    std::vector<Skin> compact;
    std::vector<std::uint16_t> source;
};
} // namespace dao::vita::skinning
