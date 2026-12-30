#include "material_culling.h"
#include "scene/internal.h"
#include <expat.h>
#include <memory>

namespace dao::vita::convert {
namespace {
using gfx::Cull;

std::string attribute(const XML_Char **fields, const char *key)
{
    for (; *fields; fields+=2) if (data::lower(fields[0])==key) return data::lower(fields[1]);
    return {};
}

bool opaque(std::string classes)
{
    classes.erase(std::remove_if(classes.begin(),classes.end(),[](char c) {
        return c==' ' || c=='\t';
    }),classes.end());
    return classes.substr(0,classes.find(','))=="opaque" &&
           classes.find("trans")==std::string::npos && classes.find("blend")==std::string::npos &&
           classes.find("punch")==std::string::npos && classes.find("alpha")==std::string::npos;
}

// A library may select different passes by shader model and detail level.
// Track the enclosing semantic so a state from another quality branch or
// a neighbouring semantic cannot silently supply a missing pass.
struct Document {
    unsigned depth = 0;
    bool failed = false;
    std::string root, semantic;
    std::map<std::string,std::vector<std::string>> passes;
    std::map<std::string,std::string> device;

    static void XMLCALL start(void *context, const XML_Char *tag, const XML_Char **fields)
    {
        auto &d = *static_cast<Document *>(context);
        ++d.depth;
        if (d.failed) return;
        try {
            const auto type = data::lower(tag);
            if (d.depth==1) d.root = type;
            if (d.root=="material") {
                if (type=="semantic") {
                    if (d.depth!=2) { d.failed = true; return; }
                    auto name = attribute(fields,"name");
                    auto [it,unique] = d.passes.try_emplace(name);
                    if (!unique) it->second.clear(); // Conflicting definitions.
                    else if (opaque(attribute(fields,"renderclass"))) d.semantic = name;
                } else if (!d.semantic.empty() && type=="pass") {
                    d.passes.at(d.semantic).push_back(attribute(fields,"state"));
                }
            } else if (d.root=="materialstate" && type=="devicestate") {
                if (d.depth!=2 || !d.device.emplace(attribute(fields,"state"),attribute(fields,"value")).second)
                    d.failed = true;
            }
        } catch (...) { d.failed = true; }
    }

    static void XMLCALL end(void *context, const XML_Char *)
    {
        auto &d = *static_cast<Document *>(context);
        if (d.depth==2) d.semantic.clear();
        --d.depth;
    }

    bool parse(data::Bytes bytes)
    {
        while (!bytes.empty() && !bytes.back()) bytes.pop_back();
        if (bytes.empty() || bytes.size()>1024*1024) return false;
        const auto *text = reinterpret_cast<const char *>(bytes.data());
        const std::string_view xml(text,bytes.size());
        if (xml.find("<!DOCTYPE")!=std::string_view::npos) return false;
        // Require an explicit root close. Some XmlLite builds synthesize
        // missing end events when a truncated stream ends after a child.
        const auto close = xml.rfind("</");
        const auto last = xml.find_last_not_of(" \t\n\r");
        if (close==xml.npos || last==xml.npos) return false;
        const auto tag = data::lower(std::string(xml.substr(close,last+1-close)));
        if (tag!="</material>" && tag!="</materialstate>") return false;
        std::unique_ptr<XML_ParserStruct,decltype(&XML_ParserFree)> parser(XML_ParserCreate(nullptr),XML_ParserFree);
        if (!parser) return false;
        XML_SetUserData(parser.get(),this);
        XML_SetStartElementHandler(parser.get(),start);
        XML_SetEndElementHandler(parser.get(),end);
        return XML_Parse(parser.get(),text,int(bytes.size()),XML_TRUE)==XML_STATUS_OK && !failed && !depth;
    }

    Cull winding()
    {
        if (device["ds_alphablendenable"]!="false" || device["ds_alphatestenable"]!="false" ||
            device["ds_zenable"]!="zbufferenable_true" || device["ds_zwriteenable"]!="true" ||
            device["ds_zfunc"]!="cmp_lessequal") return Cull::none;
        // Device state specifies the discarded winding. The scene builder
        // records the retained one in the same downward-Y screen plane.
        const auto &discard = device["ds_cullmode"];
        if (discard=="cull_cw") return Cull::frontCCW;
        if (discard=="cull_ccw") return Cull::frontCW;
        return Cull::none;
    }
};
} // namespace

gfx::Cull MaterialCulling::front(std::string library, std::string semantic)
{
    if (library.empty() || semantic.empty()) return Cull::none;
    auto [file,first] = libraries.try_emplace(data::lower(library));
    if (first) {
        Document doc;
        if (doc.parse(read(file->first+".xml"))) file->second = std::move(doc.passes);
    }
    const auto selected = file->second.find(data::lower(semantic));
    if (selected==file->second.end()) return Cull::none;
    auto front = Cull::none;
    for (const auto &name : selected->second) {
        if (name.empty()) return Cull::none;
        auto [state,fresh] = states.try_emplace(name,Cull::none);
        if (fresh) {
            Document doc;
            if (doc.parse(read(name+".xml"))) state->second = doc.winding();
        }
        if (state->second==Cull::none || (front!=Cull::none && front!=state->second)) return Cull::none;
        front = state->second;
    }
    return front;
}

scene::Scene loadWithMaterialCulling(const data::Installation &game, const std::string &layout)
{
    MaterialCulling materials([&](const std::string &name) {
        return game.contains(name) ? game.read(name) : data::Bytes{};
    });
    return scene::Builder(game,false,[&](const std::string &library, const std::string &semantic) {
        return materials.front(library,semantic);
    }).build(layout);
}
} // namespace dao::vita::convert
