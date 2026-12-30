#include "detail.h"
#include "../campaign/actor_templates.h"
#include "../campaign/talk.h"
#include "../campaign/template_collect.h"
#include <cstdio>
#include <filesystem>

namespace dao::vita::creation {
namespace {
using detail::check;
using campaign::Inventory;
using campaign::templates::Collector;

// Host-only subset of the installation's morph configuration. Ignore
// later elf hair, beard and eye lists by limiting the search to heads.
std::string_view section(std::string_view xml, const std::string &tag)
{
    const auto marker = "<"+tag+">";
    const auto open = xml.find(marker);
    check(open != xml.npos,"Missing character head section");
    xml.remove_prefix(open+marker.size());
    const auto close = xml.find("</"+tag+">");
    check(close != xml.npos,"Unclosed character head section");
    return xml.substr(0,close);
}

std::vector<std::string> presets(std::string_view heads, const std::string &tag,
                                 const data::Installation &game)
{
    auto list = section(heads,tag);
    std::vector<std::string> result;
    constexpr std::string_view key = "name=\"";
    while (list.find("<resource ") != list.npos) {
        list.remove_prefix(list.find("<resource "));
        const auto name = list.find(key);
        check(name < list.find('>'),"Invalid head resource");
        list.remove_prefix(name+key.size());
        const auto end = list.find('"');
        check(end < list.find('>'),"Missing head resource name");
        auto file = data::lower(std::string(list.substr(0,end)));
        check(file.size() > 4 && file.substr(file.size()-4) == ".mop" && game.contains(file),
              "Missing character head preset");
        result.push_back(file.substr(0,file.size()-4));
        list.remove_prefix(end+1);
    }
    return result;
}

Inventory blank()
{
    auto inventory = campaign::placement::emptyInventory();
    inventory.holders.at(inventory.party).capacity = 96;
    return inventory;
}

Inventory hero(Collector &collector, const std::string &name)
{
    auto inventory = blank();
    unsigned next = detail::firstItem;
    collector.append(inventory,detail::localHero,next,name);
    auto &owner = inventory.holders.at(detail::localHero);
    auto &party = inventory.holders.at(inventory.party);
    owner.shared = inventory.party;
    party.backpack.swap(owner.backpack);
    party.plot.swap(owner.plot);
    return inventory;
}

Bytes collect(const std::filesystem::path &root, const campaign::Worksheets &tables,
              const std::string &locale)
{
    const data::Installation game(root);
    // These are the original CreateHero defaults used by the live VM
    // and follower pool. Do not silently accept a modified template.
    const auto utc = game.read("default_player.utc");
    const auto row = convert::Gff3(utc,"UTC V3.2").record();
    check(campaign::templates::number(row,"Package") == 1 &&
          campaign::templates::number(row,"GroupId") == 0 &&
          campaign::templates::number(row,"CharType") == 0,"Unsupported initial hero template");
    const auto source = game.read("chargenmorphcfg.xml");
    const auto heads = section({reinterpret_cast<const char *>(source.data()),source.size()},"heads");
    detail::Assets assets;
    assets.presets[0] = presets(heads,"elf_male",game);
    assets.presets[1] = presets(heads,"elf_female",game);
    campaign::TalkTables strings;
    check(!locale.empty() && locale.find_first_not_of("abcdefghijklmnopqrstuvwxyz-") == locale.npos,
          "Invalid game language");
    strings.add((root/"modules/single player/data/talktables"/("singleplayer_"+locale+".tlk")).string());
    strings.add((root/"packages/core/data/talktables"/("core_"+locale+".tlk")).string());
    Collector collector(game,tables);
    for (const auto resource : detail::temporary)
        assets.gear.emplace(resource,hero(collector,resource));
    for (const auto &origin : detail::origins(tables)) {
        for (auto id : {origin.maleName,origin.femaleName}) {
            const auto name = strings.find(id);
            check(name && detail::validName(*name),"Missing default hero name");
            assets.names.emplace(id,*name);
        }
        assets.gear.emplace(origin.resource,hero(collector,origin.resource));
    }
    assets.recipes = blank();
    unsigned id = detail::firstItem;
    for (const auto resource : detail::recipes) {
        auto value = collector.definition(resource);
        value.id = id;
        assets.recipes.holders.at(assets.recipes.party).backpack.push_back(id);
        assets.recipes.items.emplace(id++,std::move(value));
    }
    return detail::encode(assets);
}
} // namespace

int collectRules(int argc, char **argv)
{
    if (argc != 4 && argc != 5) {
        std::fprintf(stderr,"Usage: dao_creation_collect GAME RULES_DVG OUTPUT_DVH [language, e.g. en-us]\n");
        return 2;
    }
    const campaign::Worksheets tables(argv[2]);
    const auto bytes = collect(argv[1],tables,argc == 5 ? argv[4] : "en-us");
    const auto rules = load(tables,bytes);
    check(detail::encode(rules.data->assets) == bytes,"Creation pack did not round-trip");
    auto *file = std::fopen(argv[3],"wbx");
    check(file,"Cannot create new private creation pack");
    const auto written = std::fwrite(bytes.data(),1,bytes.size(),file);
    check(!std::fclose(file) && written == bytes.size(),"Creation pack write failed");
    std::printf("origins=%zu presets=%zu voices=%zu templates=%zu recipes=%zu bytes=%zu\n",
                rules.origins.size(),rules.presets[0].size()+rules.presets[1].size(),rules.voices.size(),
                rules.data->assets.gear.size(),rules.data->assets.recipes.items.size(),bytes.size());
    return 0;
}
} // namespace dao::vita::creation

int main(int argc, char **argv) try {
    return dao::vita::creation::collectRules(argc,argv);
} catch (const std::exception &error) {
    std::fprintf(stderr,"%s\n",error.what());
    return 1;
}
