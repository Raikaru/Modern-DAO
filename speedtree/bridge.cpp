// AMD64 implementation of the SpeedTree interface consumed by DAO. The
// Windows channel delegates to the DLL. Linux can use a local, static cache.
#if defined(DAO_TREE_CACHE)
#include "data/tree_channel.h"
#else
#include "channel.h"
#endif
#include "decode.h"
#include "SpeedTreeBatch.h"
#include "Port/Providers/SpeedTreeLods.h"
#include <map>
#include <mutex>

static_assert(sizeof(void *) == 8, "The bridge belongs in the AMD64 process");

namespace dao_tree
{
namespace
{
void releaseError(const char *message) noexcept
{
#if defined(DAO_TREE_CACHE)
    std::fputs(message, stderr);
#else
    OutputDebugStringA(message);
#endif
}

template<class... Values>
Packet Args(const Values &...values)
{
    Packet p;
    (p.Put(values), ...);
    return p;
}

struct TreeState
{
    Word id = 0;
    bool cached = false;
    TreeStats stats{};
    std::vector<Collision> collisions;
};

struct WindState
{
    Word id = 0;
    Word matrixCount = 0, angleCount = 0;
    std::vector<float> matrices, rock, rustle;
    float strength = 0;
    bool hasRock = false, hasRustle = false, cached = false;

    void Counts(Packet &p)
    {
        matrixCount = p.Number(MaxMatrices);
        angleCount = p.Number(MaxMatrices);
        cached = false;
    }

    void Update(Packet p)
    {
        Counts(p);
        matrices.resize(matrixCount * 16);
        rock.resize(angleCount);
        rustle.resize(angleCount);
        p.Read(matrices.data(), matrices.size() * sizeof(float));
        hasRock = p.Flag();
        hasRustle = p.Flag();
        p.Read(rock.data(), rock.size() * sizeof(float));
        p.Read(rustle.data(), rustle.size() * sizeof(float));
        strength = p.Get<float>();
        p.End();
        cached = true;
    }
};

struct Session
{
    std::mutex mutex;
    std::unique_ptr<Channel> channel;
    CSpeedTreeAllocator *allocator = nullptr;
    std::map<const Tree *, TreeState> trees;
    std::map<const CSpeedWind *, WindState> winds;
    std::map<Geometry *, GeometryViews> geometry;
    std::map<Bank *, std::unique_ptr<Arena>> maps;
    CameraState camera{};
    Frame frame{};
    bool haveCamera = false, haveFrame = false;
    Word last = 0;

    Word NewId()
    {
        Require(last != UINT32_MAX, "SpeedTree handle limit reached");
        return ++last;
    }

    Packet Call(Request op, Word id = 0, Packet input = {})
    {
        if (!channel) {
            auto worker = std::make_unique<Channel>();
            auto hello = worker->Call(Request::Hello);
            Require(hello.Get<Word>() == 4, "Expected a Win32 SpeedTree worker");
            Lighting light;
            Lod lod;
            Require(std::memcmp(&light, hello.Take(sizeof(light)), sizeof(light)) == 0 &&
                    std::memcmp(&lod, hello.Take(sizeof(lod)), sizeof(lod)) == 0,
                    "Unexpected SpeedTree 4.1 defaults");
            hello.End();
            channel = std::move(worker);
        }
        return channel->Call(op, id, std::move(input));
    }

    TreeState &Info(const Tree *t)
    {
        TreeState &state = trees.at(t);
        if (!state.cached) {
            auto data = Call(Request::TreeInfo, state.id);
            state.stats = data.Get<TreeStats>();
            state.collisions.resize(data.Number(MaxCollisions));
            data.Read(state.collisions.data(), state.collisions.size() * sizeof(Collision));
            data.End();
            state.cached = true;
        }
        return state;
    }

    WindState &Wind(const CSpeedWind *w)
    {
        auto &s = winds.at(w);
        if (!s.cached)
            s.Update(Call(Request::WindData, s.id));
        return s;
    }

    void Camera(Packet p)
    {
        camera = p.Get<CameraState>();
        p.End();
        haveCamera = true;
        haveFrame = false;
    }
};

// The DLL has process-wide camera and wind settings. Serialize complete
// request/reply pairs, including updates to the corresponding local caches.
Session &Shared()
{
    static Session state;
    return state;
}

struct Access
{
    Session &session = Shared();
    std::lock_guard<std::mutex> lock{session.mutex};
    Session *operator->() { return &session; }
};

void Configure(const Tree *t, Request op, Packet args)
{
    Access s;
    auto &state = s->trees.at(t);
    state.cached = false;
    s->Call(op, state.id, std::move(args)).End();
}

void Discard(Tree *t, Request op)
{
    Access s;
    s->Call(op, s->trees.at(t).id).End();
}
} // namespace
} // namespace dao_tree

