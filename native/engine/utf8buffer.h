#pragma once
#include "Port/TextProvider.h"
namespace ATL
{
template <int N = 128> class CW2AEX
{
    std::string bytes;

  public:
    char *m_psz;
    explicit CW2AEX(const wchar_t *s)
        : bytes(s ? dao::port::text::toUtf8(s, wcslen(s)) : std::string()), m_psz(s ? bytes.data() : nullptr)
    {
    }
    CW2AEX(const CW2AEX &) = delete;
    CW2AEX &operator=(const CW2AEX &) = delete;
    operator char *() const
    {
        return m_psz;
    }
};
} // namespace ATL
