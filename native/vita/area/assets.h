#pragma once
#include "renderer.h"
#include "physics.h"
#include "placeables.h"
#include <string>

namespace dao::vita {
enum class AreaId { forest, ruins, denerim };
const char *areaName(AreaId area);
const char *areaTitle(AreaId area);
std::uint32_t crc32(const void *data, std::size_t length);

struct AssetPack {
    AssetPack() = default;
    AreaId area = AreaId::forest;
    std::string campaignArea;
    std::string campaignTitle;
    const char *title() const
    {
        if (!campaignTitle.empty()) return campaignTitle.c_str();
        return campaignArea.empty() ? areaTitle(area) : campaignArea.c_str();
    }
    Header header;
    PartyMember member;
    ScenePopulation population;
    dpl::Data placeables;
    unsigned rigCount() const { return population.count-unsigned(placeables.actors.size()); }
    unsigned rigFor(unsigned index) const {
        const auto count = rigCount();
        return index<count ? index : placeables.actors.at(index-count).rig;
    }
    bool hasCompanion() const { return hasPartyMember(header.version); }
    unsigned partyBones() const {
        return population.count ? population.residents[0].actor.firstBone : header.bones;
    }
    bool companionMesh(unsigned mesh) const {
        return hasCompanion() && mesh >= member.firstMesh &&
               (!population.count || mesh < population.residents[0].actor.firstMesh);
    }
    struct BoneRange { unsigned first, count; };
    // DAV v3 weights address a shared palette. Version 4 indices are
    // actor-local so a large scene can keep one-byte skinning weights.
    BoneRange bonesFor(unsigned mesh) const;
    void arrive(Vec3 feet, float yaw);
    bool waypointArrival = false; // runtime only, never part of the saved roster
    std::vector<Mesh> meshes;
    std::vector<Instance> instances;
    std::vector<Texture> textures;
    std::vector<Vertex> vertices;
    std::vector<std::uint16_t> indices;
    std::vector<Skin> skins;
    std::vector<Palette> palettes;
    std::vector<Room> rooms;
    std::vector<std::uint8_t> texels;
    std::vector<std::uint8_t> collision;
    texture_cache::Prepared streamed;
    std::uint32_t fileSize = 0;

    static AssetPack load(const std::string &directory, AreaId id, bool graphics = true,
                          std::uint32_t textureBudget = 0);
    // Explicit campaign resource from the local area index. Coexists
    // with the three fixed benchmark presets and their original names.
    static AssetPack loadResource(const std::string &directory, const std::string &resource,
                                  bool graphics = true, std::uint32_t textureBudget = 0);
    Upload upload() const;
    std::unique_ptr<Physics> makePhysics() const;
    void validate() const;
    // Call after uploading static data and compiling bind vertices with their weights.
    void discardStaging();
private:
    AssetPack(const std::string &resource, const Header &h, std::uint32_t size)
        : campaignArea(resource), header(h), fileSize(size) {}
    void validateTables() const;
    void validateMotions() const;
};
} // namespace dao::vita
