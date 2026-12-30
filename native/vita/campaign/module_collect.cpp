#include "campaign/module.h"
#include "data/resources.h"
#include "Gff4/FieldIds.h"

#include <cstdio>
#include <cstring>
#include <iterator>
#include <set>

namespace dao::vita::campaign {
namespace {
using namespace Gff4::FieldId;
using data::Gff;

void readLocal(Locals &result, Gff::Record variable)
{
    const auto name = data::lower(variable.text(ScriptVarTableName));
    const auto value = variable.scalar(ScriptVarTableValue);
    switch (variable.number(ScriptVarTableType)) {
    case 1:
        if (value.type != 4 && value.type != 5) break;
        result.integers[name] = int(value.bits);
        return;
    case 2:
        if (value.type != 8) break;
        std::memcpy(&result.reals[name], &value.bits, sizeof(float));
        return;
    case 3: case 12:
        if (value.type != 14) break;
        (variable.number(ScriptVarTableType) == 3 ? result.strings : result.resources)[name] = value.text;
        return;
    case 4:
        if (value.type != 4 && value.type != data::nullRef) break;
        result.objects[name] = value.type == 4 ? value.bits : ~0u;
        return;
    }
    throw std::runtime_error("Unsupported campaign variable");
}

void collectScripts(const data::Installation &game, Module &result)
{
    std::set<std::string> pending{result.handler};
    if (!result.clientHandler.empty()) pending.insert(result.clientHandler);
    // A plot, dialogue, or area script can request a scene that never
    // appears as a literal in the module scripts. Record just the name
    // and the end callback that the PC runs on completion or skip.
    auto &callbacks = result.cutsceneEnds.emplace();
    for (const auto &file : game.list("",".cut")) {
        const Gff scene(game.read(file),"CUT ");
        result.cutscenes.insert(file);
        const auto root = scene.root();
        if (!root.has(CutsceneEndScript)) continue;
        auto end = data::lower(root.text(CutsceneEndScript));
        if (end.empty()) continue;
        if (end.size() > 4 && end.substr(end.size()-4) == ".ncs") end.resize(end.size()-4);
        if (!world::resourceName(end) || !game.contains(end+".ncs"))
            throw std::runtime_error("Missing cutscene completion script");
        callbacks.emplace(file,end);
        pending.insert(std::move(end));
    }
    while (!pending.empty()) {
        auto name = *pending.begin();
        pending.erase(pending.begin());
        result.scripts.add(name, game.read(name + ".ncs"));
        for (auto &literal : result.scripts.references(name)) {
            const auto ref = data::lower(literal);
            if (ref.size() <= 4 || ref.substr(ref.size()-4) != ".ncs") continue;
            const auto dependency = ref.substr(0, ref.size()-4);
            // Some shared branches reference other campaigns. Keep only
            // installed resources. A missing callee still fails dispatch.
            if (!result.scripts.resources().count(dependency) && game.contains(ref))
                pending.insert(dependency);
        }
    }
}

std::vector<Map> collectMaps(const data::Installation &game)
{
    std::map<std::string, Map> maps;
    std::map<std::string, std::string> parents;
    for (auto &file : game.list("", ".map")) {
        const Gff source(game.read(file), "MAPO");
        const auto root = source.root();
        const auto name = file.substr(0, file.size() - 4);
        auto &map = maps[name];
        map.resource = name;
        map.tag = root.text(MapTag);
        map.type = root.number(MapType);
        const auto parent = data::lower(root.text(MapMapParentResRef));
        if (!parent.empty()) parents[name] = parent;
        for (auto &p : root.children(MapPinList)) {
            if (p.kind(MapPinName) != 17 || p.kind(MapPinTooltip) != 17)
                throw std::runtime_error("Invalid map localization");
            map.pins.push_back({p.text(MapPinTag), p.text(MapPinAreatag), p.text(MapPinWaypointOverride),
                                {int(p.number(MapPinPosX)), int(p.number(MapPinPosY))},
                                p.number(MapPinState), p.number(MapPinTerraintype), p.number(MapPinType),
                                p.get<data::Word>(MapPinName), p.get<data::Word>(MapPinTooltip)});
        }
        for (auto &t : root.children(MapTrailList)) {
            MapTrail trail{t.text(MapTrailPin1Tag), t.text(MapTrailPin2Tag), {}};
            for (auto &p : t.children(MapPointList))
                trail.path.push_back({int(p.number(MapPointPosX)), int(p.number(MapPointPosY))});
            map.trails.push_back(std::move(trail));
        }
    }
    // WorldMap::MergeLoadedMaps appends add-in pins and trails to their
    // base. Reject ambiguous multi-level ownership instead of losing data.
    for (auto &[child, parent] : parents) {
        if (!maps.count(parent)) continue;
        if (parents.count(parent)) throw std::runtime_error("Nested world map parent");
        auto &from = maps.at(child), &to = maps.at(parent);
        std::move(from.pins.begin(), from.pins.end(), std::back_inserter(to.pins));
        std::move(from.trails.begin(), from.trails.end(), std::back_inserter(to.trails));
        maps.erase(child);
    }
    std::vector<Map> result;
    for (auto &[name, map] : maps) result.push_back(std::move(map));
    return result;
}

Module collect(const data::Installation &game, Gff::Record campaign)
{
    Module result;
    auto &packages = result.packages.emplace();
    if (campaign.has(CampaignCIFPackagesList)) {
        for (const auto &name : campaign.strings(CampaignCIFPackagesList,4096,65536))
            packages.push_back(data::lower(name));
    }
    // ChunkManager builds all-ones room visibility for an outdoor area.
    // Retain that distinction even when a scene has no indoor portal data.
    for (const auto &file : game.list("",".arl")) {
        const Gff layout(game.read(file),"ARL ");
        const auto root = layout.root();
        if (root.has(EnvAreaChunkIsChunk) && root.number(EnvAreaChunkIsChunk))
            result.chunkLayouts.emplace(file.substr(0,file.size()-4));
    }
    result.arrival.areaList = data::lower(campaign.text(CampaignCIFEntryAreaList));
    result.arrival.area = campaign.text(CampaignCIFEntryArea);
    auto vector = [&](data::Word field) {
        if (campaign.kind(field) != 10) throw std::runtime_error("Invalid campaign vector");
        return campaign.get<world::Point>(field);
    };
    result.arrival.position = vector(CampaignCIFEntryPosition);
    result.arrival.facing = vector(CampaignCIFEntryOrientation);
    result.handler = data::lower(campaign.text(CampaignCIFEntryScript));
    result.clientHandler = data::lower(campaign.text(CampaignCIFEntryClientScript));
    for (auto &entry : campaign.children(ScriptVarTable)) readLocal(result.defaults, entry);
    result.maps = collectMaps(game);
    collectScripts(game, result);
    return result;
}
} // namespace

int collectModule(int argc, char **argv)
{
    if (argc != 4) {
        std::fprintf(stderr, "usage: dao_module_collect GAME CAMPAIGN.cif NEW_PRIVATE.dvm\n");
        return 2;
    }
    const data::Installation game(argv[1]);
    const Gff file(data::readFile(argv[2]), "CIF ");
    const auto module = collect(game, file.root());
    const auto bytes = module.encode();
    if (Module::decode(bytes).encode() != bytes) throw std::runtime_error("Module round trip");
    auto output = std::fopen(argv[3], "wbx");
    if (!output) throw std::runtime_error("Cannot create private module pack");
    const auto written = std::fwrite(bytes.data(), 1, bytes.size(), output);
    if (std::fclose(output) || written != bytes.size()) throw std::runtime_error("Module pack write failed");
    const auto &v = module.defaults;
    size_t pins = 0, trails = 0, points = 0;
    for (auto &map : module.maps) {
        pins += map.pins.size();
        trails += map.trails.size();
        for (auto &trail : map.trails) points += trail.path.size();
    }
    std::printf("maps=%zu pins=%zu trails=%zu points=%zu\n", module.maps.size(), pins, trails, points);
    std::printf("packages=%zu chunk_layouts=%zu\n",module.packages->size(),module.chunkLayouts.size());
    std::printf("cutscenes=%zu end_scripts=%zu\n",module.cutscenes.size(),module.cutsceneEnds->size());
    std::printf("module_scripts=%zu locals=%zu bytes=%zu\n", module.scripts.resources().size(),
                v.integers.size() + v.reals.size() + v.strings.size() + v.objects.size() + v.resources.size(),
                bytes.size());
    return 0;
}
} // namespace dao::vita::campaign

int main(int argc, char **argv) try
{
    return dao::vita::campaign::collectModule(argc, argv);
} catch (const std::exception &e) {
    std::fprintf(stderr, "%s\n", e.what());
    return 1;
}
