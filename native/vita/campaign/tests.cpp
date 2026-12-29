#include "campaign/catalog.h"
#include "campaign/interaction.h"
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
} // namespace

int main() try
{
    lists();
    scripts();
    areaScripts();
    return 0;
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
