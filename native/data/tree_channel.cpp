#include "tree_channel.h"
#include "resources.h"

#include <zlib.h>
#include <cmath>
#include <cstdlib>

namespace dao_tree {
namespace {
constexpr Word matrices = 6, angles = 8;
void windCounts(Packet &out)
{
    out.Put(matrices);
    out.Put(angles);
}

// The initial static renderer has no wind solver. Return the rest pose of
// the game's six wind matrices and keep both leaf animation channels still.
void restPose(Packet &out)
{
    windCounts(out);
    const float identity[16]{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    for (Word i = 0; i < matrices; ++i) out.Put(identity);
    out.Flag(true);
    out.Flag(true);
    out.Put(std::array<float, angles * 2>{});
    out.Put(0.f);
}

Frame billboardFrame(const CameraState &camera)
{
    Frame f{};
    const float x = std::cos(camera.azimuth), y = std::sin(camera.azimuth);
    for (int i = 0; i < 12; i += 3) {
        f.normal[i] = -x;
        f.normal[i+1] = -y;
        f.tangent[i] = y;
        f.tangent[i+1] = -x;
        f.binormal[i+2] = 1;
    }
    return f;
}
} // namespace

bool Channel::StaticTree::load(const Byte *data, Word length)
{
    namespace fs = std::filesystem;
    loaded = false;
    const char *folder = std::getenv("DAO_TREE_CACHE");
    if (!folder || !*folder) return false;
    char name[32];
    std::snprintf(name, sizeof(name), "%08x.tree", unsigned(crc32(0, data, length)));
    const auto path = fs::path(folder) / name;
    if (!fs::is_regular_file(path)) return false;
    Require(fs::file_size(path) <= MaxBytes, "Tree cache exceeds size limit");
    const auto bytes = dao::data::readFile(path);
    const dao::data::View view{bytes.data(), bytes.size()};
    Require(view.ascii(0, 8) == "DAOTREE1" && view.word(8) == Protocol &&
            view.word(12) == length && view.word(16) == parts.size() &&
            !std::memcmp(view.sub(20, length).p, data, length), "Stale or incompatible tree cache");
    size_t at = 20 + length;
    for (auto &part : parts) {
        const auto src = view.sub(at + 4, view.word(at));
        part.data.assign(src.p, src.p + src.size);
        part.pos = 0;
        at += src.size + 4;
    }
    Require(at == view.size && parts[7].data.size() == 257 * sizeof(Lod), "Incomplete tree cache");
    auto defaults = parts[0];
    const Lighting lighting;
    const Lod levels;
    Require(defaults.Get<Word>() == 4 &&
            !std::memcmp(&lighting, defaults.Take(sizeof(lighting)), sizeof(lighting)) &&
            !std::memcmp(&levels, defaults.Take(sizeof(levels)), sizeof(levels)), "Wrong cached runtime defaults");
    defaults.End();
    loaded = true;
    return true;
}

void Channel::StaticTree::lod(Packet &out, float level) const
{
    Require(loaded && std::isfinite(level), "Invalid tree detail request");
    const size_t sample = size_t(std::clamp(level, 0.f, 1.f) * 256.f + 0.5f);
    out.Write(parts[7].data.data() + sample * sizeof(Lod), sizeof(Lod));
}

Packet Channel::Call(Request op, Word id, Packet input)
{
    Packet out;
    auto get = [&]() -> StaticTree & {
        auto &tree = trees.at(id);
        Require(tree.loaded, "Missing cached tree");
        return tree;
    };
    switch (op) {
    case Request::Hello:
        out.Put(Word(4));
        out.Put(Lighting{});
        out.Put(Lod{});
        break;
    case Request::NewTree:
        Require(id && trees.try_emplace(id).second, "Invalid tree handle");
        break;
    case Request::DropTree:
        Require(trees.erase(id) == 1, "Unknown tree handle");
        break;
    case Request::LoadTree: {
        const auto n = input.Number(MaxBytes);
        const bool loaded = n && trees.at(id).load(input.Take(n), n);
        error = loaded ? "" : "Tree not prepared in DAO_TREE_CACHE";
        out.Flag(loaded);
        break;
    }
    case Request::Compute: {
        const auto seed = input.Get<Word>();
        const bool composite = input.Flag(), transformed = input.Flag();
        if (transformed) input.Take(16 * sizeof(float));
        const bool ok = trees.at(id).loaded && seed == 1 && composite && !transformed;
        if (!ok) error = "Only the default static tree configuration was cached";
        out.Flag(ok);
        break;
    }
    case Request::Size: {
        const auto size = input.Get<float>();
        const auto variance = input.Get<float>();
        Require(size == -1 && variance == -1, "Unexpected cached tree size");
        break;
    }
    case Request::BranchLighting: case Request::LeafLighting: case Request::FrondLighting:
    case Request::BranchWind: case Request::LeafWind: case Request::FrondWind:
        Require(input.Get<int>() == 0, "Unsupported cached tree mode");
        break;
    case Request::TreeInfo: out = get().parts[1]; break;
    case Request::MapData: out = get().parts[2]; break;
    case Request::GeometryData: {
        const Word mask = input.Number(15);
        Require(mask != 0, "Missing tree channel");
        for (Word i = 0; i < 4; ++i) if (mask & (1u << i)) {
            const auto &bytes = get().parts[3+i].data;
            out.Write(bytes.data(), bytes.size());
        }
        break;
    }
    case Request::LodValues: get().lod(out, input.Get<float>()); break;
    case Request::LodBatch:
        for (Word n = input.Number(MaxQueries); n; --n) {
            auto &tree = trees.at(input.Get<Word>());
            tree.lod(out, input.Get<float>());
        }
        break;
    case Request::ErrorText: out.Text(error.c_str()); break;
    case Request::SetCamera:
        input.Read(camera.position, sizeof(camera.position));
        input.Read(camera.direction, sizeof(camera.direction));
        camera.azimuth = std::atan2(camera.direction[1], camera.direction[0]);
        camera.pitch = std::asin(std::clamp(camera.direction[2], -1.f, 1.f));
        [[fallthrough]];
    case Request::Camera: out.Put(camera); break;
    case Request::BillboardLight: out.Put(billboardFrame(camera)); break;
    case Request::NewWind: windCounts(out); break;
    case Request::LoadWind: {
        const Word n = input.Number(MaxBytes);
        input.Take(n);
        out.Flag(n > 0);
        windCounts(out);
        break;
    }
    case Request::Advance:
        input.Take(6 * sizeof(Word));
        [[fallthrough]];
    case Request::WindData: restPose(out); break;
    case Request::WindDirection: input.Take(4 * sizeof(float)); break;
    case Request::Gusting: input.Take(5 * sizeof(float)); break;
    case Request::LeafRocking: case Request::TextureFlip: case Request::BillboardDrop:
        input.Flag();
        break;
    case Request::MatrixCount: input.Number(MaxMatrices); break;
    case Request::DeleteBranches: case Request::DeleteFronds: case Request::DeleteLeaves:
    case Request::DeleteTransient: case Request::DropWind: break;
    default: throw std::runtime_error("Unsupported cached tree request");
    }
    input.End();
    return out;
}
} // namespace dao_tree
