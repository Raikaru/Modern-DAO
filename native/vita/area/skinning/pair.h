#pragma once

#include "skinning.h"
#include <memory>

namespace dao::vita::skinning {
// A loaded party owns disjoint outputs for its two actors. The scene
// retains all buffers until after the helper thread has stopped.
class Pair {
public:
    struct Part {
        const BindPose *bind;
        const Skin *weights;
        Vertex *output;
        std::uint32_t *revision;
    };
    static std::unique_ptr<Pair> create(std::vector<Part> parts);
    ~Pair();
    Pair(const Pair &) = delete;
    Pair &operator=(const Pair &) = delete;

    // The caller and helper read the same complete palette. This call
    // returns only after both independent output ranges are ready.
    void update(const Palette *pose, unsigned boneCount, bool neon);

private:
    struct Worker;
    explicit Pair(std::vector<Part> parts);
    std::unique_ptr<Worker> worker;
};
} // namespace dao::vita::skinning
