// Native counterpart to native/tools/cache_trees.py. The helper is a 64-bit
// process. Only the project's existing x86 worker loads the owner's PC DLL.
#include "channel.h"
#include "data/resources.h"
#include <bcrypt.h>
#include <zlib.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <vector>

namespace {
namespace fs = std::filesystem;
using namespace dao_tree;
using dao::data::Bytes;
using dao::data::Installation;

constexpr wchar_t cacheTool[] = L"dao_tree_cache.exe";
constexpr wchar_t worker[] = L"dao-speedtree-x86.exe";
constexpr wchar_t library[] = L"speedtreert.dll";
constexpr wchar_t converter[] = L"dao_vita_convert.exe";

fs::path folder()
{
    wchar_t path[32768];
    const DWORD n = GetModuleFileNameW(nullptr,path,DWORD(std::size(path)));
    Require(n && n < std::size(path),"Cannot locate the tools directory");
    return fs::path(path).parent_path();
}

std::string hex(const Byte *bytes, size_t length)
{
    static constexpr char digits[] = "0123456789abcdef";
    std::string result;
    for (size_t i = 0; i < length; ++i) {
        result += digits[bytes[i] >> 4];
        result += digits[bytes[i] & 15];
    }
    return result;
}

void verifyLibrary(const fs::path &file)
{
    Require(fs::is_regular_file(file) && fs::file_size(file) < 4*1024*1024,
            "Missing or unsupported bin_ship\\speedtreert.dll");
    auto bytes = dao::data::readFile(file);
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    Require(BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0)==0,
            "Cannot open Windows SHA-256 provider");
    Byte digest[32]{};
    const auto status = BCryptHash(algorithm,nullptr,0,bytes.data(),ULONG(bytes.size()),digest,sizeof(digest));
    BCryptCloseAlgorithmProvider(algorithm,0);
    Require(status == 0 && hex(digest,sizeof(digest)) ==
            "c3a26d2f68ff00424877b68e624aa03b57f06ca1d7f096a5021b9e6aa8d83018",
            "Unsupported SpeedTree DLL. The cache helper requires the supported PC 4.1 build.");
}

template<class... T>
Packet args(const T &...values)
{
    Packet out;
    (out.Put(values),...);
    return out;
}

void writeTree(Channel &channel, const Packet &defaults, const Bytes &source, const fs::path &file)
{
    channel.Call(Request::NewTree,1);
    Packet input = args(Word(source.size()));
    input.Write(source.data(),source.size());
    Require(channel.Call(Request::LoadTree,1,std::move(input)).Flag(),"Cannot load tree model");
    for (Request op : {Request::BranchLighting,Request::LeafLighting,Request::FrondLighting,
                       Request::BranchWind,Request::LeafWind,Request::FrondWind})
        channel.Call(op,1,args(0));
    channel.Call(Request::Size,1,args(-1.f,-1.f));
    Require(channel.Call(Request::Compute,1,args(1u,1u,0u)).Flag(),"Cannot compute tree model");
    channel.Call(Request::LeafRocking,1,args(1u));

    Packet out;
    out.Write("DAOTREE1",8);
    out.Put(Protocol);
    out.Put(Word(source.size()));
    out.Put(Word(8));
    out.Write(source.data(),source.size());
    auto part = [&](const Packet &data) {
        out.Put(Word(data.data.size()));
        out.Write(data.data.data(),data.data.size());
    };
    part(defaults);
    part(channel.Call(Request::TreeInfo,1));
    part(channel.Call(Request::MapData,1));
    for (Word mask : {1u,2u,4u,8u}) part(channel.Call(Request::GeometryData,1,args(mask)));
    Packet levels = args(257u);
    for (Word i = 0; i <= 256; ++i) {
        levels.Put(1u);
        levels.Put(i/256.f);
    }
    part(channel.Call(Request::LodBatch,0,std::move(levels)));
    channel.Call(Request::DropTree,1);

    std::ofstream stream;
    stream.exceptions(std::ios::badbit|std::ios::failbit);
    stream.open(file,std::ios::binary);
    stream.write(reinterpret_cast<const char *>(out.data.data()),out.data.size());
    stream.close();
}

