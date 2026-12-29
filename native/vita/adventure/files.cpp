#include "session.h"

#include <algorithm>
#include <cstdio>
#include <limits>
#include <sstream>
#include <stdexcept>

namespace dao::vita::adventure {
namespace {
world::Bytes readFile(const std::string &name, long limit)
{
    std::unique_ptr<std::FILE,decltype(&std::fclose)> input(std::fopen(name.c_str(),"rb"),&std::fclose);
    if (!input || std::fseek(input.get(),0,SEEK_END)) throw std::runtime_error("CAMPAIGN FILE MISSING");
    const long n=std::ftell(input.get());
    if (n<=0 || n>limit || std::fseek(input.get(),0,SEEK_SET))
        throw std::runtime_error("BAD CAMPAIGN FILE LENGTH");
    world::Bytes data(static_cast<std::size_t>(n));
    if (std::fread(data.data(),1,data.size(),input.get())!=data.size() ||
        std::fgetc(input.get())!=EOF || std::ferror(input.get()))
        throw std::runtime_error("SHORT CAMPAIGN FILE");
    return data;
}

Start parseStart(const world::Bytes &data)
{
    if (!std::all_of(data.begin(),data.end(),[](unsigned char c) {
            return (32<=c && c<127) || c=='\n' || c=='\r' || c=='\t';
        })) throw std::runtime_error("INVALID CAMPAIGN START TEXT");
    std::istringstream in(std::string(data.begin(),data.end()));
    in.imbue(std::locale::classic());
    Start start;
    std::string field;
    if (!(in>>field) || field!="DAO-START-1" ||
        !(in>>start.resource>>start.waypoint>>start.snapshot) ||
        !world::resourceName(start.resource) || start.waypoint.size()>128)
        throw std::runtime_error("BAD CAMPAIGN START");
    if (start.waypoint=="-") start.waypoint.clear();
    // Four explicit decimal words. A checkpoint can restore this state
    // exactly without depending on the host or Vita system clock.
    for (auto &word : start.stream.state) {
        std::uint64_t value;
        if (!(in>>value) || value>std::numeric_limits<std::uint32_t>::max())
            throw std::runtime_error("BAD GAME RANDOM STATE");
        word=std::uint32_t(value);
    }
    if (in>>field || start.stream.state==GameRandom::State{})
        throw std::runtime_error("INVALID CAMPAIGN OPTIONS");
    return start;
}
} // namespace

Files Files::read(const std::string &dir, std::uint32_t textureBudget)
{
    Files files;
    files.directory=dir;
    files.budget=textureBudget;
    files.start=parseStart(readFile(dir+"/start.txt",512));
    {
        auto actors=campaign::Replay::decode(readFile(dir+"/rules.dvi",8<<20));
        if (files.start.snapshot>=actors.saves.size()) throw std::runtime_error("MISSING PARTY SNAPSHOT");
        files.party=std::move(actors.saves[files.start.snapshot]);
    }
    files.rules=campaign::Interactions::decode(readFile(dir+"/rules.dva",8<<20));
    return files;
}
} // namespace dao::vita::adventure
