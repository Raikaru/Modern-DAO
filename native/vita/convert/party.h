#pragma once
#include "pack.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace dao::vita::convert {
// Compose in memory, before serializing. The loader, texture streaming
// path and companion can still process a single file per area.
inline void attachCompanion(Pack &area, const Pack &guest)
{
    auto &a = area.header;
    const auto &g = guest.header;
    const auto validActor = [](const Header &h) {
        return std::isfinite(h.spawn[0]) && std::isfinite(h.spawn[1]) && std::isfinite(h.spawn[2]) &&
               std::isfinite(h.yaw) && std::isfinite(h.height) && h.height>0 &&
               std::isfinite(h.radius) && h.radius>0 && std::isfinite(h.fps) && h.fps>0;
    };
    if (a.version != areaVersion || g.version != areaVersion || !a.bones || !g.bones ||
        !validActor(a) || !validActor(g) || a.bones > 255 || g.bones > 256 - a.bones ||
        a.frames < 2 || a.frames > 600 || g.collisionBytes || g.collisionCrc32 ||
        a.frames != g.frames || a.fps != g.fps ||
        area.palettes.size() != a.bones * a.frames || guest.palettes.size() != g.bones * g.frames ||
        area.skins.empty() || guest.skins.empty() || area.meshes.empty() || guest.meshes.empty() ||
        guest.meshes.size() != guest.instances.size() || !guest.rooms.empty())
        throw std::invalid_argument("Party members require compatible player and companion motion sets");
    if (area.meshes.size() + guest.meshes.size() > 8192 ||
        area.instances.size() + guest.instances.size() > 32768 ||
        area.vertices.size() + guest.vertices.size() > 1500000 ||
        area.indices.size() + guest.indices.size() > 6000000 ||
        area.textures.size() + guest.textures.size() > 2048 ||
        area.pixels.size() + guest.pixels.size() > 56*1024*1024)
        throw std::length_error("Combined area exceeds limits, reduce player detail or texture size");
    const Word meshBase = Word(area.meshes.size());
    const Word vertexBase = Word(area.vertices.size());
    const Word indexBase = Word(area.indices.size());
    const Word skinBase = Word(area.skins.size());
    const Word textureBase = Word(area.textures.size());
    const Word byteBase = Word(area.pixels.size());
    for (const auto &m : guest.meshes) {
        if (!(m.flags & player) || (m.flags & billboard) || m.texture >= guest.textures.size() ||
            !m.vertexCount || m.vertexCount > maxMeshVertices || !m.indexCount || m.indexCount%3 ||
            m.firstSkin == noSkin || std::size_t(m.firstSkin) + m.vertexCount > guest.skins.size() ||
            std::size_t(m.firstVertex) + m.vertexCount > guest.vertices.size() ||
            std::size_t(m.firstIndex) + m.indexCount > guest.indices.size())
            throw std::runtime_error("Invalid party member mesh");
        for (Word i = 0; i < m.indexCount; ++i)
            if (guest.indices[std::size_t(m.firstIndex)+i] >= m.vertexCount)
                throw std::runtime_error("Invalid party member local index");
    }
    std::vector<bool> seen(guest.meshes.size());
    for (const auto &instance : guest.instances) {
        if (instance.mesh >= guest.meshes.size() || seen[instance.mesh] || instance.roomMask)
            throw std::runtime_error("Invalid party mesh placement");
        seen[instance.mesh] = true;
    }
    for (const auto &t : guest.textures)
        if (std::size_t(t.offset) + t.bytes > guest.pixels.size())
            throw std::runtime_error("Invalid party material");
    for (const auto &s : guest.skins) {
        unsigned sum = 0;
        for (unsigned j = 0; j < 4; ++j) {
            if (s.weight[j] && s.bone[j] >= g.bones)
                throw std::runtime_error("Invalid party skin index");
            sum += s.weight[j];
        }
        if (sum != 255) throw std::runtime_error("Invalid party skin weights");
    }
    for (const auto &pose : guest.palettes)
        for (float value : pose.m)
            if (!std::isfinite(value)) throw std::runtime_error("Invalid party bone transform");

    // Preserve mesh-local 16-bit indices and each actor's original scale.
    std::vector<Palette> poses;
    poses.reserve(area.palettes.size()+guest.palettes.size());
    for (Word i = 0; i < a.frames; ++i) {
        const auto u = area.palettes.begin() + i*a.bones;
        const auto v = guest.palettes.begin() + i*g.bones;
        poses.insert(poses.end(),u,u+a.bones);
        poses.insert(poses.end(),v,v+g.bones);
    }
    area.member = {meshBase,a.bones,{g.spawn[0],g.spawn[1],g.spawn[2]},g.yaw,g.height,g.radius};
    for (auto m : guest.meshes) {
        m.firstVertex += vertexBase;
        m.firstIndex += indexBase;
        m.firstSkin += skinBase;
        m.texture += textureBase;
        area.meshes.push_back(m);
    }
    for (auto instance : guest.instances) {
        instance.mesh += meshBase;
        area.instances.push_back(instance);
    }
    for (auto t : guest.textures) {
        t.offset += byteBase;
        area.textures.push_back(t);
    }
    for (auto s : guest.skins) {
        for (unsigned j = 0; j < 4; ++j)
            s.bone[j] = s.weight[j] ? std::uint8_t(a.bones + s.bone[j]) : 0;
        area.skins.push_back(s);
    }
    area.vertices.insert(area.vertices.end(),guest.vertices.begin(),guest.vertices.end());
    area.indices.insert(area.indices.end(),guest.indices.begin(),guest.indices.end());
    area.pixels.insert(area.pixels.end(),guest.pixels.begin(),guest.pixels.end());
    area.palettes = std::move(poses);
    a.bones += g.bones;
    a.version = partyAreaVersion;
}
} // namespace dao::vita::convert
