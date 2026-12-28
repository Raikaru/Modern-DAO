// Build this same consumer twice. The Win32 build imports the supplied DLL,
// while the AMD64 build links the bridge. This code never calls the packet
// encoder or decoder to produce its fingerprints.
#include "protocol.h"
#include "CSpeedTreeAllocator.h"
#include "Port/VegetationProvider.h"
#if !defined(_WIN64) && !defined(DAO_TREE_CACHE)
#include "runtime32.h"
#else
namespace dao_tree
{
template<class T> struct Native
{
    T value;
    T &Get() { return value; }
};
using RuntimeTree = Native<Tree>;
using RuntimeWind = Native<CSpeedWind>;
using RuntimeBillboard = Native<Billboard>;
using RuntimeGeometry = Native<Geometry>;
using RuntimeBank = Native<Bank>;
}
#endif
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

using namespace dao_tree;

namespace
{
struct Counts
{
    unsigned vertices = 0, indices = 0, leafCount = 0, cards = 0, meshLeaves = 0;
    unsigned billboards = 0, collisions = 0, levels = 0, unusedNonFinite = 0;
};

struct Fingerprint
{
    std::uint64_t value = 14695981039346656037ull;
    void Bytes(const void *p, size_t n)
    {
        Require(!n || p, "Missing data in tree");
        const Byte *s = static_cast<const Byte *>(p);
        for (size_t i = 0; i < n; ++i) {
            value ^= s[i];
            value *= 1099511628211ull;
        }
    }
    template<class T> void Add(const T &v)
    {
        static_assert(!std::is_pointer_v<T> && std::is_trivially_copyable_v<T>);
        Bytes(&v, sizeof(v));
    }
    template<class T> void Optional(const T *p, Word n)
    {
        if (!n) return;
        Add(Word(!!p));
        if (p) Bytes(p, size_t(n) * sizeof(T));
    }
    void Floats(const float *v, Word n)
    {
        Require(!n || v, "Missing float array");
        for (Word i = 0; i < n; ++i)
            Require(std::isfinite(v[i]), "Non-finite tree value");
        Bytes(v, size_t(n) * sizeof(float));
    }
    void Text(const char *s)
    {
        Add(Word(!!s));
        if (s) {
            const size_t length = strnlen(s, MaxText);
            Require(length < MaxText, "Unterminated map name");
            Bytes(s, length + 1);
        }
    }
};

struct Allocator : public CSpeedTreeAllocator
{
    unsigned allocations = 0, releases = 0;
    void *Allocate(unsigned size, const char *) override
    {
        ++allocations;
        return ::operator new(size);
    }
    void Free(void *memory) override
    {
        ++releases;
        ::operator delete(memory);
    }
};

std::vector<Byte> Read(const std::string &name)
{
    std::unique_ptr<FILE, int (*)(FILE *)> f(fopen(name.c_str(), "rb"), fclose);
    Require(f && fseek(f.get(), 0, SEEK_END) == 0, "Cannot open tree input");
    long n = ftell(f.get());
    Require(n > 0 && n < int(MaxBytes), "Invalid test file size");
    rewind(f.get());
    std::vector<Byte> data(n);
    Require(fread(data.data(), 1, n, f.get()) == size_t(n), "Short tree input");
    return data;
}

void IndexedData(const Indexed &g, Fingerprint &h, Counts &totals)
{
    Word n = Count(g.vertexCount);
    Word levels = Count(g.unk00, MaxLevels);
    totals.vertices += n;
    totals.levels += levels;
    h.Add(n);
    h.Add(levels);
    // Some 4.1 models include dormant branch vertices with NaN coordinates
    // and no draw strips. Retain their exact bits, and reject any index
    // that would submit a non-finite position to the renderer.
    h.Bytes(g.positions, n * 3 * sizeof(float));
    auto finite = [&](Word vertex) {
        const auto *p = g.positions + vertex * 3;
        return std::isfinite(p[0]) && std::isfinite(p[1]) && std::isfinite(p[2]);
    };
    for (Word vertex = 0; vertex < n; ++vertex)
        if (!finite(vertex)) ++totals.unusedNonFinite;
    h.Optional(g.colors, n);
    h.Optional(g.normals, n * 3);
    h.Optional(g.tangents, n * 3);
    h.Optional(g.binormals, n * 3);
    for (auto *w : g.windWeights) h.Optional(w, n);
    for (auto *v : g.windMatrixIndices) h.Optional(v, n);
    for (auto *uv : g.texCoords) h.Optional(uv, n * 2);
    for (Word i = 0; i < levels; ++i) {
        Word count = Count(g.stripCounts[i]);
        h.Add(count);
        for (Word j = 0; j < count; ++j) {
            Word size = Count(g.stripLengths[i][j]);
            totals.indices += size;
            h.Add(size);
            if (!size) continue;
            auto *indices = static_cast<const Word *>(g.strips[i][j]);
            Require(indices != nullptr, "Missing strip");
            for (Word k = 0; k < size; ++k) {
                Require(indices[k] < n, "Strip index outside vertex buffer");
                Require(finite(indices[k]), "Non-finite rendered vertex");
            }
            h.Bytes(indices, size * sizeof(*indices));
        }
    }
}

void LeafData(const Geometry &g, Fingerprint &h, Counts &totals)
{
    Word levels = Count(g.unkC0, MaxLevels);
    totals.levels += levels;
    h.Add(levels);
    for (Word level = 0; level < levels; ++level) {
        const LeafLod &l = g.leafLods[level];
        Word n = Count(l.numLeaves);
        totals.leafCount += n;
        h.Add(n);
        h.Add(l.leafRockScalar);
        h.Add(l.leafRustleScalar);
        h.Floats(l.centerCoords, n * 3);
        h.Floats(l.windWeights, n);
        h.Floats(l.cornerNormals, n * 12);
        h.Optional(l.binormals, n * 12);
        h.Optional(l.tangents, n * 12);
        for (auto *w : l.windMatrixWeights) h.Floats(w, n);
        for (auto *ind : l.windMatrixIndices) h.Bytes(ind, n);
        h.Bytes(l.cardIndices, n);
        for (Word i = 0; i < n; ++i) {
            const auto &card = l.cards[l.cardIndices[i]];
            h.Add(card.width); h.Add(card.height);
            h.Add(card.pivotX); h.Add(card.pivotY);
            h.Add(card.angleX); h.Add(card.angleY);
            h.Optional(card.texCoords, 4);
            h.Add(Word(!!card.mesh));
            if (card.mesh && card.mesh->indexCount > 2) {
                ++totals.meshLeaves;
                const auto &m = *card.mesh;
                Word v = Count(m.vertexCount);
                Word length = Count(m.indexCount);
                totals.vertices += v;
                totals.indices += length;
                h.Add(v); h.Add(length);
                h.Floats(&m.positions[0][0], 3 * v);
                h.Floats(&m.normals[0][0], 3 * v);
                h.Floats(&m.texCoords[0][0], 2 * v);
                for (Word j = 0; j < length; ++j)
                    Require(Word(m.indices[j]) < v, "Leaf mesh index out of range");
                h.Bytes(m.indices, length * sizeof(int));
            } else {
                ++totals.cards;
                totals.vertices += 6;
                Require(card.texCoords != nullptr, "No leaf UV data");
            }
        }
    }
}

void MapData(const Bank &bank, Fingerprint &h)
{
    auto maps = [&](const char *const *set) {
        h.Add(Word(!!set));
        if (set) for (int i = 0; i < 3; ++i) h.Text(set[i]);
    };
    maps(bank.branchMaps);
    h.Add(bank.leafMapCount);
    for (Word i = 0; i < bank.leafMapCount; ++i) maps(bank.leafMaps[i]);
    h.Add(bank.unk0C);
    for (Word i = 0; i < bank.unk0C; ++i) maps(bank.frondMaps[i]);
    maps(bank.compositeMaps);
    maps(bank.billboardMaps);
    h.Text(bank.shadow);
}

void Parameters(Tree &tree, Fingerprint &h, Counts &totals)
{
    float bounds[6]{};
    tree.GetBoundingBox(bounds);
    h.Floats(bounds, 6);
    for (Word i = 0; i < 3; ++i) Require(bounds[i] <= bounds[i+3], "Inverted tree bounds");
    h.Floats(tree.GetBranchMaterial(), 13);
    h.Floats(tree.GetLeafMaterial(), 13);
    h.Floats(tree.GetFrondMaterial(), 13);
    h.Add(tree.GetLeafLightingAdjustment());
    h.Add(int(tree.GetBranchLightingMethod()));
    h.Add(int(tree.GetBranchWindMethod()));
    Lighting light;
    tree.GetLightShaderParams(light);
    h.Add(light);
    totals.collisions = Count(tree.GetNumCollisionObjects(), MaxCollisions);
    h.Add(totals.collisions);
    for (Word i = 0; i < totals.collisions; ++i) {
        Tree::ECollisionObjectType type{};
        float p[3]{}, dim[3]{}, rot[3]{};
        tree.GetCollisionObject(i, type, p, dim, rot);
        Require(type >= Tree::CO_SPHERE && type <= Tree::CO_BOX, "Unknown tree collider");
        h.Add(int(type)); h.Floats(p, 3); h.Floats(dim, 3); h.Floats(rot, 3);
    }
    for (Word i = 0; i <= 32; ++i) {
        Lod lod;
        tree.GetLodValues(lod, float(i) / 32.0f);
        h.Add(lod);
    }
}

void CheckTree(const std::string &root, int i, FILE *report)
{
    char file[64];
    std::snprintf(file, sizeof(file), "/trees%04d.spt", i);
    auto bytes = Read(root + file);
    RuntimeTree owner;
    auto &tree = owner.Get();
    if (!tree.LoadTree(bytes.data(), Word(bytes.size()))) {
        const char *reason = Tree::GetCurrentError();
        throw std::runtime_error(reason ? reason : "Tree load failed");
    }
    tree.SetBranchLightingMethod({});
    tree.SetLeafLightingMethod({});
    tree.SetFrondLightingMethod({});
    tree.SetBranchWindMethod({});
    tree.SetLeafWindMethod({});
    tree.SetFrondWindMethod({});
    tree.SetTreeSize(-1.f, -1.f);
    Require(tree.Compute(nullptr, 1, true), "Tree generation failed");
    tree.SetLeafRockingState(true);
    Tree::SetDropToBillboard(true);

    Counts totals;
    Fingerprint info, branch, frond, leaf, billboard, maps;
    Parameters(tree, info, totals);
    RuntimeGeometry parts[4];
    for (Word k = 0; k < 4; ++k)
        tree.GetGeometry(parts[k].Get(), 1u << k);
    auto &b = parts[0].Get().indexed[0];
    auto &f = parts[1].Get().indexed[1];
    auto &l = parts[2].Get();
    auto &bill = parts[3].Get();
    Require(int(b.unk00) == tree.GetNumBranchLodLevels() &&
            int(f.unk00) == tree.GetNumFrondLodLevels() &&
            int(l.unkC0) == tree.GetNumLeafLodLevels(), "Mismatched geometry levels");
    IndexedData(b, branch, totals);
    IndexedData(f, frond, totals);
    LeafData(l, leaf, totals);
    totals.billboards = Count(bill.billboardCount, MaxMaps);
    billboard.Add(totals.billboards);
    billboard.Add(bill.billboardWidth);
    billboard.Add(bill.billboardHeight);
    billboard.Add(bill.billboardScale);
    billboard.Floats(bill.billboardData, 8 * totals.billboards);
    RuntimeBank bank;
    tree.GetMapBank(bank.Get());
    MapData(bank.Get(), maps);
    tree.DeleteTransientData();
    tree.DeleteBranchGeometry();
    tree.DeleteFrondGeometry();
    tree.DeleteLeafGeometry();
    fprintf(report, "%d,%u,%u,%u,%u,%u,%u,%u,%u,%u,%016llx,%016llx,%016llx,%016llx,%016llx,%016llx\n",
            i, totals.vertices, totals.indices, totals.levels, totals.leafCount, totals.cards,
            totals.meshLeaves, totals.billboards, totals.collisions, totals.unusedNonFinite,
            (unsigned long long)info.value, (unsigned long long)branch.value, (unsigned long long)frond.value,
            (unsigned long long)leaf.value, (unsigned long long)billboard.value, (unsigned long long)maps.value);
}

#ifndef DAO_TREE_CACHE
void CheckWind(const std::string &root, FILE *report, FILE *samples, bool useProvider)
{
    auto config = Read(root + "/wind.txt");
    const Word length = Word(config.size());
    config.push_back(0);
    auto records = Read(root + "/wind.bin");
    constexpr Word stride = 9 * sizeof(float);
    Require(records.size() % stride == 0, "Wind record size");
    fprintf(report, "profile,frames,matrices,angles,wind_hash,camera_hash\n");
    for (Word i = 0; i < records.size() / stride; ++i) {
        // Start each path in a fresh process. The library keeps global camera
        // state and may consume random numbers while a profile is advanced.
        std::unique_ptr<RuntimeWind> direct;
        dao::port::vegetation::WindOwner provider;
        float v[9];
        std::memcpy(v, records.data() + i * stride, sizeof(v));
        unsigned matrices, angles;
        auto copy = config;
        if (useProvider) {
            provider = dao::port::vegetation::createWind();
            Require(provider->loadProfile(), "Load game wind profile");
            provider->setDirection(v[0], {v[1], v[2], v[3]});
            provider->setGust(v[4], v[5], v[6], v[7], v[8]);
            matrices = provider->matrixCount();
            angles = provider->leafAngleCount();
        } else {
            direct = std::make_unique<RuntimeWind>();
            auto &w = direct->Get();
            Require(w.Load(reinterpret_cast<char *>(copy.data()), length), "Wind configuration");
            w.SetWindStrengthAndDirection(v[0], v[1], v[2], v[3]);
            w.SetGusting(v[4], v[5], v[6], v[7], v[8]);
            matrices = w.GetNumWindMatrices();
            angles = w.GetNumLeafAngleMatrices();
        }
        Require(matrices == 6 && angles == 8, "Wind profile counts");
        Tree::SetNumWindMatrices(int(matrices));
        Fingerprint wind, camera;
        bool moving = false;
        constexpr Word frames = 120;
        const float directions[4][3] = {{1,0,0}, {0,1,0}, {-1,0,0}, {0,0.8f,0.6f}};
        for (Word frame = 0; frame < frames; ++frame) {
            float eye[3]{float(frame), -3.f, 10.f}, p[3]{}, d[3]{};
            float a, b;
            if (useProvider) {
                auto &view = dao::port::vegetation::view();
                const float *dir = directions[frame / 30];
                view.camera({{eye[0],eye[1],eye[2]}, {dir[0],dir[1],dir[2]}});
                auto state = view.camera();
                auto heading = view.angles();
                std::copy_n(state.position.data(), 3, p);
                std::copy_n(state.direction.data(), 3, d);
                a = heading.azimuth;
                b = heading.pitch;
            } else {
                Tree::SetCamera(eye, directions[frame / 30]);
                Tree::GetCamera(p, d);
                Tree::GetCameraAngles(a, b);
            }
            camera.Floats(p, 3); camera.Floats(d, 3); camera.Add(a); camera.Add(b);
            RuntimeBillboard box;
            Tree::UpdateBillboardLighting(box.Get());
            camera.Floats(box.Get().normals, 12);
            camera.Floats(box.Get().binormals, 12);
            camera.Floats(box.Get().tangents, 12);
            dao::port::vegetation::Wind sample;
            if (useProvider) {
                sample = provider->sample(frame / 60.0f, {d[0], d[1], d[2]});
            } else {
                auto &w = direct->Get();
                w.Advance(frame / 60.0f, true, false, d[0], d[1], d[2]);
                for (Word j = 0; j < matrices; ++j)
                    std::copy_n(w.GetWindMatrix(j), 16, sample.matrices[j].data());
                Require(w.GetRockAngles(sample.rock.data()) && w.GetRustleAngles(sample.rustle.data()),
                        "Leaf angle update");
                sample.strength = w.GetFinalStrength();
            }
            auto record = [samples](const float *values, size_t n) {
                Require(fwrite(values, sizeof(float), n, samples) == n, "Write wind sample");
            };
            for (const auto &matrix : sample.matrices)
                record(matrix.data(), matrix.size());
            record(sample.rock.data(), sample.rock.size());
            record(sample.rustle.data(), sample.rustle.size());
            record(&sample.strength, 1);
            for (Word j = 0; j < matrices; ++j)
                wind.Floats(sample.matrices[j].data(), 16);
            wind.Floats(sample.rock.data(), angles);
            wind.Floats(sample.rustle.data(), angles);
            float strength = sample.strength;
            Require(std::isfinite(strength), "Non-finite wind");
            moving |= (sample.rock[0] != 0 || sample.rustle[0] != 0) && strength > 0;
            wind.Add(strength);
        }
        Require(moving, "The wind never moved");
        fprintf(report, "%u,%u,%u,%u,%016llx,%016llx\n", i, frames, matrices,
                angles, wind.value, camera.value);
    }
}
#endif
} // namespace

