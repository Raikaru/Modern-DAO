#include "D3DDriver/ShaderMetadata.h"
#include "Port/Utf16.h"
#include "wideformat.h"
#include <array>
#include <cstdio>
#include <cstring>
#include <stdexcept>

static void require(bool ok)
{
    if (!ok) throw std::runtime_error("Engine data conversion failed");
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

int main()
{
    strings();
    metadata();
    std::puts("UTF-16, wide formatting, shader registers and invalid CTAB bounds passed");
}
