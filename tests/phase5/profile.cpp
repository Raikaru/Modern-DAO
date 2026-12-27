// Read-only compatibility check. No section names, option values or profile
// paths are logged. Give it a copy of the game's Settings directory.
#define NOMINMAX
#include "Port/SettingsProvider.h"
#include "Port/TextProvider.h"
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {
std::string strip(const std::string &s)
{
    const auto i = s.find_first_not_of(" \t\r");
    return i == std::string::npos ? "" : s.substr(i, s.find_last_not_of(" \t\r") - i + 1);
}

unsigned check(const std::filesystem::path &file)
{
    std::ifstream source(file, std::ios::binary);
    if (!source)
        return 0;
#ifdef _WIN32
    const auto path = file.wstring();
#else
    const auto raw = file.string();
    const auto path = dao::port::text::fromUtf8(raw.data(), raw.size());
#endif
    if (path.empty())
        return 0;
    auto wide = [](const std::string &s) { return dao::port::text::fromUtf8(s.data(), s.size()); };
    std::wstring section;
    std::string rawLine;
    unsigned lineNumber = 0, entries = 0;
    while (std::getline(source, rawLine))
    {
        if (!lineNumber++ && rawLine.compare(0, 3, "\xef\xbb\xbf") == 0)
            rawLine.erase(0, 3);
        const auto line = strip(rawLine);
        if (line.empty() || line[0] == ';' || line[0] == '#')
            continue;
        if (line[0] == '[' && line.back() == ']')
        {
            section = wide(strip(line.substr(1, line.size() - 2)));
            continue;
        }
        const auto split = line.find('=');
        if (section.empty() || split == std::string::npos)
            return 0;
        const auto key = wide(strip(line.substr(0, split)));
        auto value = strip(line.substr(split + 1));
        if (value.size() >= 2 && (value.front() == '\'' || value.front() == '"') && value.front() == value.back())
            value = value.substr(1, value.size() - 2);
        const auto expected = wide(value);
        if (key.empty() || (!value.empty() && expected.empty()))
            return 0;
        std::vector<wchar_t> text(expected.size() + 2, L'?');
        auto &settings = dao::port::settings();
        const auto got = settings.read(path.c_str(), section.c_str(), key.c_str(), text.data(), text.size());
        if (got != expected.size() || text[got] != 0 || std::wstring(text.data()) != expected)
        {
            std::fprintf(stderr, "Profile differs at line %u.\n", lineNumber);
            return 0;
        }
        ++entries;
    }
    return source.bad() ? 0 : entries;
}
} // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t **argv)
#else
int main(int argc, char **argv)
#endif
{
    if (argc != 2)
        return 2;
    const std::filesystem::path root(argv[1]);
    const unsigned config = check(root / "DragonAge.ini");
    const unsigned keys = check(root / "KeyBindings.ini");
    if (!config || !keys)
        return 1;
    std::printf("{\"settings\": %u, \"bindings\": %u}\n", config, keys);
}
