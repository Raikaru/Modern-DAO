#pragma once

// The material readers use only Expat's element callbacks and a single
// complete input buffer. The Windows-only build maps this subset to XmlLite.
using XML_Char = char;
#define XMLCALL __cdecl
using XML_StartElementHandler = void (XMLCALL *)(void *, const char *, const char **);
using XML_EndElementHandler = void (XMLCALL *)(void *, const char *);
struct XML_ParserStruct {
    void *user = nullptr;
    XML_StartElementHandler start = nullptr;
    XML_EndElementHandler end = nullptr;
};
using XML_Parser = XML_ParserStruct *;
constexpr int XML_STATUS_OK = 1, XML_STATUS_ERROR = 0, XML_TRUE = 1;

inline XML_Parser XML_ParserCreate(const char *encoding)
{
    return encoding ? nullptr : new XML_ParserStruct;
}
inline void XML_ParserFree(XML_Parser p) { delete p; }
inline void XML_SetUserData(XML_Parser p, void *user) { p->user = user; }
inline void XML_SetStartElementHandler(XML_Parser p, XML_StartElementHandler fn) { p->start = fn; }
inline void XML_SetEndElementHandler(XML_Parser p, XML_EndElementHandler fn) { p->end = fn; }
int XML_Parse(XML_Parser parser, const char *bytes, int count, int final);
