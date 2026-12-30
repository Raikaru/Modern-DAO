#include "pair.h"
#include "../worker.h"
#include <algorithm>
#include <utility>

namespace dao::vita::skinning {
struct Pair::Worker {
    std::vector<Part> parts;
    unsigned split = 0;
    const Palette *pose = nullptr;
    unsigned bones = 0;
    bool neon = false;
    WalkPhase leader, companion;
    AreaWorker helper;

    explicit Worker(std::vector<Part> input) : parts(std::move(input))
    {
        // The companion can cost more than the player. Choose a fixed
        // mesh boundary nearest half the actual transform count.
        std::size_t total = 0, prefix = 0, best = std::size_t(-1);
        const auto work = [](const auto &part) {
#ifdef DAO_AREA_WALK_CACHE_MIB
            if (part.walk && part.walk->size()) return part.walk->size();
#endif
            return part.bind->transforms();
        };
        for (const auto &part : parts) total += work(part);
        for (unsigned i = 1; i < parts.size(); ++i) {
            prefix += work(parts[i-1]);
            const auto load = std::max(prefix, total - prefix);
            if (load < best) {
                best = load;
                split = i;
            }
        }
    }

    bool launch()
    {
        return helper.launch("DAO party",this,[](void *context) {
            auto &w = *static_cast<Worker *>(context);
            w.skin(w.split,unsigned(w.parts.size()));
        });
    }

    void skin(unsigned first, unsigned end) const
    {
        for (unsigned i = first; i < end; ++i) {
            const auto &part = parts[i];
#ifdef DAO_AREA_WALK_CACHE_MIB
            if (!part.walk || !part.walk->sample(part.output,part.companion ? companion : leader,neon))
#endif
                part.bind->update(part.output, pose, bones, neon);
            if (!++*part.revision) ++*part.revision;
        }
    }
};

Pair::Pair(std::vector<Part> parts) : worker(std::make_unique<Worker>(std::move(parts))) {}
Pair::~Pair() = default;

std::unique_ptr<Pair> Pair::create(std::vector<Part> parts)
{
    if (parts.size() < 2) return {};
    auto pair = std::unique_ptr<Pair>(new Pair(std::move(parts)));
    if (!pair->worker->launch()) return {};
    return pair;
}

void Pair::update(const Palette *pose, unsigned boneCount, bool neon,
                  WalkPhase leader, WalkPhase companion)
{
    auto &w = *worker;
    w.pose = pose;
    w.bones = boneCount;
    w.neon = neon;
    w.leader = leader;
    w.companion = companion;
    AreaWorker::Run other(&w.helper);
    w.skin(0, w.split);
    other.wait();
}
} // namespace dao::vita::skinning
