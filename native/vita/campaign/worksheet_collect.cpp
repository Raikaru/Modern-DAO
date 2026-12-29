#include "worksheet_writer.h"
#include "tables.h"

#include <cstdio>

namespace dao::vita::campaign::worksheet {
namespace {
using data::Word;
using data::Gff;
using namespace Gff4::FieldId;

struct Counts {
    unsigned parts{}, duplicates{}, rows{}, cells{};
};

void addPart(Sheet &sheet, const Gff &file, Counts &stats)
{
    ++stats.parts;
    const auto fields = file.root().children(G2DAColumnList);
    const auto rows = file.root().children(G2DARowList);
    if (fields.empty() || fields.front().number(G2DAColumnHash) != worksheetHash("id")) return;
    // M2DA::FindColumn uses the first part's hashes. MergePart selects
    // fields by number in later parts and keeps the first row of each ID.
    if (sheet.columns.empty()) {
        for (auto &column : fields)
            sheet.columns.push_back({column.number(G2DAColumnHash), false});
    }
    if (fields.size() != sheet.columns.size()) throw std::runtime_error("Worksheet part width mismatch");
    for (auto &source : rows) {
        const int id = int(source.number(G2DAColumn1));
        auto [it, added] = sheet.rows.try_emplace(id);
        if (!added) { ++stats.duplicates; continue; }
        ++stats.rows;
        auto &values = it->second;
        values.reserve(fields.size());
        for (Word i = 0; i < fields.size(); ++i) {
            const Word key = G2DAColumn1+i;
            const auto kind = source.kind(key);
            const bool text = kind == 14;
            if (sheet.rows.size() == 1) sheet.columns[i].text = text;
            if (sheet.columns[i].text != text)
                throw std::runtime_error("Worksheet part changed column type");
            if (text) values.emplace_back(source.text(key));
            else if (kind == 8) values.emplace_back(source.get<Word>(key));
            else values.emplace_back(source.number(key));
            ++stats.cells;
        }
    }
}

Book collect(const data::Installation &game, Counts &stats)
{
    Book result;
    for (auto &[id, name] : tables::worksheets(game)) {
        if (name.empty()) continue;
        auto &sheet = result[int(id)];
        sheet.name = name;
        // GdaStore::Load also keeps empty declarations in the index.
        if (id >= 10001 && id <= 10999) {
            if (game.contains(name+".gda")) addPart(sheet, Gff(game.read(name+".gda"), "G2DA"), stats);
        } else {
            for (auto &part : game.list(name, ".gda"))
                addPart(sheet, Gff(game.read(part), "G2DA"), stats);
        }
    }
    return result;
}

void verify(const Book &book, const Worksheets &result)
{
    auto check = [](bool ok) { if (!ok) throw std::runtime_error("Worksheet verification failed"); };
    check(book.size() == result.count());
    std::map<Word, int> named;
    for (auto &[id, sheet] : book) named[worksheetHash(sheet.name)] = id;
    for (auto &[id, sheet] : book) {
        check(result.named(sheet.name) == named.at(worksheetHash(sheet.name)));
        check(result.columns(id) == sheet.columns.size() && result.rowIds(id).size() == sheet.rows.size());
        size_t index = 0;
        for (auto &[row, values] : sheet.rows) {
            check(result.rowIds(id)[index++] == row);
            for (size_t i = 0; i < values.size(); ++i) {
                auto hash = sheet.columns[i].hash;
                if (auto s = std::get_if<std::string>(&values[i])) check(result.text(id, row, hash) == *s);
                else check(result.number(id, row, hash) == std::get<Word>(values[i]));
            }
        }
    }
}
} // namespace

int convert(int argc, char **argv)
{
    if (argc != 3) {
        std::fprintf(stderr, "usage: dao_worksheet_collect GAME NEW_PRIVATE.dvg\n");
        return 2;
    }
    Counts stats;
    const auto book = collect(data::Installation(argv[1]), stats);
    const auto bytes = encode(book);
    auto output = std::fopen(argv[2], "wbx");
    if (!output) throw std::runtime_error("Cannot create new worksheet pack");
    auto written = std::fwrite(bytes.data(), 1, bytes.size(), output);
    if (std::fclose(output) || written != bytes.size()) throw std::runtime_error("Worksheet pack write failed");
    const Worksheets result(argv[2]);
    verify(book, result);
    std::printf("worksheets=%zu parts=%u rows=%u duplicates=%u cells=%u bytes=%zu cache=%zu\n",
                result.count(), stats.parts, stats.rows, stats.duplicates, stats.cells, bytes.size(),
                result.cachedBytes());
    return 0;
}
} // namespace dao::vita::campaign::worksheet

int main(int argc, char **argv) try
{
    return dao::vita::campaign::worksheet::convert(argc, argv);
} catch (const std::exception &e) {
    std::fprintf(stderr, "%s\n", e.what());
    return 1;
}
