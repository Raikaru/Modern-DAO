#pragma once
#include "pack.h"
#include "data/save.h"
#include "../area/formation.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace dao::vita::convert {
inline void atArrival(const Header &leader, const data::Character &source, Header &guest)
{
    // The save record uses the opposite yaw convention.
    placeFollower(leader,source.feet.x,source.feet.y,-source.yaw,guest);
}

// Compose in memory, before serializing. The loader, texture streaming
// path and companion can still process a single file per area.
enum class Role { follower, extraFollower, resident };
inline void attachActor(Pack &area, const Pack &guest, Role role, float seconds)
{
    auto &a = area.header;
    const auto &g = guest.header;
    const bool resident = role==Role::resident;
    const bool additional = role==Role::extraFollower;
    const bool party = hasPartyMember(a.version);
    const bool firstInRoster = a.version==rosterAreaVersion && area.roster.count==1;
    const Word limit = resident || additional ? 2048 : 256;
    if (resident) {
        if (!supportedAreaVersion(a.version) || a.frames > 64 ||
            (hasPopulation(a.version) != (area.population.count > 0)) ||
            area.population.count>=Population::capacity || !std::isfinite(seconds) || seconds<=0 ||
            std::abs(g.fps*seconds-float(g.frames-1))>.001f)
            throw std::invalid_argument("Invalid resident animation or roster");
    } else if (a.version!=(additional || firstInRoster ? rosterAreaVersion : areaVersion) || a.fps!=g.fps ||
               (additional && (!area.roster.valid() || area.roster.count<2 ||
                               area.roster.count>=PartyRoster::capacity))) {
        throw std::invalid_argument("Incompatible companion animation");
    }
    const auto validActor = [](const Header &h) {
        return std::isfinite(h.spawn[0]) && std::isfinite(h.spawn[1]) && std::isfinite(h.spawn[2]) &&
               std::isfinite(h.yaw) && std::isfinite(h.height) && h.height>0 &&
               std::isfinite(h.radius) && h.radius>0 && std::isfinite(h.fps) && h.fps>0;
    };
    if (g.version != areaVersion || !a.bones || !g.bones || g.bones>256 ||
        !validActor(a) || !validActor(g) || a.bones > limit - g.bones ||
        (!hasPopulation(a.version) && !hasRoster(a.version) && a.bones>256) ||
        a.frames < 2 || a.frames > 600 || g.collisionBytes || g.collisionCrc32 ||
        a.frames != g.frames ||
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
    auto &motions = area.placeables.motions;
    const auto &extra = guest.placeables.motions;
    if (motions.tracks.size()+extra.tracks.size()>dpl::Motions::limit ||
        motions.samples.size()+extra.samples.size()>dpl::byteLimit/sizeof(dpl::MotionSample))
        throw std::length_error("Combined motion set exceeds handheld limits");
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
    const PartyMember actor{meshBase,a.bones,{g.spawn[0],g.spawn[1],g.spawn[2]},g.yaw,g.height,g.radius};
    if (resident) area.population.residents[area.population.count++] = {actor,seconds};
    else if (additional) area.roster.extra[area.roster.count-2] = actor;
    else area.member = actor;
    for (auto track : extra.tracks) {
        track.firstMesh += meshBase;
        track.firstSample += Word(motions.samples.size());
        track.firstEvent += Word(motions.events.size());
        motions.tracks.push_back(track);
    }
    motions.samples.insert(motions.samples.end(),extra.samples.begin(),extra.samples.end());
    motions.events.insert(motions.events.end(),extra.events.begin(),extra.events.end());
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
    // Only the legacy pair shares a byte-addressed palette. Subsequent
    // rigs restart at bone zero within their own ranges.
    for (auto s : guest.skins) {
        if (role==Role::follower) for (unsigned j = 0; j < 4; ++j)
            s.bone[j] = s.weight[j] ? std::uint8_t(a.bones + s.bone[j]) : 0;
        area.skins.push_back(s);
    }
    area.vertices.insert(area.vertices.end(),guest.vertices.begin(),guest.vertices.end());
    area.indices.insert(area.indices.end(),guest.indices.begin(),guest.indices.end());
    area.pixels.insert(area.pixels.end(),guest.pixels.begin(),guest.pixels.end());
    area.palettes = std::move(poses);
    a.bones += g.bones;
    if (resident) a.version = hasRoster(a.version) ? populatedRosterVersion :
                              party ? populatedPartyVersion : crowdAreaVersion;
    else if (!hasRoster(a.version)) a.version = partyAreaVersion;
}

inline void attachCompanion(Pack &area, const Pack &guest)
{
    if (hasRoster(area.header.version))
        throw std::invalid_argument("A saved party requires the companion identity");
    attachActor(area,guest,Role::follower,0);
}

inline void startRoster(Pack &area, const PartyIdentity &hero)
{
    PartyRoster roster;
    roster.actors[roster.count++] = hero;
    if (area.header.version!=areaVersion || !area.header.bones || !roster.valid())
        throw std::invalid_argument("A roster requires a saved hero");
    area.roster = roster;
    area.header.version = rosterAreaVersion;
}

inline void attachPartyMember(Pack &area, const Pack &guest, const PartyIdentity &identity)
{
    auto &roster = area.roster;
    if (area.header.version!=rosterAreaVersion || !roster.valid() || roster.count>=PartyRoster::capacity)
        throw std::invalid_argument("Missing or full party roster");
    auto next = roster;
    next.actors[next.count++] = identity;
    if (!next.valid()) throw std::invalid_argument("Invalid or repeated companion");
    if (roster.count==1) {
        // The first companion retains the v3 shared-palette layout.
        attachActor(area,guest,Role::follower,0);
    } else {
        attachActor(area,guest,Role::extraFollower,0);
    }
    roster.actors[roster.count++] = identity;
}

inline void attachResident(Pack &area, const Pack &guest, float seconds)
{
    attachActor(area,guest,Role::resident,seconds);
}
} // namespace dao::vita::convert
