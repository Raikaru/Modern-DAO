#include "D3DDriver/ShaderMetadata.h"
#include "Port/Utf16.h"
#include "Port/ObjectIndex.h"
#include "Port/MatrixProduct.h"
#include "Port/StableReferences.h"
#include "wideformat.h"
#include <array>
#include <cstdio>
#include <cstring>
#include <stdexcept>

static void require(bool ok)
{
    if (!ok) throw std::runtime_error("Engine data conversion failed");
}

static void products()
{
    // The second row here is deliberately misaligned for 256-bit loads.
    alignas(32) __m128 storage[13];
    auto *a = storage + 1;
    auto *b = a + 4;
    auto *out = b + 4;
    __m128 expected[4];
    unsigned seed = 57;
    for (int n = 0; n < 4096; ++n) {
        float values[32];
        for (float &x : values) {
            seed = 1664525 * seed + 1013904223;
            x = float(int(seed >> 9) - 4194304) / 1000000.0f;
        }
        std::memcpy(a, values, sizeof(values));
        const auto *rhs = (n % 2) ? b : a;
        for (int i = 0; i < 4; ++i) {
            const __m128 v = a[i];
            auto sum = _mm_mul_ps(_mm_shuffle_ps(v, v, 0x00), rhs[0]);
            sum = _mm_add_ps(_mm_mul_ps(_mm_shuffle_ps(v, v, 0x55), rhs[1]), sum);
            sum = _mm_add_ps(_mm_mul_ps(_mm_shuffle_ps(v, v, 0xaa), rhs[2]), sum);
            expected[i] = _mm_add_ps(_mm_mul_ps(_mm_shuffle_ps(v, v, 0xff), rhs[3]), sum);
        }
        dao::port::multiplyRows(out, a, rhs);
        require(!std::memcmp(out, expected, sizeof(expected)));
    }
}

static void metadata()
{
    // One synthetic float4 at register c5. The CTAB record starts at index 3.
    std::array<DWORD, 22> code = {
        D3DPS_VERSION(3, 0), (19u << 16) | D3DSIO_COMMENT, 0x42415443,
        28, 64, D3DPS_VERSION(3, 0), 1, 28, 0, 64,
        64, D3DXRS_FLOAT4 | (5u << 16), 1, 48, 0,
        D3DXPC_VECTOR | (unsigned(D3DXPT_FLOAT) << 16), 1 | (4u << 16), 1, 0,
        0, 0, D3DSIO_END
    };
    std::memcpy(&code[19], "value", 6);
    ID3DXConstantTable *table = nullptr;
    auto load = [&] { return readShaderMetadata(code.data(), sizeof(code), &table); };
    require(load() == S_OK && table);
    D3DXCONSTANTTABLE_DESC desc{};
    require(table->GetDesc(&desc) == S_OK && desc.Constants == 1);
    auto h = table->GetConstant(nullptr, 0);
    require(h && h == table->GetConstantByName(nullptr, "value"));
    D3DXCONSTANT_DESC value{};
    UINT n = 1;
    require(table->GetConstantDesc(h, &value, &n) == S_OK);
    require(value.RegisterIndex == 5 && value.RegisterCount == 1 && value.Bytes == 16);
    require(value.Rows == 1 && value.Columns == 4 && value.Type == D3DXPT_FLOAT);
    require(table->Release() == 0);
    table = nullptr;
    code[13] = ~0u;
    require(FAILED(load()) && !table);
    code[13] = 48;
    code[10] = ~0u;
    require(FAILED(load()) && !table);
    code[10] = 64;
    code[1] |= 0x7fff0000;
    require(FAILED(load()) && !table);
    require(FAILED(readShaderMetadata(code.data(), sizeof(code) - 1, &table)));
}

static void strings()
{
    using namespace dao::port::text;
    constexpr wchar_t sample[] = L"\u00c5\u5f13\U0001f332";
    auto units = toUtf16(sample, std::size(sample));
    require(units.size() == 5 && units[2] == 0xd83c && units[3] == 0xdf32 && units[4] == 0);
    unsigned char odd[11]{};
    std::memcpy(odd + 1, units.data(), 10);
    require(fromUtf16(odd + 1, 5) == sample);
    require(fromUtf16(odd + 1, 3).empty());
    require(fromUtf16(odd + 7, 1).empty());
    const wchar_t invalid[] = {0xd800, 0x110000};
    require(toUtf16(invalid, 1).empty() && toUtf16(invalid + 1, 1).empty());
    require(archiveString(odd + 1, 5) == archiveString(units.data(), 5));
    require(wideFormat(L"%s %S %hs %ls %I64d %02u %%") == L"%ls %s %s %ls %lld %02u %%");
    wchar_t formatted[64];
    require(printWide(formatted, std::size(formatted), L"%s %S %I64d", L"wide", "ascii", 1LL << 40) > 0);
    require(std::wstring(formatted) == L"wide ascii 1099511627776");
}

static void objectIndex()
{
    dao::port::ObjectIndex<int, 8> objects;
    int first = 1, second = 2, third = 3;
    require(!objects.find(0));
    objects.insert(1, &first);
    require(objects.find(1) == &first);
    objects.insert(9, &second);
    require(!objects.find(1) && objects.find(9) == &second);
    objects.erase(1);
    require(objects.find(9) == &second);
    objects.erase(9);
    require(!objects.find(9));
    objects.insert(9, &third);
    require(objects.find(9) == &third);
    objects.clear();
    require(!objects.find(9));

    dao::port::ObjectIndex<int> pools;
    pools.insert(1, &first);
    pools.insert(0x40000001u, &second);
    pools.insert(0x80000001u, &third);
    require(pools.find(1) == &first && pools.find(0x40000001u) == &second &&
            pools.find(0x80000001u) == &third);
}

static void stableOrder()
{
    // Compare the full permutation, including tied priorities and scores,
    // with the previous value sort. Track each original registration too.
    struct Light { int id, priority, score; };
    dao::port::StableReferences<Light> live;
    std::vector<Light> reference;
    std::vector<Light *> registered;
    for (int i = 0; i < 73; ++i) {
        Light value{i, int(i % 7 == 0), 0};
        live.push_back(value);
        reference.push_back(value);
        registered.push_back(&live[i]);
    }
    auto before = [](const Light &a, const Light &b) {
        return a.priority != b.priority ? a.priority > b.priority : a.score > b.score;
    };
    for (int pass = 0; pass < 64; ++pass) {
        for (unsigned i = 0; i < live.size(); ++i) {
            live[i].score = reference[i].score = (pass * reference[i].id) % 5;
        }
        std::sort(reference.begin(), reference.end(), before);
        live.sort(before);
        for (unsigned i = 0; i < live.size(); ++i) {
            require(live[i].id == reference[i].id && registered[live[i].id] == &live[i]);
        }
        unsigned remove = (pass * 17) % live.size();
        reference[remove] = reference.back();
        reference.pop_back();
        live.RemoveAtSwap(remove);
        require(live.size() == reference.size());
    }
}

int main()
{
    products();
    stableOrder();
    objectIndex();
    strings();
    metadata();
    std::puts("UTF-16, wide formatting, shader registers and invalid CTAB bounds passed");
}