int main(int argc, char **argv)
{
    const bool adapter = argc == 4 && std::string(argv[3]) == "--provider";
    if (argc != 3 && !adapter) return 2;
    static Allocator allocator;
    int index = -1;
    try {
        const int count = std::atoi(argv[2]);
        Require(count > 0 && count <= 100000, "Number of trees");
        using File = std::unique_ptr<FILE, int (*)(FILE *)>;
#ifdef DAO_TREE_CACHE
        if (adapter) return 2;
        Tree::SetAllocator(&allocator);
        Tree::SetTextureFlip(true);
        Tree::SetNumWindMatrices(6);
#else
        File wind(fopen(adapter ? "provider-wind.csv" : "wind.csv", "wb"), fclose);
        File samples(fopen(adapter ? "provider-wind.bin" : "direct-wind.bin", "wb"), fclose);
        Require(wind && samples, "Open wind reports");
#ifdef _WIN64
        Tree::SetAllocator(&allocator);
#endif
        Tree::SetTextureFlip(true);
        CheckWind(argv[1], wind.get(), samples.get(), adapter);
        Require(!fflush(samples.get()) && !fflush(wind.get()), "Flush wind results");
        if (adapter) {
#ifdef _WIN64
            Tree::SetAllocator(nullptr);
#endif
            return 0;
        }
#endif
        File trees(fopen("trees.csv", "wb"), fclose);
        Require(trees != nullptr, "Open tree reports");
        setvbuf(trees.get(), nullptr, _IONBF, 0);
        fprintf(trees.get(), "id,vertices,indices,levels,leaves,cards,mesh_leaves,billboards,colliders,unused_nonfinite_positions,"
                             "parameters,branches,fronds,leaf_geometry,billboard_geometry,maps\n");
        for (index = 0; index < count; ++index)
            CheckTree(argv[1], index, trees.get());
#if defined(_WIN64) || defined(DAO_TREE_CACHE)
        Require(allocator.allocations && allocator.allocations == allocator.releases, "Leaked view memory");
        Tree::SetAllocator(nullptr);
#endif
        printf("Trees %d, pointer %zu, native view allocations %u releases %u\n", count, sizeof(void *),
               allocator.allocations, allocator.releases);
        return 0;
    } catch (const std::exception &e) {
        fprintf(stderr, "Tree test failed at %d. %s\n", index, e.what());
        return 1;
    }
}
