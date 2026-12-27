// Compare the portable conversion with an independent reference on both
// Windows UTF-16 and Linux UTF-32. No filesystem or locale normalization.
#define DAO_TEXT_PROVIDER_HEADER "Port/Providers/StandardText.h"
#include "Port/TextProvider.h"

#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>

int main(int argc, char **argv)
{
    std::wstring scalars;
    for (unsigned code = 0; code <= 0x10ffff; ++code)
    {
        if (code >= 0xd800 && code <= 0xdfff)
            continue;
        if (sizeof(wchar_t) == 2 && code >= 0x10000)
        {
            scalars += static_cast<wchar_t>(0xd800 + ((code - 0x10000) >> 10));
            scalars += static_cast<wchar_t>(0xdc00 + (code & 0x3ff));
        }
        else
            scalars += static_cast<wchar_t>(code);
    }
    namespace text = dao::port::text;
    const auto bytes = text::toUtf8(scalars.data(), scalars.size());
    if (bytes.size() != 4382592 || text::fromUtf8(bytes.data(), bytes.size()) != scalars)
    {
        std::fputs("Unicode round trip failed\n", stderr);
        return 1;
    }
    if (argc == 2)
    {
        std::ifstream input(argv[1], std::ios::binary);
        const std::string expected{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
        if (!input || expected != bytes)
        {
            std::fputs("Encoded output differs from the reference\n", stderr);
            return 1;
        }
    }
    std::printf("All 1112064 Unicode scalar values passed (%zu-byte wchar_t, %zu UTF-8 bytes)\n",
                sizeof(wchar_t), bytes.size());
    return 0;
}
