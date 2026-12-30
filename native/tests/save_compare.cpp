// Read two PC saves without opening the game archives. Only report counts and
// errors. A re-save can legitimately change the clock, effects and area objects.
#include "data/save_area.h"
#include <Gff4/FieldIds.h>
#include <algorithm>
#include <cmath>
#include <iostream>
#include <tuple>

namespace {
using namespace dao::data;
using namespace Gff4::FieldId;
static_assert(activeFollower(1) && activeFollower(7));
static_assert(!activeFollower(0) && !activeFollower(2) && !activeFollower(3) &&
              !activeFollower(5) && !activeFollower(6));
using Slot = std::tuple<Word, Word, Word, std::string, std::string>;

void check(bool ok, const char *message)
{
    if (!ok) throw std::runtime_error(message);
}

struct Member {
    std::array<float, 3> position;
    std::array<float, 4> orientation;
    std::map<Word, Word> bases;
    std::vector<Slot> bar;
};

struct Save {
    std::string area;
    Word player, selected;
    std::map<Word, Member> party;
    std::vector<std::pair<std::string, Word>> backpack;
};

void addMember(Save &save, Gff::Record row)
{
    check(row.kind(Position) == 10 && row.kind(Orientation) == 13, "Invalid transform types");
    Member member{};
    member.position = row.get<decltype(member.position)>(Position);
    member.orientation = row.get<decltype(member.orientation)>(Orientation);

    const auto stats = row.child(SavegameCreatureStats);
    for (auto property : stats.children(SavegameStatList)) {
        const Word index = property.number(SavegameStatPropertyIndex);
        check(property.kind(SavegameStatPropertyBase) == 8, "Invalid stat type");
        // Keep the exact float representation. No tolerance for a lost XP point.
        const Word bits = property.get<Word>(SavegameStatPropertyBase);
        check(member.bases.emplace(index, bits).second, "Duplicate stat index");
    }
    check(!member.bases.empty(), "Empty stat list");
    for (Word page : {SavegameQuickslots, SavegameQuickslots1, SavegameQuickslots2,
                      SavegameQuickslots3, SavegameQuickslots4}) {
        if (!stats.has(page)) continue;
        for (auto slot : stats.children(page))
            member.bar.emplace_back(page, slot.number(SavegameQuickslotNumber),
                slot.number(SavegameQuickslotAbility), slot.text(SavegameQuickslotItemTag),
                slot.text(SavegameQuickslotTemplate));
    }
    std::sort(member.bar.begin(), member.bar.end());
    check(save.party.emplace(row.number(ObjectID), std::move(member)).second, "Duplicate member");
}

Save read(const fs::path &path)
{
    const Gff file(readFile(path), "SAVE");
    const auto root = file.root();
    const auto player = root.child(SavegamePlayerchar).child(SavegamePlayerCharChar);
    const auto party = root.child(SavegamePartyList);
    Save save{activeArea(root), player.number(ObjectID), party.number(SavegameSelectedCharacter), {}, {}};
    for (auto item : party.children(SavegameBackpack))
        save.backpack.emplace_back(item.text(TemplateResRef), item.number(ItemStackSize));
    std::sort(save.backpack.begin(), save.backpack.end());
    addMember(save, player);
    for (auto row : party.children(SavegamePartyPoolMembers))
        if (activeFollower(row.number(SavegamePartyMembers)))
            addMember(save, row);
    check(save.party.count(save.selected), "Selected character outside active party");
    return save;
}

template<size_t N>
double delta(const std::array<float, N> &a, const std::array<float, N> &b, int sign = 1)
{
    double sum = 0;
    for (size_t i = 0; i < N; ++i) {
        const double d = double(a[i]) - sign * b[i];
        check(std::isfinite(d), "Non-finite transform");
        sum += d * d;
    }
    return std::sqrt(sum);
}
} // namespace

int main(int argc, char **argv) try
{
    check(argc == 3, "Usage: dao_compare_saves ORIGINAL.das RESAVED.das");
    check(!fs::equivalent(argv[1], argv[2]), "Choose two different files");
    const auto a = read(argv[1]);
    const auto b = read(argv[2]);
    check(a.area == b.area, "Active area changed");
    check(a.player == b.player && a.selected == b.selected, "Player or selection changed");
    check(a.party.size() == b.party.size(), "Party size changed");
    check(a.backpack == b.backpack, "Backpack contents changed");
    size_t bases = 0, slots = 0;
    double position = 0, rotation = 0;
    for (const auto &[id, x] : a.party) {
        check(b.party.count(id), "Party membership changed");
        const auto &y = b.party.at(id);
        check(x.bases == y.bases, "Base stats changed");
        check(x.bar == y.bar, "Quickbar changed");
        bases += x.bases.size();
        slots += x.bar.size();
        position = std::max(position, delta(x.position, y.position));
        // Both signs of a unit quaternion represent the same orientation.
        rotation = std::max(rotation, std::min(delta(x.orientation, y.orientation),
                                               delta(x.orientation, y.orientation, -1)));
    }
    std::cout << "members=" << a.party.size() << " base_stats=" << bases << " slots=" << slots
              << " backpack_stacks=" << a.backpack.size() << " max_position_delta=" << position
              << " max_quaternion_delta=" << rotation << '\n';
    check(position <= 1e-4 && rotation <= 1e-5, "Party moved between saves");
    return 0;
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
