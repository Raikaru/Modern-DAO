#include "identity.h"
#include "adventure/session.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <vector>
#ifdef __vita__
#include <psp2/io/dirent.h>
#else
#include <filesystem>
#endif

namespace dao::vita::adventure::checkpoint {
namespace {
using Names = std::vector<std::string>;
constexpr unsigned blockBytes=32768;
constexpr std::size_t maxEntries=4096;

// start.txt is the standalone start manifest. Keep this list in step
// with Files::load. Optional effects and objects depend on the conversion.
constexpr std::string_view required[]={
    "start.txt","core.tlk","campaign.tlk","rules.dvi","rules.dva",
    "rules.dvm","rules.dvp","rules.dvs","rules.dvc","rules.dvg"
};

bool content(std::string_view directory,std::string_view leaf)
{
    if (directory.empty()) {
        for (auto name : required) if (leaf==name) return true;
        return leaf=="rules.dvo" || leaf=="rules.dve";
    }
    const auto dot=leaf.find('.');
    if (dot==leaf.npos || !world::resourceName(leaf.substr(0,dot))) return false;
    const auto ext=leaf.substr(dot);
    if (directory=="areas/") return ext==".daw" || ext==".dvt";
    return ext==".dav" || ext==".bin" || ext==".dpl";
}

void collect(Names &names,const std::string &root,const std::string &directory)
{
    const auto path=root+"/"+directory;
    auto add=[&](std::string_view leaf,bool regular) {
        if (!content(directory,leaf)) return;
        if (!regular || names.size()>=maxEntries)
            throw std::runtime_error("INVALID CAMPAIGN CONTENT LIST");
        names.emplace_back(directory+std::string(leaf));
    };
#ifdef __vita__
    struct Directory {
        SceUID handle;
        ~Directory() { if (handle>=0) sceIoDclose(handle); }
    } folder{sceIoDopen(path.c_str())};
    if (folder.handle<0) throw std::runtime_error("CANNOT OPEN CAMPAIGN DIRECTORY");
    SceIoDirent file{};
    for (;;) {
        const int result=sceIoDread(folder.handle,&file);
        if (result<0) throw std::runtime_error("CANNOT READ CAMPAIGN DIRECTORY");
        if (!result) break;
        add(file.d_name,SCE_S_ISREG(file.d_stat.st_mode));
    }
#else
    for (const auto &entry : std::filesystem::directory_iterator(path)) {
        const auto name=entry.path().filename().string();
        if (content(directory,name)) add(name,entry.is_regular_file());
    }
#endif
}

Names manifest(const Files &files)
{
    if (files.directory.empty() || !world::resourceName(files.start.resource))
        throw std::runtime_error("INVALID CAMPAIGN ROOT");
    Names names;
    for (const auto *dir : {"","areas/","scenes/"}) collect(names,files.directory,dir);
    std::sort(names.begin(),names.end());
    auto need=[&](std::string_view name) {
        if (!std::binary_search(names.begin(),names.end(),name))
            throw std::runtime_error("INCOMPLETE CAMPAIGN CONTENT");
    };
    for (auto name : required) need(name);
    need("areas/"+files.start.resource+".daw");
    need("scenes/"+files.start.resource+".dav");
    for (const auto &name : names) {
        if (name=="rules.dve") need("rules.dvo");
        const auto ext=name.substr(name.size()-4);
        if (ext==".dav") need(name.substr(0,name.size()-4)+".bin");
        if (ext==".bin" || ext==".dpl") need(name.substr(0,name.size()-4)+".dav");
        if (ext==".dvt") need(name.substr(0,name.size()-4)+".daw");
    }
    return names;
}

void include(Digest &sum,const std::string &path,const std::string &name,std::uint8_t *buffer)
{
    std::unique_ptr<std::FILE,decltype(&std::fclose)> file(std::fopen(path.c_str(),"rb"),&std::fclose);
    if (!file || std::fseek(file.get(),0,SEEK_END))
        throw std::runtime_error("CANNOT OPEN CAMPAIGN CONTENT");
    const auto length=std::ftell(file.get());
    if (length<=0 || length>0x7fffffffL || std::fseek(file.get(),0,SEEK_SET))
        throw std::runtime_error("INVALID CAMPAIGN CONTENT LENGTH");
    sum.text(name).word(unsigned(length));
    for (unsigned left=unsigned(length);left;) {
        const auto n=std::min(left,blockBytes);
        if (std::fread(buffer,1,n,file.get())!=n) throw std::runtime_error("SHORT CAMPAIGN READ");
        // Repeat the end of each block separately. A CRC taken directly
        // over a payload followed by its own CRC can have a fixed residue.
        sum.bytes(buffer,n).bytes(buffer+n-std::min(n,4u),std::min(n,4u));
        left-=n;
    }
    if (std::fgetc(file.get())!=EOF || std::ferror(file.get()))
        throw std::runtime_error("CAMPAIGN CONTENT CHANGED DURING READ");
}

std::string fingerprint(const Files &files)
{
    std::array<Digest,4> sums;
    sums[0].text("manifest-1");
    sums[1].text("areas-1");
    sums[2].text("geometry-1");
    sums[3].text("collision-1");
    auto buffer=std::make_unique<std::uint8_t[]>(blockBytes);
    for (const auto &name : manifest(files)) {
        unsigned group=0;
        if (name.compare(0,6,"areas/")==0) group=1;
        if (name.compare(0,7,"scenes/")==0)
            group=name.compare(name.size()-4,4,".dav")==0 ? 2 : 3;
        include(sums[group],files.directory+"/"+name,name,buffer.get());
    }
    std::string id;
    id.reserve(32);
    for (const auto &sum : sums)
        for (int shift=28;shift>=0;shift-=4)
            id.push_back("0123456789abcdef"[(sum.value()>>shift)&15]);
    return id;
}
} // namespace

Identity identify(const Files &files,unsigned revision)
{
    if (!files.release.empty()) {
        if (files.release.size()!=32 || files.release.find_first_not_of("0123456789abcdef")!=std::string::npos)
            throw std::runtime_error("INVALID CAMPAIGN RELEASE");
        return {files.release,revision,files.start.stream.state};
    }
    if (!files.catalog.empty()) throw std::runtime_error("MISSING CAMPAIGN RELEASE");
    return {fingerprint(files),revision,files.start.stream.state};
}
} // namespace dao::vita::adventure::checkpoint
