#pragma once
#include "Port/FileProvider.h"
#include <cstdio>
#include <cstring>

static bool checkStreams(const wchar_t *name)
{
    using namespace dao::port::files;
    const char expected[] = {'a', '\r', '\n', 0, 'b', '\x1a'};
    EXPECT(!openStream(nullptr, Mode::Read) && !openStream(L"", Mode::Write));
    auto *output = openStream(name, Mode::Write);
    EXPECT(output);
    const auto written = std::fwrite(expected, 1, sizeof(expected), output);
    EXPECT(std::fclose(output) == 0 && written == sizeof(expected));
    auto *input = openStream(name, Mode::Read);
    EXPECT(input);
    char actual[sizeof(expected) + 1]{};
    const auto count = std::fread(actual, 1, sizeof(actual), input);
    EXPECT(std::fclose(input) == 0 && count == sizeof(expected));
    EXPECT(!std::memcmp(expected, actual, count));
    return true;
}
