#include "scene.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <stdexcept>

namespace dao::vita {
namespace {
constexpr float pi = 3.14159265f, tickSeconds = 1.f / 30;
using Matrix = gfx::Matrix;
using Plane = std::array<float,4>;

Vec3 vec(const float *v) { return {v[0], v[1], v[2]}; }
Vec3 add(Vec3 a, Vec3 b) { return {a.x+b.x, a.y+b.y, a.z+b.z}; }
Vec3 mul(Vec3 v, float s) { return {v.x*s, v.y*s, v.z*s}; }
Vec3 sub(Vec3 a, Vec3 b) { return add(a, mul(b, -1)); }
float dot(Vec3 u, Vec3 v) { return u.x*v.x + u.y*v.y + u.z*v.z; }
float length(Vec3 v) { return std::sqrt(dot(v,v)); }
Vec3 cross(Vec3 a, Vec3 b) { return {a.y*b.z-a.z*b.y, a.z*b.x-a.x*b.z, a.x*b.y-a.y*b.x}; }
float unit(float f) { return std::clamp(f, 0.f, 1.f); }

std::uint32_t color(const float *rgb)
{
    auto channel = [](float v) { return std::uint32_t(255 * unit(v) + .5f); };
    return channel(rgb[0]) | (channel(rgb[1]) << 8) | (channel(rgb[2]) << 16) | 0xff000000u;
}

Matrix multiply(const Matrix &a, const Matrix &b)
{
    Matrix r{};
    for (int col = 0; col < 16; col += 4)
        for (int k = 0; k < 4; ++k)
            for (int row = 0; row < 4; ++row) r[col+row] += a[4*k+row] * b[col+k];
    return r;
}

Matrix place(Vec3 p, float angle)
{
    const float s = std::sin(angle), c = std::cos(angle);
    return {c,-s,0,0, s,c,0,0, 0,0,1,0, p.x,p.y,p.z,1};
}

Matrix cameraMatrix(Vec3 origin, Vec3 right, Vec3 forward, float aspect)
{
    constexpr float near = .055f, far = 230.f;
    const float sy = 1.f/std::tan(57.f * pi / 360), z = far/(far-near);
    const auto x = mul(right, sy/aspect);
    const auto y = mul(cross(right, forward), -sy);
    return {x.x,y.x,z*forward.x,forward.x, x.y,y.y,z*forward.y,forward.y,
            x.z,y.z,z*forward.z,forward.z, -dot(x,origin),-dot(y,origin),
            -z*(dot(forward,origin)+near),-dot(forward,origin)};
}

struct Frustum {
    std::array<Plane,6> planes{};
    explicit Frustum(const Matrix &m)
    {
        for (int j = 0; j < 4; ++j) {
            const auto *v = m.data() + j * 4;
            planes[0][j] = v[3] + v[0];
            planes[1][j] = v[3] - v[0];
            planes[2][j] = v[3] + v[1];
            planes[3][j] = v[3] - v[1];
            planes[4][j] = v[2];
            planes[5][j] = v[3] - v[2];
        }
        for (auto &p : planes) {
            const float scale = 1.f/length(vec(p.data()));
            for (auto &x : p) x *= scale;
        }
    }

