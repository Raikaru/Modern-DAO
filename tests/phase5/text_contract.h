#pragma once
#include "Port/CalendarProvider.h"
#include "Port/TextProvider.h"
#include <cstring>
#include <cwchar>

static bool textAndCalendar()
{
    namespace calendar = dao::port::calendar;
    namespace text = dao::port::text;
    const char bytes[] = "A\xc3\xa9\xe7\x8c\xab\xf0\x9f\x8c\xb3\0z";
    const auto decoded = text::fromUtf8(bytes, sizeof(bytes) - 1);
    EXPECT(decoded.size() == (sizeof(wchar_t) == 2 ? 7u : 6u));
    EXPECT(decoded[1] == 0xe9 && decoded[2] == 0x732b);
    EXPECT(decoded[decoded.size() - 2] == 0 && decoded.back() == 'z');
    EXPECT(text::toUtf8(decoded.data(), decoded.size()) == std::string(bytes, sizeof(bytes) - 1));
    EXPECT(text::fromUtf8(nullptr, 8).empty() && text::toUtf8(nullptr, 8).empty());
    char tag[4] = {'?', '?', '?', '!'};
    EXPECT(text::writeTag(L"TAG", tag, 3) && std::memcmp(tag, "TAG!", 4) == 0);
    EXPECT(!text::writeTag(nullptr, tag, 2));
    wchar_t number[32]{};
    EXPECT(text::formatNumber(0x409, L"-12345.677", 2, L'.', L',', number, 32));
    EXPECT(std::wcscmp(number, L"-12.345,68") == 0);
    EXPECT(text::formatNumber(0x409, L"1000.001", 2, L',', L'.', number, 32));
    EXPECT(std::wcscmp(number, L"1,000.00") == 0);
    // Host rounding across a group boundary differs between Wine and Windows.
    // Compare the real host adapter to its platform and the fallback to its
    // documented decimal rule, independently of the host locale.
    EXPECT(text::formatNumber(0x409, L"999.999", 2, L',', L'.', number, 32));
#if defined(_WIN32) && !defined(DAO_TEXT_PROVIDER_HEADER)
    wchar_t expected[32]{}, dot[] = L".", comma[] = L",";
    NUMBERFMTW fmt{2, 1, 3, dot, comma, 1};
    EXPECT(::GetNumberFormatW(0x409, 0, L"999.999", &fmt, expected, 32));
    EXPECT(std::wcscmp(number, expected) == 0);
#else
    EXPECT(std::wcscmp(number, L"1,000.00") == 0);
#endif
    EXPECT(!text::formatNumber(0x409, L"234", 1, L',', L'.', number, 2));
    const calendar::Date grant{2024, 2, 28, 12, 0, 0, 0};
    EXPECT(!calendar::olderThanDay(grant, {2024, 2, 29, 12, 0, 0, 999}));
    EXPECT(calendar::olderThanDay(grant, {2024, 2, 29, 12, 0, 1, 0}));
    EXPECT(!calendar::olderThanDay(grant, {2023, 12, 31, 0, 0, 0, 0}));
    std::int64_t stamp = 0;
    EXPECT(!calendar::seconds({1900, 2, 29, 0, 0, 0, 0}, stamp));
    EXPECT(calendar::seconds({2000, 2, 29, 0, 0, 0, 0}, stamp));
    EXPECT(calendar::seconds(calendar::utc(), stamp));
    EXPECT(calendar::seconds(calendar::local(), stamp));
    return true;
}
