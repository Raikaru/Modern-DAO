#include "identity.h"
#include "adventure/session.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <vector>

namespace {
namespace fs=std::filesystem;
namespace ck=dao::vita::adventure::checkpoint;
using dao::vita::adventure::Files;
using Clock=std::chrono::steady_clock;

void check(bool condition,const char *what)
{
    if (!condition) throw std::runtime_error(what);
}
void rejects(const Files &files)
{
    try { ck::identify(files,1); }
    catch (const std::runtime_error &) { return; }
    throw std::runtime_error("Invalid campaign fingerprint accepted");
}

struct Scratch {
    fs::path root=fs::temp_directory_path()/("dao-identity-"+std::to_string(Clock::now().time_since_epoch().count()));
    Scratch() { check(fs::create_directory(root),"Unable to create test directory"); }
    ~Scratch()
    {
        std::error_code ignored;
        fs::remove_all(root,ignored);
    }
};
void write(const fs::path &name,const std::string &bytes)
{
    std::ofstream out(name,std::ios::binary);
    out.write(bytes.data(),std::streamsize(bytes.size()));
    out.close();
    check(bool(out),"Cannot write test fixture");
}

std::string sample(const std::string &name,bool changed=false)
{
    if (name=="scenes/forest.dav") {
        std::string payload((1u<<16)+11,'M');
        if (changed) payload.at(45321)='m';
        return payload;
    }
    auto payload=name+(changed ? " A" : " a");
    // A checksum over the bytes plus their own CRC would have a constant
    // residue for both versions of this file.
    const auto value=ck::Digest{}.bytes(payload.data(),payload.size()).value();
    for (unsigned i=0;i<32;i+=8) payload.push_back(char((value>>i)&255));
    return payload;
}

void tests()
{
    Scratch temp;
    const auto a=temp.root/"original", b=temp.root/"relocated";
    std::vector<std::string> names={
        "start.txt","core.tlk","campaign.tlk","rules.dvi","rules.dva","rules.dvm","rules.dvp",
        "rules.dvs","rules.dvc","rules.dvg","rules.dvo","rules.dve","areas/forest.daw",
        "areas/forest.dvt","areas/ruins.daw","scenes/forest.bin","scenes/forest.dav",
        "scenes/forest.dpl","scenes/avatar.bin","scenes/avatar.dav"
    };
    for (const auto &dir : {a,b}) {
        fs::create_directories(dir/"areas");
        fs::create_directory(dir/"scenes");
        for (const auto &name : names) write(dir/name,sample(name));
        std::reverse(names.begin(),names.end());
    }
    Files files;
    files.directory=a.string();
    files.start.resource="forest";
    files.start.stream.state={1,2,3,4};
    const auto original=ck::identify(files,7);
    check(original.content.size()==32 && original.seed==files.start.stream.state &&
          original.revision==7,"Invalid campaign fingerprint fields");
    files.directory=b.string();
    write(b/"slot0-a.dvj","private checkpoint");
    write(b/"scenes"/"report.csv","telemetry");
    check(ck::identify(files,7)==original,"Path or directory enumeration leaked into identity");
    check(!(ck::identify(files,8)==original),"Replay revision ignored");
    files.start.stream.state[1]++;
    check(!(ck::identify(files,7)==original),"Replay seed ignored");
    files.start.stream.state[1]--;
    for (const auto &name : names) {
        write(b/name,sample(name,true));
        check(ck::identify(files,7).content!=original.content,"Same-length content change missed");
        write(b/name,sample(name));
    }
    check(ck::identify(files,7)==original,"Content restoration mismatch");
    fs::remove(b/"rules.dve");
    check(ck::identify(files,7).content!=original.content,"Optional file removal missed");
    fs::remove(b/"scenes/avatar.bin");
    rejects(files);
    fs::remove(b/"scenes/avatar.dav");
    write(b/"core.tlk","");
    rejects(files);
    fs::remove(b/"core.tlk");
    rejects(files);

    files.directory=(temp.root/"does-not-exist").string();
    files.catalog.emplace("areas","never opened");
    rejects(files);
    files.release="bad";
    rejects(files);
    files.release=std::string(32,'X');
    rejects(files);
    files.release="0123456789abcdef0123456789abcdef";
    const auto qa=ck::identify(files,5);
    check(qa.content==files.release && qa.seed==files.start.stream.state && qa.revision==5,
          "QA release identity mismatch");
    std::puts("Campaign fingerprint, relocation, content changes and QA identity passed");
}

void profile(const char *root)
{
    // Profile just the standalone directory scan. The ordinary campaign
    // loader has its own tests for validating the manifest and the data.
    Files files;
    files.directory=root;
    std::ifstream manifest(fs::path(root)/"start.txt");
    std::string type;
    check(bool(manifest>>type>>files.start.resource) && type=="DAO-START-1","Invalid campaign start");
    const auto start=Clock::now();
    const auto result=ck::identify(files,1);
    check(result.content.size()==32,"Expected a campaign identity");
    const auto ms=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
    std::printf("Standalone campaign fingerprint %.2f ms\n",ms);
}
} // namespace

int main(int argc,char **argv) try
{
    if (argc==1) tests();
    else if (argc==2) profile(argv[1]);
    else throw std::runtime_error("Expected an optional private campaign directory");
    return 0;
} catch (const std::exception &error) {
    std::fprintf(stderr,"%s\n",error.what());
    return 1;
}
