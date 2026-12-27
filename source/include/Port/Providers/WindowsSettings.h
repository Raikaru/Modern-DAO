#pragma once
#include "Port/Settings.h"
#include <windows.h>

namespace dao { namespace port {
class WindowsSettings final : public Settings
{
  public:
    std::size_t read(const wchar_t *path, const wchar_t *section, const wchar_t *key, wchar_t *text,
                     std::size_t capacity) override
    {
        if (!text || !capacity || capacity > 0xffffffffu)
            return 0;
        return ::GetPrivateProfileStringW(section, key, L"", text, static_cast<DWORD>(capacity), path);
    }
    bool write(const wchar_t *path, const wchar_t *section, const wchar_t *key, const wchar_t *text) override
    {
        return ::WritePrivateProfileStringW(section, key, text, path) != FALSE;
    }
};
inline Settings &settings()
{
    static WindowsSettings ini;
    return ini;
}
}} // namespace dao::port
