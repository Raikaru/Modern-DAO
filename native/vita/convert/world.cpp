#include "world.h"
#include "gff3.h"
#include "data/save.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <stdexcept>

namespace dao::vita::convert {
namespace {
using namespace world;
using Record = Gff3::Record;
using View = data::View;

void check(bool condition, const char *message)
{
    if (!condition) throw std::runtime_error(message);
}

std::string value(const Gff3 &src, View f)
{
    switch (f.word(0)) {
    case 10: return src.text(f);
    case 11: {
        const auto pos = std::size_t(f.word(8));
        return src.values.ascii(pos+1,src.values.get<std::uint8_t>(pos));
    }
    default: throw std::runtime_error("Expected text or resource reference");
    }
}

std::string text(const Gff3 &src, const Record &r, const char *name)
{
    const auto it = r.find(name);
    return it==r.end() ? std::string{} : value(src,it->second);
}

float number(const Record &r, const char *name, float fallback=0)
{
    const auto it = r.find(name);
    if (it==r.end()) return fallback;
    const auto f = it->second;
    if (f.word(0) <= 5) return float(static_cast<std::int32_t>(f.word(8)));
    check(f.word(0)==8 && std::isfinite(f.get<float>(8)),"Invalid placement number");
    return f.get<float>(8);
}

void attributes(Object &o, const Record &r)
{
    auto field = [&](const char *key, Word &out) {
        const auto it = r.find(key);
        if (it!=r.end() && it->second.word(0)<=5) out=it->second.word(8);
    };
    field("Appearance",o.appearance);
    if (o.type==Type::placeable) {
        field("InitialState",o.state);
        field("Useable",o.interactive);
    } else {
        field("State",o.state);
        field("Interactive",o.interactive);
    }
    field("Plot",o.plot);
}

template<class Visit>
void entries(const Gff3 &src, const Record &r, const char *key, Visit visit)
{
    const auto list = r.find(key);
    if (list==r.end()) return;
    const auto field = list->second;
    check(field.word(0)==15,"Expected placement list");
    const std::size_t first = field.word(8);
    const auto n = src.lists.word(first);
    check(n <= src.records.size/12, "Invalid placement list count");
    const auto refs = src.lists.sub(first+4,std::size_t(n)*4);
    for (Word i=0; i<n; ++i) {
        const Word id = refs.word(i*4);
        visit(id,src.record(id));
    }
}

class Builder {
    const data::Installation &game;
    ImportCounts &counts;
    std::map<std::string,Text> strings;
    Area area;

    Text intern(const std::string &s)
    {
        if (s.empty()) return 0;
        check(s.size()<=65535 && s.find('\0')==s.npos, "Invalid placement text");
        auto [at, fresh] = strings.try_emplace(s,Word(area.strings.size()));
        if (fresh) {
            check(area.strings.size()+s.size()+1 <= 8u<<20, "World string budget exhausted");
            area.strings.insert(area.strings.end(),s.begin(),s.end());
            area.strings.push_back(0);
        }
        return at->second;
    }

    void defaults(const Gff3 &src, const Record &r, Object &o)
    {
        attributes(o,r);
        auto intField=[&](const char *key,auto &value) {
            const auto it=r.find(key);
            if (it==r.end()) return;
            check(it->second.word(0)<=5,"Expected object integer");
            value=it->second.word(8);
        };
        if (o.type==Type::placeable || o.type==Type::creature || o.type==Type::trigger) {
            auto &b=area.behaviors.back();
            // CCObject::ReadFields runs before CCCreature::ReadFields
            // for each layer. A present empty resource clears a default.
            intField("GroupId",b.group);
            intField("TeamId",b.team);
            intField("GroupOverridden",b.overrideSet);
            intField("GroupForceHsti",b.overrideValue);
            intField("PlotGiver",b.plotGiver);
            intField("IsPlotGiver",b.plotGiver);
            if (r.count("Conversation")) b.conversation=intern(text(src,r,"Conversation"));
            if (o.type==Type::creature) {
                // CAppearance reads a nested UTC structure. "Appearance"
                // alone only covers the placeable and older simple fields.
                if (const auto it=r.find("Appearance Data"); it!=r.end()) {
                    check(it->second.word(0)==14,"Expected appearance structure");
                    const auto model=src.record(it->second.word(8));
                    if (const auto item=model.find("Appearance_Type"); item!=model.end()) {
                        check(item->second.word(0)<=5,"Expected actor appearance index");
                        o.appearance=item->second.get<std::uint16_t>(8);
                    }
                }
                if (r.count("DialogResRef")) b.conversation=intern(text(src,r,"DialogResRef"));
                intField("Race",b.race);
                intField("Rank",b.rank);
                intField("Package",b.package);
                intField("PackageAI",b.packageAI);
                intField("Combatant",b.combatant);
                intField("CharType",b.charType);
                intField("StealthMode",b.stealth);
                intField("IsSelectable",o.interactive);
            }
        }
        if (o.type!=Type::placeable) return;
        auto &lock=area.locks.at(o.lock);
        intField("Static",lock.isStatic);
        intField("PickLock",lock.pickLock);
        intField("KeyRequired",lock.keyRequired);
        intField("AutoRemoveKey",lock.autoRemoveKey);
        intField("Locked",lock.locked);
        if (r.count("KeyName")) lock.keyName=intern(text(src,r,"KeyName"));
        if (lock.isStatic==1) o.plot=1;
    }

