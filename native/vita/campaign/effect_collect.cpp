#include "effect.h"
#include "data/save_area.h"
#include "Gff4/FieldIds.h"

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

// CGameEffect::ReadFromSave loads two CDataArrays. Scripts can only see
// the one in SavegameDataarray. The second contains engine-private state.
void collect(ActiveEffects &save, Row owner)
{
    if (!owner.has(SavegameEffectList)) return;
    const auto id = owner.number(ObjectID);
    auto [it, inserted] = save.byOwner.try_emplace(id);
    check(inserted, "Duplicate saved effect owner");
    for (auto row : owner.children(SavegameEffectList)) {
        auto &e = it->second.emplace_back();
        e.id = row.number(SavegameEffectID);
        e.creator = row.number(SavegameEffectCreator);
        e.type = int(row.number(SavegameEffectType));
        e.durationType = int(row.number(SavegameEffectDurationType));
        e.durationMs = int(row.number(SavegameEffectDuration));
        e.elapsedMs = int(row.number(SavegameEffectTimeIndex));
        e.animation = int(row.number(SavegameEffectAnimation));
        e.animationPriority = int(row.number(SavegameEffectPriority));
        e.ability = int(row.number(SavegameEffectAbilityID));
        if (row.has(SavegameEffectFlags)) e.flags = int(row.number(SavegameEffectFlags));
        auto data = row.child(SavegameDataarray);
        auto values = data.integers(SavegameDataarrayInt);
        for (size_t i = 0; i < values.size; i += 4) e.integers.push_back(values.get<std::int32_t>(i));
        values = data.floats(SavegameDataarrayFloat);
        for (size_t i = 0; i < values.size; i += 4) e.floats.push_back(values.get<float>(i));
        values = data.words(SavegameDataarrayOID);
        for (size_t i = 0; i < values.size; i += 4) e.objects.push_back(values.word(i));
        e.strings = data.strings(SavegameDataarrayString, 4096, 65536);
        if (data.has(SavegameDataarrayVector)) {
            values = data.vectors(SavegameDataarrayVector);
            check(values.size / 12 <= 4096, "Too many effect vectors");
            for (size_t i = 0; i < values.size; i += 12)
                e.vectors.push_back({values.get<float>(i),values.get<float>(i+4),values.get<float>(i+8)});
        }
        if (row.has(SavegameEffectEngineData) &&
            (!(row.kind(SavegameEffectEngineData) & 0x20000000u) ||
             row.get<unsigned>(SavegameEffectEngineData) != ~0u)) {
            const auto source = row.child(SavegameEffectEngineData);
            auto params = std::make_shared<EffectEngineData>();
            values = source.integers(SavegameDataarrayInt);
            for (size_t i = 0; i < values.size; i += 4) params->integers.push_back(values.get<std::int32_t>(i));
            values = source.blob(SavegameDataarrayBool);
            for (size_t i = 0; i < values.size; ++i) params->flags.push_back(values.get<std::uint8_t>(i));
            values = source.floats(SavegameDataarrayFloat);
            for (size_t i = 0; i < values.size; i += 4) params->floats.push_back(values.get<float>(i));
            for (const auto key : {SavegameDataarrayString, SavegameDataarrayOID,
                                   SavegameDataarrayVector, SavegameDataarrayQuaternion})
                check(!source.has(key) || source.get<unsigned>(key) == ~0u, "Unsupported effect engine parameter");
            e.engine = std::move(params);
        }
    }
}

ActiveEffects readSave(const char *path)
{
    const data::Gff source(data::readFile(path), "SAVE");
    const auto root = source.root();
    ActiveEffects save;
    save.module = root.child(SavegameCampaign).number(ObjectID);
    const auto game = root.child(SavegameGameState);
    if (game.has(SavegameEffectStartingID)) save.nextId = game.number(SavegameEffectStartingID);
    collect(save, root.child(SavegamePlayerchar).child(SavegamePlayerCharChar));
    for (auto follower : root.child(SavegamePartyList).children(SavegamePartyPoolMembers))
        collect(save, follower);
    const auto current = data::activeArea(root);
    for (auto area : root.children(SavegameAreaList)) {
        if (data::lower(area.text(Tag)) != current) continue;
        check(save.area == ~0u, "Multiple active areas");
        save.area = area.number(ObjectID);
        collect(save, area);
        for (unsigned field : {SavegameAreaPlaceables, SavegameAreaCreatures, SavegameAreaTriggers,
                               SavegameAreaAOEs, SavegameAreaWaypoints, SavegameAreaStores, SavegameAreaSounds})
            if (area.has(field)) for (auto row : area.children(field)) collect(save, row);
    }
    check(save.area != ~0u, "No active area");
    return save;
}
} // namespace

int collectEffects(int argc, char **argv)
{
    if (argc < 3) {
        std::fprintf(stderr, "usage: dao_effect_collect NEW_PRIVATE.dve SAVE.das [SAVE.das ...]\n");
        return 2;
    }
    std::vector<ActiveEffects> saves;
    for (int i = 2; i < argc; ++i) saves.push_back(readSave(argv[i]));
    const auto bytes = ActiveEffects::encode(saves);
    auto *file = std::fopen(argv[1], "wbx");
    check(file, "Cannot create new private effect pack");
    const auto written = std::fwrite(bytes.data(), 1, bytes.size(), file);
    check(!std::fclose(file) && written == bytes.size(), "Could not write effect pack");
    std::vector<ActiveEffects> restored;
    unsigned holders{}, effects{}, ints{}, floats{}, objects{}, strings{};
    for (unsigned i = 0; i < saves.size(); ++i) {
        auto &slot = restored.emplace_back(ActiveEffects::read(argv[1], i));
        holders += unsigned(slot.byOwner.size());
        for (const auto &[id,list] : slot.byOwner) for (const auto &e : list) {
            ++effects;
            ints += unsigned(e.integers.size());
            floats += unsigned(e.floats.size());
            objects += unsigned(e.objects.size());
            strings += unsigned(e.strings.size());
        }
    }
    check(ActiveEffects::encode(restored) == bytes, "Effect pack round trip failed");
    std::printf("slots=%zu holders=%u effects=%u integers=%u floats=%u objects=%u strings=%u bytes=%zu\n",
                saves.size(), holders, effects, ints, floats, objects, strings, bytes.size());
    return 0;
}
} // namespace dao::vita::campaign

int main(int argc, char **argv) try
{
    return dao::vita::campaign::collectEffects(argc,argv);
} catch (const std::exception &e) {
    std::fprintf(stderr,"%s\n",e.what());
    return 1;
}