void generate(const fs::path &game, const fs::path &cache)
{
    verifyLibrary(folder()/library);
    const Installation installation(game);
    Require(fs::create_directories(cache),"Select a new, empty tree cache path");
    Channel channel;
    auto defaults = channel.Call(Request::Hello);
    Require(defaults.Get<Word>() == 4,"Expected the 32-bit SpeedTree worker");
    channel.Call(Request::MatrixCount,0,args(6u));
    channel.Call(Request::TextureFlip,0,args(1u));
    channel.Call(Request::BillboardDrop,0,args(1u));
    size_t count = 0;
    for (const auto &name : installation.list("",".spt")) {
        const auto source = installation.read(name);
        Require(!source.empty() && source.size()<MaxBytes,"Unsupported tree size");
        char key[32];
        std::snprintf(key,sizeof(key),"%08x.tree",unsigned(crc32(0,source.data(),source.size())));
        const auto file = cache/key;
        if (fs::exists(file)) {
            const auto prior = dao::data::readFile(file);
            Require(prior.size() >= 20 + source.size() &&
                    std::equal(source.begin(),source.end(),prior.begin()+20),"Tree cache key collision");
            continue;
        }
        writeTree(channel,defaults,source,file);
        ++count;
    }
    Require(count != 0,"No SPT resources in the selected installation");
    std::printf("Prepared %zu tree models.\n",count);
}

// Quote each argument for the MSVC runtime, including drive roots with a
// trailing backslash. No game path or user input is interpreted by a shell.
void run(const fs::path &app, const std::vector<std::wstring> &arguments)
{
    auto quote = [](const std::wstring &value) {
        Require(value.find(L'"')==std::wstring::npos,"Unexpected quotation mark in path");
        size_t end = value.size();
        while (end && value[end-1]==L'\\') --end;
        return L"\"" + value + std::wstring(value.size()-end,L'\\') + L"\"";
    };
    std::wstring command = quote(app.wstring());
    for (const auto &arg : arguments) command += L" " + quote(arg);
    STARTUPINFOW info{};
    info.cb = sizeof(info);
    PROCESS_INFORMATION child{};
    Require(CreateProcessW(app.c_str(),command.data(),nullptr,nullptr,FALSE,0,nullptr,
                           app.parent_path().c_str(),&info,&child)!=FALSE,"Cannot start companion executable");
    CloseHandle(child.hThread);
    Handle process;
    process.Reset(child.hProcess);
    DWORD code = 1;
    Require(WaitForSingleObject(process.Get(),INFINITE)==WAIT_OBJECT_0 &&
            GetExitCodeProcess(process.Get(),&code) && code==0,"Companion did not finish successfully");
}

// Isolate the validated game DLL and x86 worker in a fresh temporary
// directory. Avoid writing into the game or installing DLLs system-wide.
struct Staging {
    fs::path path;
    bool preserve = false;
    explicit Staging(const fs::path &root = fs::temp_directory_path(), const char *prefix = "dao-trees-")
    {
        Byte nonce[16];
        Require(BCryptGenRandom(nullptr,nonce,sizeof(nonce),BCRYPT_USE_SYSTEM_PREFERRED_RNG)==0,
                "Cannot initialize temporary directory name");
        path = root/(prefix+hex(nonce,sizeof(nonce)));
        Require(fs::create_directory(path),"Cannot create fresh temporary directory");
    }
    ~Staging()
    {
        if (preserve) return;
        std::error_code error;
        fs::remove_all(path,error);
        if (error) std::wcerr << L"Remove temporary conversion data from " << path << L"\n";
    }
};

// Generate all three pairs on the destination volume before touching any
// earlier files. A failed conversion cannot mix old areas with new ones.
void publish(Staging &stage, const fs::path &destination)
{
    const auto backup = stage.path/L"previous";
    const auto status = fs::symlink_status(destination);
    Require(!fs::exists(status) || fs::is_directory(status),"The data path must be a real directory.");
    struct File {
        fs::path next, live, previous;
        bool present, saved = false, installed = false;
    };
    std::vector<File> files;
    for (const auto *name : {L"forest.dav",L"forest.bin",L"ruins.dav",L"ruins.bin",
                            L"denerim.dav",L"denerim.bin"}) {
        const auto current = fs::symlink_status(destination/name);
        Require(!fs::exists(current) || fs::is_regular_file(current),"Unexpected path in data.");
        Require(fs::is_regular_file(stage.path/name) && fs::file_size(stage.path/name)>0,
                "Incomplete area conversion");
        files.push_back({stage.path/name,destination/name,backup/name,fs::exists(current)});
    }
    fs::create_directory(backup);
    fs::create_directories(destination);
    try {
        for (auto &f : files) if (f.present) {
            fs::rename(f.live,f.previous);
            f.saved = true;
        }
        for (auto &f : files) {
            fs::rename(f.next,f.live);
            f.installed = true;
        }
    } catch (...) {
        for (const auto &f : files) {
            std::error_code ec;
            if (f.installed) fs::rename(f.live,f.next,ec);
            if (f.saved && !ec) fs::rename(f.previous,f.live,ec);
            if (ec) stage.preserve = true;
        }
        if (stage.preserve) std::wcerr << L"Could not restore all previous files. Recover them from "
                                      << backup << L" before retrying.\n";
        throw;
    }
}

