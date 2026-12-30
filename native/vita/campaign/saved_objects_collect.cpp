#include "saved_objects.h"
#include "save_actor.h"
#include "inventory_collect.h"
#include "worksheets.h"
#include "data/save_area.h"

#include <cstdio>
#include <stdexcept>

namespace dao::vita::campaign {
namespace {
using namespace Gff4::FieldId;
using Row = data::Gff::Record;

void check(bool valid, const char *message)
{
    if (!valid) throw std::runtime_error(message);
}

void variables(SavedObjects &save, Row row)
{
    if (!row.has(ScriptVarTable)) return;
    for (auto value : row.children(ScriptVarTable)) {
        auto &locals = save.locals[row.number(ObjectID)];
        const auto name = data::lower(value.text(ScriptVarTableName));
        const auto tag = value.tag();
        // ScriptVariableTable::ReadFromSave dispatches by struct label.
        // Object IDs and resources share field widths with integers and
        // strings but occupy different variable tables.
        if (tag == "SVI1") locals.integers[name] = int(value.number(ScriptVarTableValue));
        else if (tag == "SVF1") {
            check(value.kind(ScriptVarTableValue) == 8, "Invalid saved float");
            locals.reals[name] = value.get<float>(ScriptVarTableValue);
        } else if (tag == "SVO1") locals.objects[name] = value.number(ScriptVarTableValue);
        else if (tag == "SVS1") locals.strings[name] = value.text(ScriptVarTableValue);
        else if (tag == "SVR1") locals.resources[name] = value.text(ScriptVarTableValue);
        else throw std::runtime_error("Unsupported saved script variable");
    }
}

void readTravel(SavedObjects &save, Row source)
{
    save.primary = source.text(SavegameWorldmapPrimaryMap);
    save.secondary = source.text(SavegameWorldmapSecondaryMap);
    save.gui = source.number(SavegameWorldmapGUIStatus);
    save.lastPin = source.number(SavegameWorldmapLastPinClicked);
    for (auto record : source.children(SavegameWorldmapMapList)) {
        auto &map = save.maps.emplace_back();
        map.id = record.number(ObjectID);
        map.tag = record.text(SavegameWorldmapMapTag);
        map.playerArea = record.text(SavegameWorldmapMapPlayerLoc);
        for (auto row : record.children(SavegameWorldmapMapPinList)) {
            auto &pin = map.pins.emplace_back();
            pin.id = row.number(ObjectID);
            pin.tag = row.text(SavegameWorldmapMapPinTag);
            pin.state = int(std::int8_t(row.number(SavegameWorldmapMapPinState)));
            if (row.has(SavegameWorldmapMapPinLastState))
                pin.lastState = int(std::int8_t(row.number(SavegameWorldmapMapPinLastState)));
            else pin.lastState = pin.state;
            pin.recent = row.number(SavegameWorldmapMapPinRecentlyActivated) == 1;
            if (row.has(SavegameWorldmapMapPinActivatedPreviously))
                pin.activatedOnce = row.number(SavegameWorldmapMapPinActivatedPreviously) != 0;
            if (row.has(SavegameWorldmapMapPinName)) {
                check(row.kind(SavegameWorldmapMapPinName) == 17, "Invalid saved map name");
                pin.name = row.get<unsigned>(SavegameWorldmapMapPinName);
            }
        }
        auto travelPath = [&](unsigned field, auto &path) {
            if (!record.has(field)) return;
            for (auto p : record.children(field)) {
                check(p.kind(SavegameWorldmapTravelPointPosX) == 8 && p.kind(SavegameWorldmapTravelPointPosY) == 8,
                      "Invalid saved travel path");
                path.push_back({p.get<float>(SavegameWorldmapTravelPointPosX),
                                p.get<float>(SavegameWorldmapTravelPointPosY)});
            }
        };
        travelPath(SavegameWorldmapMapTravelPathBefore, map.before);
        travelPath(SavegameWorldmapMapTravelPathAfter, map.after);
    }
}

void readObject(SavedObjects &save, Row row, unsigned sourceIndex, int type, const Worksheets &rules,
                const data::Installation &game)
{
    auto &o = save.objects.emplace_back();
    o.id = row.number(ObjectID);
    o.type = type;
    o.sourceIndex = sourceIndex;
    if (row.has(SavegameObjectTag)) o.tag = row.text(SavegameObjectTag);
    if (row.has(TemplateResRef)) o.resource = row.text(TemplateResRef);
    // CCObject::SaveToStruct omits a tag equal to the template name.
    // On load an empty tag resolves to that name.
    if (o.tag.empty()) o.tag = o.resource;
    if (row.has(SavegameObjectEventScript)) o.script = data::lower(row.text(SavegameObjectEventScript));
    if (row.has(Position)) {
        check(row.kind(Position) == 10, "Invalid saved position");
        o.position = row.get<world::Point>(Position);
    }
    if (row.has(Orientation)) {
        check(row.kind(Orientation) == 13, "Invalid saved orientation");
        o.orientation = row.get<std::array<float,4>>(Orientation);
    }
    auto flag = [&](unsigned key, std::optional<bool> &target) {
        if (row.has(key)) target = row.number(key) != 0;
    };
    flag(SavegameObjectActive, o.active);
    flag(SavegameSoundActive, o.active);
    flag(SavegameObjectPlot, o.plot);
    flag(SavegameCreatureInteractive, o.interactive);
    flag(SavegameAreaPlaceableUseable, o.interactive);
    flag(SavegameIsPlotGiver, o.plotGiver);
    flag(SavegameObjectImmortal, o.immortal);
    flag(SavegameCreatureIsGhost, o.ghost);
    flag(SavegameCreatureIsStatue, o.statue);
    flag(SavegameCreaturePoolAvailable, o.poolAvailable);
    if (row.has(SavegameGroupID)) o.group = row.number(SavegameGroupID);
    if (row.has(SavegameTeamID)) o.team = int(row.number(SavegameTeamID));
    if (row.has(SavegameAreaPlaceableState)) o.state = int(row.number(SavegameAreaPlaceableState));
    if (row.has(SavegameCreatureStealth)) o.stealth = int(row.number(SavegameCreatureStealth));
    if (row.has(SavegameCreatureTimeSinceDeath)) o.deathTime = int(row.number(SavegameCreatureTimeSinceDeath));
    if (row.has(SavegameObjectHealth)) o.health = float(int(row.number(SavegameObjectHealth)));
    if (type == ScriptConst::OBJECT_TYPE_AREAOFEFFECTOBJECT && row.has(SavegameAOEAbilityID))
        o.areaEffectAbility = int(row.number(SavegameAOEAbilityID));
    variables(save, row);
    if (type != ScriptConst::OBJECT_TYPE_CREATURE) return;
    auto actor = saved::traits(row, game);
    // CCCreature::SaveToStruct deliberately leaves the stats reference
    // null on noncombatants. Missing HP cannot be used to mark them dead.
    if (saved::present(row, SavegameCreatureStats)) {
        saved::attributes(actor, row.child(SavegameCreatureStats), [&](unsigned ability, unsigned kind) {
            return rules.number(1, int(ability), 0xe1a8f4ea) == kind;
        });
        for (const auto &stat : actor.saved) {
            if (stat.list == SavedStat::List::ordinary &&
                stat.id == ScriptConst::PROPERTY_DEPLETABLE_HEALTH && stat.current)
                o.health = *stat.current;
        }
    }
    check(save.actors.emplace(o.id,std::move(actor)).second, "Duplicate saved actor");
}

SavedObjects collect(const char *file, const Worksheets &rules, const data::Installation &game,
                     saved::InventoryCollector *inventory)
{
    const data::Gff source(data::readFile(file), "SAVE");
    const auto root = source.root();
    const auto module = root.child(SavegameCampaign);
    SavedObjects save;
    save.module = module.number(ObjectID);
    variables(save, module);
    readTravel(save, module.child(SavegameWorldmap));
    variables(save, root.child(SavegamePlayerchar).child(SavegamePlayerCharChar));
    const auto party = root.child(SavegamePartyList);
    for (auto follower : party.children(SavegamePartyPoolMembers)) variables(save, follower);
    const auto active = data::activeArea(root);
    for (auto area : root.children(SavegameAreaList)) {
        const auto tag = area.text(Tag);
        if (data::lower(tag) != active) continue;
        save.area = area.number(ObjectID);
        save.areaTag = tag;
        variables(save, area);
        auto objects = [&](unsigned field, int type) {
            if (!area.has(field)) return;
            unsigned index = 0;
            for (auto row : area.children(field)) readObject(save, row, index++, type, rules, game);
        };
        objects(SavegameAreaPlaceables, ScriptConst::OBJECT_TYPE_PLACEABLE);
        objects(SavegameAreaCreatures, ScriptConst::OBJECT_TYPE_CREATURE);
        objects(SavegameAreaTriggers, ScriptConst::OBJECT_TYPE_TRIGGER);
        objects(SavegameAreaAOEs, ScriptConst::OBJECT_TYPE_AREAOFEFFECTOBJECT);
        objects(SavegameAreaWaypoints, ScriptConst::OBJECT_TYPE_WAYPOINT);
        objects(SavegameAreaStores, ScriptConst::OBJECT_TYPE_STORE);
        objects(SavegameAreaSounds, ScriptConst::OBJECT_TYPE_SOUND);
        if (inventory) save.inventory = inventory->collect(root,area);
    }
    check(save.area != ~0u, "No active area record");
    return save;
}
} // namespace

int collectObjects(int argc, char **argv)
{
    const bool equipment = argc >= 5 && std::string_view(argv[4]) == "--inventory";
    const int first = equipment ? 5 : 4;
    if (argc <= first) {
        std::fprintf(stderr, "usage: dao_objects_collect GAME PRIVATE.dvg NEW_PRIVATE.dvo "
                             "[--inventory] SAVE.das [SAVE.das ...]\n");
        return 2;
    }
    const data::Installation game(argv[1]);
    const Worksheets rules(argv[2]);
    std::vector<SavedObjects> entries;
    saved::InventoryCollector inventory(game,rules);
    for (int i = first; i < argc; ++i)
        entries.push_back(collect(argv[i], rules, game, equipment ? &inventory : nullptr));
    const auto bytes = SavedObjects::encode(entries);
    if (equipment) check(bytes.size() <= (16u<<20), "Split snapshots to fit the 16 MiB object limit");
    auto *file = std::fopen(argv[3], "wbx");
    check(file, "Cannot create a new private object pack");
    auto written = std::fwrite(bytes.data(), 1, bytes.size(), file);
    check(!std::fclose(file) && written == bytes.size(), "Object pack write failed");
    std::vector<SavedObjects> restored;
    for (unsigned i = 0; i < entries.size(); ++i) restored.push_back(SavedObjects::read(argv[3], i));
    check(SavedObjects::encode(restored) == bytes, "Object pack round trip failed");
    std::printf("object_snapshots=%zu bytes=%zu\n", restored.size(), bytes.size());
    return 0;
}
} // namespace dao::vita::campaign

int main(int argc, char **argv) try
{
    return dao::vita::campaign::collectObjects(argc, argv);
} catch (const std::exception &e) {
    std::fprintf(stderr, "%s\n", e.what());
    return 1;
}