using namespace dao_tree;

CSpeedTreeRT::CSpeedTreeRT()
{
    Access s;
    Word id = s->NewId();
    s->Call(Request::NewTree, id).End();
    s->trees[this].id = id;
}

CSpeedTreeRT::~CSpeedTreeRT()
{
    Access s;
    auto found = s->trees.find(this);
    if (found != s->trees.end()) {
        Word id = found->second.id;
        s->trees.erase(found);
        try { s->Call(Request::DropTree, id).End(); }
        catch (...) { releaseError("SpeedTree error while releasing tree\n"); }
    }
}

void CSpeedTreeRT::operator delete(void *p)
{
    // SpeedTreeLibrary::AddTree uses ::new SpeedTreeModel in the parent.
    ::operator delete(p);
}

void CSpeedTreeRT::SetAllocator(CSpeedTreeAllocator *allocator)
{
    // C++ callbacks belong to their originating process. The worker uses
    // the DLL's own allocator. The game owns the native mesh/map arrays.
    Access s;
    s->allocator = allocator;
}

CSpeedTreeRT::SGeometry::SGeometry()
{
    std::memset(this, 0, sizeof(*this));
    Shared(); // Ensure the registry outlives even statically constructed views.
}

CSpeedTreeRT::SGeometry::~SGeometry()
{
    Access s;
    s->geometry.erase(this);
}

CSpeedTreeRT::SMapBank::SMapBank()
{
    std::memset(this, 0, sizeof(*this));
    Shared();
}

CSpeedTreeRT::SMapBank::~SMapBank()
{
    Access s;
    s->maps.erase(this);
}

CSpeedTreeRT::SGeometry::S360Billboard::S360Billboard()
    : pad00{}, normals(nullptr), binormals(nullptr), tangents(nullptr)
{
}

// These two POD defaults are compared to the DLL constructors on connection.
CSpeedTreeRT::SLodValues::SLodValues()
    : branchLod(-1), branchAlpha(-1), frondLod(-1), frondAlpha(-1),
      leafLod0(-1), leafLod1(-1), leafAlpha0(-1), leafAlpha1(-1), billboardFade(0)
{
}

CSpeedTreeRT::SLightShaderParams::SLightShaderParams()
    : lightScalarGlobal(1), lightScalarBranch(1), lightScalarFrond(1), lightScalarLeaf(1),
      materialAmbientScalar(0.5f), billboardScalarY(1), billboardScalarX(1), billboardScalarZ(0.5f)
{
}

bool CSpeedTreeRT::LoadTree(const unsigned char *bytes, unsigned size)
{
    if (!bytes || !size || size > MaxBytes - 4)
        return false;
    Packet input = Args(size);
    input.Write(bytes, size);
    Access s;
    auto &state = s->trees.at(this);
    state.cached = false;
    auto result = s->Call(Request::LoadTree, state.id, std::move(input));
    bool ok = result.Flag();
    result.End();
    return ok;
}

bool CSpeedTreeRT::Compute(const float *matrix, unsigned seed, bool composite)
{
    Packet input = Args(seed);
    input.Flag(composite);
    input.Flag(matrix != nullptr);
    if (matrix) input.Write(matrix, 16 * sizeof(float));
    Access s;
    auto &state = s->trees.at(this);
    state.cached = false;
    auto response = s->Call(Request::Compute, state.id, std::move(input));
    bool ok = response.Flag();
    response.End();
    if (ok)
        s->Info(this);
    return ok;
}

void CSpeedTreeRT::GetGeometry(SGeometry &geometry, unsigned mask)
{
    Access s;
    auto p = s->Call(Request::GeometryData, s->trees.at(this).id, Args(mask));
    s->geometry[&geometry].Update(p, geometry, mask, s->allocator);
}

void CSpeedTreeRT::GetMapBank(SMapBank &maps) const
{
    Access s;
    auto p = s->Call(Request::MapData, s->trees.at(this).id);
    auto view = std::make_unique<Arena>(s->allocator);
    ReadBank(p, *view, maps);
    s->maps[&maps] = std::move(view);
}

void CSpeedTreeRT::GetLodValues(SLodValues &lod, float level)
{
    Access s;
    auto data = s->Call(Request::LodValues, s->trees.at(this).id, Args(level));
    data.Read(&lod, sizeof(lod));
    data.End();
}

