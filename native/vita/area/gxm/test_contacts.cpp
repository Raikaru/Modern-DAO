#include "contacts.h"
#include "layout.h"

#include <cmath>
#include <cstdio>
#include <limits>
#include <stdexcept>

namespace {
using namespace dao::vita;
using namespace dao::vita::gxm;
using Stream = std::array<Flat,maxContactVertices>;

void require(bool ok, const char *reason)
{
    if (!ok) throw std::runtime_error(reason);
}

bool close(float a, float b) { return std::abs(a-b) < .00001f; }

void batch()
{
    GroundContacts c;
    Stream vertices{};
    require(!buildContacts(c,vertices.data()),"empty input");
    c.count = GroundContacts::capacity + 1;
    for (unsigned i = 0; i < c.discs.size(); ++i)
        c.discs[i] = {{(i%4)*.4f-.6f,(i/4)*.4f-.6f,.5f},{0,3,4},.12f,.5f};
    const auto count = buildContacts(c,vertices.data());
    require(count == GroundContacts::capacity,"bounded contact count");
    for (unsigned i = 0; i < count; ++i) {
        const auto &d = c.discs[i];
        const unsigned base = i*verticesPerContact;
        const auto &v = vertices[base];
        require(close(v.x,d.center[0]) && close(v.y,d.center[1]+.006f) &&
                close(v.z,d.center[2]+.008f),"slope offset");
        require(v.color == 0x80000000u,"straight center alpha");
        for (unsigned j = 1; j < verticesPerContact; ++j) {
            const auto &p = vertices[base+j];
            const float x = p.x-v.x, y = p.y-v.y, z = p.z-v.z;
            const bool rim = j > contactSides;
            require(close(.6f*y+.8f*z,0),"nonplanar shadow");
            require(close(std::sqrt(x*x+y*y+z*z),d.radius*(rim ? 1.f : .5f)),"disc radius");
            require(rim ? p.color == 0 : p.color > 0 && p.color < v.color,"radial fade");
        }
        float area = 0;
        auto vertex = [&](unsigned j) -> const Flat & {
            const auto index = contactIndices[i*indicesPerContact+j];
            require(index >= base && index < base+verticesPerContact,"index crosses contact");
            return vertices[index];
        };
        for (unsigned j = 0; j < indicesPerContact; j += 3) {
            const auto &a = vertex(j), &b = vertex(j+1), &p = vertex(j+2);
            const float xy = (b.x-a.x)*(p.y-a.y) - (b.y-a.y)*(p.x-a.x);
            require(xy > 0,"inverted or degenerate triangle");
            area += .5f * xy / .8f;
        }
        // Twelve equal center triangles cover 12 * r^2 * sin(30 deg) / 2.
        require(close(area,3*d.radius*d.radius),"missing or overlapping triangles");
    }
}

void projectionAndDepth()
{
    GroundContacts c;
    Stream v;
    c.count = 1;
    c.discs[0] = {{.2f,.3f,0},{0,0,1},.4f,.45f};
    // A perspective camera looking down from z=2. Use the same projection
    // conversion, vertex shader multiplication and viewport as game meshes.
    constexpr float k = 8.f/7.9f;
    c.clip = {.9f,0,0,0, 0,-1.5f,0,0, 0,0,-k,-1, 0,0,1.9f*k,2};
    require(buildContacts(c,v.data()) == 1,"visible contact");
    const auto m = projection(c.clip);
    const auto &p = v[0];
    auto row = [&](unsigned i) {
        return m[4*i]*p.x + m[4*i+1]*p.y + m[4*i+2]*p.z + m[4*i+3];
    };
    const auto x = .5f+.5f*row(0)/row(3), y = .5f-.5f*row(1)/row(3);
    const auto depth = .5f+.5f*row(2)/row(3);
    require(close(x,.5f+.09f/1.99f) && close(y,.5f-.225f/1.99f),"window coordinates");
    require(depth < 1.9f*k/2 && depth > 1.8f*k/1.9f,"shadow must pass floor depth and fail nearer geometry");
    c.discs[0].center[2] = 1.91f;
    require(!buildContacts(c,v.data()),"near-plane intersection");
    c.discs[0].center[2] = 2.5f;
    require(!buildContacts(c,v.data()),"behind camera");
    c.discs[0].center[2] = -7.f;
    require(!buildContacts(c,v.data()),"beyond far plane");
}

void limits()
{
    GroundContacts c;
    Stream v{};
    const float nan = std::numeric_limits<float>::quiet_NaN();
    c.count = 8;
    c.discs[0] = {{0,0,.5f},{0,0,-1},.12f,.5f};
    c.discs[1] = {{0,0,.5f},{1,0,0},.12f,.5f};
    c.discs[2] = {{nan,0,.5f},{0,0,1},.12f,.5f};
    c.discs[3] = {{0,0,.5f},{0,0,1},.12f,0};
    c.discs[4] = {{0,0,.5f},{0,0,1},-1,.5f};
    c.discs[5] = {{0,0,.5f},{0,0,1},.8f,.5f};
    c.discs[6] = {{2,0,.5f},{0,0,1},.12f,.5f};
    c.discs[7] = {{1,0,.5f},{0,0,1},.12f,.5f};
    require(buildContacts(c,v.data()) == 1 && v[0].x == 1,"rejection and partial visibility");
    c.clip[1] = nan;
    require(!buildContacts(c,v.data()),"invalid matrix");

    c.clip = dao::gfx::identity;
    c.count = GroundContacts::capacity;
    c.discs.fill({{0,0,.5f},{0,0,1},.5f,1.f});
    require(buildContacts(c,v.data()) == 4 && v[0].color > 0 &&
            v[0].color < 0xff000000u,"overdraw bound and close fade");
}
} // namespace

int main() try
{
    batch();
    projectionAndDepth();
    limits();
    return 0;
} catch (const std::exception &e) {
    std::fprintf(stderr,"GXM contact check failed. %s\n",e.what());
    return 1;
}
