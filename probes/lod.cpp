// Compare scalar and batched lookups on the same live SDK objects. This is
// a transport benchmark for synthetic groups, not a game frame-rate test.
#include "protocol.h"
#include "SpeedTreeBatch.h"
#include "Port/Providers/SpeedTreeLods.h"
static_assert(sizeof(dao::port::vegetation::Detail) == sizeof(dao_tree::Lod), "LOD comparison size");
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <memory>

using namespace dao_tree;

static std::unique_ptr<Tree> Load(const std::string &dir, int index)
{
    char suffix[64];
    sprintf_s(suffix, "/trees%04d.spt", index);
    std::unique_ptr<FILE, decltype(&fclose)> f(fopen((dir + suffix).c_str(), "rb"), fclose);
    Require(f && fseek(f.get(), 0, SEEK_END) == 0, "LOD input");
    long size = ftell(f.get());
    Require(size > 0 && size < int(MaxBytes), "LOD file size");
    rewind(f.get());
    std::vector<Byte> data(size);
    Require(fread(data.data(), 1, size, f.get()) == size_t(size), "LOD file");
    auto tree = std::unique_ptr<Tree>(::new Tree);
    Require(tree->LoadTree(data.data(), unsigned(size)), "LOD load");
    tree->SetBranchLightingMethod({});
    tree->SetLeafLightingMethod({});
    tree->SetFrondLightingMethod({});
    tree->SetBranchWindMethod({});
    tree->SetLeafWindMethod({});
    tree->SetFrondWindMethod({});
    tree->SetTreeSize(-1.f, -1.f);
    Require(tree->Compute(nullptr, 1, true), "LOD compute");
    tree->SetLeafRockingState(true);
    Tree::SetDropToBillboard(true);
    return tree;
}

int main(int argc, char **argv)
{
    if (argc != 3) return 2;
    try {
        int count = std::atoi(argv[2]);
        Require(count > 0, "No tree models");
        Tree::SetTextureFlip(true);
        Tree::SetNumWindMatrices(6);
        std::vector<std::unique_ptr<Tree>> models;
        for (int i = 0; i < std::min(8, count); ++i)
            models.push_back(Load(argv[1], i * count / std::min(8, count)));
        std::vector<LodQuery> group;
        std::vector<Lod> scalar;
        using Timer = std::chrono::steady_clock;
        auto ms = [](auto t) { return std::chrono::duration<double, std::milli>(Timer::now() - t).count(); };
        EvaluateLods(nullptr, 0);
        puts("instances,rounds,checked,scalar_median_ms,batch_median_ms");
        for (Word n : {1u, 64u, 256u, 1024u, MaxQueries + 1}) {
            int rounds = n > MaxQueries ? 3 : 9;
            group.resize(n);
            scalar.resize(n);
            std::vector<double> direct, batched;
            for (int r = 0; r < rounds; ++r) {
                for (Word i = 0; i < n; ++i) {
                    float level = float(((i * 3253 + 109 * r) % 4096) + 1) / 4096;
                    group[i] = {dao::port::vegetation::borrow(models[i % models.size()].get()), level, {}, nullptr};
                }
                auto single = [&] {
                    auto start = Timer::now();
                    for (Word i = 0; i < n; ++i)
                        dao::port::vegetation::native(group[i].model)->GetLodValues(scalar[i], group[i].level);
                    direct.push_back(ms(start));
                };
                auto batch = [&] {
                    auto start = Timer::now();
                    EvaluateLods(group.data(), group.size());
                    batched.push_back(ms(start));
                };
                if (r % 2) { single(); batch(); } else { batch(); single(); }
                for (Word i = 0; i < n; ++i)
                    Require(!std::memcmp(&group[i].values, &scalar[i], sizeof(Lod)), "LOD mismatch");
            }
            std::sort(direct.begin(), direct.end());
            std::sort(batched.begin(), batched.end());
            printf("%u,%d,%u,%.6f,%.6f\n", n, rounds, n * rounds, direct[rounds / 2], batched[rounds / 2]);
        }
        for (size_t i = 0; i < group.size(); ++i) {
            group[i].values = {};
            if (i % 2 == 0) group[i] = {nullptr, 0.f, {}, nullptr};
        }
        EvaluateLods(group.data(), group.size());
        for (size_t i = 0; i < group.size(); ++i) {
            Lod empty;
            Require(!std::memcmp(&group[i].values, i % 2 ? &scalar[i] : &empty, sizeof(Lod)),
                    "Billboard-only entries changed the result order");
        }
        return 0;
    } catch (const std::exception &e) {
        fprintf(stderr, "LOD test failed. %s\n", e.what());
        return 1;
    }
}