void prepare(const fs::path &game, const fs::path &destination,
             const fs::path &forest = {}, const fs::path &ruins = {}, const fs::path &market = {})
{
    const auto tools = folder();
    const auto source = game/"bin_ship"/library;
    Require(fs::is_directory(game/"packages"/"core") && fs::is_directory(game/"modules"/"single player"),
            "Select the installed game root containing packages, modules and bin_ship.");
    for (const auto &save : {forest,ruins,market})
        Require(save.empty() || fs::is_regular_file(save),"Expected a copy of the area's savegame.das.");
    verifyLibrary(source);
    Staging stage;
    for (const auto *file : {cacheTool,worker}) fs::copy_file(tools/file,stage.path/file);
    fs::copy_file(source,stage.path/library);
    const auto cache = destination.empty() ? stage.path/"trees" : fs::absolute(destination);
    run(stage.path/cacheTool,{L"--local",game.wstring(),cache.wstring()});
    if (!destination.empty()) return;
    Require(SetEnvironmentVariableW(L"DAO_TREE_CACHE",cache.c_str())!=FALSE,"Cannot select tree cache");
    Staging output(tools,"dao-data-");
    const std::vector<std::wstring> defaults{L"--game",game.wstring(),L"--out",output.path.wstring(),
        L"--bc",L"--simplify",L"--max-texture",L"512",L"--player-lod",L"2"};
    if (forest.empty() && ruins.empty() && market.empty()) run(tools/converter,defaults);
    else {
        const auto build = [&](const wchar_t *name, const fs::path &save, bool residents) {
            auto arguments = defaults;
            arguments.insert(arguments.end(),{L"--area",name});
            if (!save.empty()) {
                arguments.insert(arguments.end(),{L"--save",fs::absolute(save).wstring()});
                if (residents) arguments.insert(arguments.end(),{L"--residents",L"4"});
                else arguments.push_back(L"--with-companion");
            }
            run(tools/converter,arguments);
        };
        build(L"forest",forest,false);
        build(L"ruins",ruins,false);
        build(L"denerim",market,true);
    }
    publish(output,tools/L"data");
    std::puts("Complete. The six private area files are in data next to the tools.");
}

std::wstring prompt(const wchar_t *question)
{
    std::wcout << question << L"\n";
    std::wstring value;
    Require(bool(std::getline(std::wcin,value)),"Input cancelled");
    if (value.size()>=2 && value.front()==L'"' && value.back()==L'"')
        value = value.substr(1,value.size()-2);
    return value;
}
} // namespace

int wmain(int argc, wchar_t **argv)
{
    try {
        const std::wstring option = argc>1 ? argv[1] : L"";
        if (option==L"--local" && argc==4) generate(argv[2],argv[3]);
        else if (option==L"--game" && argc==5 && std::wstring(argv[3])==L"--out")
            prepare(fs::absolute(argv[2]),argv[4]);
        else if (option==L"--build" && argc<=6) {
            std::wstring root = argc>=3 ? argv[2] : L"";
            std::wstring forest = argc>=4 ? argv[3] : L"";
            std::wstring ruins = argc>=5 ? argv[4] : L"";
            std::wstring market = argc>=6 ? argv[5] : L"";
            if (root.empty()) {
                root = prompt(L"Enter the installed game folder containing bin_ship and packages.");
                Require(!root.empty(),"Missing game directory");
                std::wcout << L"Optional party saves require viewer 1.01 or newer. Market residents require "
                              L"1.02. For the original solo areas, press Enter at all three prompts.\n";
                forest = prompt(L"Forest Clearing savegame.das path, or Enter to skip");
                ruins = prompt(L"Elven Ruins savegame.das path, or Enter to skip");
                market = prompt(L"Denerim Market savegame.das for four residents, or Enter to skip");
            }
            prepare(fs::absolute(root),{},forest,ruins,market);
        } else {
            std::puts("dao_tree_cache --build [INSTALL [FOREST_SAVE [RUINS_SAVE [MARKET_SAVE]]]]\n"
                      "dao_tree_cache --game INSTALL --out NEW_CACHE");
            return option==L"--help" ? 0 : 1;
        }
        return 0;
    } catch (const std::exception &e) {
        std::fprintf(stderr,"Area preparation failed. %s\n",e.what());
        return 1;
    }
}
