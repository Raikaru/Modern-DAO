#include <expat.h>
#include <zlib.h>

#include <cstring>
#include <memory>
#include <stdexcept>
#include <string>

namespace {
void XMLCALL element(void *user, const char *name, const char **fields)
{
    auto &value = *static_cast<std::string *>(user);
    if (std::strcmp(name,"Texture")) return;
    for (; *fields; fields+=2)
        if (!std::strcmp(fields[0],"ResName")) value = fields[1];
}

void XMLCALL end(void *user, const char *name)
{
    auto &value = *static_cast<std::string *>(user);
    value += "/";
    value += name;
}

int parse(const char *xml, std::string &value)
{
    std::unique_ptr<XML_ParserStruct,decltype(&XML_ParserFree)> parser(XML_ParserCreate(nullptr),XML_ParserFree);
    XML_SetUserData(parser.get(),&value);
    XML_SetStartElementHandler(parser.get(),element);
    XML_SetEndElementHandler(parser.get(),end);
    return XML_Parse(parser.get(),xml,int(std::strlen(xml)),XML_TRUE);
}
} // namespace

int main()
{
    std::string value;
    if (parse("<Material><Texture Name='mml_tDiffuse' ResName='A&amp;B.dds'/></Material>",value)!=XML_STATUS_OK ||
        value!="A&B.dds/Texture/Material") throw std::runtime_error("XmlLite material callback mismatch");
    if (parse("<Material>",value)==XML_STATUS_OK ||
        parse("<!DOCTYPE Material><Material/>",value)==XML_STATUS_OK)
        throw std::runtime_error("Unexpected XML input accepted");
    constexpr auto text = "123456789";
    if (crc32(0,text,9)!=0xcbf43926u || crc32(crc32(0,text,3),text+3,6)!=0xcbf43926u)
        throw std::runtime_error("CRC-32 mismatch");
    return 0;
}
