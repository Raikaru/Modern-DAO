#include "session.h"

#include <algorithm>
#include <cerrno>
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
    if (in>>field) {
        if (field!="placed-actors") throw std::runtime_error("UNKNOWN ACTOR SOURCE");
        start.placedActors=true;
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
    files.load();
    return files;
}

namespace {
bool digest(std::string_view value, unsigned n)
{
    return value.size()==n && std::all_of(value.begin(),value.end(),[](char c) {
        return ('0'<=c && c<='9') || ('a'<=c && c<='f');
    });
}

constexpr const char *requiredGroups[]={
    "areas","start.txt","core.tlk","campaign.tlk","rules.dvi","rules.dva",
    "rules.dvm","rules.dvp","rules.dvs","rules.dvc","rules.dvg"
};

bool group(std::string_view label)
{
    if (label.substr(0,6)=="scene-") return world::resourceName(label.substr(6));
    for (const auto *name : requiredGroups)
        if (label==name) return true;
    return label=="rules.dvo" || label=="rules.dve";
}
} // namespace

Files Files::readCache(const std::string &dir, const std::string &release, std::uint32_t textureBudget)
{
    if (!digest(release,32)) throw std::runtime_error("INVALID CAMPAIGN RELEASE");
    const auto raw=readFile(dir+"/"+release+".idx",64<<10);
    const std::string body(raw.begin(),raw.end());
    constexpr std::string_view magic="DAO-CACHE-1\n";
    if (body.compare(0,magic.size(),magic)!=0 || body.back()!='\n')
        throw std::runtime_error("BAD CAMPAIGN INDEX");
    Files files;
    files.directory=dir;
    files.budget=textureBudget;
    files.release=release;
    for (auto pos=magic.size();pos<body.size();) {
        const auto end=body.find('\n',pos);
        const std::string_view row(body.data()+pos,end-pos);
        const auto key=row.substr(0,row.find(' '));
        if (!group(key) || row.size()!=key.size()+65 || !digest(row.substr(key.size()+1),64) ||
            files.catalog.size()>=269 || (!files.catalog.empty() && key<=files.catalog.rbegin()->first))
            throw std::runtime_error("INVALID CAMPAIGN GROUP");
        files.catalog.emplace(std::string(key),dir+"/"+std::string(row.substr(key.size()+1)));
        pos=end+1;
    }
    for (const auto *name : requiredGroups)
        if (!files.catalog.count(name)) throw std::runtime_error("INCOMPLETE CAMPAIGN INDEX");
    if (files.catalog.count("rules.dve") && !files.catalog.count("rules.dvo"))
        throw std::runtime_error("EFFECTS REQUIRE SAVED OBJECTS");
    files.load();
    files.scenes(files.start.resource);
    return files;
}

std::string Files::areas() const
{
    return catalog.empty() ? directory+"/areas" : catalog.at("areas");
}

std::string Files::scenes(const std::string &resource) const
{
    if (catalog.empty()) return directory+"/scenes";
    const auto row=catalog.find("scene-"+resource);
    if (row==catalog.end()) throw std::runtime_error("SCENE NOT IN CAMPAIGN");
    return row->second;
}

std::string Files::path(const std::string &name) const
{
    return (catalog.empty() ? directory : catalog.at(name))+"/"+name;
}

bool Files::hasScene(const std::string &key) const
{
    if (!world::resourceName(key)) return false;
    if (!catalog.empty()) return catalog.count("scene-"+key)!=0;
    if (auto *f=std::fopen((scenes(key)+"/"+key+".dav").c_str(),"rb")) {
        std::fclose(f);
        return true;
    }
    return false;
}

world::Bytes Files::areaActors(const std::string &resource) const
{
    if (!world::resourceName(resource)) throw std::runtime_error("INVALID ACTOR AREA");
    if (templates) return templates->actors(resource);
    if (!catalog.empty()) return {}; // Legacy saved campaign releases.
    const auto file=areas()+"/"+resource+".dvt";
    if (auto *f=std::fopen(file.c_str(),"rb")) std::fclose(f);
    else if (errno==ENOENT) return {};
    else throw std::runtime_error("CANNOT OPEN AREA ACTORS");
    return readFile(file,8<<20);
}

void Files::load()
{
    start=parseStart(readFile(path("start.txt"),512));
    bool fresh=false;
    {
        auto actors=campaign::Replay::decode(readFile(path("rules.dvi"),8<<20));
        fresh=actors.saves.empty();
        if (fresh) {
            if (start.snapshot || !start.placedActors) throw std::runtime_error("BAD NEW GAME START");
        } else {
            if (start.snapshot>=actors.saves.size()) throw std::runtime_error("MISSING PARTY SNAPSHOT");
            party=std::move(actors.saves[start.snapshot]);
        }
    }
    rules=campaign::Interactions::decode(readFile(path("rules.dva"),8<<20));
    definition=campaign::Module::decode(readFile(path("rules.dvm"),8<<20));
    plots=campaign::Plots::decode(readFile(path("rules.dvp"),8<<20));
    if (fresh ? !plots.saves.empty() : start.snapshot>=plots.saves.size())
        throw std::runtime_error("INCOMPATIBLE PLOT SNAPSHOT");
    auto present=[&](const std::string &name) {
        if (!catalog.empty()) return catalog.count(name)!=0;
        if (auto *file=std::fopen(path(name).c_str(),"rb")) { std::fclose(file); return true; }
        return false;
    };
    if (fresh) {
        if (!present("rules.dvo") || present("rules.dve"))
            throw std::runtime_error("INCOMPATIBLE NEW GAME OBJECTS");
        templates.emplace(path("rules.dvo"));
        if (!templates->hasArea(start.resource)) throw std::runtime_error("MISSING ORIGIN ACTORS");
    } else if (present("rules.dvo")) {
        saved=campaign::SavedObjects::read(path("rules.dvo"),start.snapshot);
        if (saved->module!=party.moduleId || saved->area!=party.areaId ||
            !world::equal(saved->areaTag,party.area)) throw std::runtime_error("MISMATCHED AREA AND PARTY");
    }
    if (present("rules.dve")) {
        effects=campaign::ActiveEffects::read(path("rules.dve"),start.snapshot);
        if (!saved || effects->module!=saved->module || effects->area!=saved->area)
            throw std::runtime_error("MISMATCHED EFFECT AND OBJECT SAVES");
    }
    programs=std::make_unique<campaign::ScriptBank>(path("rules.dvs"),campaign::ScriptBank::maxBytes);
    if (present("rules.dvc")) dialogs=std::make_unique<campaign::DialogBank>(path("rules.dvc"));
    tables=std::make_unique<campaign::Worksheets>(path("rules.dvg"));
    text.add(path("campaign.tlk"));
    text.add(path("core.tlk"));
    plots.dropEmptyJournal([&](unsigned id) {
        const auto line=text.find(id);
        return line && !line->empty();
    });
}
} // namespace dao::vita::adventure