void dao_tree::EvaluateLods(LodQuery *queries, std::size_t count)
{
    if (!count) return;
    Require(queries != nullptr, "Empty LOD query buffer");
    Access s;
    while (count) {
        Word n = Word(std::min<size_t>(count, MaxQueries));
        Packet request;
        request.data.reserve(4 + n * 8);
        Word active = 0;
        request.Put(active);
        for (Word i = 0; i < n; ++i) {
            if (queries[i].level <= 0)
                continue; // SetLod chooses a billboard without consulting the DLL.
            request.Put(s->trees.at(dao::port::vegetation::native(queries[i].model)).id);
            request.Put(queries[i].level);
            ++active;
        }
        if (active) {
            std::memcpy(request.data.data(), &active, sizeof(active));
            auto reply = s->Call(Request::LodBatch, 0, std::move(request));
            for (Word i = 0; i < n; ++i)
                if (!(queries[i].level <= 0)) {
                    Lod native;
                    reply.Read(&native, sizeof(native));
                    queries[i].values = dao::port::vegetation::detail(native);
                }
            reply.End();
        }
        count -= n;
        queries += n;
    }
}

void CSpeedTreeRT::GetBoundingBox(float *bounds) const
{
    Access s;
    auto &info = s->Info(this).stats;
    std::memcpy(bounds, info.bounds, sizeof(info.bounds));
}

int CSpeedTreeRT::GetNumCollisionObjects()
{
    Access s;
    return int(s->Info(this).collisions.size());
}

void CSpeedTreeRT::GetCollisionObject(unsigned index, ECollisionObjectType &kind,
                                      float *position, float *dimensions, float *rotation)
{
    Access s;
    const auto &c = s->Info(this).collisions.at(index);
    kind = ECollisionObjectType(c.type);
    std::memcpy(position, c.position, sizeof(c.position));
    std::memcpy(dimensions, c.dimensions, sizeof(c.dimensions));
    std::memcpy(rotation, c.rotation, sizeof(c.rotation));
}

void CSpeedTreeRT::GetLightShaderParams(SLightShaderParams &out) const
{
    Access s;
    std::memcpy(&out, s->Info(this).stats.lighting, sizeof(out));
}

CSpeedTreeRT::EWindMethod CSpeedTreeRT::GetBranchWindMethod() const
{
    Access s;
    return EWindMethod(s->Info(this).stats.branchWind);
}

CSpeedTreeRT::ELightingMethod CSpeedTreeRT::GetBranchLightingMethod() const
{
    Access s;
    return ELightingMethod(s->Info(this).stats.branchLighting);
}

int CSpeedTreeRT::GetNumBranchLodLevels() const { return Access()->Info(this).stats.levels[0]; }
int CSpeedTreeRT::GetNumFrondLodLevels() const { return Access()->Info(this).stats.levels[1]; }
int CSpeedTreeRT::GetNumLeafLodLevels() const { return Access()->Info(this).stats.levels[2]; }
const float *CSpeedTreeRT::GetBranchMaterial() const { return Access()->Info(this).stats.materials[0]; }
const float *CSpeedTreeRT::GetLeafMaterial() const { return Access()->Info(this).stats.materials[1]; }
const float *CSpeedTreeRT::GetFrondMaterial() const { return Access()->Info(this).stats.materials[2]; }
float CSpeedTreeRT::GetLeafLightingAdjustment() const { return Access()->Info(this).stats.adjustment; }

void CSpeedTreeRT::SetTreeSize(float size, float variance) { Configure(this, Request::Size, Args(size, variance)); }
void CSpeedTreeRT::SetBranchLightingMethod(ELightingMethod m) { Configure(this, Request::BranchLighting, Args(int(m))); }
void CSpeedTreeRT::SetLeafLightingMethod(ELightingMethod m) { Configure(this, Request::LeafLighting, Args(int(m))); }
void CSpeedTreeRT::SetFrondLightingMethod(ELightingMethod m) { Configure(this, Request::FrondLighting, Args(int(m))); }
void CSpeedTreeRT::SetBranchWindMethod(EWindMethod m) { Configure(this, Request::BranchWind, Args(int(m))); }
void CSpeedTreeRT::SetLeafWindMethod(EWindMethod m) { Configure(this, Request::LeafWind, Args(int(m))); }
void CSpeedTreeRT::SetFrondWindMethod(EWindMethod m) { Configure(this, Request::FrondWind, Args(int(m))); }
void CSpeedTreeRT::SetLeafRockingState(bool on) { Configure(this, Request::LeafRocking, Args(Word(on))); }
void CSpeedTreeRT::DeleteBranchGeometry() { Discard(this, Request::DeleteBranches); }
void CSpeedTreeRT::DeleteFrondGeometry() { Discard(this, Request::DeleteFronds); }
void CSpeedTreeRT::DeleteLeafGeometry() { Discard(this, Request::DeleteLeaves); }
void CSpeedTreeRT::DeleteTransientData() { Discard(this, Request::DeleteTransient); }

const char *CSpeedTreeRT::GetCurrentError()
{
    thread_local std::string error;
    Access s;
    auto result = s->Call(Request::ErrorText);
    error = result.Text();
    result.End();
    return error.c_str();
}

