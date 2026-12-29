#include "campaign/catalog.h"
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <stdexcept>

namespace dao::vita::campaign {
namespace {
struct Totals {
    unsigned tested{}, allowed{}, commands{}, instructions{}, checksum{2166136261u};
    void observe(Decision d)
    {
        ++tested;
        allowed += d.allowed;
        instructions += d.instructions;
        commands += d.commands;
        for (auto value : {unsigned(d.allowed), d.instructions, d.commands})
            checksum = (checksum ^ value) * 16777619u;
    }
    void print(const char *name) const
    {
        std::printf("%s events=%u allow=%u deny=%u commands=%u instructions=%u check=%08x\n",
                    name, tested, allowed, tested - allowed, commands, instructions, checksum);
    }
};

// Independent expectations from the base game's race, class, item property
// and ability tables. These are test inputs, never a runtime script fallback.
void checkBase(const Catalog &catalog)
{
    unsigned checks{};
    Actor hero, companion;
    hero.id = 1;
    companion.id = 2;
    const Object item{3, "sample"};
    hero.active = companion.active = true;
    hero.followerState = companion.followerState = 1;
    auto expect = [&](unsigned property, bool expected, const Actor &actor) {
        const auto result = catalog.scripts.at(property).run({actor, hero, item});
        if (result.allowed != expected)
            throw std::runtime_error("Unexpected base-game decision for property " + std::to_string(property));
        ++checks;
    };
    for (int race : {1, 2, 3}) { // dwarf, elf, human
        hero.race = race;
        expect(6000, race != 3, hero);
        expect(6001, race != 2, hero);
        expect(6002, race != 1, hero);
        expect(6005, race == 3, hero);
        expect(6006, race == 2, hero);
        expect(6007, race == 1, hero);
    }
    for (float cls : {1.f, 2.f, 3.f}) { // warrior, mage, rogue
        hero.properties = {{27, cls, 0.f, -1.f, cls}};
        expect(6010, cls == 2, hero);
        expect(6011, cls == 1, hero);
        expect(6012, cls == 3, hero);
        expect(6015, cls != 2, hero);
        expect(6016, cls != 1, hero);
        expect(6017, cls != 3, hero);
    }
    expect(10018, true, hero);
    expect(10018, false, companion);
    for (const auto [id, ability] : std::initializer_list<std::pair<unsigned, int>>{
            {6020, 4021}, {6021, 4025}, {6022, 4016}, {6023, 4014}, {6024, 4015},
            {6025, 4018}, {6026, 4013}, {6032, 4030}, {6033, 4019}, {6034, 4029},
            {6053, 100061}, {6055, 100075}, {6063, 4017}, {6064, 4012}}) {
        hero.abilities.clear();
        expect(id, false, hero);
        hero.abilities.push_back(ability);
        expect(id, true, hero);
    }
    std::printf("independent_base_checks=%u\n", checks);
}

void run(const Replay &pack)
{
    const auto &catalog = pack.catalog;
    unsigned actors = 0;
    Totals rules, equipment;
    for (const auto &save : pack.saves) {
        const auto &hero = save.party.front();
        // Assign a free transient object ID. Nothing is written back to the
        // original inventory, and no object identities are emitted.
        unsigned itemId = 0;
        while (std::any_of(save.party.begin(), save.party.end(),
                           [=](const Actor &a) { return a.id == itemId; })) ++itemId;
        for (const auto &actor : save.party) {
            ++actors;
            const Object sample{itemId, "sample"};
            for (const auto &rule : catalog.scripts)
                rules.observe(rule.second.run({actor, hero, sample}));
            for (const auto &item : catalog.templates)
                equipment.observe(catalog.test(item, itemId, actor, hero));
        }
    }
    std::printf("snapshots=%zu actor_samples=%u item_rules=%zu restricted_templates=%zu\n",
                pack.saves.size(), actors, catalog.scripts.size(), catalog.templates.size());
    rules.print("individual_rules");
    equipment.print("template_gates");
}
} // namespace

int replay(int argc, char **argv)
{
    if (argc < 2 || argc > 3 || (argc == 3 && std::string(argv[2]) != "--check-base")) {
        std::fprintf(stderr, "usage: dao_item_replay PRIVATE.dvi [--check-base]\n");
        return 2;
    }
    std::ifstream input(argv[1], std::ios::binary | std::ios::ate);
    const auto size = input.tellg();
    if (size < 1 || size > (8 << 20)) throw std::runtime_error("Invalid item replay file");
    std::vector<std::uint8_t> bytes(static_cast<size_t>(size));
    if (!input.seekg(0).read(reinterpret_cast<char *>(bytes.data()), size))
        throw std::runtime_error("Incomplete item replay");
    const auto pack = Replay::decode(bytes);
    if (pack.encode() != bytes) throw std::runtime_error("Replay encoding mismatch");
    run(pack);
    if (argc == 3) checkBase(pack.catalog);
    return 0;
}
} // namespace dao::vita::campaign

int main(int argc, char **argv) try
{
    return dao::vita::campaign::replay(argc, argv);
} catch (const std::exception &e) {
    std::fprintf(stderr, "%s\n", e.what());
    return 1;
}
