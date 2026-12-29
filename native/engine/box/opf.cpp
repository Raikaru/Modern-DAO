#include "opf.h"
#include "Physics/StaticPhysicsStream.h"
#include <tinyxml.h>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstring>
#include <initializer_list>
#include <stdexcept>
#include <string_view>
#include <unordered_map>

namespace dao::campaign {
namespace {
namespace wire = Physics::StaticStream;
using namespace collision;
using Element = TiXmlElement;
using Text = std::string_view;
using Names = std::unordered_map<Text, size_t>;
using wire::Word;

void require(bool ok, const char *why)
{
    if (!ok) throw std::runtime_error(why);
}

// TinyXML builds a recursive DOM. Bound its input and recursion before
// parsing. These exports contain plain ASCII tags, attributes and numbers.
// The largest PC collection is under 10 MiB, 114k elements, 8 levels.
void checkXml(Text xml)
{
    for (unsigned char c : xml)
        require((c == '\r' || c == '\n' || c == '\t' || (c >= 32 && c <= 126)) &&
                c != '&' && c != '!' && c != '?', "unsupported OPF markup");
    size_t depth = 0, count = 0;
    for (size_t pos = xml.find('<'); pos != Text::npos; pos = xml.find('<', pos + 1)) {
        const auto end = xml.find_first_of("<>", pos + 1);
        require(end != Text::npos && xml[end] == '>' && end > pos + 1 && end - pos <= 4096,
                "invalid OPF tag");
        const auto tag = xml.substr(pos + 1, end - pos - 1);
        // The exporter quotes attributes with double quotes. A delimiter
        // hidden inside one would invalidate the depth count below.
        require(tag.find('\'') == Text::npos && std::count(tag.begin(), tag.end(), '"') % 2 == 0 &&
                std::count(tag.begin(), tag.end(), '=') <= 16, "invalid OPF attributes");
        if (tag.front() == '/') {
            require(depth != 0, "invalid OPF nesting");
            --depth;
        } else {
            require(++count <= 160000 && depth < 12, "OPF element limit");
            if (tag.back() != '/') ++depth;
        }
        pos = end;
    }
    require(!depth, "incomplete OPF document");
}

const Element &child(const Element &e, const char *tag)
{
    const auto *found = e.FirstChildElement(tag);
    require(found && !found->NextSiblingElement(tag), "missing or repeated OPF field");
    return *found;
}

const char *attr(const Element &e, const char *key)
{
    const char *value = e.Attribute(key);
    require(value && *value, "missing OPF attribute");
    return value;
}

Text text(const Element &e)
{
    require(!e.FirstChildElement(), "unexpected nested OPF value");
    return e.GetText() ? e.GetText() : "";
}

bool listed(Text tag, std::initializer_list<Text> allowed)
{
    return std::find(allowed.begin(), allowed.end(), tag) != allowed.end();
}

void fields(const Element &parent, std::initializer_list<Text> allowed)
{
    for (auto *e = parent.FirstChildElement(); e; e = e->NextSiblingElement())
        require(listed(e->Value(), allowed), "unsupported OPF descriptor");
}

struct Numbers {
    Text rest;
    bool more()
    {
        rest.remove_prefix(std::min(rest.size(), rest.find_first_not_of(" \t\n\r")));
        return !rest.empty();
    }
    template<class T> T next()
    {
        require(more(), "missing OPF number");
        T value;
        const char *begin = rest.data();
        const auto parsed = std::from_chars(begin, begin + rest.size(), value);
        require(parsed.ec == std::errc{}, "invalid OPF number");
        rest.remove_prefix(size_t(parsed.ptr - begin));
        require(rest.empty() || rest.find_first_of(" \t\n\r") == 0, "invalid OPF separator");
        return value;
    }
    float scalar()
    {
        const float f = next<float>();
        require(std::isfinite(f) && std::abs(f) <= 1e6f, "invalid OPF coordinate");
        return f;
    }
    Vec3 point() { return {scalar(), scalar(), scalar()}; }
    void finish() { require(!more(), "extra OPF numbers"); }
};

Word integer(Text value)
{
    Numbers n{value};
    const auto result = n.next<Word>();
    n.finish();
    return result;
}

float scalar(Text value)
{
    Numbers n{value};
    const auto result = n.scalar();
    n.finish();
    return result;
}

Pose pose(const Element &e)
{
    // Three rows of rotation followed by translation. Pose stores columns.
    Numbers n{text(e)};
    const auto a = n.point(), b = n.point(), c = n.point();
    const Vec3 x{a.x, b.x, c.x}, y{a.y, b.y, c.y}, z{a.z, b.z, c.z};
    const Vec3 cross{x.y*y.z - x.z*y.y, x.z*y.x - x.x*y.z, x.x*y.y - x.y*y.x};
    auto dot = [](Vec3 u, Vec3 v) { return u.x*v.x + u.y*v.y + u.z*v.z; };
    require(std::abs(dot(x,x) - 1) < .01f && std::abs(dot(y,y) - 1) < .01f &&
            std::abs(dot(z,z) - 1) < .01f && std::abs(dot(x,y)) < .01f &&
            std::abs(dot(x,z)) < .01f && std::abs(dot(y,z)) < .01f &&
            dot(cross,z) > .99f, "invalid OPF rotation");
    Pose result{x, y, z, n.point()};
    n.finish();
    return result;
}

// The XML names map to the same flag bits as in the binary collection.
Word flags(const Element &container, std::initializer_list<Text> names)
{
    Word bits = 0, seen = 0;
    for (auto *e = container.FirstChildElement(); e; e = e->NextSiblingElement()) {
        const auto it = std::find(names.begin(), names.end(), Text(e->Value()));
        require(it != names.end(), "unknown OPF flag");
        const Word bit = 1u << (it - names.begin());
        const auto value = text(*e);
        require(!(seen & bit) && (value == "true" || value == "false"), "invalid OPF flag");
        seen |= bit;
        if (value == "true") bits |= bit;
    }
    return bits;
}

Mesh mesh(const Element &e)
{
    fields(e, {"materialIndices", "heightFieldVerticalAxis", "heightFieldVerticalExtent",
               "pmapSize", "pmapDensity", "pmapData", "convexEdgeThreshold", "cookedDataSize",
               "cookedData", "NxSimpleTriangleMesh"});
    require(text(child(e, "materialIndices")).empty() && text(child(e, "cookedData")).empty() &&
            integer(text(child(e, "cookedDataSize"))) == 0 && text(child(e, "pmapData")).empty() &&
            integer(text(child(e, "pmapSize"))) == 0, "unsupported OPF mesh payload");
    // Some exported terrain has height-field hints alongside its explicit
    // triangle soup. As in the binary reader, use that geometry directly.
    const auto &data = child(e, "NxSimpleTriangleMesh");
    fields(data, {"NxMeshFlags", "points", "triangles"});
    const auto bits = flags(child(data, "NxMeshFlags"),
                            {"NX_MF_FLIPNORMALS", "NX_MF_16_BIT_INDICES", "NX_MF_HARDWARE_MESH"});
    require(!(bits & ~1u), "unsupported OPF mesh flags");
    Mesh result;
    result.flipNormals = bits & 1;
    Numbers points{text(child(data, "points"))}, indices{text(child(data, "triangles"))};
    while (points.more()) result.points.push_back(points.point());
    while (indices.more()) {
        const auto i = indices.next<Word>();
        require(i < result.points.size(), "OPF triangle index out of range");
        result.indices.push_back(static_cast<int32_t>(i));
    }
    require(result.points.size() >= 3 && !result.indices.empty() && result.indices.size() % 3 == 0,
            "incomplete OPF triangle mesh");
    return result;
}

Shape shape(const Element &e, const Names &meshes)
{
    const Text tag = e.Value();
    Shape result;
    if (tag == "NxBoxShapeDesc") {
        fields(e, {"NxShapeDesc"});
        Numbers n{attr(e, "dimensions")};
        const auto d = n.point();
        n.finish();
        require(d.x > 0 && d.y > 0 && d.z > 0, "invalid OPF box");
        result.extents = d;
    } else if (tag == "NxSphereShapeDesc" || tag == "NxCapsuleShapeDesc") {
        result.kind = Kind::sphere;
        result.radius = scalar(attr(e, "radius"));
        require(result.radius > 0, "invalid OPF radius");
        if (tag == "NxCapsuleShapeDesc") {
            fields(e, {"NxShapeDesc", "NxCapsuleShapeFlag"});
            result.kind = Kind::capsule;
            result.height = scalar(attr(e, "height"));
            require(result.height >= 0 && !flags(child(e, "NxCapsuleShapeFlag"), {"NX_SWEPT_SHAPE"}),
                    "unsupported OPF capsule");
        } else {
            fields(e, {"NxShapeDesc"});
        }
    } else if (tag == "NxTriangleMeshShapeDesc") {
        fields(e, {"NxShapeDesc", "NxMeshShapeFlag", "meshPagingMode"});
        require(!flags(child(e, "NxMeshShapeFlag"),
                       {"NX_MESH_SMOOTH_SPHERE_COLLISIONS", "NX_MESH_DOUBLE_SIDED"}),
                "unsupported OPF mesh shape flags");
        const auto found = meshes.find(attr(e, "meshData"));
        require(found != meshes.end(), "missing OPF mesh");
        result.kind = Kind::mesh;
        result.mesh = found->second;
    } else throw std::runtime_error("unsupported OPF shape");

    const auto &base = child(e, "NxShapeDesc");
    fields(base, {"localPose", "NxShapeFlag", "group", "materialIndex", "CCDSkeleton",
                  "shapeDensity", "shapeMass", "skinWidth", "NxGroupsMask"});
    if (base.FirstChildElement("CCDSkeleton"))
        require(text(child(base, "CCDSkeleton")).empty(), "unsupported OPF CCD skeleton");
    result.local = pose(child(base, "localPose"));
    result.flags = flags(child(base, "NxShapeFlag"), {
        "NX_TRIGGER_ON_ENTER", "NX_TRIGGER_ON_LEAVE", "NX_TRIGGER_ON_STAY", "NX_SF_VISUALIZATION",
        "NX_SF_DISABLE_COLLISION", "NX_SF_FEATURE_INDICES", "NX_SF_DISABLE_RAYCASTING",
        "NX_SF_POINT_CONTACT_FORCE", "NX_SF_FLUID_DRAIN", "", "NX_SF_FLUID_DISABLE_COLLISION",
        "NX_SF_FLUID_TWOWAY", "NX_SF_DISABLE_RESPONSE", "NX_SF_DYNAMIC_DYNAMIC_CCD",
        "NX_SF_DISABLE_SCENE_QUERIES", "NX_SF_CLOTH_DRAIN", "NX_SF_CLOTH_DISABLE_COLLISION",
        "NX_SF_CLOTH_TWOWAY", "NX_SF_SOFTBODY_DRAIN", "NX_SF_SOFTBODY_DISABLE_COLLISION",
        "NX_SF_SOFTBODY_TWOWAY"});
    result.group = integer(text(child(base, "group")));
    result.material = integer(text(child(base, "materialIndex")));
    result.skin = scalar(text(child(base, "skinWidth")));
    const auto &mask = child(base, "NxGroupsMask");
    result.mask = integer(attr(mask, "bits0"));
    require(result.group < 32 && result.material <= UINT16_MAX && !integer(attr(mask, "bits1")) &&
            !integer(attr(mask, "bits2")) && !integer(attr(mask, "bits3")), "invalid OPF shape metadata");
    return result;
}

struct Records {
    const wire::Data &file;
    Word actors = 0, shapes = 0;

