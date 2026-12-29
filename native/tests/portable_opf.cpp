// Exercise .opf decoding without game assets. The optional replay compares
// a real XML collection against its binary .arl counterpart supplied on stdin.
#include "box/opf.h"
#include "physics/world.h"
#include "Physics/StaticPhysicsStream.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>

namespace {
namespace wire = Physics::StaticStream;
using namespace dao::collision;
using dao::campaign::decodeOpf;
using Bytes = std::vector<unsigned char>;

void check(bool ok, const char *message)
{
    if (!ok) throw std::runtime_error(message);
}

const std::string sample = R"opf(
<NXUSTREAM2>
 <NxuPhysicsCollection sdkVersion="272" nxuVersion="103">
  <NxTriangleMeshDesc id="plane">
   <materialIndices/><pmapSize>0</pmapSize><pmapData/><cookedDataSize>0</cookedDataSize><cookedData/>
   <NxSimpleTriangleMesh>
    <points>0 0 0  1 0 0  0 1 0</points><triangles>0 1 2</triangles><NxMeshFlags/>
   </NxSimpleTriangleMesh>
  </NxTriangleMeshDesc>
  <NxSceneDesc hasFilter="false">
   <groundPlane>false</groundPlane><boundsPlanes>false</boundsPlanes>
   <NxActorDesc userProperties="0,0,-1" hasBody="false">
    <globalPose>0 -1 0  1 0 0  0 0 1  4 2 0</globalPose>
    <NxActorFlag><NX_AF_USER_ACTOR_PAIR_FILTERING>true</NX_AF_USER_ACTOR_PAIR_FILTERING></NxActorFlag>
    <group>8</group>
    <NxSphereShapeDesc radius="0.5">
     <NxShapeDesc>
      <localPose>1 0 0  0 1 0  0 0 1  1 0 0</localPose>
      <NxShapeFlag><NX_SF_VISUALIZATION>true</NX_SF_VISUALIZATION></NxShapeFlag>
      <group>2</group><materialIndex>0</materialIndex><skinWidth>0.05</skinWidth>
      <NxGroupsMask bits0="2147483648" bits1="0" bits2="0" bits3="0"/>
     </NxShapeDesc>
    </NxSphereShapeDesc>
    <NxTriangleMeshShapeDesc meshData="plane">
     <NxMeshShapeFlag/>
     <NxShapeDesc>
      <localPose>1 0 0  0 1 0  0 0 1  -2 0 0</localPose><NxShapeFlag/>
      <group>3</group><materialIndex>0</materialIndex><skinWidth>0.05</skinWidth>
      <NxGroupsMask bits0="32" bits1="0" bits2="0" bits3="0"/>
     </NxShapeDesc>
    </NxTriangleMeshShapeDesc>
   </NxActorDesc>
  </NxSceneDesc>
 </NxuPhysicsCollection>
</NXUSTREAM2>)opf";

Bytes envelope(const std::string &xml)
{
    Bytes bytes(16 + xml.size() + wire::ActorStride + wire::ShapeStride);
    auto *p = bytes.data();
    wire::Write(p, bytes.size());
    wire::Write(p + 4, xml.size());
    std::memcpy(p + 8, xml.data(), xml.size());
    p += 8 + xml.size();
    wire::Write(p, 1);
    wire::Write(p + 4, 44);
    wire::Write(p + 12, 27);
    wire::Write(p + 16, 3);
    p += 4 + wire::ActorStride;
    wire::Write(p, 1);
    const float volume = .5f;
    std::memcpy(p + 8, &volume, sizeof(volume));
    p[12] = 1;
    return bytes;
}

