#include "save.h"

#include <Gff4/FieldIds.h>
#include <algorithm>
#include <cmath>

namespace dao::data {
namespace {
using namespace Gff4::FieldId;

void check(bool ok, const char *why)
{
    if (!ok) throw std::runtime_error(why);
}

struct Appearance {
    float male = 1.8f, female = 1.8f, radius = 0.6f;
};

using Sizes = std::map<Word, Appearance>;

Sizes readSizes(const Installation &game)
{
    // Same column keys and fallback dimensions as CAppearance::SizeFromAprBase.
    Gff table(game.read("apr_base.gda"), "G2DA");
    std::map<Word, Word> columns;
    Word index = G2DAColumn1;
    for (auto col : table.root().children(G2DAColumnList))
        columns[col.number(G2DAColumnHash)] = index++;
    Sizes result;
    for (auto row : table.root().children(G2DARowList)) {
        auto &sizes = result[row.number(G2DAColumn1)];
        auto read = [&](Word hash, float &dest) {
            const auto col = columns.find(hash);
            if (col == columns.end()) return;
            check(row.kind(col->second) == 8, "Invalid appearance size column");
            const float value = row.get<float>(col->second);
            if (value > 0 && value < 100) dest = value;
        };
        read(0x0dd1f4c1, sizes.male);
        read(0x1b23d645, sizes.female);
        read(0xb04db298, sizes.radius);
    }
    return result;
}

Character character(Gff::Record row, const Sizes &table)
{
    const auto visual = row.child(SavegameAppearance);
    const auto it = table.find(visual.number(SavegameAppearanceType));
    const auto sizes = it == table.end() ? Appearance{} : it->second;
    const float height = visual.number(SavegameAppearanceGender) == 2 ? sizes.female : sizes.male;
    check(row.kind(Position) == 10 && row.kind(Orientation) == 13, "Unsupported character transform");
    const auto pos = row.get<collision::Vec3>(Position);
    const auto q = row.get<std::array<float, 4>>(Orientation);
    const float yaw = 2 * std::atan2(q[2], q[3]);
    check(std::abs(pos.x) < 1e6f && std::abs(pos.y) < 1e6f && std::abs(pos.z) < 1e6f &&
          std::isfinite(yaw), "Invalid character transform");
    return {row.number(ObjectID), pos, std::min(height, 1.7f), sizes.radius, yaw};
}
} // namespace

std::string areaLayout(const Bytes &bytes)
{
    // ARE is still GFF3. A single field uses its field index directly,
    // otherwise the root points into an array of indices.
    const View header{bytes.data(), bytes.size()};
    check(header.ascii(0, 8) == "ARE V3.2", "Expected PC GFF 3.2 area");
    const auto section = [&](size_t field, size_t stride) {
        return header.sub(header.word(field), stride * header.word(field + 4));
    };
    const auto root = section(8, 12).sub(0, 12);
    const auto fields = section(16, 12), labels = section(24, 16);
    const auto data = section(32, 1), indices = section(40, 1);
    const size_t first = root.word(4), count = root.word(8);
    check(count <= fields.size / 12, "Invalid area field count");
    for (size_t i = 0; i < count; ++i) {
        const size_t index = count == 1 ? first : indices.word(first + 4*i);
        const auto field = fields.sub(12*index, 12);
        const auto label = labels.ascii(size_t(field.word(4))*16, 16);
        if (label.substr(0, label.find('\0')) != "Layout") continue;
        check(field.word(0) == 10, "Invalid area layout field type");
        const size_t offset = field.word(8);
        const size_t length = data.word(offset);
        check(length && length <= 32, "Invalid layout name size");
        return lower(data.ascii(offset + 4, length));
    }
    throw std::runtime_error("Missing area layout field");
}

Party readParty(const Installation &game, const fs::path &save)
{
    const Gff file(readFile(save), "SAVE");
    const auto root = file.root();
    const auto areas = root.children(SavegameAreaList);
    check(areas.size() == 1, "Expected one active area in save");
    Party result;
    result.area = lower(areas.front().text(Tag));
    result.layout = areaLayout(game.read(result.area + ".are"));
    const auto sizes = readSizes(game);
    const auto members = root.child(SavegamePartyList);
    const auto selected = members.number(SavegameSelectedCharacter);
    result.characters.push_back(character(root.child(SavegamePlayerchar).child(SavegamePlayerCharChar), sizes));
    for (auto member : members.children(SavegamePartyPoolMembers)) {
        if (!member.number(SavegameObjectActive) || !member.number(SavegamePartyMembers)) continue;
        if (member.number(ObjectID) == selected) result.selected = result.characters.size();
        result.characters.push_back(character(member, sizes));
    }
    check(result.characters.at(result.selected).id == selected, "Selected character outside active party");
    return result;
}

collision::Area readCollision(const Installation &game, const std::string &layout)
{
    Gff level(game.read(layout + ".arl"), "ARL ");
    const auto area = level.root().child(EnvAreaPathfindExport).child(AreaGridArea);
    const auto bytes = area.child(EnvStatPhys).blob(EnvStatPhysData);
    return collision::Area::decode(bytes.p, bytes.size);
}

} // namespace dao::data
