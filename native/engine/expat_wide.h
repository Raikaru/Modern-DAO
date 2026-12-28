#pragma once
#include <expat.h>
#include "Port/TextProvider.h"
#include <vector>
#include <cstring>
namespace dao::port::xml
{
inline std::wstring wide(const char *p)
{
    return text::fromUtf8(p, std::strlen(p));
}
template <auto Start, auto End> void elements(XML_Parser parser)
{
    XML_SetElementHandler(
        parser,
        [](void *user, const char *name, const char **attrs) {
            std::vector<std::wstring> values;
            for (auto p = attrs; p && *p; ++p)
                values.push_back(wide(*p));
            std::vector<const wchar_t *> view;
            view.reserve(values.size() + 1);
            for (const auto &v : values)
                view.push_back(v.c_str());
            view.push_back(nullptr);
            Start(user, wide(name).c_str(), view.data());
        },
        [](void *user, const char *name) { End(user, wide(name).c_str()); });
}
template <auto Text> void characters(XML_Parser parser)
{
    XML_SetCharacterDataHandler(parser, [](void *user, const char *p, int size) {
        auto value = text::fromUtf8(p, size);
        Text(user, value.c_str(), int(value.size()));
    });
}
} // namespace dao::port::xml
#define XML_SetElementHandler(parser, first, last) ::dao::port::xml::elements<first, last>(parser)
#define XML_SetCharacterDataHandler(parser, text) ::dao::port::xml::characters<text>(parser)
