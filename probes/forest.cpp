// Run the original and grouped forest update bodies on identical placements.
// The input models and LOD results come from the DLL. Only the camera path,
// placements and the renderer-free containers around the methods are fixtures.
#include "protocol.h"
#include "Port/Providers/SpeedTreeLods.h"
#include "Math/Vector4f.h"
#include "ECBase/ECDynArray.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>
#ifndef _WIN64
#include "runtime32.h"
#else
namespace dao_tree
{
struct RuntimeTree
{
    Tree tree;
    Tree &Get() { return tree; }
};
}
#endif

namespace SpeedTree
{
float s_lodFactorSquared = 1;
float s_lodNearDistanceSq = 16;
float s_lodFarDistanceSq = 625;
}
static char g_captureMovie;
static Math::Vector4f g_speedTreeCameraPosition;

namespace GraphicsStructures
{
// Deliberately small fixture classes. No virtual renderer, GPU buffers,
// filesystem, or assertions about the layout of live game objects.
class SpeedTreeInstance
{
public:
    unsigned serial = 0;
    CSpeedTreeRT *model = nullptr;
    union {
        unsigned flags = 0;
        struct { unsigned active : 1, visible : 1; };
    };
    Math::Vector4f position;
    float nearDistanceSquared = 0, farDistanceSquared = 0;
    bool drawBillboard = false;
    float lod = -1, billboardFade = 0;
    int branchLod = -1, frondLod = -1, leafLod[2] = {-1, -1};
    float branchAlpha = 0, frondAlpha = 0, leafAlpha[2]{};
    bool IsActive();
    void SetVisible(bool);
#ifdef DAO_SPEEDTREE_BATCH
    void SetLod(float, const ::dao::port::vegetation::Detail *);
#else
    void SetLod(float);
#endif
};

struct SpeedTreeForest
{
    struct ModelGroup
    {
        ECBase::ECDynArray<SpeedTreeInstance *> instances, thirdList, pendingInstances;
        unsigned anyVisible = 0;
    };
    ECBase::ECDynArray<ModelGroup *> modelGroups;
    unsigned drawFlags = 0;
#ifdef DAO_SPEEDTREE_BATCH
    void UpdateGroupLods(ModelGroup *, std::vector<::dao::port::vegetation::DetailRequest<SpeedTreeInstance>> &);
#else
    void UpdateGroupLods(ModelGroup *);
#endif
    void UpdateLods();
};
}
#include "forest_lods.inl"

