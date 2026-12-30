#include "actor_templates.h"
#include "area.h"
#include "template_collect.h"

#include <cstdio>

namespace dao::vita::campaign {
namespace {
using templates::check;

Inventory collect(const data::Installation &game, const Worksheets &rules, const world::Area &area)
{
    templates::Collector collector(game,rules);
    auto source = placement::emptyInventory();
    auto next = placement::localId(unsigned(area.objects.size()));
    const auto bytes = game.read(std::string(area.text(area.objects.front().resource))+".are");
    const templates::File are(bytes,"ARE V3.2");
    for (unsigned i = 0; i < area.objects.size(); ++i) {
        const auto &object = area.objects[i];
        if (object.type != world::Type::creature) continue;
        const auto placed = are.record(object.record);
        const auto name = templates::resource(are,placed);
        check(name == area.text(object.resource) && game.contains(name+".utc"),
              "Missing or mismatched creature template");
        const auto id = placement::localId(i);
        collector.append(source,id,next,name,&are,placed);
        source.templateActors.at(id).appearance = object.appearance;
        source.holders.at(id).eventScript = area.text(object.script);
    }
    return source;
}
} // namespace

int collectActors(int argc,char **argv)
{
    if (argc != 6) {
        std::fprintf(stderr,"Usage: dao_actor_collect GAME RULES_DVG AREAS OUTPUT_DVT AREA\n");
        return 2;
    }
    const data::Installation game(argv[1]);
    const Worksheets rules(argv[2]);
    const auto area = world::Area::read(argv[3],argv[5]);
    auto source = collect(game,rules,area);
    const auto bytes = placement::encode(area,source);
    unsigned next = placement::localId(unsigned(area.objects.size()));
    auto live = templateInventory(bytes,area,0,1,2,placement::localId,[&]{ return next++; });
    check(live.items.size() == source.items.size(),"Actor pack lost equipment");
    AreaContext context;
    context.templateInventory = &live;
    context.worksheets = &rules;
    unsigned ranged = 0, equipped = 0, abilities = 0;
    for (const auto &[id,actor] : live.templateActors) {
        auto setup = AttackSetup::load(context,id);
        ranged += setup.ranged;
        equipped += setup.mainHand != ~0u;
        abilities += unsigned(actor.abilities.size());
    }
    auto *file = std::fopen(argv[4],"wbx");
    check(file,"Cannot create new private actor pack");
    auto written = std::fwrite(bytes.data(),1,bytes.size(),file);
    check(!std::fclose(file) && written == bytes.size(),"Actor pack write failed");
    std::printf("actors=%zu items=%zu abilities=%u main_hand=%u ranged=%u bytes=%zu\n",
                live.templateActors.size(),live.items.size(),abilities,equipped,ranged,bytes.size());
    return 0;
}
} // namespace dao::vita::campaign

int main(int argc,char **argv) try
{
    return dao::vita::campaign::collectActors(argc,argv);
} catch (const std::exception &e) {
    std::fprintf(stderr,"%s\n",e.what());
    return 1;
}
