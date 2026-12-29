#include "area.h"

#include <cstdio>
#include <stdexcept>

namespace {
using namespace dao::vita::world;
void expect(bool ok)
{
    if (!ok) throw std::runtime_error("world invariant failed");
}
template<class F> void reject(F f)
{
    try { f(); } catch (const std::runtime_error &) { return; }
    throw std::runtime_error("invalid world accepted");
}

Area fixture()
{
    Area result;
    auto string = [&](std::string_view name) {
        const auto id=Text(result.strings.size());
        result.strings.insert(result.strings.end(),name.begin(),name.end());
        result.strings.push_back(0);
        return id;
    };
    result.layout=string("sample_01");
    Object root;
    root.tag=string("Courtyard");
    root.resource=string("sample_area");
    result.objects.push_back(root);

    Object wp;
    wp.record=2; wp.type=Type::waypoint; wp.tag=string("GateArrival");
    wp.feet={10,20,0};
    result.objects.push_back(wp);
    Object gate;
    gate.record=4; gate.type=Type::trigger; gate.tag=string("To_Courtyard");
    gate.feet={-55,4,1};
    gate.points=4;
    result.points={{-1,-1,0},{1,-1,0},{1,1,0},{-1,1,0}};
    auto dest=string("TRIGGER_AT_DEST_AREA_TAG");
    result.variables.push_back({dest,Value::text,string("none")});
    result.variables.push_back({dest,Value::text,string("COURTYARD")});
    result.variables.push_back({string("TRIGGER_AT_DEST_TAG"),Value::text,string("gatearrival")});
    result.variables.push_back({string("bDisabled"),Value::integer,1});
    result.variables.push_back({string("Dialogue"),Value::resource,string("gate_dialog")});
    result.variables.push_back({string("LastUser"),Value::object,unknown});
    gate.variables=Word(result.variables.size());
    result.objects.push_back(gate);
    return result;
}

void check()
{
    for (auto wrong : {"", "../x", "Foo", "/a", "a.dav", "a\\b", "ux0:test",
                       "abcdefghijklmnopqrstuvwxyz0123456789"})
        expect(!resourceName(wrong));
    expect(resourceName("alpha_01") && resourceName("a-b"));
    const auto file=fixture().encode();
    auto doc=Area::decode(file.data(),file.size());
    expect(doc.encode()==file);
    expect(doc.behaviors.empty() && !doc.behavior(2) && file[8]==1);
    auto actors=fixture();
    actors.objects[1].type=Type::creature;
    actors.behaviors.push_back({1,actors.objects[1].tag,27,1,0});
    actors.behaviors.push_back({2});
    const auto extended=actors.encode();
    expect(extended[8]==2 && extended.size()==file.size()+2*44);
    const auto restored=Area::decode(extended.data(),extended.size());
    const auto *npc=restored.behavior(1);
    expect(npc && npc->group==27 && npc->overrideSet && !npc->overrideValue &&
           restored.text(npc->conversation)=="GateArrival" && restored.behavior(2)->group==unknown &&
           !restored.behavior(3) && restored.encode()==extended);
    expect(npc->team==unknown && npc->charType==unknown && npc->stealth==unknown);
    auto assigned=actors;
    assigned.behaviors[0].charType=0;
    assigned.behaviors[0].stealth=1;
    assigned.behaviors[1].team=39;
    const auto full=assigned.encode();
    expect(full[8]==3 && full.size()==file.size()+2*sizeof(Behavior));
    auto withTeam=Area::decode(full.data(),full.size());
    expect(withTeam.behavior(1)->charType==0 && withTeam.behavior(1)->stealth==1 &&
           withTeam.behavior(2)->team==39 && withTeam.encode()==full);
    withTeam.behaviors[1].charType=1;
    reject([&] { withTeam.validate(); });
    assigned.behaviors[0].stealth=256;
    reject([&] { assigned.validate(); });
    for (std::size_t n=0; n<full.size(); ++n)
        reject([&] { Area::decode(full.data(),n); });
    for (auto &row : actors.behaviors) {
        const auto good=row;
        row.index=0; reject([&] { actors.validate(); }); row=good;
        row.overrideSet=2; reject([&] { actors.validate(); }); row=good;
        row.conversation=unknown; reject([&] { actors.validate(); }); row=good;
    }
    actors.behaviors.back().index=1;
    reject([&] { actors.validate(); });
    actors.behaviors.back().index=2;
    actors.objects[1].type=Type::waypoint;
    reject([&] { actors.validate(); });
    for (std::size_t n=0; n<extended.size(); ++n)
        reject([&] { Area::decode(extended.data(),n); });
    const auto &gate=doc.objects.back();
    expect(doc.unique(Type::trigger,"to_courtyard")==&gate);
    expect(doc.containsXY(gate,{-55,4,10}) && !doc.containsXY(gate,{-53,4,1}));
    expect(!doc.containsXY(doc.objects[1],{-55,4,1}));
    expect(doc.variable(gate,"Bdisabled")->data==1);
    expect(doc.stringValue(gate,"Dialogue")=="gate_dialog");
    expect(doc.variable(gate,"LastUser")->data==unknown);
    expect(!doc.variable(gate,"unknown") && doc.stringValue(gate,"bDisabled").empty());
    auto link=doc.configuredLink(gate);
    expect(bool(link) && equal(link.area,"Courtyard"));
    expect(doc.arrival(link)==&doc.objects[1]);
    expect(!doc.arrival({"other",link.waypoint}) && !doc.arrival({link.area,"unknown"}));
    // Ambiguity must not turn into a teleport to the first matching record.
    auto dup=doc.objects[1];
    dup.record=7;
    doc.objects.push_back(dup);
    expect(!doc.arrival(link));
    auto door=fixture();
    auto &placeable=door.objects.back();
    placeable.type=Type::placeable;
    placeable.lock=0;
    door.locks.push_back({-1,1,0,placeable.tag,unknown,0});
    auto bytes=door.encode();
    auto back=Area::decode(bytes.data(),bytes.size());
    expect(back.locks[0].pickLock==-1 && back.locks[0].keyRequired==1 &&
           back.locks[0].autoRemoveKey==0 && back.locks[0].locked==unknown);
    door.locks[0].isStatic=2;
    reject([&] { door.validate(); });
    door.locks[0].isStatic=0;
    placeable.lock=1;
    reject([&] { door.validate(); });
    for (std::size_t length=0; length<file.size(); ++length)
        reject([&] { Area::decode(file.data(),length); });
    for (std::size_t offset=0; offset<file.size(); ++offset) {
        auto bad=file;
        bad[offset] ^= 0x20;
        reject([&] { Area::decode(bad.data(),bad.size()); });
    }
    auto bad=fixture();
    bad.variables.back().data=5;
    reject([&] { bad.validate(); });
    bad=fixture();
    bad.variables[1].data++;
    reject([&] { bad.validate(); });
    bad=fixture();
    bad.objects.back().points=~0u;
    reject([&] { bad.encode(); });
    bad=fixture();
    bad.objects.back().firstVar=1;
    reject([&] { bad.encode(); });
    bad=fixture();
    bad.objects.front().type=Type::creature;
    reject([&] { bad.validate(); });
}
} // namespace

int main() try {
    check();
    return 0;
} catch (const std::exception &e) {
    std::fprintf(stderr,"%s\n",e.what());
    return 1;
}