void synthetic()
{
    const auto bytes = envelope(sample);
    World world(decodeOpf(bytes.data(), bytes.size()));
    const auto hit = world.ray({4, 3, 2}, {0, 0, -4});
    check(hit && hit->objectId == 44 && hit->roomId == 27 && hit->soundMaterial == 3 &&
          hit->info.actorFlags == 64 && hit->info.actorGroup == 8 && hit->info.group == 5 &&
          hit->info.flags == 8 && hit->info.mask == 0x80000000u && hit->info.volume == .5f &&
          hit->info.emitter && std::abs(hit->point.z - .5f) < 1.e-5f, "OPF transform or binding");
    const auto &other = world.shapeInfo(0, 1);
    check(other.kind == Kind::mesh && !other.hasUserData && other.group == 3, "unlinked OPF shape");
    auto reject = [](const void *p, size_t size) {
        try { decodeOpf(p, size); }
        catch (const std::runtime_error &) { return; }
        throw std::runtime_error("malformed OPF accepted");
    };
    reject(bytes.data(), bytes.size() - 1);
    reject(bytes.data(), dao::campaign::maxOpfSize + 1);
    auto invalid = [&](const std::string &from, const std::string &to) {
        std::string xml = sample;
        xml.replace(xml.find(from), from.size(), to);
        const auto data = envelope(xml);
        reject(data.data(), data.size());
    };
    invalid("103", "999");
    invalid("0,0,-1", "0,0,1");
    invalid("0,0,-1", "0,-1,-1");
    invalid("0,0,-1", "0,0");
    invalid("hasBody=\"false\"", "hasBody=\"true\"");
    invalid("0 -1 0", "0 0 0");
    invalid("0.5", "nan");
    invalid("0.5", "1x");
    invalid("0 1 2", "0 1 3");
    invalid("<cookedData/>", "<cookedData>unavailable</cookedData>");
    invalid("<NxShapeFlag/>", "<NxShapeFlag/><CCDSkeleton>unsupported</CCDSkeleton>");
    invalid("meshData=\"plane\"", "meshData=\"absent\"");
    invalid("bits1=\"0\"", "bits1=\"1\"");
    invalid("2147483648", "4294967296");
    invalid("<NxMeshShapeFlag/>", "<NxMeshShapeFlag/><UnknownShape/>");
    invalid("<NxMeshShapeFlag/>", "<NxMeshShapeFlag/><NxMeshShapeFlag/>");
    invalid("<NxMeshShapeFlag/>", "<a><a><a><a><a><a><a><a/></a></a></a></a></a></a></a>");
    invalid("0.5", std::string(1, '\0'));
    invalid("0.5", "&#49;");
    invalid("</NXUSTREAM2>", "</NXUSTREAM2>junk");
}

void compare(const Area &a, const Area &b)
{
    float error = 0;
    const auto number = [&](float x, float y) {
        check(std::abs(x - y) <= 1.e-8f, "OPF numeric field differs");
        error = std::max(error, std::abs(x - y));
    };
    const auto vector = [&](Vec3 x, Vec3 y) { number(x.x, y.x); number(x.y, y.y); number(x.z, y.z); };
    const auto pose = [&](const Pose &x, const Pose &y) {
        vector(x.position, y.position);
        vector(x.right, y.right);
        vector(x.forward, y.forward);
        vector(x.up, y.up);
    };
    check(a.meshes.size() == b.meshes.size() && a.actors.size() == b.actors.size(), "OPF collection counts");
    for (size_t i = 0; i < a.meshes.size(); ++i) {
        const auto &x = a.meshes[i], &y = b.meshes[i];
        check(x.flipNormals == y.flipNormals && x.indices == y.indices && x.points.size() == y.points.size(),
              "OPF triangle topology");
        for (size_t j = 0; j < x.points.size(); ++j) vector(x.points[j], y.points[j]);
    }
    size_t count = 0;
    for (size_t i = 0; i < a.actors.size(); ++i) {
        const auto &x = a.actors[i], &y = b.actors[i];
        pose(x.pose, y.pose);
        check(x.objectId == y.objectId && x.roomId == y.roomId && x.soundMaterial == y.soundMaterial &&
              x.actorFlags == y.actorFlags && x.actorGroup == y.actorGroup && x.shapes.size() == y.shapes.size(),
              "OPF actor metadata");
        count += x.shapes.size();
        for (size_t j = 0; j < x.shapes.size(); ++j) {
            const auto &u = x.shapes[j], &v = y.shapes[j];
            pose(u.local, v.local);
            vector(u.extents, v.extents);
            number(u.radius, v.radius);
            number(u.height, v.height);
            number(u.skin, v.skin);
            check(u.kind == v.kind && u.mesh == v.mesh && u.flags == v.flags && u.group == v.group &&
                  u.mask == v.mask && u.material == v.material && u.emitter == v.emitter &&
                  std::memcmp(&u.volume, &v.volume, sizeof(float)) == 0 && u.hasUserData == v.hasUserData,
                  "OPF shape metadata");
        }
    }
    World world(a);
    check(world.shapeCount() == count, "OPF world shape count");
    std::cout << "actors=" << a.actors.size() << " shapes=" << count << " meshes=" << a.meshes.size()
              << " max_error=" << error << '\n';
}
} // namespace

int main(int argc, char **argv)
{
    try {
        if (argc == 1) {
            synthetic();
            std::cout << "OPF decoding, scene binding and invalid inputs passed\n";
        } else {
            check(argc == 2, "expected one OPF file and binary reference on stdin");
            std::ifstream file(argv[1], std::ios::binary);
            check(file.good(), "opening OPF file");
            Bytes xml(std::istreambuf_iterator<char>(file), {});
            Bytes reference(std::istreambuf_iterator<char>(std::cin), {});
            compare(decodeOpf(xml.data(), xml.size()), Area::decode(reference.data(), reference.size()));
        }
        return 0;
    } catch (const std::exception &e) {
        std::cerr << "OPF test failed. " << e.what() << '\n';
        return 1;
    }
}
