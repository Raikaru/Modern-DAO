#include <expat.h>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shlwapi.h>
#include <xmllite.h>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
struct Release {
    void operator()(IUnknown *object) const { object->Release(); }
};

std::string readText(IXmlReader *reader, bool value = false)
{
    const wchar_t *text = nullptr;
    UINT length = 0;
    const auto hr = value ? reader->GetValue(&text,&length) : reader->GetQualifiedName(&text,&length);
    if (FAILED(hr)) throw std::runtime_error("Failed reading material XML");
    if (!length) return {};
    const int n = WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,text,int(length),nullptr,0,nullptr,nullptr);
    std::string utf8(n,0);
    if (!n || !WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,text,int(length),utf8.data(),n,nullptr,nullptr))
        throw std::runtime_error("Invalid material XML encoding");
    return utf8;
}
} // namespace

int XML_Parse(XML_Parser parser, const char *bytes, int count, int final)
{
    if (!parser || !parser->start || !bytes || count<=0 || !final) return XML_STATUS_ERROR;
    std::unique_ptr<IStream,Release> stream(SHCreateMemStream(reinterpret_cast<const BYTE *>(bytes),UINT(count)));
    IXmlReader *raw = nullptr;
    if (!stream || FAILED(CreateXmlReader(IID_PPV_ARGS(&raw),nullptr))) return XML_STATUS_ERROR;
    std::unique_ptr<IXmlReader,Release> reader(raw);
    if (FAILED(reader->SetProperty(XmlReaderProperty_DtdProcessing,DtdProcessing_Prohibit)) ||
        FAILED(reader->SetInput(stream.get()))) return XML_STATUS_ERROR;
    XmlNodeType node;
    HRESULT hr;
    // With DTDs disabled, every node consumes at least one input byte.
    // Some XmlLite implementations can repeat a tag at a truncated EOF.
    unsigned remaining = unsigned(count);
    while ((hr = reader->Read(&node)) == S_OK) {
        if (!remaining--) return XML_STATUS_ERROR;
        if (node == XmlNodeType_EndElement && parser->end)
            parser->end(parser->user,readText(raw).c_str());
        if (node != XmlNodeType_Element) continue;
        const auto tag = readText(raw);
        std::vector<std::string> fields;
        auto attr = reader->MoveToFirstAttribute();
        while (attr == S_OK) {
            fields.push_back(readText(raw));
            fields.push_back(readText(raw,true));
            attr = reader->MoveToNextAttribute();
        }
        if (FAILED(attr) || (!fields.empty() && FAILED(reader->MoveToElement()))) return XML_STATUS_ERROR;
        std::vector<const char *> args;
        for (const auto &field : fields) args.push_back(field.c_str());
        args.push_back(nullptr);
        parser->start(parser->user,tag.c_str(),args.data());
        // XmlLite does not emit a matching EndElement for an empty tag.
        if (parser->end && reader->IsEmptyElement()) parser->end(parser->user,tag.c_str());
    }
    return hr == S_FALSE ? XML_STATUS_OK : XML_STATUS_ERROR;
}
