#pragma once

#include "pack_io.h"
#include "worksheet_format.h"
#include "worksheets.h"

#include <map>
#include <variant>

namespace dao::vita::campaign::worksheet {
// Offline converter only. DVG keeps a sorted row-ID index and fixed-width
// cells followed by a shared pool of length-prefixed UTF-8 values.
using Cell = std::variant<std::uint32_t, std::string>;
using Row = std::vector<Cell>;
struct Sheet {
    std::string name;
    std::vector<Column> columns;
    std::map<int, Row> rows;
};
using Book = std::map<int, Sheet>;

inline binary::Bytes encode(const Book &book)
{
    using binary::require;
    require(book.size() <= maxTables);
    binary::Writer index, cells, pool;
    std::map<std::string, unsigned> offsets;
    for (auto &[id, sheet] : book) {
        require(id >= 0 && !sheet.name.empty() && sheet.columns.size() <= maxColumns &&
                sheet.rows.size() <= maxRows);
        index.number(unsigned(id));
        index.number(worksheetHash(sheet.name));
        index.count(sheet.columns);
        index.count(sheet.rows);
        for (auto &column : sheet.columns) {
            index.number(column.hash);
            index.number(column.text);
        }
        for (auto &[row, values] : sheet.rows) {
            require(!values.empty() && values.size() == sheet.columns.size() &&
                    std::get<std::uint32_t>(values.front()) == std::uint32_t(row));
            index.number(unsigned(row));
            for (size_t i = 0; i < values.size(); ++i) {
                if (sheet.columns[i].text) {
                    const auto &s = std::get<std::string>(values[i]);
                    require(s.size() <= maxText);
                    auto [entry, inserted] = offsets.emplace(s, unsigned(pool.bytes.size()));
                    if (inserted) pool.write(s);
                    cells.number(entry->second);
                } else cells.number(std::get<std::uint32_t>(values[i]));
            }
        }
        require(index.bytes.size()+16 <= maxIndex && cells.bytes.size() <= binary::maximumSize);
    }
    binary::Writer out;
    out.number(magic);
    out.count(book);
    out.number(unsigned(index.bytes.size()+16));
    out.count(pool.bytes);
    for (const auto *part : {&index, &cells, &pool})
        out.bytes.insert(out.bytes.end(), part->bytes.begin(), part->bytes.end());
    return std::move(out.bytes);
}
} // namespace dao::vita::campaign::worksheet
