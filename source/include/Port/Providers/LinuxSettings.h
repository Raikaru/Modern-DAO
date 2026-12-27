#pragma once
#include "Port/LocationProvider.h"
#include "Port/Settings.h"
#include "Port/TextProvider.h"
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <mutex>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <unistd.h>

namespace dao { namespace port {
// The calls made by Resources/IniFile.cpp are single-key reads and writes.
// Operate on the original lines so writes preserve unrelated settings,
// comments, key order, UTF-8 BOM and Windows line endings.
class LinuxSettings final : public Settings
{
    std::mutex writer;
    using View = std::wstring_view;
    struct Entry
    {
        std::size_t first, last;
        bool section, key;
    };

    static View trim(View s)
    {
        const auto first = s.find_first_not_of(L" \t");
        return first == View::npos ? View{} : s.substr(first, s.find_last_not_of(L" \t") - first + 1);
    }
    static bool same(View a, View b)
    {
        // Game option names, section identifiers and action names are ASCII.
        auto lower = [](wchar_t c) { return c >= L'A' && c <= L'Z' ? c - L'A' + L'a' : int(c); };
        return a.size() == b.size() &&
               std::equal(a.begin(), a.end(), b.begin(), [lower](wchar_t x, wchar_t y) {
                   return lower(x) == lower(y);
               });
    }
    static Entry lookup(View body, View section, View key)
    {
        bool selected = false;
        for (std::size_t first = 0; first < body.size();)
        {
            auto end = body.find(L'\n', first);
            const auto next = end == View::npos ? body.size() : end + 1;
            if (end == View::npos)
                end = body.size();
            if (end > first && body[end - 1] == L'\r')
                --end;
            auto line = trim(body.substr(first, end - first));
            if (line.size() >= 2 && line.front() == L'[' && line.back() == L']')
            {
                if (selected)
                    return {first, first, true, false};
                selected = same(trim(line.substr(1, line.size() - 2)), section);
            }
            else if (selected && !line.empty() && line.front() != L';' && line.front() != L'#')
            {
                const auto equal = line.find(L'=');
                if (equal != View::npos && same(trim(line.substr(0, equal)), key))
                    return {static_cast<std::size_t>(line.data() - body.data()) + equal + 1, end, true, true};
            }
            first = next;
        }
        return {body.size(), body.size(), selected, false};
    }
    static bool load(const std::string &name, std::wstring &body, bool &bom)
    {
        std::ifstream input(name, std::ios::binary);
        if (!input)
            return false;
        const std::string bytes{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
        if (input.bad() || bytes.find('\0') != std::string::npos)
            return false;
        bom = bytes.compare(0, 3, "\xef\xbb\xbf") == 0;
        const auto offset = bom ? 3u : 0u;
        body = text::fromUtf8(bytes.data() + offset, bytes.size() - offset);
        return !body.empty() || bytes.size() == offset;
    }
    static bool save(const std::string &name, const std::wstring &body, bool bom, mode_t mode)
    {
        std::string bytes = text::toUtf8(body.data(), body.size());
        if (!body.empty() && bytes.empty())
            return false;
        if (bom)
            bytes.insert(0, "\xef\xbb\xbf");
        std::string tmp = name + ".XXXXXX";
        const int fd = ::mkstemp(tmp.data());
        if (fd < 0)
            return false;
        bool ok = ::fchmod(fd, mode & 0777) == 0;
        for (std::size_t done = 0; ok && done < bytes.size();)
        {
            const auto n = ::write(fd, bytes.data() + done, bytes.size() - done);
            if (n < 0 && errno == EINTR)
                continue;
            if (n <= 0)
                ok = false;
            else
                done += static_cast<std::size_t>(n);
        }
        if (ok)
            ok = ::fsync(fd) == 0;
        if (::close(fd) != 0)
            ok = false;
        if (!ok || ::rename(tmp.c_str(), name.c_str()) != 0)
        {
            ::unlink(tmp.c_str());
            return false;
        }
        return true;
    }

  public:
    std::size_t read(const wchar_t *path, const wchar_t *section, const wchar_t *key, wchar_t *out,
                     std::size_t capacity) override
    {
        if (!out || !capacity)
            return 0;
        out[0] = 0;
        std::wstring body;
        bool bom = false;
        if (!path || !section || !key || !load(paths::native(path), body, bom))
            return 0;
        const auto entry = lookup(body, section, key);
        if (!entry.key)
            return 0;
        auto value = trim(View(body).substr(entry.first, entry.last - entry.first));
        if (value.size() >= 2 && (value.front() == L'"' || value.front() == L'\'') &&
            value.front() == value.back())
            value = value.substr(1, value.size() - 2);
        const auto count = std::min(value.size(), capacity - 1);
        if (count)
            value.copy(out, count);
        out[count] = 0;
        return count;
    }
    bool write(const wchar_t *path, const wchar_t *section, const wchar_t *key, const wchar_t *value) override
    {
        if (!path || !section || !*section || !key || !*key || !value ||
            View(section).find_first_of(L"\r\n[]") != View::npos ||
            View(key).find_first_of(L"\r\n=") != View::npos ||
            View(value).find_first_of(L"\r\n") != View::npos)
            return false;
        const auto name = paths::native(path);
        if (name.empty())
            return false;
        std::lock_guard<std::mutex> lock(writer);
        std::wstring body;
        bool bom = false;
        mode_t mode = 0600;
        struct stat info{};
        if (::lstat(name.c_str(), &info) == 0)
        {
            if (!S_ISREG(info.st_mode) || ::access(name.c_str(), W_OK) || !load(name, body, bom))
                return false;
            mode = info.st_mode;
        }
        else if (errno != ENOENT)
            return false;
        const auto entry = lookup(body, section, key);
        if (entry.key)
            body.replace(entry.first, entry.last - entry.first, value);
        else
        {
            const auto eol = body.empty() || body.find(L"\r\n") != View::npos ? L"\r\n" : L"\n";
            std::wstring addition;
            if (entry.first && body[entry.first - 1] != L'\n')
                addition += eol;
            if (!entry.section)
                addition += std::wstring(L"[") + section + L"]" + eol;
            addition += std::wstring(key) + L"=" + value + eol;
            body.insert(entry.first, addition);
        }
        return save(name, body, bom, mode);
    }
};

inline Settings &settings()
{
    static LinuxSettings profile;
    return profile;
}
}} // namespace dao::port
