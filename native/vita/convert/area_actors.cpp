#include "area_actors.h"
#include "character.h"
#include "gff3.h"
#include "party.h"
#include "world.h"
#include "../area/actor_bindings.h"

#include <algorithm>
#include <cstdio>
#include <tuple>

namespace dao::vita::convert {
void areaActors(Pack &pack, const data::Installation &game, const std::string &resource,
                const std::string &companionTag, Word count, Word lod, Word maxSize, bool optional)
{
    ImportCounts counts;
    const auto area = importArea(game,resource,counts);
    const auto bytes = game.read(resource+".are");
    const Gff3 placements(bytes,"ARE V3.2");
    const auto traveling = activeActorFor(area,companionTag);
    if (traveling!=world::unknown)
        std::printf("traveling_actor_record=%u\n",area.objects[traveling].record);

    // Keep speakers first, then order by distance and original order.
    // Restrict this snapshot to active placements in this specific ARE.
    std::vector<std::tuple<bool,float,unsigned>> ordered;
    const auto *origin = pack.header.spawn;
    for (unsigned i = 0; i < area.objects.size(); ++i) {
        const auto &o = area.objects[i];
        if (o.type!=world::Type::creature || !o.active || !o.resource || i==traveling) continue;
        const auto *behavior = area.behavior(i);
        if (behavior && behavior->stealth!=world::unknown && behavior->stealth) continue;
        const bool speaker = o.interactive && behavior && behavior->conversation &&
                             !world::equal(area.text(behavior->conversation),"none");
        const float x = o.feet.x-origin[0], y = o.feet.y-origin[1], z = o.feet.z-origin[2];
        ordered.emplace_back(!speaker,x*x+y*y+z*z,i);
    }
    std::sort(ordered.begin(),ordered.end());
    unsigned speakers = 0, skipped = 0;
    for (const auto &[ambient,distance,index] : ordered) {
        if (pack.population.count==count) break;
        const auto &o = area.objects[index];
        Pack guest;
        guest.compressed = true;
        auto &h = guest.header;
        h.spawn[0] = o.feet.x;
        h.spawn[1] = o.feet.y;
        h.spawn[2] = o.feet.z;
        h.yaw = o.yaw;
        const bool prone = startsProne(area,o);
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
        speakers += !ambient;
        std::printf("actor_record=%u resident=%u speaker=%d prone=%d\n",
                    o.record,pack.population.count-1,!ambient,prone);
    }
    if (!optional && !pack.population.count)
        throw std::runtime_error("No supported active actors in the campaign area");
    std::printf("area_actors=%u requested=%u speakers=%u skipped=%u\n",
                pack.population.count,count,speakers,skipped);
}
} // namespace dao::vita::convert