    bool outside(Vec3 center, float radius) const
    {
        for (const auto &p : planes)
            if (dot(vec(p.data()),center) + p[3] < -radius - .01f) return true;
        return false;
    }
};

void skin(const Vertex &v, const Skin &s, const Palette *bones, Vertex &out)
{
    float p[3]{}, n[3]{};
    for (unsigned w = 0; w < 4; ++w) {
        if (!s.weight[w]) continue;
        const float weight = s.weight[w] * (1.f / 255);
        const auto *m = bones[s.bone[w]].m;
        for (unsigned i = 0; i < 3; ++i, m += 4) {
            p[i] += weight * (v.x*m[0] + v.y*m[1] + v.z*m[2] + m[3]);
            n[i] += weight * (v.nx*m[0] + v.ny*m[1] + v.nz*m[2]);
        }
    }
    out.x = p[0]; out.y = p[1]; out.z = p[2];
    const float scale = 127.f / std::max(.001f, length(vec(n)));
    auto quantize = [scale](float x) { return std::int8_t(std::clamp(x*scale,-127.f,127.f)); };
    out.nx = quantize(n[0]); out.ny = quantize(n[1]); out.nz = quantize(n[2]);
}
} // namespace

Scene::Scene(AssetPack pack, Renderer &renderer) : assets(std::move(pack)), world(assets.makePhysics())
{
    partition();
    avatar.resize(assets.meshes.size());
    pose.resize(assets.header.bones);
    for (std::size_t i = 0; i < assets.meshes.size(); ++i) {
        const auto &m = assets.meshes[i];
        if (m.firstSkin == noSkin) continue;
        auto &a = avatar[i];
        const auto start = assets.vertices.begin() + m.firstVertex;
        a.bind.assign(start, start + m.vertexCount);
        a.result = a.bind;
    }
    opaque.reserve(assets.instances.size());
    alpha.reserve(assets.instances.size());
    renderer.upload(assets.upload());
    assets.discardStaging();
    reset();
}

void Scene::partition()
{
    // Use conservative spheres around 16-unit cells. Oversized background
    // geometry gets its own cell so it cannot keep a whole region visible.
    std::map<std::pair<int,int>, std::size_t> grid;
    for (unsigned j = 0; j < assets.instances.size(); ++j) {
        const auto &obj = assets.instances[j];
        if (assets.meshes[obj.mesh].flags & player) {
            playerParts.push_back(j);
            continue;
        }
        const auto p = vec(obj.center);
        const auto key = std::make_pair(int(std::floor(p.x/16)), int(std::floor(p.y/16)));
        const auto slot = obj.radius > 24 ? cells.size() : grid.emplace(key, cells.size()).first->second;
        if (slot == cells.size()) cells.push_back({p, 0, {}});
        auto &cell = cells[slot];
        cell.radius = std::max(cell.radius, length(sub(p,cell.center)) + obj.radius);
        cell.objects.push_back(j);
    }
}

void Scene::reset()
{
    if (!world->snap(vec(assets.header.spawn))) throw std::runtime_error("SPAWN NO LONGER CLEAR");
    yaw = facing = assets.header.yaw;
    pitch = -.21f;
    distance = playerParts.empty() ? 0.f : 3.35f;
    walk = blend = 0;
    counts = {};
    messageTime = 0;
    updateCamera(true);
    facing = yaw;
    animate();
}

void Scene::tick(Input input, Physics::Clock clock)
{
    lastPhysics = 0;
    if (input.reset) { reset(); return; }
    if (messageTime) --messageTime;
    yaw = std::remainder(yaw + input.lookX * 2.5f*tickSeconds, 2*pi);
    pitch = std::clamp(pitch + input.lookY * 1.75f*tickSeconds, -1.22f, .72f);
    if (!playerParts.empty()) distance = std::clamp(distance + input.zoom*4*tickSeconds, .6f, 7.f);
    const float magnitude = std::hypot(input.right, input.forward);
    float stride = 0;
    const auto start = clock ? clock() : 0;
    if (magnitude > .001f) {
        const float angle = std::atan2(input.right, input.forward) + yaw;
        facing += std::clamp(std::remainder(angle-facing, 2*pi), -.48f, .48f);
        const float travel = std::min(1.f, magnitude) * 2.85f * tickSeconds;
        const int slices = std::max(1, int(std::ceil(travel / .0625f)));
        const float dx = std::sin(angle)*travel/slices, dy = std::cos(angle)*travel/slices;
        for (int i = 0; i < slices; ++i) {
            const Vec3 before = world->feet();
            const auto step = world->move(dx,dy);
            ++counts.moves;
            counts.blocked += step.side || !step.accepted;
            if (!step.accepted) break;
            stride += std::hypot(step.feet.x-before.x, step.feet.y-before.y);
        }
    }
    counts.travelled += stride;
    const unsigned frames = assets.header.frames;
    // Advance by actual travel after collision. Planted feet in the walk
    // clip travel backwards at about 1.4 metres per second at its source rate.
    if (frames > 1) walk = std::fmod(walk + stride * assets.header.fps / 1.4f, float(frames-1));
    const float previous = blend;
    blend = unit(blend + (stride > .001f ? .25f : -.25f));
    updateCamera();
    if (input.inspect) inspect();
    if (clock) lastPhysics = clock() - start;
    if (previous > 0 || blend > 0) animate();
}

void Scene::updateCamera(bool findClearView)
{
    const float c = std::cos(pitch);
    const auto target = add(world->feet(), {0,0,assets.header.height*.67f});
    const auto direction = [&](float angle) {
        return Vec3{std::sin(angle)*c, std::cos(angle)*c, std::sin(pitch)};
    };
    const auto space = [&](float angle) {
        const auto obstacle = world->ray(target, mul(direction(angle), -distance));
        return obstacle ? std::clamp(obstacle->distance - .16f, .04f, distance) : distance;
    };
    float back = distance > 0 ? space(yaw) : 0;
    // On arrival only, avoid framing the player against a wall. Preserve
    // the user's look direction when a wall closes in during traversal.
    if (findClearView && back < 2.f && distance > 0) {
        const float initial = yaw;
        for (int i = 1; i <= 24 && back < distance-.1f; ++i) {
            const float angle = std::remainder(initial + (i%2 ? 1 : -1)*((i+1)/2)*pi/12, 2*pi);
            const float room = space(angle);
            if (room > back) { yaw = angle; back = room; }
        }
    }
    ahead = direction(yaw);
    firstPerson = back < (firstPerson && !findClearView ? 1.f : .8f);
    eye = firstPerson ? add(world->feet(), {0,0,assets.header.height*.93f}) :
                        sub(target, mul(ahead, back));

    // Overlapping room bounds are common in indoor layouts. Only reject
    // rooms when the floor supplies a known visibility set.
    const auto feet = world->feet();
    if (!assets.rooms.empty() && (findClearView || length(sub(feet,lastRoomCheck)) > .001f)) {
        lastRoomCheck = feet;
        visibleRooms = ~0u;
        if (const auto floor = world->terrain(feet))
            for (const auto &r : assets.rooms)
                if (r.id == int(floor->roomId)) { visibleRooms = r.visibleMask; break; }
    }
}

void Scene::inspect()
{
    const Vec3 origin = add(world->feet(), {0,0,assets.header.height*.68f});
    const auto hit = world->ray(origin, mul(ahead, 6.f));
    if (!hit) std::snprintf(notice, sizeof(notice), "NO SURFACE IN REACH");
    else std::snprintf(notice, sizeof(notice), "RANGE %.1F M  MATERIAL %d  ROOM %d",
                       double(hit->distance), int(hit->soundMaterial), int(hit->roomId));
    messageTime = 100;
}

void Scene::animate()
{
    const auto &h = assets.header;
    if (!h.bones) return;
    const unsigned a = h.frames > 1 ? unsigned(walk) + 1 : 0;
    const unsigned b = a + 1 < h.frames ? a + 1 : a ? 1 : 0;
    const float t = walk - std::floor(walk);
    for (unsigned k = 0; k < h.bones; ++k) {
        const auto *pal = assets.palettes.data() + k;
        const auto *u = pal[a * h.bones].m, *v = pal[b * h.bones].m;
        for (int n = 0; n < 12; ++n) {
            const float rest = pal->m[n];
            pose[k].m[n] = rest + blend * (u[n] + t*(v[n]-u[n]) - rest);
        }
    }
    for (unsigned i = 0; i < avatar.size(); ++i) {
        auto &anim = avatar[i];
        if (anim.bind.empty()) continue;
        const Skin *weights = assets.skins.data() + assets.meshes[i].firstSkin;
        for (unsigned v = 0; v < anim.bind.size(); ++v)
            skin(anim.bind[v], weights[v], pose.data(), anim.result[v]);
    }
}

void Scene::prepare(Frame &frame, unsigned width, unsigned height)
{
    const auto right = Vec3{std::cos(yaw),-std::sin(yaw),0};
    const auto vp = cameraMatrix(eye, right, ahead, float(width)/height);
    const Frustum frustum(vp);
    const auto body = place(world->feet(), facing);
    counts.visible = counts.visited = counts.playerDraws = counts.triangles = 0;
    counts.cells = unsigned(cells.size());
    frame.clear = color(assets.header.sky);
    frame.batches.clear();
    frame.ui.clear();
    frame.batches.reserve(assets.instances.size());
    opaque.clear();
    alpha.clear();
    auto show = [&](unsigned j, float d2) {
        const auto idx = assets.instances[j].mesh;
        auto &queue = assets.meshes[idx].flags & cutout ? alpha : opaque;
        queue.push_back({j,idx,d2});
    };
    for (const auto &cell : cells) {
        if (frustum.outside(cell.center, cell.radius)) continue;
        ++counts.visited;
        for (auto j : cell.objects) {
            const auto &obj = assets.instances[j];
            if (obj.roomMask && !(visibleRooms & obj.roomMask)) continue;
            const auto p = vec(obj.center), delta = sub(p,eye);
            const float d2 = dot(delta,delta);
            if (d2 < obj.nearDistance*obj.nearDistance || d2 >= obj.farDistance*obj.farDistance ||
                frustum.outside(p, obj.radius)) continue;
            show(j,d2);
        }
    }
    if (!firstPerson)
        for (auto j : playerParts) show(j, distance*distance);
    // Adjacent opaque batches reuse geometry state and texture bindings.
    // Cutout draws also work on devices using blended alpha as a fallback.
    std::sort(opaque.begin(), opaque.end(), [&](Visible a, Visible b) {
        const auto u = assets.meshes[a.mesh].texture, v = assets.meshes[b.mesh].texture;
        if (u != v) return u < v;
        return a.mesh != b.mesh ? a.mesh < b.mesh : a.distance2 < b.distance2;
    });
    std::sort(alpha.begin(), alpha.end(), [](Visible a, Visible b) { return a.distance2 > b.distance2; });
    for (const auto *queue : {&opaque, &alpha}) {
        for (const auto &v : *queue) {
            const auto &obj = assets.instances[v.index];
            const auto &m = assets.meshes[v.mesh];
            Matrix model;
            std::copy_n(obj.model, 16, model.begin());
            if (m.flags & billboard) {
                const float scale = length(vec(model.data()));
                model[0] = right.x*scale; model[1] = right.y*scale; model[2] = 0;
                model[4] = -right.y*scale; model[5] = right.x*scale; model[6] = 0;
            }
            if (m.flags & player) {
                model = multiply(body, model);
                ++counts.playerDraws;
            }
            auto &draw = frame.batches.emplace_back();
            draw.mesh = v.mesh;
            draw.model = model;
            draw.clip = multiply(vp, model);
            draw.tint = obj.tint;
            draw.animated = m.firstSkin == noSkin ? nullptr : avatar[v.mesh].result.data();
            draw.instance = v.index;
            counts.triangles += m.indexCount / 3;
        }
    }
    counts.visible = unsigned(frame.batches.size());
    counts.culled = unsigned(assets.instances.size()) - counts.visible;
}
} // namespace dao::vita