void CSpeedTreeRT::SetNumWindMatrices(int count) { Access()->Call(Request::MatrixCount, 0, Args(count)).End(); }
void CSpeedTreeRT::SetDropToBillboard(bool on) { Access()->Call(Request::BillboardDrop, 0, Args(Word(on))).End(); }
void CSpeedTreeRT::SetTextureFlip(bool on) { Access()->Call(Request::TextureFlip, 0, Args(Word(on))).End(); }

void CSpeedTreeRT::SetCamera(const float *p, const float *d)
{
    Packet input;
    input.Write(p, 3 * sizeof(float));
    input.Write(d, 3 * sizeof(float));
    Access s;
    s->Camera(s->Call(Request::SetCamera, 0, std::move(input)));
}

void CSpeedTreeRT::GetCamera(float *p, float *d)
{
    Access s;
    if (!s->haveCamera) s->Camera(s->Call(Request::Camera));
    std::memcpy(p, s->camera.position, sizeof(s->camera.position));
    std::memcpy(d, s->camera.direction, sizeof(s->camera.direction));
}

void CSpeedTreeRT::GetCameraAngles(float &azimuth, float &pitch)
{
    Access s;
    if (!s->haveCamera) s->Camera(s->Call(Request::Camera));
    azimuth = s->camera.azimuth;
    pitch = s->camera.pitch;
}

void CSpeedTreeRT::UpdateBillboardLighting(SGeometry::S360Billboard &billboard)
{
    Access s;
    if (!s->haveFrame) {
        auto p = s->Call(Request::BillboardLight);
        s->frame = p.Get<Frame>();
        p.End();
        s->haveFrame = true;
    }
    thread_local Frame view;
    view = s->frame;
    billboard.normals = view.normal;
    billboard.binormals = view.binormal;
    billboard.tangents = view.tangent;
}

CSpeedWind::CSpeedWind() : unk0(0)
{
    Access s;
    Word id = s->NewId();
    auto result = s->Call(Request::NewWind, id);
    WindState &state = s->winds[this];
    state.id = id;
    state.Counts(result);
    result.End();
}

CSpeedWind::~CSpeedWind()
{
    Access s;
    auto found = s->winds.find(this);
    if (found != s->winds.end()) {
        Word id = found->second.id;
        s->winds.erase(found);
        try { s->Call(Request::DropWind, id).End(); }
        catch (...) { releaseError("SpeedTree error while releasing wind\n"); }
    }
}

bool CSpeedWind::Load(char *data, unsigned length)
{
    if (!data || !length || length > MaxBytes - 4)
        return false;
    auto p = Args(length);
    p.Write(data, length);
    Access s;
    auto &state = s->winds.at(this);
    auto result = s->Call(Request::LoadWind, state.id, std::move(p));
    bool ok = result.Flag();
    state.Counts(result);
    result.End();
    return ok;
}

void CSpeedWind::SetWindStrengthAndDirection(float strength, float x, float y, float z)
{
    Access s;
    auto &state = s->winds.at(this);
    s->Call(Request::WindDirection, state.id, Args(strength, x, y, z)).End();
    state.cached = false;
}

void CSpeedWind::SetGusting(float low, float high, float frequency, float minTime, float maxTime)
{
    Access s;
    auto &state = s->winds.at(this);
    s->Call(Request::Gusting, state.id, Args(low, high, frequency, minTime, maxTime)).End();
    state.cached = false;
}

void CSpeedWind::Advance(float time, bool updateMatrices, bool updateAngles, float x, float y, float z)
{
    Access s;
    auto &state = s->winds.at(this);
    auto input = Args(time, Word(updateMatrices), Word(updateAngles), x, y, z);
    state.Update(s->Call(Request::Advance, state.id, std::move(input)));
}

unsigned CSpeedWind::GetNumWindMatrices() const { return Access()->winds.at(this).matrixCount; }
unsigned CSpeedWind::GetNumLeafAngleMatrices() const { return Access()->winds.at(this).angleCount; }
float CSpeedWind::GetFinalStrength() { return Access()->Wind(this).strength; }

float *CSpeedWind::GetWindMatrix(unsigned index) const
{
    Access s;
    auto &w = s->Wind(this);
    return index < w.matrixCount ? w.matrices.data() + index * 16 : nullptr;
}

bool CSpeedWind::GetRockAngles(float *out) const
{
    Access s;
    const auto &w = s->Wind(this);
    if (!out || !w.hasRock) return false;
    std::copy(w.rock.begin(), w.rock.end(), out);
    return true;
}

bool CSpeedWind::GetRustleAngles(float *out) const
{
    Access s;
    const auto &w = s->Wind(this);
    if (!out || !w.hasRustle) return false;
    std::copy(w.rustle.begin(), w.rustle.end(), out);
    return true;
}
