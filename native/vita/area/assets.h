#pragma once
#include "avatar.h"
#include "renderer.h"
#include "physics.h"
#include "placeables.h"
#include "party_roster.h"
#include <stdexcept>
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
    PartyRoster roster;
    ScenePopulation population;
    // On-disk resident rigs retain their indices. Extra rigs for newly
    // recruited actors precede the shared placements in memory only.
    struct Arrival {
        std::string resource;
        unsigned sourceRecord;
    };
    std::vector<Arrival> arrivals, encounters;
    dpl::Data placeables;
    unsigned rigCount() const { return population.count-unsigned(placeables.actors.size()); }
    unsigned areaRigs() const { return rigCount()-unsigned(arrivals.size()+encounters.size()); }
    unsigned encounterStart() const { return rigCount()-unsigned(encounters.size()); }
    bool arrivalRig(unsigned rig) const { return rig>=areaRigs() && rig<encounterStart(); }
    bool encounterRig(unsigned rig) const { return rig>=encounterStart() && rig<rigCount(); }
    unsigned rigFor(unsigned index) const {
        const auto count = rigCount();
        return index<count ? index : placeables.actors.at(index-count).rig;
    }
    unsigned partySize() const {
        return hasRoster(header.version) ? roster.count : hasPartyMember(header.version) ? 2 : 1;
    }
    unsigned arrivalPartySize() const { return partySize()+unsigned(arrivals.size()); }
    const PartyIdentity *partyIdentity(unsigned slot) const {
        return hasRoster(header.version) && slot<roster.count && slot<PartyRoster::capacity ?
               &roster.actors[slot] : nullptr;
    }
    bool hasCompanion() const { return partySize()>1; }
    const PartyMember &follower(unsigned slot) const {
        if (!slot || slot>=partySize() || slot>=PartyRoster::capacity)
            throw std::out_of_range("Invalid companion slot");
        return slot==1 ? member : roster.extra[slot-2];
    }
    // Palette shared by the original pair only. Further companions use
    // the same local bone addressing as the independently animated NPCs.
    unsigned partyBones() const {
        if (partySize()>2) return roster.extra[0].firstBone;
        return population.count ? population.residents[0].actor.firstBone : header.bones;
    }
    unsigned partySlot(unsigned mesh) const {
        if (population.count && mesh>=population.residents[0].actor.firstMesh) return ~0u;
        for (unsigned slot=partySize(); slot>1; --slot)
            if (mesh>=follower(slot-1).firstMesh) return slot-1;
        return 0;
    }
    bool companionMesh(unsigned mesh) const {
        return partySlot(mesh)==1;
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
                                  bool graphics = true, std::uint32_t textureBudget = 0,
                                  const AvatarSelection &avatar = {});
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
    void applyAvatar(AssetPack &avatar);
    void appendActor(AssetPack &actor, const TemplateActorSelection &selection,
                     const EncounterSelection *placement);
};
} // namespace dao::vita
