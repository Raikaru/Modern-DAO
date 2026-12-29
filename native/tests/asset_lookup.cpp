#include "Port/ArchiveIndex.h"
#include "Port/AssetNames.h"
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#define CHECK(condition) do { if (!(condition)) { \
    std::fprintf(stderr, "line %d failed %s\n", __LINE__, #condition); std::abort(); } } while (false)

static void archiveLookup()
{
    struct Row { std::wstring name; };
    dao::port::ArchiveIndex index;
    std::vector<Row> rows;
    index.build(rows);
    CHECK(index.empty() && !index.find(rows, std::wstring(L"absent")));
    for (unsigned i = 0; i < 4096; ++i)
        rows.push_back({L"item" + std::to_wstring(i) + L".msh"});
    rows.push_back({std::wstring(L"a\0b", 3)});
    rows.push_back({L"a"});
    index.build(rows);
    for (const auto &row : rows)
    {
        CHECK(index.find(rows, row.name) == &row);
        CHECK(!index.find(rows, row.name + L".xml"));
    }
    // The caller has already lowercased the requested name. Archive map
    // comparisons remain case sensitive, including for the fast lookup.
    CHECK(!index.find(rows, std::wstring(L"ITEM0.MSH")));
    index.clear();
    CHECK(index.empty() && !index.find(rows, rows.front().name));
    rows = {{L"new.mmh"}};
    index.build(rows);
    CHECK(index.find(rows, rows.front().name) == rows.data());
    CHECK(!index.find(rows, std::wstring(L"item0.msh")));
}

static void assetNames()
{
    dao::port::AssetNames names;
    using String = std::u16string;
    const String first = u"Armor", second = u"ARMOR", query = u"armor";
    const String accented = u"\u00c9pee", different = u"\u00e9pee";
    // 'a' * 33 + '!' == 'b' * 33 + 0. Both candidates need a full check.
    const String collision = u"a!", embedded(u"b\0", 2);
    std::vector<const String *> slots;
    auto add = [&](const String *name) {
        slots.push_back(name);
        names.append(name);
    };
    auto find = [&](const String &key, const String *a, const String *b = nullptr) {
        return names.first(key, static_cast<unsigned>(slots.size()), [&](unsigned i) {
            return slots[i] && (slots[i] == a || slots[i] == b);
        });
    };
    CHECK(find(query, &first) == 0);
    add(nullptr);
    add(&first);
    add(&second);
    add(&accented);
    add(&collision);
    add(&embedded);
    CHECK(find(query, &first, &second) == 1);
    slots[1] = nullptr;
    CHECK(find(query, &first, &second) == 2);
    CHECK(find(accented, &accented) == 3);
    CHECK(find(different, &accented) == slots.size());
    unsigned checked = 0;
    CHECK(names.first(embedded, 6, [&](unsigned i) {
        ++checked;
        return slots[i] == &embedded;
    }) == 5);
    CHECK(checked == 2);
    for (int i = 0; i < 2; ++i)
    {
        slots.erase(slots.begin());
        names.erase(0);
    }
    add(&first);
    CHECK(find(query, &first, &second) == 0);
    CHECK(find(embedded, &embedded) == 3);
    slots[0] = nullptr;
    CHECK(find(query, &first, &second) == 4);
}

int main()
{
    archiveLookup();
    assetNames();
    std::puts("Archive, mesh and blueprint lookups passed");
}