namespace
{
using dao_tree::Byte;
using dao_tree::Require;
using dao_tree::Tree;
using dao_tree::RuntimeTree;
using GraphicsStructures::SpeedTreeForest;
using GraphicsStructures::SpeedTreeInstance;
using File = std::unique_ptr<FILE, decltype(&fclose)>;

void Load(Tree &tree, const char *dir, unsigned index)
{
    char suffix[64];
    sprintf_s(suffix, "/trees%04u.spt", index);
    File f(fopen((std::string(dir) + suffix).c_str(), "rb"), fclose);
    Require(f && fseek(f.get(), 0, SEEK_END) == 0, "Forest input");
    long length = ftell(f.get());
    Require(length > 0 && length < int(dao_tree::MaxBytes), "SPT size");
    rewind(f.get());
    std::vector<Byte> bytes(length);
    Require(fread(bytes.data(), 1, length, f.get()) == size_t(length), "Read SPT");
    Require(tree.LoadTree(bytes.data(), unsigned(length)), "Load SPT");
    tree.SetBranchLightingMethod({});
    tree.SetLeafLightingMethod({});
    tree.SetFrondLightingMethod({});
    tree.SetBranchWindMethod({});
    tree.SetLeafWindMethod({});
    tree.SetFrondWindMethod({});
    tree.SetTreeSize(-1.f, -1.f);
    Require(tree.Compute(nullptr, 1, true), "Build tree");
    tree.SetLeafRockingState(true);
    Tree::SetDropToBillboard(true);
}

struct Digest
{
    std::uint64_t value = 14695981039346656037ull;
    template<class T> void Add(T v)
    {
        static_assert(std::is_arithmetic_v<T> && sizeof(T) <= 4);
        const auto *p = reinterpret_cast<const Byte *>(&v);
        for (size_t i = 0; i < sizeof(T); ++i)
            value = (value ^ p[i]) * 1099511628211ull;
    }
};

void Test(const char *dir, unsigned count, FILE *report)
{
    SpeedTreeForest forest;
    forest.UpdateLods();
    Require(forest.drawFlags == 2, "Empty forest flags");
    Tree::SetTextureFlip(true);
    Tree::SetNumWindMatrices(6);
    // Empty groups between groups with active and inactive instances exercise
    // the offsets used to map a single answer back to multiple draw lists.
    std::vector<std::unique_ptr<RuntimeTree>> models;
    std::vector<std::unique_ptr<SpeedTreeForest::ModelGroup>> groups;
    std::vector<SpeedTreeInstance> instances(count * 13);
    auto addGroup = [&]() {
        groups.push_back(std::make_unique<SpeedTreeForest::ModelGroup>());
        forest.modelGroups.push_back(groups.back().get());
    };
    addGroup();
    for (unsigned i = 0; i < count; ++i) {
        models.push_back(std::make_unique<RuntimeTree>());
        auto &tree = models.back()->Get();
        Load(tree, dir, i);
        addGroup();
        for (unsigned j = 0; j < 13; ++j) {
            unsigned serial = i * 13 + j;
            auto &inst = instances[serial];
            inst.model = &tree;
            inst.serial = serial;
            inst.position = Math::Vector4f(float(int(i % 7) - 3), float(j * 3), float(i % 3), 1);
            inst.nearDistanceSquared = 9.f;
            inst.farDistanceSquared = 400.f + 10.f * (i % 10);
            groups.back()->instances.push_back(&inst);
        }
        if (i % 5 == 0) addGroup();
    }
    addGroup();
    fprintf(report, "frame,groups,instances,active,models,billboards,flags,instance_hash,order_hash\n");
    for (unsigned frame = 0; frame < 10; ++frame) {
        g_captureMovie = (frame == 3 || frame == 4);
        SpeedTree::s_lodFactorSquared = frame == 5 ? 2.25f : 1.f;
        const float y = frame == 7 ? -200.f : float(frame * 4);
        g_speedTreeCameraPosition = Math::Vector4f(0, y, 0, 1);
        unsigned active = 0;
        for (auto &inst : instances) {
            inst.flags = frame == 8 ? 0u : unsigned((inst.serial + frame) % 5 != 0);
            active += inst.active;
        }
        forest.UpdateLods();
        Digest state, order;
        for (auto &inst : instances) {
            Require(inst.visible, "Visibility");
            state.Add(inst.serial); state.Add(inst.flags); state.Add(inst.lod);
            state.Add(inst.drawBillboard); state.Add(inst.billboardFade);
            state.Add(inst.branchLod); state.Add(inst.frondLod);
            state.Add(inst.branchAlpha); state.Add(inst.frondAlpha);
            for (int i : {0, 1}) {
                state.Add(inst.leafLod[i]);
                state.Add(inst.leafAlpha[i]);
            }
        }
        unsigned draws = 0, billboards = 0;
        for (const auto &ptr : groups) {
            auto &g = *ptr;
            Require(g.anyVisible == 1, "Group visibility");
            order.Add(unsigned(g.pendingInstances.size()));
            for (auto *inst : g.pendingInstances) {
                Require(inst->active && std::fabs(inst->lod) >= 0.001f, "Model list");
                order.Add(inst->serial);
                ++draws;
            }
            order.Add(unsigned(g.thirdList.size()));
            for (auto *inst : g.thirdList) {
                Require(inst->active && inst->drawBillboard, "Billboard list");
                order.Add(inst->serial);
                ++billboards;
            }
        }
        Require(bool(forest.drawFlags & 2) == !draws, "Empty flag");
        if (frame == 7) Require(!draws && billboards == active, "Billboard-only pass");
        if (frame == 8) Require(!draws && !billboards, "Inactive pass");
        if (frame == 9) Require(draws && billboards, "Reactivated forest");
        fprintf(report, "%u,%zu,%zu,%u,%u,%u,%u,%016llx,%016llx\n", frame, groups.size(),
                instances.size(), active, draws, billboards, forest.drawFlags, state.value, order.value);
    }
}
} // namespace

int main(int argc, char **argv)
{
    try {
        if (argc != 4) return 2;
        int count = std::atoi(argv[2]);
        Require(count > 0 && count <= 1024, "Forest size");
        File f(fopen(argv[3], "wb"), fclose);
        Require(bool(f), "Forest report");
        Test(argv[1], unsigned(count), f.get());
        return 0;
    } catch (const std::exception &e) {
        fprintf(stderr, "Forest test failed. %s\n", e.what());
        return 1;
    }
}