    Actor actor(const Element &e, const Names &meshes)
    {
        require(Text(attr(e, "hasBody")) == "false", "dynamic OPF actor");
        Actor result;
        result.pose = pose(child(e, "globalPose"));
        result.actorFlags = flags(child(e, "NxActorFlag"), {
            "NX_AF_DISABLE_COLLISION", "NX_AF_DISABLE_RESPONSE", "NX_AF_LOCK_COM",
            "NX_AF_FLUID_DISABLE_COLLISION", "NX_AF_CONTACT_MODIFICATION",
            "NX_AF_FORCE_CONE_FRICTION", "NX_AF_USER_ACTOR_PAIR_FILTERING"});
        result.actorGroup = integer(text(child(e, "group")));
        require(result.actorGroup <= UINT16_MAX, "invalid OPF actor group");

        const char *links = attr(e, "userProperties");
        Word id;
        require(wire::Bindings::Index(links, id), "invalid OPF actor link");
        if (id != UINT32_MAX) {
            require(id == actors && actors < file.actorCount, "OPF actor link out of sequence");
            const auto *record = file.actors + wire::ActorStride * actors++;
            std::memcpy(&result.objectId, record, 4);
            std::memcpy(&result.roomId, record + 8, 4);
            std::memcpy(&result.soundMaterial, record + 12, 4);
        }
        for (auto *item = e.FirstChildElement(); item; item = item->NextSiblingElement()) {
            if (listed(item->Value(), {"globalPose", "density", "NxActorFlag", "group",
                                       "compartment", "dominanceGroup"})) continue;
            auto s = shape(*item, meshes);
            require(*links == ',' && wire::Bindings::Index(++links, id), "invalid OPF shape link");
            s.hasUserData = id != UINT32_MAX;
            if (s.hasUserData) {
                require(id == shapes && shapes < file.shapeCount, "OPF shape link out of sequence");
                const auto *record = file.shapes + wire::ShapeStride * shapes++;
                std::memcpy(&s.volume, record + 4, 4);
                s.emitter = record[8] != 0;
                s.group = 5; // StaticStream::Bindings::Attach rebinds linked level shapes.
            }
            result.shapes.push_back(s);
        }
        require(!*links && !result.shapes.empty(), "incomplete OPF actor");
        return result;
    }
};
} // namespace

collision::Area decodeOpf(const void *payload, size_t length)
{
    wire::Data data;
    require(length <= maxOpfSize && wire::Parse(payload, length, data), "invalid OPF envelope");
    const std::string xml(reinterpret_cast<const char *>(data.collection), data.collectionSize);
    checkXml(xml);
    TiXmlDocument document;
    document.SetTabSize(0);
    const auto *tail = document.Parse(xml.c_str(), nullptr, TIXML_ENCODING_LEGACY);
    const auto *root = document.RootElement();
    require(!document.Error() && (!tail || !*tail) && root && !root->NextSibling() &&
            Text(root->Value()) == "NXUSTREAM2", "invalid OPF XML");
    fields(*root, {"NxuPhysicsCollection"});
    const auto &collection = child(*root, "NxuPhysicsCollection");
    require(Text(attr(collection, "sdkVersion")) == "272" && Text(attr(collection, "nxuVersion")) == "103",
            "unsupported OPF version");
    fields(collection, {"NxPhysicsSDKDesc", "NxTriangleMeshDesc", "NxSceneDesc"});
    Area result;
    Names meshes;
    for (auto *e = collection.FirstChildElement("NxTriangleMeshDesc"); e;
         e = e->NextSiblingElement("NxTriangleMeshDesc")) {
        require(meshes.emplace(attr(*e, "id"), result.meshes.size()).second, "duplicate OPF mesh");
        result.meshes.push_back(mesh(*e));
    }

    // Only the static content is instantiated in the existing game scene.
    // The exported SDK, threading, solver and broad-phase settings are inert.
    const auto &scene = child(collection, "NxSceneDesc");
    require(Text(attr(scene, "hasFilter")) == "false" && text(child(scene, "groundPlane")) == "false" &&
            text(child(scene, "boundsPlanes")) == "false", "unsupported OPF scene geometry or filters");
    fields(scene, {"NxActorDesc", "filterBool", "filterOp0", "filterOp1", "filterOp2", "NxGroupsMask",
                   "gravity", "maxTimestep", "maxIter", "timeStepMethod", "maxBounds", "NxSceneLimits",
                   "simType", "groundPlane", "boundsPlanes", "NxSceneFlags", "internalThreadCount",
                   "backgroundThreadCount", "threadMask", "backgroundThreadMask", "simThreadStackSize",
                   "simThreadPriority", "workerThreadStackSize", "workerThreadPriority", "upAxis",
                   "subdivisionLevel", "staticStructure", "dynamicStructure"});
    Records records{data};
    for (auto *e = scene.FirstChildElement("NxActorDesc"); e; e = e->NextSiblingElement("NxActorDesc"))
        result.actors.push_back(records.actor(*e, meshes));
    require(records.actors == data.actorCount && records.shapes == data.shapeCount, "unbound OPF records");
    return result;
}
} // namespace dao::campaign
