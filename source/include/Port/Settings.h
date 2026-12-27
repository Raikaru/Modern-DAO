#pragma once

#include <cstddef>

namespace dao { namespace port {
class Settings
{
  public:
    virtual ~Settings() = default;
    virtual std::size_t read(const wchar_t *path, const wchar_t *section, const wchar_t *key, wchar_t *text,
                             std::size_t capacity) = 0;
    virtual bool write(const wchar_t *path, const wchar_t *section, const wchar_t *key, const wchar_t *text) = 0;
};
}} // namespace dao::port
