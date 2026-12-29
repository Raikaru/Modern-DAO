#include "worksheets.h"
#include "pages.h"
#include "worksheet_format.h"

namespace dao::vita::campaign {
namespace {
using Word = std::uint32_t;
constexpr Word idColumn = 0x66fbc936u;

void check(bool condition)
{
    if (!condition) throw std::runtime_error("Invalid campaign worksheet data");
}

struct Sheet {
    int id;
    Word name, start;
    std::vector<worksheet::Column> columns;
    std::vector<int> rows;
};
} // namespace

Word worksheetHash(std::string_view name)
{
    // ECString::Trim, ToLowerAscii, Crc32. The 16-bit code units are
    // independent of the host's wchar_t width.
    const auto first = name.find_first_not_of(" \t");
    if (first == name.npos) return 0;
    name = name.substr(first, name.find_last_not_of(" \t") + 1 - first);
    Word value = ~Word(0);
    for (unsigned char c : name) {
        if (c > 127 || !c) throw std::runtime_error("Invalid worksheet identifier");
        if (c >= 'A' && c <= 'Z') c += 'a'-'A';
        value ^= c;
        for (int i = 0; i < 16; ++i) value = (value >> 1) ^ ((value & 1) ? 0xedb88320u : 0);
    }
    return ~value;
}

struct Worksheets::Reader {
    detail::Pages file;
    std::vector<Sheet> sheets;
    Word strings;

    explicit Reader(const std::string &path) : file(path)
    {
        Word offset = 0;
        auto read = [&] {
            auto value = file.word(offset);
            offset += 4;
            return value;
        };
        check(read() == worksheet::magic);
        const Word count = read(), indexSize = read(), textSize = read();
        check(count <= worksheet::maxTables && indexSize <= worksheet::maxIndex &&
              textSize <= file.size() && indexSize <= file.size()-textSize);
        strings = file.size()-textSize;
        sheets.reserve(count);
        Word start = indexSize;
        for (Word i = 0; i < count; ++i) {
            const int id = int(read());
            check(id >= 0 && (sheets.empty() || id > sheets.back().id));
            Sheet sheet{id, read(), start};
            const Word columns = read(), rows = read();
            check(columns <= worksheet::maxColumns && rows <= worksheet::maxRows);
            check(offset <= indexSize && 8*columns + 4*rows <= indexSize-offset);
            check(!rows || columns);
            const auto span = std::uint64_t(4)*columns*rows;
            check(span <= strings-start);
            start += Word(span);
            sheet.columns.reserve(columns);
            for (Word j = 0; j < columns; ++j) {
                const Word hash = read(), kind = read();
                check((j || (hash == idColumn && !kind)) && kind <= 1);
                sheet.columns.push_back({hash, kind != 0});
            }
            sheet.rows.reserve(rows);
            for (Word j = 0; j < rows; ++j) {
                const int row = int(read());
                check(!j || row > sheet.rows.back());
                sheet.rows.push_back(row);
            }
            sheets.push_back(std::move(sheet));
        }
        check(start == strings && offset == indexSize);
    }

    const Sheet *find(int id) const
    {
        const auto it = std::lower_bound(sheets.begin(), sheets.end(), id,
            [](const Sheet &s, int i) { return s.id < i; });
        return it == sheets.end() || it->id != id ? nullptr : &*it;
    }

    std::optional<Word> cell(int id, int row, Word hash, bool text) const
    {
        const auto *sheet = find(id);
        if (!sheet) return {};
        const auto &cols = sheet->columns;
        const auto col = std::find_if(cols.begin(), cols.end(),
            [hash](auto &column) { return column.hash == hash; });
        if (col == cols.end()) return {};
        const auto &rows = sheet->rows;
        const auto it = std::lower_bound(rows.begin(), rows.end(), row);
        if (it == rows.end() || *it != row) return {};
        if (col->text != text) throw std::runtime_error("Unexpected worksheet cell type");
        const auto index = (it - rows.begin())*cols.size() + (col - cols.begin());
        return file.word(sheet->start + 4*Word(index));
    }
};

Worksheets::Worksheets(const std::string &path) : data(std::make_unique<Reader>(path)) {}
Worksheets::~Worksheets() = default;
Worksheets::Worksheets(Worksheets &&) noexcept = default;
Worksheets &Worksheets::operator=(Worksheets &&) noexcept = default;

int Worksheets::named(std::string_view name) const
{
    if (name.empty()) return -1;
    const auto hash = worksheetHash(name);
    for (auto it = data->sheets.rbegin(); it != data->sheets.rend(); ++it)
        if (it->name == hash) return it->id;
    return -1;
}
bool Worksheets::contains(int table) const { return data->find(table); }
const std::vector<int> &Worksheets::rowIds(int table) const
{
    static const std::vector<int> empty;
    const auto *sheet = data->find(table);
    return sheet ? sheet->rows : empty;
}
unsigned Worksheets::columns(int table) const
{
    const auto *sheet = data->find(table);
    return sheet ? unsigned(sheet->columns.size()) : 0u;
}
std::optional<Word> Worksheets::number(int table, int row, Word column) const
{
    return data->cell(table, row, column, false);
}
std::string Worksheets::text(int table, int row, Word column) const
{
    const auto cell = data->cell(table, row, column, true);
    if (!cell) return {};
    const auto &file = data->file;
    check(*cell <= file.size()-data->strings);
    const auto offset = data->strings + *cell;
    const auto length = file.word(offset);
    check(length <= worksheet::maxText);
    std::string out(length, '\0');
    file.copy(offset+4, reinterpret_cast<unsigned char *>(out.data()), length);
    return out;
}
std::size_t Worksheets::count() const { return data->sheets.size(); }
std::size_t Worksheets::cachedBytes() const
{
    std::size_t size = sizeof(*data) + data->sheets.capacity()*sizeof(Sheet);
    for (auto &s : data->sheets)
        size += s.rows.capacity()*sizeof(int) + s.columns.capacity()*sizeof(worksheet::Column);
    return size;
}
std::uint64_t Worksheets::pageReads() const { return data->file.pageReads(); }
} // namespace dao::vita::campaign
