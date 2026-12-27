// This executable links only to the user's Win32 4.1 DLL and the CRT.
// It has no path-based asset RPC, registry changes or network listener.
#include "encode.h"
#include <map>

namespace dao_tree
{
static void WindCounts(Packet &out, const CSpeedWind &wind)
{
    out.Put(Count(wind.GetNumWindMatrices(), MaxMatrices));
    out.Put(Count(wind.GetNumLeafAngleMatrices(), MaxMatrices));
}

static void WindValues(Packet &out, CSpeedWind &wind)
{
    WindCounts(out, wind);
    for (Word i = 0; i < wind.GetNumWindMatrices(); ++i)
        out.Write(wind.GetWindMatrix(i), 16 * sizeof(float));
    std::vector<float> rock(wind.GetNumLeafAngleMatrices()), rustle(rock.size());
    out.Flag(!rock.empty() && wind.GetRockAngles(rock.data()));
    out.Flag(!rustle.empty() && wind.GetRustleAngles(rustle.data()));
    out.Write(rock.data(), rock.size() * sizeof(float));
    out.Write(rustle.data(), rustle.size() * sizeof(float));
    out.Put(wind.GetFinalStrength());
}

static void TreeInfo(Packet &out, Tree &t)
{
    TreeStats values{};
    t.GetBoundingBox(values.bounds);
    const float *colors[] = {t.GetBranchMaterial(), t.GetLeafMaterial(), t.GetFrondMaterial()};
    for (Word i = 0; i < 3; ++i) {
        Require(colors[i] != nullptr, "Missing tree material");
        std::memcpy(values.materials[i], colors[i], sizeof(values.materials[i]));
    }
    Lighting params;
    t.GetLightShaderParams(params);
    std::memcpy(values.lighting, &params, sizeof(params));
    values.adjustment = t.GetLeafLightingAdjustment();
    values.levels[0] = t.GetNumBranchLodLevels();
    values.levels[1] = t.GetNumFrondLodLevels();
    values.levels[2] = t.GetNumLeafLodLevels();
    values.branchWind = int(t.GetBranchWindMethod());
    values.branchLighting = int(t.GetBranchLightingMethod());
    out.Put(values);
    const Word n = Count(t.GetNumCollisionObjects(), MaxCollisions);
    out.Put(n);
    for (Word i = 0; i < n; ++i) {
        Collision c{};
        Tree::ECollisionObjectType kind{};
        t.GetCollisionObject(i, kind, c.position, c.dimensions, c.rotation);
        c.type = int(kind);
        out.Put(c);
    }
}

static void Camera(Packet &out)
{
    CameraState camera{};
    Tree::GetCamera(camera.position, camera.direction);
    Tree::GetCameraAngles(camera.azimuth, camera.pitch);
    out.Put(camera);
}

class Worker
{
    std::map<Word, std::unique_ptr<RuntimeTree>> trees;
    std::map<Word, std::unique_ptr<RuntimeWind>> winds;

public:
    void Run(Request op, Word id, Packet &in, Packet &out)
    {
        auto tree = [&]() -> Tree & { return trees.at(id)->Get(); };
        auto wind = [&]() -> CSpeedWind & { return winds.at(id)->Get(); };
        auto light = [&]() { return static_cast<Tree::ELightingMethod>(in.Get<int>()); };
        auto method = [&]() { return static_cast<Tree::EWindMethod>(in.Get<int>()); };
        switch (op) {
        case Request::Hello: {
            out.Put(Word(sizeof(void *)));
            Lighting lightDefaults;
            Lod lodDefaults;
            out.Put(lightDefaults);
            out.Put(lodDefaults);
            break;
        }
        case Request::NewTree:
            Require(id && !trees.count(id), "Invalid tree identifier");
            trees.emplace(id, std::make_unique<RuntimeTree>());
            break;
        case Request::DropTree:
            Require(trees.erase(id) == 1, "Unknown tree identifier");
            break;
        case Request::LoadTree: {
            Word length = in.Number(MaxBytes);
            Require(length > 0, "Empty tree");
            out.Flag(tree().LoadTree(in.Take(length), length));
            break;
        }
        case Request::Compute: {
            Word seed = in.Get<Word>();
            bool composite = in.Flag();
            bool transformed = in.Flag();
            float matrix[16]{};
            if (transformed)
                in.Read(matrix, sizeof(matrix));
            out.Flag(tree().Compute(transformed ? matrix : nullptr, seed, composite));
            break;
        }
        case Request::Size: {
            float size = in.Get<float>();
            float variance = in.Get<float>();
            tree().SetTreeSize(size, variance);
            break;
        }
        case Request::BranchLighting: tree().SetBranchLightingMethod(light()); break;
        case Request::LeafLighting: tree().SetLeafLightingMethod(light()); break;
        case Request::FrondLighting: tree().SetFrondLightingMethod(light()); break;
        case Request::BranchWind: tree().SetBranchWindMethod(method()); break;
        case Request::LeafWind: tree().SetLeafWindMethod(method()); break;
        case Request::FrondWind: tree().SetFrondWindMethod(method()); break;
        case Request::LeafRocking: tree().SetLeafRockingState(in.Flag()); break;
        case Request::DeleteBranches: tree().DeleteBranchGeometry(); break;
        case Request::DeleteLeaves: tree().DeleteLeafGeometry(); break;
        case Request::DeleteFronds: tree().DeleteFrondGeometry(); break;
        case Request::DeleteTransient: tree().DeleteTransientData(); break;
        case Request::TreeInfo: TreeInfo(out, tree()); break;
        case Request::GeometryData: WriteGeometry(out, tree(), in.Number(15)); break;
        case Request::MapData: WriteBank(out, tree()); break;
        case Request::LodValues: {
            Lod lod;
            tree().GetLodValues(lod, in.Get<float>());
            out.Put(lod);
            break;
        }
        case Request::LodBatch: {
            Word count = in.Number(MaxQueries);
            out.data.reserve(count * sizeof(Lod));
            for (Word i = 0; i < count; ++i) {
                auto &t = trees.at(in.Get<Word>())->Get();
                Lod lod;
                t.GetLodValues(lod, in.Get<float>());
                out.Put(lod);
            }
            break;
        }
        case Request::ErrorText: out.Text(Tree::GetCurrentError()); break;
        case Request::MatrixCount: Tree::SetNumWindMatrices(int(in.Number(MaxMatrices))); break;
        case Request::TextureFlip: Tree::SetTextureFlip(in.Flag()); break;
        case Request::BillboardDrop: Tree::SetDropToBillboard(in.Flag()); break;
        case Request::SetCamera: {
            float p[3], d[3];
            in.Read(p, sizeof(p));
            in.Read(d, sizeof(d));
            Tree::SetCamera(p, d);
            Camera(out);
            break;
        }
        case Request::Camera: Camera(out); break;
        case Request::BillboardLight: {
            RuntimeBillboard owner;
            auto &b = owner.Get();
            Tree::UpdateBillboardLighting(b);
            out.Write(b.normals, sizeof(Frame::normal));
            out.Write(b.binormals, sizeof(Frame::binormal));
            out.Write(b.tangents, sizeof(Frame::tangent));
            break;
        }
        case Request::NewWind:
            Require(id && !winds.count(id), "Invalid wind identifier");
            winds.emplace(id, std::make_unique<RuntimeWind>());
            WindCounts(out, wind());
            break;
        case Request::DropWind:
            Require(winds.erase(id) == 1, "Unknown wind identifier");
            break;
        case Request::LoadWind: {
            Word n = in.Number(MaxBytes);
            std::vector<char> text(n + 1);
            in.Read(text.data(), n);
            out.Flag(wind().Load(text.data(), n));
            WindCounts(out, wind());
            break;
        }
        case Request::WindDirection: {
            float v[4];
            in.Read(v, sizeof(v));
            wind().SetWindStrengthAndDirection(v[0], v[1], v[2], v[3]);
            break;
        }
        case Request::Gusting: {
            float v[5];
            in.Read(v, sizeof(v));
            wind().SetGusting(v[0], v[1], v[2], v[3], v[4]);
            break;
        }
        case Request::Advance: {
            float time = in.Get<float>();
            bool updateMatrix = in.Flag();
            bool updateAngles = in.Flag();
            float d[3];
            in.Read(d, sizeof(d));
            wind().Advance(time, updateMatrix, updateAngles, d[0], d[1], d[2]);
            WindValues(out, wind());
            break;
        }
        case Request::WindData: WindValues(out, wind()); break;
        default: throw std::runtime_error("Unsupported SpeedTree request");
        }
        in.End();
    }
};
} // namespace dao_tree

int main(int argc, char **argv)
{
    using namespace dao_tree;
    if (argc != 2 || std::strcmp(argv[1], "--stdio") != 0)
        return 2;
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    try {
        HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
        HANDLE output = GetStdHandle(STD_OUTPUT_HANDLE);
        Worker worker;
        Message request{};
        while (request.Receive(input)) {
            Message reply{request.op, request.object, {}};
            try {
                worker.Run(request.op, request.object, request.body, reply.body);
            } catch (const std::exception &e) {
                reply.op = Request::Error;
                reply.body = Packet{};
                reply.body.Text(e.what());
            }
            reply.Send(output);
        }
        return 0; // Parent closed its pipe. Destroy all remaining DLL objects.
    } catch (const std::exception &) {
        return 1;
    }
}
