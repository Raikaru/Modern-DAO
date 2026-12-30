#include "internal.h"
#include "data/dds.h"

#include <tuple>

namespace dao::scene {

Word Builder::texture(std::string name, bool alpha, Word maxSize)
{
    if (name.empty()) return 0;
    name = data::lower(name);
    if (name.find('.') == std::string::npos) name += ".dds";
    if (!game.contains(name)) return 0;
    const auto key = name + (alpha ? ".alpha" : ".rgb") + std::to_string(maxSize);
    auto found = textures.find(key);
    if (found != textures.end()) return found->second;
    auto bytes = game.read(name);
    auto image = data::textureDds({bytes.data(), bytes.size()}, alpha, allowBC, maxSize);
    textureBytes += image.rgba.size();
    require(textureBytes <= (size_t(1) << 30) && result.geometry.textures.size() < 2048, "Texture budget exceeded");
    const Word index = Word(result.geometry.textures.size());
    result.geometry.textures.push_back(std::move(image));
    textures.emplace(key, index);
    return index;
}

Word Builder::vertex(vec3 p, vec2 uv, vec3 normal, vec2 light)
{
    auto &vertices = result.geometry.vertices;
    require(vertices.size() < 12000000 && finite(p) && finite(normal) &&
            std::isfinite(uv.x) && std::isfinite(uv.y) && std::isfinite(light.x) && std::isfinite(light.y),
            "Invalid scene vertex");
    vertices.push_back({p.x, p.y, p.z, uv.x, uv.y, normal.x, normal.y, normal.z, 0xffffffff, light.x, light.y});
    return Word(vertices.size()-1);
}

void Builder::triangle(Word a, Word b, Word c)
{
    if (a == b || b == c || c == a) return;
    auto &indices = result.geometry.indices;
    require(indices.size() < 48000000, "Scene index budget exceeded");
    indices.insert(indices.end(), {a,b,c});
}

void Builder::commit(Part &part)
{
    const auto &g = result.geometry;
    part.draw.count = Word(g.indices.size()) - part.draw.first;
    if (!part.draw.count) return;
    vec3 low(1e9f), high(-1e9f);
    for (size_t i = part.draw.first; i < g.indices.size(); ++i) {
        const auto &p = g.vertices.at(g.indices[i]);
        const vec3 v(p.x, p.y, p.z);
        low = glm::min(low, v);
        high = glm::max(high, v);
    }
    part.bounds = vec4((low+high)*0.5f, glm::length(high-low)*0.5f);
}

void Builder::place(const Part &part, mat4 world, vec3 color, Word light)
{
    if (!part.draw.count) return;
    auto draw = part.draw;
    auto model = world * part.local;
    const float scale = glm::length(vec3(model[0]));
    const auto center = vec3(model * vec4(vec3(part.bounds), 1));
    const float radius = scale * part.bounds.w;
    require(result.objects.size() < 500000 && finite(center) && radius < 1e6f, "Invalid scene instance");
    draw.maps[2] = light;
    draw.transform.surface(part.tiling, result.fogDensity, light ? 0.9f : 0.f);
    draw.transform.tint = {color.x, color.y, color.z, 1};
    result.objects.push_back({model, center, radius, draw, part.nearDistance, part.farDistance,
                              part.billboard, result.rooms});
}

void Builder::room(const std::string &name)
{
    Gff file(game.read(name), "RML ");
    auto root = file.root();
    const mat4 world = placement(root);
    ++result.rooms;
    for (auto obj : root.children(EnvRoomModelList)) {
        auto file = data::lower(obj.text(EnvModelFile));
        auto entry = models.try_emplace(file);
        if (entry.second) entry.first->second = model(file);
        const auto &parts = entry.first->second;
        if (parts.empty()) { ++result.skipped; continue; }
        ++result.models;
        const auto transform = world * placement(obj, EnvModelScale);
        const auto lights = obj.children(EnvModelLightmapAtlasList);
        for (const auto &part : parts) {
            Word light = 0;
            if (part.uvLight) for (auto info : lights) {
                if (info.text(EnvModelLightmapPartID) != part.id) continue;
                const auto rect = info.get<vec4>(EnvModelLightmapOffsetScale);
                // Packed multi-part atlases require per-instance offsets.
                if (rect.x < .01f && rect.y < .01f && rect.z > .98f && rect.w > .98f)
                    light = texture(info.text(EnvModelLightmapAtlas), true, 512);
                break;
            }
            place(part, transform, vec3(1.f), light);
        }
    }
    if (!root.has(EnvRoomTreenodeList)) return;
    for (auto obj : root.children(EnvRoomTreenodeList)) {
        const auto &file = plants.at(obj.number(EnvAreaTreecontrollerID));
        auto entry = models.try_emplace(file);
        if (entry.second) entry.first->second = tree(file);
        if (entry.first->second.empty()) { ++result.skipped; continue; }
        const auto transform = world * placement(obj, EnvTreeScale);
        const auto tint = vec3(obj.get<vec4>(EnvTreeColorTint));
        const vec3 color = vec3(0.72f) + glm::clamp(tint, vec3(0), vec3(1)) * 0.65f;
        for (const auto &part : entry.first->second)
            place(part, transform, color);
        ++result.trees;
    }
}

Scene Builder::build(const std::string &layout)
{
    static_assert(sizeof(vec3)==12 && sizeof(glm::quat)==16, "Require packed float types");
    result.geometry.textures.push_back({1, 1, {255,255,255,255}});
    Gff file(game.read(layout+".arl"), "ARL ");
    auto root = file.root();
    const auto direction = -root.get<vec3>(EnvAreaSunlightDirection);
    const auto color = root.get<vec3>(EnvAreaSunlightColor);
    if (finite(direction) && glm::length(direction) > .001f)
        result.lighting.sun = {direction.x, direction.y, direction.z, 0};
    if (finite(color)) result.lighting.direct = {color.x, color.y, color.z, 0};
    if (root.has(AtmoData)) {
        const auto sky = root.child(AtmoData);
        const auto fog = sky.get<vec3>(AtmoFogColor);
        const auto cap = sky.get<float>(AtmoFogCap);
        const auto density = sky.get<float>(AtmoFogIntensity);
        if (finite(fog) && cap >= 0 && cap <= 1 && density >= 0 && density < 10) {
            result.lighting.fog = {fog.x, fog.y, fog.z, cap};
            result.fogDensity = density;
        }
    }
    if (file.root().has(EnvAreaTreecontrollerList))
        for (auto info : file.root().children(EnvAreaTreecontrollerList))
            plants.push_back(data::lower(info.text(EnvTreeFile)) + ".spt");
    std::set<std::string> rooms;
    if (game.contains(layout+".rml")) rooms.insert(layout+".rml");
    for (auto entry : file.root().children(EnvAreaRoomList)) {
        const auto room = data::lower(entry.text(EnvRoomFile));
        if (room.empty()) continue;
        if (game.contains(room+"_0.rml")) rooms.insert(room+"_0.rml");
        else if (game.contains(room+".rml")) rooms.insert(room+".rml");
        else ++result.skipped;
    }
    for (const auto &file : rooms) room(file);
    require(!result.objects.empty(), "No visible room models in area");
    // Depth-writing opaque and cutout materials only. Preserve order among
    // identical groups and leave transparent objects for a later pass.
    const auto key = [](const gfx::Draw &d) {
        return std::tie(d.cull, d.texture, d.maps, d.first, d.count);
    };
    std::stable_sort(result.objects.begin(), result.objects.end(), [&](const Instance &a, const Instance &b) {
        return key(a.draw) < key(b.draw);
    });
    // The optional material veto changes raster state only. Applying it
    // before sorting would reorder geometry, including equal-depth ties.
    if (!unconfirmed.empty()) for (auto &object : result.objects)
        if (unconfirmed.count(object.draw.first)) object.draw.cull = gfx::Cull::none;
    return std::move(result);
}

Scene load(const data::Installation &game, const std::string &layout, bool allowBC)
{
    return Builder(game, allowBC).build(layout);
}

gfx::Frame Scene::view(vec3 eye, vec3 direction, float aspect) const
{
    const vec3 up(0,0,1);
    auto projection = glm::perspectiveRH_ZO(glm::radians(57.f), aspect, .055f, 420.f);
    projection[1][1] *= -1;
    const auto vp = projection * glm::lookAtRH(eye, eye+direction, up);
    const auto r = glm::transpose(vp);
    std::array<vec4,6> planes{r[3]+r[0],r[3]-r[0],r[3]+r[1],r[3]-r[1],r[2],r[3]-r[2]};
    for (auto &p : planes) p /= glm::length(vec3(p));
    gfx::Frame frame;
    frame.lighting = lighting;
    frame.clear = lighting.fog;
    frame.clear[3] = 1;
    frame.draws.reserve(objects.size());
    for (const auto &obj : objects) {
        const vec3 delta = obj.center-eye;
        const float d2 = glm::dot(delta, delta);
        if (d2 < obj.nearDistance * obj.nearDistance || d2 >= obj.farDistance * obj.farDistance) continue;
        if (std::any_of(planes.begin(), planes.end(), [&](vec4 plane) {
            return glm::dot(plane, vec4(obj.center,1)) < -obj.radius;
        })) continue;
        auto model = obj.model;
        if (obj.billboard) {
            const auto scale = glm::length(vec3(model[0]));
            const vec3 right = glm::normalize(glm::cross(direction, up));
            model[0] = vec4(scale * right, 0);
            model[1] = vec4(scale * glm::cross(up,right), 0);
        }
        auto draw = obj.draw;
        const auto clip = vp*model;
        std::memcpy(draw.transform.clip.data(), glm::value_ptr(clip), sizeof(clip));
        for (unsigned i = 0; i < 3; ++i)
            std::memcpy(draw.transform.normal.data()+4*i, glm::value_ptr(model[i]), 3*sizeof(float));
        frame.draws.push_back(draw);
    }
    return frame;
}

} // namespace dao::scene
