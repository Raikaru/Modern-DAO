#include "campaign/catalog.h"
#include "campaign/interaction.h"
#include "campaign/module.h"
#include "Game/ScriptConstants.h"
#include "data/resources.h"
#include "Scripting/VMOpcodes.h"

#include <cstring>
#include <iostream>
#include <stdexcept>

namespace {
using namespace dao::vita::campaign;
using namespace dao::data;
namespace op = Scripting::VMOpcode;
namespace tag = Scripting::ScriptType;

void check(bool ok)
{
    if (!ok) throw std::runtime_error("Unexpected script test result");
}

template<class F> void reject(F operation)
{
    try { operation(); }
    catch (const std::exception &) { return; }
    throw std::runtime_error("Unexpected acceptance");
}

void setWord(Bytes &data, size_t offset, Word value)
{
    for (unsigned i = 0; i < 4; ++i) data.at(offset + i) = std::uint8_t(value >> (8 * i));
}

void lists()
{
    // One structure, one reference to a two-element list at body offset four.
    Bytes bytes(72);
    std::memcpy(bytes.data(), "GFF V4.0PC  TEST", 16);
    setWord(bytes, 20, 1);
    setWord(bytes, 24, 56);
    setWord(bytes, 32, 1);
    setWord(bytes, 36, 44);
    setWord(bytes, 40, 4);
    setWord(bytes, 44, 123);
    setWord(bytes, 48, 0x80000004);
    setWord(bytes, 56, 4);
    setWord(bytes, 60, 2);
    setWord(bytes, 64, 42);
    setWord(bytes, 68, 0xdeadbeef);
    const Gff file(bytes, "TEST");
    auto words = file.root().words(123);
    check(words.size == 8 && words.word(0) == 42 && words.word(4) == 0xdeadbeef);
    reject([&] { file.root().blob(123); });
    reject([&] { file.root().words(124); });
    setWord(bytes, 56, nullRef);
    check(!Gff(bytes).root().words(123).size);
    auto invalid = [&] { Gff(bytes).root().words(123); };
    setWord(bytes, 56, 0xfffffffe);
    reject(invalid);
    setWord(bytes, 56, 4);
    setWord(bytes, 60, 0xfffffffe);
    reject(invalid);
    setWord(bytes, 60, 3);
    reject(invalid);
    setWord(bytes, 60, 2);
    setWord(bytes, 48, 0x80000000);
    reject(invalid);
    setWord(bytes, 48, 0x80000005);
    reject(invalid);
    check(Gff(bytes).root().integers(123).get<std::int32_t>(4) == std::int32_t(0xdeadbeef));
    setWord(bytes, 60, 3);
    reject([&] { Gff(bytes).root().integers(123); });
    setWord(bytes, 60, 2);
    setWord(bytes, 48, 0x80000004);
    reject([&] { Gff(bytes).root().integers(123); });
    setWord(bytes, 52, 3);
    reject(invalid);

    // Generic descriptor in a campaign variable. Its offset is relative
    // to the GFF body, not to the containing record.
    auto scalar = [&] { return Gff(bytes).root().scalar(123); };
    reject(scalar);
    setWord(bytes, 40, 8);
    setWord(bytes, 48, 0x2000ffff);
    setWord(bytes, 52, 0);
    setWord(bytes, 56, 5);
    setWord(bytes, 60, 8);
    check(scalar().type == 5 && scalar().bits == 42);
    setWord(bytes, 56, 8);
    check(scalar().type == 8 && scalar().bits == 42);
    setWord(bytes, 60, 13);
    reject(scalar);
    setWord(bytes, 56, 14);
    setWord(bytes, 60, 8);
    reject(scalar);
    setWord(bytes, 64, 2);
    setWord(bytes, 68, 'a' + ('b' << 16));
    check(scalar().type == 14 && scalar().text == "ab");
    setWord(bytes, 56, nullRef);
    reject(scalar);
    setWord(bytes, 60, nullRef);
    check(scalar().type == nullRef);
    setWord(bytes, 56, 14);
    check(scalar().text.empty());
    setWord(bytes, 56, 0x40000000);
    reject(scalar);
    setWord(bytes, 40, 7);
    reject(scalar);
}

Bytes script(std::initializer_list<std::uint8_t> code)
{
    Bytes bytes{'N','C','S',' ','V','1','.','0','B', 0,0,0,0};
    bytes.insert(bytes.end(), code);
    bytes.at(12) = std::uint8_t(bytes.size());
    return bytes;
}

Bytes decide(std::uint8_t value)
{
    return script({op::Const,tag::Int,0,0,0,value,
                   op::Const,tag::Object,0,0,0,0,
                   op::Action,0,3,45,2, op::Return,0});
}

void areaScripts()
{
    check(interactionSmokeTest());
    AreaContext context;
    context.owner.id = 1;
    context.module.id = 2;
    context.handler = "on_use";
    AreaEvent event{14, 7, {5}};
    auto run = [&](Bytes bytes) {
        Scripts scripts;
        scripts.add(context.handler, std::move(bytes));
        return scripts.dispatch(context, event);
    };
    // Complete syntax with a jump into an operand, truncated data, a stack
    // underflow, an invalid cell range and an unknown command all fail.
    reject([&] { run(script({op::Jump,0,0,0,0,2,op::Return,0})); });
    reject([&] { run(script({op::Const,tag::Resource,0,8,'a'})); });
    reject([&] { run(script({op::MoveSP,0,255,255,255,252,op::Return,0})); });
    reject([&] { run(script({op::CopyTopSP,1,255,255,255,252,0,4,op::Return,0})); });
    reject([&] { run(script({op::Action,0,0x7f,0xff,0,op::Return,0})); });
    reject([&] { run(script({op::Const,tag::Object,0,0,0,0,
                            op::Const,tag::String,0,1,'a',op::Equal,0x23,op::Return,0})); });
    Scripts nested;
    nested.add("on_use",script({
        op::Const,tag::Int,0,0,0,7,
        op::Const,tag::Resource,0,3,'b','a','d',
        op::Action,0,0,108,0,op::Action,0,0,121,2,op::Return,0}));
    nested.add("bad",script({op::CopyTopSP,1,255,255,255,252,0,4,op::Return,0}));
    reject([&] { nested.dispatch(context, event); });

    // SetEventInteger returns a modified copy. Queuing it must leave the
    // original event untouched even after the VM releases its own handles.
    auto changed = run(script({
        op::Const,tag::Int,0,0,0,8,
        op::Const,tag::Int,0,0,0,0,
        op::Action,0,0,108,0,op::Action,0,0,114,3,
        op::Action,0,0,224,0,op::Action,0,0,105,2,op::Return,0}));
    check(changed.queued.size() == 1 && changed.queued.front().recipient == context.module.id);
    check(changed.queued.front().event.integers.at(0) == 8 && event.integers.at(0) == 5);
    Interactions pack;
    pack.scripts.add("test", script({op::Return,0}));
    pack.appearances[1] = {5,"barrier"};
    InteractionState row{};
    row[0].id = ScriptConst::PLACEABLE_ACTION_DESTROY;
    pack.states["barrier"].push_back(row);
    dao::vita::world::Object barrier;
    barrier.type = dao::vita::world::Type::placeable;
    barrier.appearance = 1;
    barrier.plot = 1;
    check(pack.action(barrier, 0) == 0 && pack.action(barrier, 1) == 0);
    reject([&] { pack.order(barrier, 1, 7, 0); });
    barrier.plot = 0;
    const auto attack = pack.order(barrier, 1, 7, 0);
    check(attack.command == ScriptConst::COMMAND_TYPE_ATTACK && !attack.actorClick &&
          attack.queuePosition == 1 && attack.actor == 7 && attack.target == 1);
    reject([&] { pack.use({}, barrier, context, 7, 0, false); });
    auto data = pack.encode();
    check(Interactions::decode(data).encode() == data);
    for (size_t size = 0; size < data.size(); ++size)
        reject([&] { Interactions::decode(Bytes(data.begin(), data.begin()+size)); });
    data.push_back(0);
    reject([&] { Interactions::decode(data); });
}

void moduleScripts()
{
    NamedObjects slots;
    slots.add("gate", 4);
    slots.add("gate", 5);
    slots.add("Gate", 7);
    check(slots.find("gate") == 5 && slots.find("gate", 1) == 4 && slots.find("Gate") == 7);
    check(slots.find("gate", -1) == ~0u && slots.find("gate", 2) == ~0u);
    check(slots.remove("gate", 5) && !slots.remove("gate", 5) && slots.find("gate") == 4);
    const std::string longName(64, 'z');
    slots.add(longName + "1", 8);
    check(slots.find(longName + "2") == 8);
    Module module;
    module.arrival = {"first", "area", {1, 2, 3}, {1, 0, 0}};
    module.handler = "module";
    module.defaults.integers["number"] = -3;
    module.defaults.reals["real"] = 1.5f;
    module.defaults.strings["value"] = "message";
    module.defaults.objects["object"] = ~0u;
    module.defaults.resources["name"] = "child.ncs";
    module.scripts.add("module", script({
        op::Const,tag::Resource,0,9,'c','h','i','l','d','.','n','c','s',
        op::Action,0,0,108,0,op::Action,0,0,121,2,op::Return,0}));
    // Ask the module for a tag and signal it using the original event.
    module.scripts.add("child", script({
        op::Action,0,0,108,0,
        op::Const,tag::Int,0,0,0,0,
        op::Const,tag::String,0,4,'g','a','t','e',
        op::Action,0,0,211,2,op::Action,0,0,105,2,op::Return,0}));
    auto bytes = module.encode();
    auto loaded = Module::decode(bytes);
    check(loaded.encode() == bytes);
    for (size_t size = 0; size < bytes.size(); ++size)
        reject([&] { Module::decode(Bytes(bytes.begin(), bytes.begin()+size)); });
    auto refs = loaded.scripts.references(loaded.handler);
    check(refs.size() == 1 && refs.front() == "child.ncs");
    AreaContext context;
    context.module = loaded.instantiate(4);
    context.byTag = [&](std::string_view tag, int index) { return slots.find(tag, index); };
    check(context.module.locals.integers.at("number") == -3 && context.module.locals.reals.at("real") == 1.5f);
    check(module.initialEvents(4, true).size() == 1 && module.initialEvents(4, false).size() == 2);
    auto signal = module.charStage(4);
    auto effects = loaded.receive(context, signal);
    check(effects.scripts == 2 && effects.queued.size() == 1);
    check(effects.queued.front().event.type == ScriptConst::EVENT_TYPE_MODULE_GETCHARSTAGE &&
          effects.queued.front().source == 4 && effects.queued.front().recipient == 4);
    signal.event.script = "child.ncs";
    check(loaded.receive(context, signal).scripts == 1);
    signal.recipient = 41;
    reject([&] { loaded.receive(context, signal); });
    reject([&] { module.instantiate(~0u); });
}

void worldMap()
{
    Map first{"town", "Town", 1};
    first.pins.push_back({"one", "camp", "entrance", {3, 6}, 0});
    first.pins.push_back({"two", "road", "", {4, 8}, 1});
    first.trails.push_back({"one", "two", {{3, 6}, {4, 8}}});
    TravelState state;
    reject([&] { state.add(first, 1, {2}); });
    reject([&] { state.add(first, 1, {2, 2}); });
    state.add(first, 1, {2, 3});
    state.add(first, 4, {5, 6});
    using Kind = MapChange::Kind;
    state.apply({{Kind::primary, 1}, {Kind::secondary, 4}, {Kind::open}}, "road");
    check(state.primary == 1 && state.secondary == 4 && state.visible);
    check(state.maps.at(1).player == 3 && state.maps.at(4).player == 6);
    state.apply({{Kind::player, 1, 5}, {Kind::status, 3, ~0u, 2, true},
                 {Kind::status, 2, ~0u, 2}, {Kind::close}}, "camp");
    check(state.maps.at(1).player == 3 && state.locations.at(2).recent && !state.visible);
    auto &pin = state.locations.at(3);
    check(pin.activatedOnce && !pin.recent && pin.state == 2 && pin.lastState == 1);
    state.apply({{Kind::status, 3, ~0u, 0}, {Kind::status, 3, ~0u, 2}, {Kind::player, 1, 2}}, {});
    check(pin.lastState == 0 && !pin.recent && state.maps.at(1).player == 2);

    Module module;
    module.arrival = {"town", "road"};
    module.maps.push_back(first);
    module.cutscenes.insert("test.cut");
    module.handler = "enter";
    module.scripts.add("enter",script({
        op::Const,tag::Int,0,0,0,0,
        op::ReserveSpace,tag::ObjectArray,
        op::Const,tag::Object,0,0,0,0,op::Const,tag::Int,0,0,0,0,
        op::WriteArray,1,255,255,255,244,0,4,op::MoveSP,0,255,255,255,252,
        op::ReserveSpace,tag::StringArray,
        op::Const,tag::String,0,3,'a','c','t',op::Const,tag::Int,0,0,0,0,
        op::WriteArray,1,255,255,255,244,0,4,op::MoveSP,0,255,255,255,252,
        op::Const,tag::Int,0,0,0,1,op::Const,tag::Object,0,0,0,0,
        op::Const,tag::Resource,0,8,'t','e','s','t','.','c','u','t',
        op::Action,0,2,135,6,op::Return,0}));
    auto data = module.encode();
    auto loaded = Module::decode(data);
    check(loaded.encode() == data);
    AreaContext input;
    input.module = loaded.instantiate(13);
    auto effects = loaded.receive(input, loaded.charStage(13));
    check(effects.cutscene && effects.cutscene->resource == "test.cut");
    check(effects.cutscene->bindings.size() == 1 && effects.cutscene->bindings[0].tag == "act" &&
          effects.cutscene->bindings[0].id == 13);
    input.hasCutscene = [](auto) { return false; };
    check(!loaded.receive(input, loaded.charStage(13)).cutscene);
}

void scripts()
{
    Actor actor;
    actor.id = 9;
    actor.race = 2;
    const Object item{6, "item"};
    auto test = [&](const Bytes &bytes) { ItemScript("test", bytes).run({actor, actor, item}); };
    reject([&] { ItemScript("../out", decide(1)); });
    reject([&] { test({}); });
    reject([&] { test(script({op::Return,0})); });
    reject([&] { test(script({op::Action,0,0,1,2, op::Return,0})); });
    reject([&] { test(script({op::Action,0,0,108,1, op::Return,0})); });
    reject([&] { test(script({op::Jump,0,0,0,0,1, op::Return,0})); });
    reject([&] { test(script({op::CallSub,0,255,255,255,250, op::Return,0})); });
    reject([&] { test(script({op::CopyTopSP,1,255,255,255,252,0,4, op::Return,0})); });
    reject([&] { test(script({op::MoveSP,0,255,255,255,252, op::Return,0})); });
    reject([&] { test(script({op::Const,tag::String,0,12,1,2, op::Return,0})); });
    reject([&] { test(script({op::Const,tag::Int,0,0})); });
    reject([&] { test(script({op::Const,tag::Int,0,0,0,1, op::Const,tag::Int,0,0,0,1,
                              op::Action,0,3,45,2, op::Return,0})); });

    Replay data;
    data.catalog.scripts.try_emplace(10, "allow", decide(1));
    data.catalog.scripts.try_emplace(20, "deny", decide(0));
    data.catalog.templates.push_back({"sample.uti", item.tag, {10, 20, 10}});
    data.saves.push_back({{actor}});
    const auto bytes = data.encode();
    const auto parsed = Replay::decode(bytes);
    check(parsed.encode() == bytes);
    const auto &catalog = parsed.catalog;
    const auto verdict = catalog.test(catalog.templates.front(), item.id, actor, actor);
    check(!verdict.allowed && verdict.instructions == 8 && verdict.commands == 2);
    check(catalog.scripts.at(10).run({actor, actor, item}).allowed);
    reject([&] { catalog.test(catalog.templates.front(), actor.id, actor, actor); });
    reject([&] { catalog.test({"missing", "test", {30}}, item.id, actor, actor); });
    for (size_t size = 0; size < bytes.size(); ++size)
        reject([&] { Replay::decode(Bytes(bytes.begin(), bytes.begin() + size)); });
    auto altered = bytes;
    altered.push_back(42);
    reject([&] { Replay::decode(altered); });
    setWord(altered, 4, 0xffffffff);
    reject([&] { Replay::decode(altered); });
}

void queuedUse()
{
    namespace world = dao::vita::world;
    world::Area area;
    auto intern = [&](std::string_view text) {
        const auto offset = world::Text(area.strings.size());
        area.strings.insert(area.strings.end(), text.begin(), text.end());
        area.strings.push_back(0);
        return offset;
    };
    area.layout = intern("courtyard");
    area.objects.emplace_back().resource = intern("fixture");
    auto &door = area.objects.emplace_back();
    door.type = world::Type::placeable;
    door.record = 1;
    door.appearance = 5;
    door.script = intern("door");
    door.state = 0;
    door.lock = 0;
    area.locks.emplace_back().pickLock = 25;
    area.validate();

    // Save lock difficulty, finish the selected action and read back the
    // updated state from the same event before the caller applies effects.
    Interactions rules;
    rules.scripts.add("door", script({
        op::Const,tag::Object,0,0,0,0, op::Action,0,0,157,1,
        op::Const,tag::String,0,1,'l', op::Const,tag::Object,0,0,0,0, op::Action,0,0,64,3,
        op::Const,tag::Int,0,0,0,0, op::Const,tag::Int,0,0,0,1,
        op::Const,tag::Object,0,0,0,0, op::Action,0,0,152,1,
        op::Const,tag::Object,0,0,0,0, op::Action,0,0,151,4,
        op::Const,tag::Object,0,0,0,0, op::Action,0,1,30,1,
        op::Const,tag::String,0,1,'s', op::Const,tag::Object,0,0,0,0, op::Action,0,0,64,3,
        op::Return,0}));
    rules.appearances[5] = {1, "gate"};
    auto &states = rules.states["gate"];
    states.resize(3);
    states[0][0] = {ScriptConst::PLACEABLE_ACTION_UNLOCK, 2, 1};
    states[1][1] = states[0][0];
    AreaContext context;
    context.owner.id = 5;
    context.area.id = 6;
    context.module.id = 7;
    const auto order = rules.order(door, 5, 8, 0);
    check(order.actorClick && order.actorClick->integers.front() == ScriptConst::PLACEABLE_ACTION_UNLOCK);
    door.state = 1; // Same action moved to the secondary slot.
    const auto result = rules.arrive(area, door, context, order, false);
    check(result && result->state == 2 && result->interactive == false && result->locals.size() == 2);
    check(result->locals[0].value == 25 && result->locals[1].value == 2);
    check(door.state == 1 && context.owner.locals.integers.empty());
    door.state = 2; // The action disappeared entirely while approaching.
    check(!rules.arrive(area, door, context, order, true));
    door.state = 0;
    context.owner.id = 9;
    check(!rules.arrive(area, door, context, order, false));
}
} // namespace

int main() try
{
    lists();
    scripts();
    areaScripts();
    queuedUse();
    moduleScripts();
    worldMap();
    return 0;
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
