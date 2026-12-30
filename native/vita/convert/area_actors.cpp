#include "area_actors.h"
#include "character.h"
#include "gff3.h"
#include "party.h"
#include "world.h"
#include "../area/actor_bindings.h"

#include <algorithm>
#include <cstdio>
#include <map>
#include <set>
#include <tuple>

namespace dao::vita::convert {
void areaActors(Pack &pack, const data::Installation &game, const std::string &resource,
                const std::vector<std::string> &companionTags, Word count, Word lod, Word maxSize, bool optional,
                bool includeInactive, Word extraInstances, Word poseFps)
{
    ImportCounts counts;
    const auto area = importArea(game,resource,counts);
    const auto bytes = game.read(resource+".are");
    const Gff3 placements(bytes,"ARE V3.2");
    std::vector<bool> traveling(area.objects.size());
    for (const auto &tag : companionTags) {
        const auto index = activeActorFor(area,tag);
        if (index==world::unknown) continue;
        traveling[index] = true;
        std::printf("traveling_actor_record=%u\n",area.objects[index].record);
    }

    // Initially active actors consume the budget first. Within each
    // group prefer speakers, then distance and original order.
    std::vector<std::tuple<bool,bool,float,unsigned>> ordered;
    std::set<std::string> wakeable, paired;
    const auto *origin = pack.header.spawn;
    unsigned speakers = 0, inactive = 0, skipped = 0;
    for (unsigned i = 0; i < area.objects.size(); ++i) {
        const auto &o = area.objects[i];
        if (o.type!=world::Type::creature || (!o.active && !includeInactive) ||
            !o.resource || traveling[i]) continue;
        if (!uniqueActorPlacement(area,o,false)) {
            std::printf("skipped_actor_record=%u reason=ambiguous-placement\n",o.record);
            ++skipped;
            continue;
        }
        const auto *behavior = area.behavior(i);
        if (behavior && behavior->stealth!=world::unknown && behavior->stealth) continue;
        if (simulatesDeath(area,o)) wakeable.emplace(area.text(o.resource));
        if (pack.motionRequest.pairedActors.count(o.record)) paired.emplace(area.text(o.resource));
        const bool speaker = o.interactive && behavior && behavior->conversation &&
                             !world::equal(area.text(behavior->conversation),"none");
        const float x = o.feet.x-origin[0], y = o.feet.y-origin[1], z = o.feet.z-origin[2];
        ordered.emplace_back(!o.active,!speaker,x*x+y*y+z*z,i);
    }
    std::sort(ordered.begin(),ordered.end());
    // templateCharacter reads the UTC plus these two optional overrides
    // and the initial pose. Share only placements that have the same
    // complete input to the appearance and animation readers.
    using Key = std::pair<std::string,bool>;
    struct Source { Word record, rig; };
    std::map<Key,Source> shared;
    auto &instances = pack.placeables.actors;
    for (const auto &[hidden,ambient,distance,index] : ordered) {
        if (pack.population.count==count && instances.size()==extraInstances) break;
        const auto &o = area.objects[index];
        const bool prone = startsProne(area,o);
        const Key key{std::string(area.text(o.resource)),prone};
        bool reusable = false;
        if (instances.size()<extraInstances) {
            const auto fields = placements.record(o.record);
            reusable = !fields.count("Appearance Data") && !fields.count("Equip_ItemList");
            const auto it = shared.find(key);
            if (reusable && it!=shared.end()) {
                const auto &source = it->second;
                const auto mesh = pack.population.residents[source.rig].actor.firstMesh;
                pack.meshes.at(mesh).flags |= sharedResident;
                instances.push_back({o.record,source.record,source.rig,unsigned(bool(o.active)),
                                     {o.feet.x,o.feet.y,o.feet.z},o.yaw});
                speakers += !ambient;
                inactive += hidden;
                std::printf("actor_record=%u shared_rig=%u speaker=%d prone=%d active=%d\n",
                            o.record,source.rig,!ambient,prone,!hidden);
                continue;
            }
        }
        if (pack.population.count==count) continue;
        Pack guest;
        guest.compressed = true;
        // A corpse may be the first copy of the same prone model used
        // by a living ambusher. Keep one rig whichever was seen first.
        guest.motionRequest = placedMotions(pack.motionRequest,prone,wakeable.count(key.first)!=0);
        // A shared rig needs the union of its placements' requests,
        // independently of which copy sorted nearest to the entrance.
        guest.motionRequest.paired = guest.motionRequest.combat && paired.count(key.first);
        guest.motionRequest.poseFps = poseFps;
        auto &h = guest.header;
        h.spawn[0] = o.feet.x;
        h.spawn[1] = o.feet.y;
        h.spawn[2] = o.feet.z;
        h.yaw = o.yaw;
        float seconds;
        try {
            seconds = templateCharacter(guest,game,placements,o.record,
                                        std::string(area.text(o.resource)),lod,maxSize,pack.header.frames,prone);
        } catch (const std::runtime_error &error) {
            std::printf("skipped_actor_record=%u reason=%s\n",o.record,error.what());
            ++skipped;
            continue;
        } catch (const std::out_of_range &) {
            std::printf("skipped_actor_record=%u reason=missing-template-fields\n",o.record);
            ++skipped;
            continue;
        }
        attachResident(pack,guest,seconds);
        if (reusable) shared.emplace(key,Source{o.record,pack.population.count-1});
        speakers += !ambient;
        inactive += hidden;
        std::printf("actor_record=%u resident=%u speaker=%d prone=%d active=%d\n",
                    o.record,pack.population.count-1,!ambient,prone,!hidden);
    }
    if (!optional && !pack.population.count)
        throw std::runtime_error("No supported actors in the campaign area");
    std::printf("area_actors=%u requested=%u speakers=%u skipped=%u inactive=%u\n",
                pack.population.count+Word(instances.size()),count+extraInstances,speakers,skipped,inactive);
    if (extraInstances)
        std::printf("resident_rigs=%u shared_placements=%zu\n",pack.population.count,instances.size());
}
} // namespace dao::vita::convert
