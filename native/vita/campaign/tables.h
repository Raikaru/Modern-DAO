#pragma once
#include "data/resources.h"
#include "Gff4/FieldIds.h"
#include <map>
#include <stdexcept>

namespace dao::vita::campaign::tables {
using data::Gff;
using data::Installation;
using data::Word;
using Columns = std::map<Word, Word>;

// GdaStore::Load indexes worksheet prefixes by ID. Individual parts may use
// different column positions. Resolve them by the engine's column hashes.
template<class F>
void rows(const Installation &game, const std::string &prefix, F visit)
{
    using namespace Gff4::FieldId;
    if (prefix.empty()) throw std::runtime_error("Empty GDA prefix");
    const auto parts = game.list(prefix, ".gda");
    if (parts.empty()) throw std::runtime_error("Missing GDA parts");
    for (const auto &name : parts) {
        const Gff table(game.read(name), "G2DA");
        Columns columns;
        Word key = G2DAColumn1;
        for (auto column : table.root().children(G2DAColumnList))
            columns.emplace(column.number(G2DAColumnHash), key++);
        for (auto row : table.root().children(G2DARowList))
            visit(row.number(columns.at(0x66fbc936)), row, columns);
    }
}

inline std::map<Word, std::string> worksheets(const Installation &game)
{
    std::map<Word, std::string> names;
    rows(game, "m2da_", [&](Word id, Gff::Record r, const Columns &c) {
        names[id] = data::lower(r.text(c.at(0xabd5a48d)));
    });
    return names;
}
} // namespace dao::vita::campaign::tables