    void locals(const Gff3 &src, const Record &r)
    {
        entries(src,r,"VarTable",[&](Word, const Record &row) {
            Variable v;
            v.name = intern(text(src,row,"Name"));
            const auto entry = row.find("Value");
            const auto type = row.find("Type");
            const Word kind = type == row.end() ? 0 : type->second.word(8);
            if (!v.name) {
                ++counts.unhandledVariables;
                return;
            }
            if (entry==row.end()) {
                // An object local is declared by name and type alone in
                // templates. It can override a default just like a value.
                if (kind!=4) { ++counts.unhandledVariables; return; }
                v.type=Value::object;
                v.data=unknown;
            } else {
                const auto f = entry->second;
                v.data = f.word(8);
                switch (f.word(0)) {
                case 0: v.data &= 0xff; break;
                case 1: v.data = Word(std::int32_t(std::int8_t(v.data))); break;
                case 2: v.data &= 0xffff; break;
                case 3: v.data = Word(std::int32_t(std::int16_t(v.data))); break;
                case 4: case 5: break;
                case 8: v.type=Value::real; break;
                case 10: case 11:
                    v.type=kind==12 ? Value::resource : Value::text;
                    v.data=intern(value(src,f));
                    break;
                default: ++counts.unhandledVariables; return;
                }
            }
            check(area.variables.size()<524288,"Too many placement variables");
            area.variables.push_back(v);
        });
    }

    void object(const Gff3 &src, const Record &row, Word id, Type type,
                const std::string &resource, const char *extension, const char *signature)
    {
        Object o;
        o.record=id;
        o.type=type;
        if (type==Type::placeable || type==Type::creature || type==Type::trigger)
            area.behaviors.push_back({Word(area.objects.size())});
        if (type==Type::placeable) {
            o.lock=Word(area.locks.size());
            area.locks.emplace_back();
            o.interactive=1;
            o.state=0;
            o.plot=0;
        }
        o.resource=intern(resource);
        o.firstVar=Word(area.variables.size());
        o.firstPoint=Word(area.points.size());
        o.feet={number(row,"XPosition"),number(row,"YPosition"),number(row,"ZPosition")};
        o.yaw=-2*std::atan2(number(row,"ZOrientation"),number(row,"WOrientation",1));
        o.active=number(row,"Active",1)!=0;
        o.interactRadius=number(row,"InteractRadius");
        std::string tag = text(src,row,"Tag");
        std::string handler = text(src,row,type==Type::area ? "ScriptResRefID" : "EventScript");
        if (extension && !resource.empty()) {
            const auto name=resource+extension;
            if (game.contains(name)) {
                const auto bytes=game.read(name);
                const Gff3 def(bytes,signature);
                const auto root=def.record();
                defaults(def,root,o);
                if (tag.empty()) tag=text(def,root,"Tag");
                if (handler.empty()) handler=text(def,root,"EventScript");
                if (!row.count("InteractRadius")) o.interactRadius=number(root,"InteractRadius");
                locals(def,root);
            } else ++counts.missingTemplates;
        }
        defaults(src,row,o);
        o.tag=intern(tag);
        o.script=intern(data::lower(handler));
        if (o.script && !world::equal(handler,"none") && !game.contains(handler+".ncs")) ++counts.missingScripts;
        locals(src,row);
        entries(src,row,"Geometry",[&](Word, const Record &point) {
            check(area.points.size()<262144,"Too many trigger vertices");
            area.points.push_back({number(point,"XPoint"),number(point,"YPoint"),number(point,"ZPoint")});
        });
        o.variables=Word(area.variables.size())-o.firstVar;
        o.points=Word(area.points.size())-o.firstPoint;
        check(area.objects.size()<65536, "Too many area objects");
        area.objects.push_back(o);
    }

public:
    Builder(const data::Installation &g, ImportCounts &c) : game(g), counts(c) {}

    Area read(const std::string &name)
    {
        check(resourceName(name),"Expected a campaign area resource");
        const auto bytes=game.read(name+".are");
        const Gff3 src(bytes,"ARE V3.2");
        const auto root=src.record();
        area.layout=intern(data::areaLayout(bytes));
        object(src,root,0,Type::area,name,nullptr,nullptr);
        auto group = [&](const char *list, Type type, const char *ext=nullptr, const char *signature=nullptr) {
            entries(src,root,list,[&](Word id,const Record &row) {
                const auto resource=data::lower(text(src,row,"TemplateResRef"));
                const auto kind=type==Type::trigger && resource.empty() && row.count("ReverbPreset")
                                ? Type::reverb : type;
                object(src,row,id,kind,resource,ext,signature);
            });
        };
        group("WaypointList",Type::waypoint);
        group("TriggerList",Type::trigger,".utt","UTT V3.2");
        group("PlaceableList",Type::placeable,".utp","UTP V3.2");
        group("CreatureList",Type::creature,".utc","UTC V3.2");
        group("StoreList",Type::store,".utm","UTM V3.2");
        group("StageList",Type::stage);
        group("SoundList",Type::sound);
        area.validate();
        return std::move(area);
    }
};
} // namespace

world::Area importArea(const data::Installation &game,const std::string &resource,ImportCounts &counts)
{
    return Builder(game,counts).read(resource);
}
} // namespace dao::vita::convert
