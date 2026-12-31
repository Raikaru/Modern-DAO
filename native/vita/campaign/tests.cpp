#include "campaign/catalog.h"
#include "campaign/character.h"
#include "campaign/interaction.h"
#include "campaign/module.h"
#include "campaign/plots.h"
#include "campaign/bank.h"
#include "campaign/dialog.h"
#include "campaign/worksheet_writer.h"
#include "campaign/startup.h"
#include "campaign/party.h"
#include "campaign/stage.h"
#include "campaign/test_program.h"
#include "Game/ScriptConstants.h"
#include "data/resources.h"
#include "Scripting/VMOpcodes.h"

#include <chrono>
#include <cstring>
#include <fstream>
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
    reject([&] { file.root().shorts(123); });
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
    setWord(bytes, 48, 0x80000003);
    setWord(bytes, 60, 4);
    setWord(bytes, 68, 0xfffd0000);
    check(Gff(bytes).root().shorts(123).get<std::int16_t>(6) == -3);
    setWord(bytes, 60, 5);
    reject([&] { Gff(bytes).root().shorts(123); });
    setWord(bytes, 68, 0xdeadbeef);
    setWord(bytes, 60, 2);
    setWord(bytes, 48, 0x80000005);
    reject(invalid);
    check(Gff(bytes).root().integers(123).get<std::int32_t>(4) == std::int32_t(0xdeadbeef));
    setWord(bytes, 60, 3);
    reject([&] { Gff(bytes).root().integers(123); });
    setWord(bytes, 48, 0x80000008);
    reject([&] { Gff(bytes).root().floats(123); });
    setWord(bytes, 60, 2);
    setWord(bytes, 64, 0x3fc00000);
    check(Gff(bytes).root().floats(123).get<float>(0) == 1.5f);
    reject([&] { Gff(bytes).root().strings(123,2,2); });
    setWord(bytes, 48, 0x8000000e);
    reject([&] { Gff(bytes).root().floats(123); });
    reject([&] { Gff(bytes).root().strings(123,2,2); });
    auto refs = bytes;
    refs.resize(80);
    setWord(refs, 64, 16);
    setWord(refs, 68, nullRef);
    setWord(refs, 72, 2);
    setWord(refs, 76, 0x00e90061);
    check(Gff(refs).root().strings(123,2,2) == std::vector<std::string>({"a\xc3\xa9",""}));
    reject([&] { Gff(refs).root().strings(123,1,2); });
    setWord(refs, 68, 16);
    reject([&] { Gff(refs).root().strings(123,2,3); });
    refs.pop_back();
    reject([&] { Gff(refs).root().strings(123,2,4); });
    // GFF4 TlkString keeps both the reference and any saved literal.
    auto localized = [&] { return Gff(refs).root().localized(123); };
    reject(localized);
    setWord(refs,48,17);
    reject(localized); // descriptor wider than the record
    setWord(refs,40,8);
    setWord(refs,56,73);
    setWord(refs,60,nullRef);
    check(localized().id == 73 && !localized().hasLiteral);
    setWord(refs,60,0); // Optional text child omitted by the SAVE writer
    check(localized().id == 73 && !localized().hasLiteral);
    setWord(refs,60,16);
    reject(localized); // child truncated by one byte
    refs.resize(84);
    setWord(refs,72,4);
    setWord(refs,76,0xd83d00e9);
    setWord(refs,80,0x0000de00);
    check(localized().hasLiteral && localized().literal == "\xc3\xa9\xf0\x9f\x98\x80");
    reject([&] { Gff(refs).root().localized(123,3); });
    setWord(refs,76,0);
    check(localized().hasLiteral && localized().literal.empty());
    setWord(refs,60,0xfffffffe);
    reject(localized);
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
    setWord(bytes, 64, 42);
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

void atmosphereScripts()
{
    AreaContext ctx;
    ctx.owner.id=9;
    ctx.handler="sky";
    using test::Program;
    check(Program().scalar(2).integer(3).call(800,2).run(ctx).atmosphere.empty());
    ctx.area.id=7;
    const auto update=Program()
        .call(331,0).record("debug")
        .scalar(1).integer(3).call(800,2)
        .scalar(3).scalar(2).scalar(1).integer(20).call(801,4)
        .scalar(.5f).integer(1).call(800,2)
        .scalar(6).scalar(5).scalar(4).integer(21).call(801,4)
        .scalar(9).scalar(8).scalar(7).integer(23).call(801,4)
        .run(ctx);
    AtmosphereOverrides live;
    live.apply(update.atmosphere,update.resetAtmosphere);
    check(update.locals.at(0).value==0 && live.channels.size()==7 &&
          live.channels.at(0)==1 && live.channels.at(1)==.5f && live.channels.at(2)==3 &&
          live.channels.at(3)==1 && live.channels.at(11)==4 && live.channels.at(13)==6 &&
          live.fogColor && *live.fogColor==ScriptVector{7,8,9});
    const auto post=Program().scalar(.25f).text("contrast").text("matrix").call(803,3)
        .integer(1).text("bloom").call(804,2)
        .scalar(-1.5707963f).call(29,1).integer(25).call(800,2).run(ctx);
    check(post.atmosphere.channels.at(25)<-.9999f);
    auto reset=Program().scalar(2).integer(25).call(800,2).call(802,0)
        .scalar(.25f).integer(3).call(800,2).run(ctx);
    live.apply(reset.atmosphere,reset.resetAtmosphere);
    check(reset.resetAtmosphere && !live.fogColor && live.channels.size()==1 && live.channels.at(3)==.25f);
    reject([&] { Program().scalar(1).integer(8).call(800,2).run(ctx); });
    reject([&] { Program().scalar(1).scalar(2).scalar(3).integer(22).call(801,4).run(ctx); });
}
void areaScripts()
{
    check(interactionSmokeTest());
    atmosphereScripts();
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
    auto integerOperation = [&](std::uint8_t opcode, std::uint8_t dividend, std::uint8_t divisor) {
        return run(script({op::Const,tag::Int,0,0,0,dividend,op::Const,tag::Int,0,0,0,divisor,
                           opcode,Scripting::VMAuxCode::IntInt,op::Const,tag::String,0,1,'v',
                           op::Const,tag::Object,0,0,0,0,op::Action,0,0,64,3,op::Return,0}));
    };
    check(integerOperation(op::Div,17,5).locals.at(0).value == 3);
    check(integerOperation(op::Mod,17,5).locals.at(0).value == 2);
    reject([&] { run(script({op::Const,tag::Float,63,128,0,0,op::Const,tag::Float,0,0,0,0,
                             op::Div,Scripting::VMAuxCode::FloatFloat,op::Return,0})); });
    reject([&] { run(script({op::Const,tag::Float,63,128,0,0,op::Const,tag::Int,0,0,0,1,
                             op::Div,Scripting::VMAuxCode::FloatFloat,op::Return,0})); });
    for (auto opcode : {op::Div,op::Mod}) {
        reject([&] { integerOperation(opcode,1,0); });
        reject([&] { run(script({op::Const,tag::Int,128,0,0,0,op::Const,tag::Int,255,255,255,255,
                                 std::uint8_t(opcode),Scripting::VMAuxCode::IntInt,op::Return,0})); });
    }
    check(integerOperation(op::ShiftLeft,1,5).locals.at(0).value == 32 &&
          integerOperation(op::ShiftRight,7,1).locals.at(0).value == 3 &&
          integerOperation(op::UShiftRight,7,1).locals.at(0).value == 3);
    reject([&] { integerOperation(op::ShiftLeft,1,32); });
    check(run(script({op::Const,tag::Int,0,0,0,3,op::Const,tag::Int,0,0,0,4,
                      op::Const,tag::Int,0,0,0,5,op::Destruct,1,0,12,0,4,0,4,
                      op::Const,tag::String,0,1,'x',op::Const,tag::Object,0,0,0,0,
                      op::Action,0,0,64,3,op::Return,0})).locals.at(0).value == 4);
    reject([&] { run(script({op::Const,tag::Int,0,0,0,3,op::Destruct,1,0,4,0,4,0,4,op::Return,0})); });
    reject([&] { run(script({op::Const,tag::Int,0,0,0,3,op::Destruct,1,0,8,0,0,0,4,op::Return,0})); });
    // WorldMap::StartTravelling needs both encounter strings. The
    // optional start pin is an object ID, distinct from the waypoint.
    auto plain = run(script({op::Const,tag::String,0,0,op::Const,tag::String,0,0,
                             op::Action,0,2,184,2,op::Return,0}));
    check(plain.journey && !plain.journey->hasEncounter() && plain.journey->startPin==~0u);
    auto detour = run(script({op::Const,tag::Object,0,0,0,0,
                              op::Const,tag::String,0,1,'w',op::Const,tag::String,0,1,'a',
                              op::Action,0,2,184,3,op::Return,0}));
    check(detour.journey && detour.journey->hasEncounter() && detour.journey->encounter=="a" &&
          detour.journey->waypoint=="w" && detour.journey->startPin==context.owner.id);
    reject([&] { run(script({op::Const,tag::String,0,0,op::Action,0,2,184,1,op::Return,0})); });
    auto single = script({op::Const,tag::Int,0,0,0,1,op::Const,tag::String,0,1,'a',
                          op::Const,tag::Object,0,0,0,0,op::Action,0,1,104,3,op::Return,0});
    reject([&] { run(single); });
    unsigned searches=0;
    context.nearest=[&](const NearestQuery &q) {
        check(q.source==context.owner.id && q.tag=="a" && q.count==1);
        if (!searches++) check(q.includeSource && !q.living && q.types==~0u);
        else check(!q.includeSource && q.living && q.types==32 && !q.perceived);
        return std::vector<unsigned>{context.owner.id};
    };
    run(single);
    run(script({op::Const,tag::Int,0,0,0,0,op::Const,tag::Int,0,0,0,1,
                op::Const,tag::Int,0,0,0,0,op::Const,tag::Int,0,0,0,32,
                op::Const,tag::String,0,1,'a',op::Const,tag::Object,0,0,0,0,
                op::Action,0,1,179,6,op::Return,0}));
    check(searches==2);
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
    pack.areas = {"court","village"};
    const auto unnamedSize = pack.encode().size();
    pack.names["court"][3] = {707,{}};
    pack.names["village"][3] = {~0u,"Guard"};
    const auto named = pack.encode();
    const auto view = Interactions::decode(named);
    check(view.encode() == named && view.displayName("court",3)->ref == 707);
    check(view.displayName("village",3)->literal == "Guard");
    check(!view.displayName("court",4) && !view.displayName("ruins",3));
    for (size_t i = unnamedSize+1; i < named.size(); ++i)
        reject([&] { Interactions::decode(Bytes(named.begin(),named.begin()+i)); });
    auto prompts = view;
    prompts.popupTexts["court"][3] = {701,{}};
    prompts.popupTexts["village"][3] = {~0u,"Open gate?"};
    const auto prompted = prompts.encode();
    const auto reread = Interactions::decode(prompted);
    check(reread.encode() == prompted && reread.displayName("court",3)->ref == 707);
    check(reread.popupTexts.at("court").at(3).ref == 701);
    check(reread.popupTexts.at("village").at(3).literal == "Open gate?");
    for (size_t i = named.size()+1; i < prompted.size(); ++i)
        reject([&] { Interactions::decode(Bytes(prompted.begin(),prompted.begin()+i)); });
    check(reread.placeableHealth.empty());
    prompts.placeableHealth["court"][3] = {-5,100};
    prompts.placeableHealth["village"][3] = {0,0};
    const auto durability = prompts.encode();
    const auto restored = Interactions::decode(durability);
    check(restored.encode() == durability &&
          restored.placeableHealth.at("court").at(3).current == -5 &&
          restored.placeableHealth.at("court").at(3).maximum == 100 &&
          restored.placeableHealth.at("village").at(3).current == 0);
    for (size_t i = prompted.size()+1; i < durability.size(); ++i)
        reject([&] { Interactions::decode(Bytes(durability.begin(),durability.begin()+i)); });
    check(restored.placeableTreasure.empty());
    prompts.placeableTreasure["court"][3] = {1,12};
    prompts.placeableTreasure["village"][3] = {-2,0};
    const auto ranks=prompts.encode();
    const auto treasure=Interactions::decode(ranks);
    check(treasure.encode()==ranks && treasure.placeableTreasure.at("court").at(3).category==12 &&
          treasure.placeableTreasure.at("village").at(3).rank==-2);
    for (size_t i=durability.size()+1;i<ranks.size();++i)
        reject([&] { Interactions::decode(Bytes(ranks.begin(),ranks.begin()+i)); });
    auto &item = pack.itemTemplates["medal"];
    item.resource = item.tag = "medal";
    item.traits.emplace().hasRunes = false;
    item.grouping.emplace().properties = {{7,2}};
    item.price = InventoryItem::Price{10,20};
    auto withItems = pack.encode();
    auto templates = Interactions::decode(withItems);
    check(templates.encode() == withItems);
    AreaContext items;
    templates.bindItems(items);
    check(items.itemTemplates && items.itemTemplates->at("medal").price->current == 20);
    view.bindItems(items);
    check(!items.itemTemplates);
    for (size_t i = named.size()+1; i < withItems.size(); ++i)
        reject([&] { Interactions::decode(Bytes(withItems.begin(),withItems.begin()+i)); });
    check(!templates.perception);
    auto &senses = templates.perception.emplace();
    senses.classes = {{"guard",5},{"scout",255}};
    senses.ranges[5] = 9.5f;
    senses.ranges[255] = 17.f;
    senses.stealthIntervalMs = 330.f;
    const auto extended = templates.encode();
    check(std::equal(withItems.begin(),withItems.end(),extended.begin()));
    const auto copy = Interactions::decode(extended);
    check(copy.perception && copy.perception->classes == senses.classes &&
          copy.perception->ranges == senses.ranges && copy.perception->stealthIntervalMs == 330.f);
    // Partial extension, truncated class, invalid class and invalid ranges.
    for (auto n : {withItems.size()+3,extended.size()-1})
        reject([&] { Interactions::decode(Bytes(extended.begin(),extended.begin()+n)); });
    auto malformed = extended;
    malformed.back() = 1;
    reject([&] { Interactions::decode(malformed); });
    senses.ranges[255] = -1;
    reject([&] { templates.encode(); });
    senses.ranges[255] = 17;
    templates.names.clear();
    check(Interactions::decode(templates.encode()).itemTemplates.size() == 1);
    templates.itemTemplates.clear();
    check(Interactions::decode(templates.encode()).perception->classes == senses.classes);
    item.resource.clear();
    reject([&] { pack.encode(); });
    pack.itemTemplates.clear();
    pack.names["village"][3].literal = "\xc0\x81";
    reject([&] { pack.encode(); });
    pack.names["village"][3].literal.clear();
    reject([&] { pack.encode(); });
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
    check(!loaded.packages && loaded.chunkLayouts.empty());
    module.packages.emplace().push_back("example");
    module.chunkLayouts.insert("outdoor");
    auto extended = module.encode();
    auto expanded = Module::decode(extended);
    check(expanded.packages == module.packages && expanded.chunkLayouts == module.chunkLayouts &&
          expanded.encode() == extended);
    extended.pop_back();
    reject([&] { Module::decode(extended); });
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

void effectScripts()
{
    AreaContext ctx;
    ctx.handler="effect";
    ctx.owner.id=18;
    ctx.owner.type=ScriptConst::OBJECT_TYPE_PLACEABLE;
    ctx.nextEffectId=~0u;
    auto run=[&](Bytes code) {
        Scripts rules;
        rules.add(ctx.handler,std::move(code));
        return rules.dispatch(ctx, {1,2});
    };
    // Keep an alias, update a copy, then apply it for 1.25 seconds.
    // A second read of the original must still see its initial flags.
    const auto code=script({
        op::Const,tag::Int,0,0,0,4, op::Action,0,0,19,1,
        op::Const,tag::Int,0,0,0,9, op::Const,tag::Object,0,0,0,0,
        op::Const,tag::Float,0x3f,0xa0,0,0, op::Const,tag::Object,0,0,0,0,
        op::Const,tag::Int,0,0,0,11, op::Const,tag::Int,0,0,0,2,
        op::Const,tag::Int,0,0,0,7, op::CopyTopSP,0,255,255,255,224,0,4,
        op::Action,0,2,97,2, op::Action,0,2,172,3,
        op::Const,tag::Int,0,0,0,2, op::Action,0,2,85,6,
        op::Action,0,2,93,1, op::Const,tag::String,0,1,'f',
        op::Const,tag::Object,0,0,0,0, op::Action,0,0,64,3, op::Return,0});
    auto out=run(code);
    check(out.nextEffectId==2 && out.applications.size()==1 && out.locals.size()==1 &&
          out.locals.front().value==0 && out.applications.front().target==18);
    const auto &e=out.applications.front().effect;
    check(e.type==4 && e.ability==9 && e.creator==18 && e.flags==7 && e.id==1 &&
          e.durationType==2 && e.durationMs==1250 && e.integers==std::vector<int>({0,0,11}));
    check(run(code).nextEffectId==2 && ctx.nextEffectId==~0u);
    ctx.nextEffectId=*out.nextEffectId;
    check(run(code).applications.front().effect.id==2);
    const auto empty=run(script({
        op::ReserveSpace,tag::Effect, op::Action,0,2,83,1,
        op::Const,tag::String,0,1,'v', op::Const,tag::Object,0,0,0,0,
        op::Action,0,0,64,3, op::Return,0}));
    check(!empty.nextEffectId && empty.locals.size()==1 && empty.locals.front().value==0);
    ctx.owner.type=ScriptConst::OBJECT_TYPE_CREATURE;
    float hp=.999f;
    ctx.property=[&](unsigned id, int prop, int mode) {
        check(id==18 && prop==7 && mode==ScriptConst::PROPERTY_VALUE_CURRENT);
        return hp;
    };
    const auto life=script({
        op::Const,tag::Object,0,0,0,0, op::Action,0,0,237,1,
        op::Const,tag::String,0,1,'d', op::Const,tag::Object,0,0,0,0, op::Action,0,0,64,3,
        op::Const,tag::Object,0,0,0,0, op::Action,0,2,114,1,
        op::Const,tag::String,0,1,'a', op::Const,tag::Object,0,0,0,0, op::Action,0,0,64,3,
        op::Return,0});
    auto dead=run(life);
    check(dead.locals.at(0).value==1 && dead.locals.at(1).value==1 &&
          dead.clearAmbient==std::vector<unsigned>({18}));
    hp=1;
    check(run(life).locals.at(0).value==0);
    ctx.controlled=56;
    ctx.owner.active=true;
    ctx.dialog=[](const std::string &name) -> std::shared_ptr<const Dialog> {
        return name=="abc" ? std::make_shared<Dialog>() : nullptr;
    };
    const auto begin=script({
        op::Const,tag::Resource,0,7,'a','b','c','.','d','l','g',
        op::Const,tag::Object,0,0,0,0, op::Const,tag::Object,0,0,0,0, op::Action,0,1,184,3,
        op::Const,tag::String,0,1,'b', op::Const,tag::Object,0,0,0,0, op::Action,0,0,64,3,
        op::Return,0});
    auto opened=run(begin);
    check(opened.beginDialog && opened.beginDialog->speaker==18 && opened.beginDialog->target==56 &&
          opened.locals.at(0).value==1);
    ctx.owner.type=ScriptConst::OBJECT_TYPE_PLACEABLE;
    ctx.placeable.health=12;
    ctx.placeable.maxHealth=15;
    check(run(begin).beginDialog && !run(life).locals.at(0).value);
    ctx.lookupPlaceable=[](unsigned) {
        Placeable saved;
        saved.health=0;
        return saved;
    };
    check(!run(begin).beginDialog && run(life).locals.at(0).value);
    ctx.lookupPlaceable={};
    ctx.owner.type=ScriptConst::OBJECT_TYPE_CREATURE;
    hp=0;
    check(!run(begin).beginDialog);
    hp=2;
    ctx.owner.active=false;
    check(run(begin).locals.at(0).value==0);
    const auto visible=run(script({
        op::Const,tag::Int,0,0,0,1, op::Const,tag::Object,0,0,0,0, op::Action,0,0,140,2,
        op::Const,tag::Object,0,0,0,0, op::Action,0,0,141,1, op::Const,tag::String,0,1,'s',
        op::Const,tag::Object,0,0,0,0, op::Action,0,0,64,3, op::Return,0}));
    check(visible.activeChanges.size()==1 && visible.activeChanges[0]==std::make_pair(18u,true) &&
          visible.locals.at(0).value==1 && !ctx.owner.active);
    reject([&] { run(script({
        op::Const,tag::Int,0,0,0,1, op::Const,tag::Int,0,0,0,128,
        op::Const,tag::Int,0,0,0,4, op::Action,0,0,19,1,
        op::Action,0,2,172,3, op::Return,0})); });
}

void bankIO(const char *directory)
{
    const auto suffix = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const auto path = (fs::path(directory) / ("program-test-" + suffix + ".dvs")).string();
    const auto test = script({op::Return, 0});
    ScriptBank::Programs programs{{"one", test}, {"two", test}};
    ScriptBank::write(path.c_str(), programs);
    struct Clean {
        std::string owned;
        ~Clean() { std::error_code ec; fs::remove(owned, ec); }
    } clean{path};
    reject([&] { ScriptBank::write(path.c_str(), programs); });
    const ScriptBank bank(path);
    check(bank.count() == 2 && bank.bytes() == 2*test.size() && bank.largest() == test.size());
    auto first = bank.load("ONE");
    check(first && bank.load("two") && !bank.load("absent") && !bank.load("../path"));
    check(first->find("one") == test);

    // Resolve a nested invocation from disk while keeping the original
    // owner and stack floor. The direct local script pack has no callee.
    Scripts direct;
    direct.add("enter", script({
        op::Const,tag::Resource,0,7,'t','w','o','.','n','c','s',
        op::Action,0,0,108,0,op::Action,0,0,121,2,op::Return,0}));
    AreaContext context;
    context.owner.id = 11;
    context.handler = "enter";
    context.bank = &bank;
    check(direct.dispatch(context, {14, 1}).scripts == 2);

    const ScriptBank tiny(path,test.size()-1);
    auto oversized=tiny.load("one");
    check(oversized && oversized!=tiny.load("one"));
    const ScriptBank cached(path,test.size());
    const auto inFlight=cached.load("one");
    check(inFlight==cached.load("ONE") && !cached.load("missing"));
    context.bank=&cached;
    check(direct.dispatch(context,{14,1}).scripts==2);
    check(inFlight->find("one")==test && inFlight!=cached.load("one"));

    const auto bytes = readFile(path);
    auto replace = [&](const Bytes &data) {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        check(bool(out.write(reinterpret_cast<const char *>(data.data()), std::streamsize(data.size()))));
    };
    for (size_t pos : {0, 4, 8, 12, 16, 23}) {
        auto altered = bytes;
        setWord(altered, pos, ~0u);
        replace(altered);
        reject([&] { ScriptBank invalid(path); });
    }
    auto altered = bytes;
    altered.pop_back();
    replace(altered);
    reject([&] { ScriptBank invalid(path); });
    reject([&] { bank.load("two"); });
    check(first->find("one") == test);

    const auto next=path+".many";
    Clean cleanMany{next};
    ScriptBank::Programs many;
    for (unsigned i=0;i<=ScriptBank::maxPrograms;++i)
        many.emplace(std::to_string(i),test);
    many["broken"]=test;
    many["broken"][0]=0;
    ScriptBank::write(next.c_str(),many);
    const ScriptBank limited(next,ScriptBank::maxBytes);
    const auto a=limited.load("0"), b=limited.load("1");
    for (unsigned i=2;i<ScriptBank::maxPrograms;++i)
        check(bool(limited.load(std::to_string(i))));
    reject([&] { limited.load("broken"); });
    check(a==limited.load("0"));
    check(bool(limited.load(std::to_string(ScriptBank::maxPrograms))));
    check(a==limited.load("0") && b!=limited.load("1"));
}

void character()
{
    using namespace ScriptConst;
    AreaContext ctx;
    ctx.handler = "creation_test";
    ctx.owner.id = ctx.hero = 3;
    ctx.owner.type = OBJECT_TYPE_CREATURE;
    ctx.party.push_back({3,"hero"});
    Inventory source;
    source.module = 0;
    source.area = 1;
    source.party = 2;
    source.holders[2].type = OBJECT_TYPE_PARTY;
    source.holders[3].type = OBJECT_TYPE_CREATURE;
    source.holders[3].shared = 2;
    Actor actor;
    actor.id = 3;
    actor.gender = 1;
    actor.appearance = 14;
    CreationState state(actor,source);
    state.package = 8;
    state.bind(ctx);
    check(state.nextFreeQuickslot(0) == 1 && state.nextFreeQuickslot(9) == 9);
    state.quickslots[1] = {1,{},{}};
    check(state.nextFreeQuickslot(0) == 0);
    state.quickslots[0] = {2,{},{}};
    check(state.nextFreeQuickslot(0) == 2);
    auto script = test::Program{}.integer(2).self().call(264,2).self().call(263,1).record("gender")
        .integer(3).self().call(270,2).integer(11).self().call(766,2)
        .text("sample").self().call(276,2).text("voice").self().call(182,2)
        .self().call(317,1).record("package").integer(9).self().call(367,2)
        .integer(9).self().call(367,2).integer(3).self().call(773,2)
        .integer(1).integer(19).self().call(178,3).integer(20).self().call(178,2)
        .integer(-1).self().call(178,2).self().call(150,1).record("appearance");
    auto effects = script.run(ctx);
    check(state.actor.gender == 1 && state.actor.appearance == 14 && state.presetIds.empty());
    Locals locals;
    effects.applyLocals(3,locals);
    check(locals.integers.at("gender") == 2 && locals.integers.at("package") == 8 &&
          locals.integers.at("appearance") == 19);
    reject([&]{ script.integer(1).text("missing").self().call(340,3).run(ctx); });
    check(state.actor.gender == 1 && state.inventory.items.empty());
    state.apply(effects);
    check(state.actor.gender == 2 && state.actor.race == 3 && state.holder().rank == 11 &&
          state.holder().nameOverride == "sample" && state.soundSet == "voice");
    check(state.presetIds == std::vector<int>{9} && state.holder().tactics->entries.size() == 3);
    InventoryItem item;
    item.id = 4;
    item.plot = true;
    check(state.addItem(item) == 4 && state.inventory.holders.at(2).plot.size() == 1);
    state.destroyItem(4);
    check(state.inventory.items.empty() && state.inventory.holders.at(2).plot.empty());
}

void startup()
{
    const auto arrival = areaArrival(12,19,23);
    check(arrival.enter.source == 23 && arrival.enter.event.type == ScriptConst::EVENT_TYPE_ENTER);
    for (const auto *signal : {&arrival.enter,&arrival.special,&arrival.preExit,&arrival.postExit}) {
        check(signal->recipient == 19 && signal->event.creator == 23 && signal->delay == 0);
        check(signal->event.integers.empty() && signal->event.objects.empty() && signal->event.target == ~0u);
    }
    check(arrival.special.source == 12 && arrival.special.event.type == ScriptConst::EVENT_TYPE_AREALOAD_SPECIAL);
    check(arrival.preExit.source == 12 && arrival.preExit.event.type == ScriptConst::EVENT_TYPE_AREALOAD_PRELOADEXIT);
    check(arrival.postExit.source == 12 && arrival.postExit.event.type == ScriptConst::EVENT_TYPE_AREALOAD_POSTLOADEXIT);
    const auto fromSave = areaArrival(12,19,23,true);
    check(fromSave.special.event.type == ScriptConst::EVENT_TYPE_AREALOADSAVE_SPECIAL &&
          fromSave.preExit.event.type == ScriptConst::EVENT_TYPE_AREALOADSAVE_PRELOADEXIT &&
          fromSave.postExit.event.type == ScriptConst::EVENT_TYPE_AREALOADSAVE_POSTLOADEXIT);
    const auto departure = areaDeparture(19,23);
    check(departure.source == 23 && departure.recipient == 19 &&
          departure.event.type == ScriptConst::EVENT_TYPE_EXIT && departure.event.creator == 23);
    reject([]{ areaArrival(~0u,19,23); });
    reject([]{ areaDeparture(19,19); });

    Hostility pairs;
    check(!pairs.set(5, 5, 1) && !pairs.get(5, 5));
    check(pairs.set(4, 5, 1) && !pairs.set(5, 4, 1) && pairs.get(5, 4));
    check(pairs.hostile({5}, {4}) && !pairs.hostile({5}, {4, true, false}));
    check(!pairs.hostile({5}, {5, true, true}) && pairs.hostile({5}, {7, true, true}));
    check(pairs.set(5, 4, 0) && pairs.count() == 0);
    check(pairs.set(1, 3, 1));

    Module module;
    module.handler = "module";
    module.defaults.integers["n"] = -1;
    // Each event observes the previous event's local, consumes a word of
    // randomness, sets hostility and checks it in the opposite direction.
    module.scripts.add(module.handler, script({
        op::Const,tag::String,0,1,'n',op::Const,tag::Object,0,0,0,0,op::Action,0,0,63,2,
        op::Const,tag::String,0,1,'p',op::Const,tag::Object,0,0,0,0,op::Action,0,0,64,3,
        op::Const,tag::Int,0,0,0,10,op::Action,0,0,25,1,
        op::Const,tag::String,0,1,'n',op::Const,tag::Object,0,0,0,0,op::Action,0,0,64,3,
        op::Const,tag::Int,0,0,0,1,op::Const,tag::Int,0,0,0,5,
        op::Const,tag::Int,0,0,0,2,op::Action,0,1,211,3,
        op::Const,tag::Int,0,0,0,2,op::Const,tag::Int,0,0,0,5,op::Action,0,1,210,2,
        op::Const,tag::String,0,1,'g',op::Const,tag::Object,0,0,0,0,op::Action,0,0,64,3,
        op::Const,tag::String,0,1,'b',op::Const,tag::String,0,1,'a',op::Action,0,1,101,2,
        op::Const,tag::String,0,1,'m',op::Const,tag::Object,0,0,0,0,op::Action,0,0,64,3,
        op::Const,tag::String,0,4,'b','o','o','k',op::Const,tag::String,0,3,'S','E','T',
        op::Action,0,3,90,2,op::Return,0}));
    AreaContext ctx;
    ctx.module.id = 4;
    ctx.hostility = &pairs;
    ctx.random = {5, 12};
    reject([&] { startNewGame(module, ctx); });
    check(ctx.module.locals.integers.empty() && pairs.count() == 1 && ctx.random.size() == 2);
    ctx.random.push_back(27);
    auto started = startNewGame(module, ctx);
    check(started.events.size() == 3 && started.randomConsumed == 3);
    check(started.module.locals.integers.at("n") == 7 && started.module.locals.integers.at("p") == 2);
    check(started.module.locals.integers.at("m") == 1 && started.module.locals.integers.at("g") == 1);
    check(started.stage.area == "set" && started.stage.picker == "book");
    check(started.hostility.get(2, 5) && started.hostility.count() == 2 && pairs.count() == 1);
    check(started.events[0].effects.groupChanges.size() == 1);
    check(started.events[1].effects.groupChanges.empty() && started.events[2].effects.groupChanges.empty());
    check(started.minimapLinks.size() == 3 && started.minimapLinks.front().first == "a" &&
          started.minimapLinks.front().second == "b");
    ctx.random.push_back(46);
    auto fresh = startNewGame(module,ctx,0,[](AreaContext &input) {
        check(input.module.locals.integers.at("n") == 5 && input.hero == ~0u);
        input.hero = input.controlled = input.leader = 7;
        input.party.push_back({7,"hero"});
    });
    check(fresh.events.size() == 4 && fresh.events.back().type == ScriptConst::EVENT_TYPE_ENTER &&
          fresh.randomConsumed == 4 && fresh.module.locals.integers.at("n") == 6);
    reject([&]{ startNewGame(module,ctx,0,[](AreaContext &){}); });
    auto entry = playerEntered(4,0,7);
    check(entry.source == 0 && entry.recipient == 4 && entry.event.creator == 7);
    auto choice = creationEvent(4,7,ScriptConst::EVENT_TYPE_CHARGEN_SELECT_BACKGROUND,{1,1});
    check(choice.source == 4 && choice.recipient == 4 && choice.event.creator == 4 &&
          choice.event.objects == std::vector<unsigned>{7} && choice.event.integers[1] == 1);
    reject([&]{ creationEvent(4,7,ScriptConst::EVENT_TYPE_CHARGEN_END,{1}); });
    reject([&]{ creationEvent(4,7,ScriptConst::EVENT_TYPE_ENTER); });
    auto text = creationEvent(4,7,ScriptConst::EVENT_TYPE_CHARGEN_SELECT_NAME,{},{"sample"});
    check(text.event.strings == std::vector<std::string>{"sample"});
    module.arrival = {"start","initial",{},{}};
    module.cutscenes = {"intro.cut","still.cut"};
    reject([&]{ module.finishCutscene(ctx,"intro.cut"); });
    auto &ends = module.cutsceneEnds.emplace();
    ends["intro.cut"] = "end";
    module.scripts.add("end",test::Program().integer(1).integer(0).call(502,0).call(746,3).bytes());
    auto bytes = module.encode();
    auto loaded = Module::decode(bytes);
    check(loaded.encode() == bytes && loaded.cutsceneEnds == module.cutsceneEnds);
    check(!loaded.finishCutscene(ctx,"still.cut").commands);
    reject([&]{ loaded.finishCutscene(ctx,"absent.cut"); });
    AreaContext creation;
    creation.module = loaded.instantiate(4);
    creation.hero = 7;
    creation.party = {{7,"hero"}};
    auto end = loaded.finishCutscene(creation,"INTRO.CUT");
    check(end.characterCreation && end.characterCreation->actor == 7 &&
          !end.characterCreation->mode && end.characterCreation->enableImport);
    creation.startupCutsceneRequested = true;
    check(!loaded.finishCutscene(creation,"intro.cut").characterCreation);
    ends["intro.cut"] = "absent";
    reject([&]{ Module::decode(module.encode()); });
    ctx.hero = 1;
    reject([&] { startNewGame(module, ctx); });
    const auto bits = exploredMap("A", 2, {{"a","b"},{"c","A"},{"b","d"},{"A","e"}}, [](auto name) {
        if (name == "A") return Bytes{2, 4};
        if (name == "b") return Bytes{1, 4};
        if (name == "c") return Bytes{0, 8};
        if (name == "d") return Bytes{8, 1};
        return Bytes{255};
    });
    check(bits == Bytes({3, 12}));
}

void worksheetIO(const char *directory)
{
    check(worksheetHash(" \tID\t ") == 0x66fbc936u);
    check(worksheetHash("Worksheet") == 0xabd5a48du);
    check(worksheetHash(" \t") == 0);
    reject([] { worksheetHash(std::string("a\0b", 3)); });

    worksheet::Book book;
    auto &example = book[5];
    example.name = "Book";
    example.columns = {{worksheetHash("id"), false}, {worksheetHash("x"), false},
                       {worksheetHash("title"), true}};
    example.rows[8] = {8u, 10u, "test"};
    example.rows[-3] = {Word(-3), 9u, std::string(4095, 'a')};
    book[6].name = "Empty";
    auto &labels = book[207];
    labels.name = "Options";
    labels.columns = {{worksheetHash("id"), false}, {0x335f4422, false}, {0x187217e1, false},
                      {0x016926a0, false}, {0x4e28b067, false}};
    labels.rows[1] = {1u, 8u, 7u, 6u, 5u};
    auto &picker = book[300];
    picker.name = "Picker";
    picker.columns = {{worksheetHash("id"), false}, {0x88578372, true}, {0xf495ce71, false},
                      {0x70f463fa, true}, {0x9512145e, false}};
    picker.rows[1] = {1u, "other", 0u, "idle", 2u};
    picker.rows[2] = {2u, "hero", 1u, "lead", 3u};
    const auto bytes = worksheet::encode(book);

    const auto suffix = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const auto path = (fs::path(directory) / ("sheet-test-" + suffix + ".dvg")).string();
    auto write = [&](const Bytes &values) {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        check(bool(out.write(reinterpret_cast<const char *>(values.data()), std::streamsize(values.size()))));
    };
    struct Clean {
        std::string owned;
        ~Clean() { std::error_code ec; fs::remove(owned, ec); }
    } clean{path};
    write(bytes);
    {
        Worksheets data(path);
        check(data.count() == 4 && data.named(" BOOK ") == 5 && data.named("unused") == -1);
        check(data.contains(6) && !data.contains(7) && !data.columns(6) && data.columns(5) == 3);
        check(data.rowIds(5) == std::vector<int>({-3, 8}) && data.rowIds(7).empty());
        check(data.number(5, -3, worksheetHash("x")) == 9u);
        check(data.text(5, -3, worksheetHash("title")) == std::string(4095, 'a'));
        check(!data.number(5, 1, worksheetHash("x")) && !data.number(6, 8, 0));
        reject([&] { data.text(5, -3, worksheetHash("x")); });
        reject([&] { data.number(5, -3, worksheetHash("title")); });

        Scripts scripts;
        scripts.add("read", script({
            op::Const,tag::String,0,4,'b','o','o','k',op::Const,tag::Int,0,0,0,8,
            op::Const,tag::String,0,1,'X',op::Const,tag::Int,255,255,255,255,op::Action,0,2,155,4,
            op::Const,tag::String,0,1,'x',op::Const,tag::Object,0,0,0,0,op::Action,0,0,64,3,
            op::Const,tag::Int,0,0,0,8,op::Const,tag::String,0,5,'t','i','t','l','e',
            op::Const,tag::Int,0,0,0,5,op::Action,0,0,9,3,
            op::Const,tag::String,0,1,'t',op::Const,tag::Object,0,0,0,0,op::Action,0,0,70,3,
            op::Const,tag::Object,0,0,0,0,op::Const,tag::Int,0,0,0,1,op::Const,tag::Int,0,0,0,4,
            op::Action,0,1,67,3,op::Return,0}));
        AreaContext ctx;
        ctx.handler = "read";
        ctx.owner.id = 9;
        reject([&] { scripts.dispatch(ctx, {14, 1}); });
        ctx.worksheets = &data;
        auto result = scripts.dispatch(ctx, {14, 1});
        check(result.worksheetReads == 3 && result.locals.at(0).value == 10);
        check(result.strings.at(0).value == "test" && result.popups.size() == 1);
        auto &popup = result.popups.at(0);
        check(popup.row == 1 && popup.message == 4 && popup.object == 9 && popup.hasCallbacks &&
              popup.buttons == std::array<int, 4>{8, 7, 6, 5});

        namespace world = dao::vita::world;
        world::Area stage;
        auto mark = [&](std::string_view name, float x) {
            world::Object obj;
            obj.type = world::Type::waypoint;
            obj.feet.x = x;
            obj.tag = world::Text(stage.strings.size());
            stage.strings.insert(stage.strings.end(), name.begin(), name.end());
            stage.strings.push_back(0);
            stage.objects.push_back(obj);
        };
        mark("char_short2", 2);
        mark("char_short1", 1);
        mark("char_HERO", 4);
        std::vector<PoolMember> pool{{{101,"hero"},1,true}, {{102,"other"},7,true},
                                     {{103,"summon"},1,true,true}};
        auto layout = stageParty(stage, data, "picker", pool, 101);
        check(layout.chosen == 2 && layout.entries.size() == 2 && layout.selected[0] == 101);
        const auto &first = layout.entries[0], &lead = layout.entries[1];
        check(first.actor == 102 && first.slot == 1 && first.feet.x == 1 && first.locked);
        check(lead.named && lead.placed && lead.slot == 0 && lead.animation == "lead" && lead.effect == 3);
        auto camera = layout.camera(2);
        check(camera.eye.x == 3.5f && camera.eye.y == 7 && camera.target.z == .75f);
        check(layout.camera(1).eye.y == 7.75f);
    }
    for (size_t pos : {0, 4, 8, 12, 16, 24, 28, 32, 36}) {
        auto data = bytes;
        setWord(data, pos, ~0u);
        write(data);
        reject([&] { Worksheets invalid(path); });
    }
    auto data = bytes;
    const auto firstCell = View{data.data(), data.size()}.word(8);
    setWord(data, firstCell+8, ~0u);
    write(data);
    reject([&] { Worksheets(path).text(5, -3, worksheetHash("title")); });
    write(Bytes(bytes.begin(), bytes.end()-1));
    reject([&] { Worksheets invalid(path); });

    // A follower's automatic leveling script clears and repopulates
    // abilities mid-event. Equipment abilities remain owned by the gear.
    worksheet::Book rules;
    auto &abilities = rules[1];
    abilities.name = "Abilities";
    abilities.columns = {{worksheetHash("id"),false},{0xe1a8f4ea,false}};
    for (unsigned i=1;i<=4;++i) abilities.rows[100+i] = {100+i,i};
    write(worksheet::encode(rules));
    Worksheets tables(path);
    Snapshot snapshot;
    snapshot.party.push_back({{9,"companion"}});
    snapshot.party.front().abilities = {101,102,104};
    Inventory inventory;
    inventory.holders[9].type = ScriptConst::OBJECT_TYPE_CREATURE;
    AreaContext level;
    level.owner.id = 9;
    level.owner.type = ScriptConst::OBJECT_TYPE_CREATURE;
    level.handler = "level";
    level.worksheets = &tables;
    level.inventory = &inventory;
    Progression progression;
    progression.quickslots[9][2] = {101,{},{}};
    level.progression = &progression;
    bindParty(level,snapshot);
    auto edits = test::Program{}.integer(1).self().call(320,2)
        .integer(101).self().call(252,2).record("cleared")
        .integer(103).self().call(253,2).integer(103).self().call(253,2)
        .integer(104).self().call(254,2)
        .integer(103).self().call(252,2).record("added")
        .integer(0).integer(0).self().call(615,3).record("count")
        .integer(2).self().call(330,2).record("free")
        .integer(103).integer(-1).self().call(748,3)
        .integer(9).self().call(330,2).record("skill")
        .self().call(320,1).integer(101).self().call(253,2)
        .integer(101).integer(-1).self().call(748,3)
        .integer(101).integer(-1).self().call(748,3).run(level);
    check(edits.locals.at(0).value == 0 && edits.locals.at(1).value == 1 &&
          edits.locals.at(2).value == 3 && snapshot.party.front().abilities.size() == 3);
    applyParty(edits,snapshot,inventory,nullptr);
    check(snapshot.party.front().abilities == std::vector<int>{104,101});
    check(edits.locals.at(3).value == 0 && edits.locals.at(4).value == 103 &&
          progression.quickslots.at(9).count(2));
    progression.apply(edits);
    check(progression.quickslots.at(9).size() == 1 &&
          progression.quickslots.at(9).at(1).ability == 101);
}

void plotScripts()
{
    Plots data;
    const std::string guid(32, '1');
    auto &plot = data.definitions[guid];
    plot.guid = guid;
    plot.resource = "quest";
    plot.script = "evaluate";
    plot.name = 21;
    plot.entryType = 2;
    plot.initial = {1, 0x80000000u, 0, 0};
    plot.flags[0] = {"one", 11};
    plot.flags[128] = {"derived", 0};
    data.saves.push_back({{guid, {0, 0, 1, 0x80000000u}}});
    auto bytes = data.encode();
    auto plots = Plots::decode(bytes);
    check(plots.encode() == bytes);
    for (size_t size = 0; size < bytes.size(); ++size)
        reject([&] { Plots::decode(Bytes(bytes.begin(), bytes.begin()+size)); });
    const auto *entry = plots.find(guid);
    check(entry && entry == plots.find("quest") && !plots.find("unknown"));
    check(plots.stored(*entry, 0) && plots.stored(*entry, 63) && !plots.stored(*entry, 64));
    check(!plots.stored(*entry, 0, 0) && plots.stored(*entry, 64, 0) && plots.stored(*entry, 127, 0));
    check(!plots.stored(*entry, -1) && !plots.stored(*entry, 128, 0));
    reject([&] { plots.stored(*entry, 0, 2); });

    AreaContext context;
    context.owner.id = 9;
    context.area.id = 10;
    context.module.id = 11;
    context.module.type = ScriptConst::OBJECT_TYPE_MODULE;
    context.party = {{12,"player"}};
    context.controlled = context.hero = 12;
    context.handler = "door";
    context.plots = &plots;
    auto read = [&](std::uint8_t flag, std::uint8_t run) {
        Scripts scripts;
        // A nested plot handler records the incoming flag on the module.
        // Its return tests that OBJECT_SELF switched to the controlled actor.
        scripts.add("evaluate", script({
            op::Const,tag::Int,0,0,0,1,
            op::Action,0,0,108,0,op::Action,0,0,113,2,
            op::Const,tag::String,0,1,'f',op::Action,0,0,224,0,
            op::Action,0,0,64,3,
            op::Const,tag::Int,0,0,0,0,op::Action,0,0,108,0,op::Action,0,0,117,2,
            op::Const,tag::Object,0,0,0,0,op::NotEqual,0x22,op::Return,0}));
        scripts.add("door", script({
            op::Const,tag::Int,0,0,0,run,op::Const,tag::Int,0,0,0,flag,
            op::Const,tag::String,0,5,'q','u','e','s','t',
            op::Const,tag::Object,0,0,0,0,op::Action,0,2,148,4,
            op::Const,tag::String,0,1,'r',op::Const,tag::Object,0,0,0,0,
            op::Action,0,0,64,3,op::Return,0}));
        return scripts.dispatch(context, {14, 12});
    };
    auto base = read(0, 0);
    check(base.plotReads == 1 && base.plotScripts == 0 && base.locals.at(0).value == 1);
    context.plotSnapshot = 0;
    auto saved = read(0, 1);
    check(saved.plotScripts == 1 && saved.locals.size() == 2);
    check(saved.locals[0].object == 11 && saved.locals[1].object == 9 && saved.locals[1].value == 0);
    auto derived = read(128, 0);
    check(derived.plotScripts == 1 && derived.scripts == 2 && derived.locals.size() == 2);
    check(derived.locals[0].value == 128 && derived.locals[1].value == 1);
    check(context.module.locals.integers.empty());
    derived.applyLocals(context.module.id, context.module.locals);
    check(context.module.locals.integers.at("f") == 128 && context.module.locals.integers.size() == 1);
    context.plots = nullptr;
    reject([&] { read(128, 0); });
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
    auto fresh = data.encode();
    check(fresh.at(3) == '5' && Replay::decode(fresh).saves.empty() &&
          Replay::decode(fresh).encode() == fresh);
    for (char version : {'1','2','3','4'}) {
        fresh[3] = version;
        reject([&] { Replay::decode(fresh); });
    }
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
    auto &sample = data.saves.front();
    sample.party.front().activeModals.emplace();
    auto &pool = sample.pool.emplace();
    pool.push_back({{actor.id, "hero"}, 1, true});
    pool.push_back({{27, "away"}, 2, false});
    sample.leader = sample.controlled = actor.id;
    sample.hostility.set(0, 2, 1);
    pool.back().membership.group = 2;
    auto v3 = data.encode();
    const auto recovered = Replay::decode(v3);
    check(recovered.encode() == v3 && recovered.saves.front().pool->at(1).id == 27);
    AreaContext ctx;
    bindParty(ctx, recovered.saves.front(), [](unsigned) { return GroupMember{5}; });
    check(ctx.hero == actor.id && ctx.groupMember(55).group == 5);
    check(ctx.hostility->hostile(ctx.groupMember(actor.id), ctx.groupMember(27)));
    ctx.owner.id = 26;
    ctx.handler = "query";
    Scripts query;
    query.add("query", script({
        op::ReserveSpace,tag::Effect,op::MoveSP,0,255,255,255,252,
        op::Action,0,1,139,0,op::Action,0,2,196,1,
        op::Const,tag::String,0,1,'p',op::Const,tag::Object,0,0,0,0,op::Action,0,0,64,3,
        op::Action,0,0,168,0,op::Action,0,1,143,1,
        op::Const,tag::String,0,1,'s',op::Const,tag::Object,0,0,0,0,op::Action,0,0,64,3,
        op::Return,0}));
    auto result = query.dispatch(ctx, {14, 9});
    check(result.locals.at(0).value == 2 && result.locals.at(1).value == 1);
    for (size_t size = bytes.size(); size < v3.size(); ++size)
        reject([&] { Replay::decode(Bytes(v3.begin(), v3.begin() + size)); });
    sample.money = 123;
    sample.area = "test";
    sample.seenLines.emplace().insert(44);
    sample.party.front().gender = 1;
    sample.party.front().stealth = 2;
    sample.party.front().position = {3.f,4.f,5.f};
    pool.back().charType = 5;
    pool.back().locked = true;
    pool.back().substate = 12;
    auto &away = sample.reserve.emplace_back();
    away.id = 27;
    away.race = 2;
    away.tag = "away";
    away.followerState = 2;
    away.abilities = {93};
    away.activeModals.emplace().push_back(77);
    away.saved.push_back({SavedStat::List::ordinary, 7, 100.f, 2.f, 80.f, 5, 6});
    const auto v4 = data.encode();
    const auto restored = Replay::decode(v4);
    const auto &slot = restored.saves.at(0);
    check(restored.encode() == v4 && slot.area == "test" && slot.seenLines->count(44));
    check(slot.pool->at(1).charType == 5 && slot.pool->at(1).locked && slot.pool->at(1).substate == 12);
    check(slot.party.front().position->at(2) == 5.f && slot.reserve.front().saved.front().combatRegen == 6);
    bindParty(ctx, slot);
    check(ctx.savedActor(27) && ctx.hasAbility(27,93) && ctx.modalActive(27,77) && ctx.money(27) == 123);
    check(ctx.property(27,7,ScriptConst::PROPERTY_VALUE_CURRENT) == 80.f);
    reject([&] { ctx.property(27,7,ScriptConst::PROPERTY_VALUE_TOTAL); });
    query.add("traits", script({
        op::Action,0,1,246,0,op::Action,0,2,247,1,
        op::Const,tag::String,0,1,'s',op::Const,tag::Object,0,0,0,0,op::Action,0,0,64,3,
        op::Action,0,1,246,0,op::Action,0,1,7,1,
        op::Const,tag::String,0,1,'g',op::Const,tag::Object,0,0,0,0,op::Action,0,0,64,3,
        op::Return,0}));
    ctx.handler = "traits";
    result = query.dispatch(ctx, {14,9});
    check(result.locals.at(0).value == 2 && result.locals.at(1).value == 1);
    for (size_t size = 0; size < v4.size(); ++size)
        reject([&] { Replay::decode(Bytes(v4.begin(), v4.begin() + size)); });
    sample.reserve.clear();
    reject([&] { Replay::decode(data.encode()); });
    pool.back().id = actor.id;
    reject([&] { Replay::decode(data.encode()); });
}

void triggerMembership()
{
    AreaContext ctx;
    ctx.owner.id=17;
    ctx.owner.type=ScriptConst::OBJECT_TYPE_TRIGGER;
    ctx.handler="trigger";
    ctx.party={{9,"hero"},{12,"ally"}};
    AreaEvent event;
    event.type=ScriptConst::EVENT_TYPE_ENTER;
    event.objects={9,12};
    test::Program script;
    script.self().eventArg(0).call(39,2).record("hero")
        .self().eventArg(1).call(39,2).record("ally")
        .self().self().call(39,2).record("object")
        .self(false).eventArg(0).call(39,2).record("missing");
    reject([&] { script.run(ctx,event); });
    unsigned calls=0;
    ctx.inTrigger=[&](unsigned actor,unsigned trigger) {
        ++calls;
        check(trigger==17 && (actor==9 || actor==12));
        return actor==9;
    };
    const auto result=script.run(ctx,event);
    check(calls==2 && result.locals.size()==4 && result.locals[0].value==1 &&
          !result.locals[1].value && !result.locals[2].value && !result.locals[3].value);
}

void removedItemLocals()
{
    AreaContext ctx;
    ctx.owner.id = 9;
    ctx.handler = "item_event";
    AreaEvent removed{ScriptConst::EVENT_TYPE_INVENTORY_REMOVED,9};
    removed.objects = {32};
    test::Program read;
    read.text("flag").eventArg(0).call(63,2).record("flag")
        .integer(5).text("flag").eventArg(0).call(64,3)
        .text("flag").eventArg(0).call(63,2).record("after")
        .text("ref").eventArg(0).call(72,2).call(206,1).record("valid")
        .text("label").eventArg(0).call(69,2).call(96,1).record("size");
    reject([&] { read.run(ctx,removed); }); // No live directory to check.
    ScriptObject item;
    item.id = 32;
    item.locals.integers["flag"] = 7;
    bool exists = true;
    ctx.lookupObject = [&](unsigned id) { return exists && id == item.id ? &item : nullptr; };
    const auto live = read.run(ctx,removed);
    check(live.locals.size() == 5 && live.locals[0].value == 7 && live.locals[1].object == 32 &&
          live.locals[2].value == 5 && item.locals.integers.at("flag") == 7);
    exists = false;
    const auto gone = read.run(ctx,removed);
    check(gone.locals.size() == 4);
    for (const auto &op : gone.locals) check(op.object == 9 && op.value == 0);
    ctx.lookupObject = [&](unsigned) { return &ctx.owner; };
    reject([&] { read.run(ctx,removed); }); // Inconsistent directory entry.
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
    check(result->placeableStates == std::vector<std::pair<unsigned,int>>{{5,2}});
    check(result->locals[0].value == 25 && result->locals[1].value == 2);
    check(door.state == 1 && context.owner.locals.integers.empty());
    door.state = 2; // The action disappeared entirely while approaching.
    check(!rules.arrive(area, door, context, order, true));
    door.state = 0;
    context.owner.id = 9;
    check(!rules.arrive(area, door, context, order, false));

    // A group event is delivered to the area. The two object arguments
    // name independent doors, neither of which is the script owner.
    auto second = door;
    second.state = 1;
    second.record = 2;
    context.owner.id = context.area.id;
    context.owner.type = ScriptConst::OBJECT_TYPE_AREA;
    context.handler = "room";
    context.lookupPlaceable = [&](unsigned id) -> std::optional<Placeable> {
        if (id == 5) return rules.describePlaceable(area,door);
        if (id == 9) return rules.describePlaceable(area,second);
        return {};
    };
    AreaEvent event{1019,8};
    event.objects = {5,9};
    rules.placeableHealth["fixture"][1] = {10,50};
    rules.placeableTreasure["fixture"][1] = {3,12};
    const auto rewards = test::Program()
        .eventArg(0).call(818,1).record("rank")
        .eventArg(0).call(817,1).record("category")
        .eventArg(1).call(818,1).record("empty")
        .self().call(818,1).record("wrong").run(context,event);
    check(rewards.locals.size()==4 && rewards.locals[0].value==3 && rewards.locals[1].value==12 &&
          !rewards.locals[2].value && !rewards.locals[3].value);
    const auto traps = test::Program()
        .integer(1).eventArg(0).call(416,2)
        .integer(0).eventArg(0).call(416,2)
        .integer(2).eventArg(1).call(416,2)
        .integer(1).self().call(416,2).run(context,event);
    check(traps.trapDetections.size()==2 && !traps.trapDetections.at(5) &&
          traps.trapDetections.at(9)==2 && traps.placeableStates.empty());
    rules.placeableHealth["fixture"][2] = {0,20};
    ScriptObject alive,broken;
    alive.id=5;
    broken.id=9;
    alive.type=broken.type=ScriptConst::OBJECT_TYPE_PLACEABLE;
    context.lookupObject = [&](unsigned id) { return id==5 ? &alive : id==9 ? &broken : nullptr; };
    const auto health = test::Program()
        .eventArg(0).call(233,1).record("current")
        .eventArg(0).call(235,1).record("max")
        .eventArg(0).call(237,1).record("alive")
        .eventArg(1).call(237,1).record("dead")
        .self(false).call(233,1).record("missing")
        .self(false).call(237,1).record("invalid").run(context,event);
    check(health.locals.size() == 6 && health.locals[0].value == 10 && health.locals[1].value == 50 &&
          !health.locals[2].value && health.locals[3].value && health.locals[4].value == -1 &&
          !health.locals[5].value);
    context.lookupObject = {};
    rules.popupTexts["fixture"][1] = {710,{}};
    rules.popupTexts["fixture"][2] = {~0u,"37"};
    context.localized = [](unsigned id) { check(id == 710); return "24"; };
    const auto prompts = test::Program()
        .eventArg(0).call(356,1).call(51,1).record("localized")
        .eventArg(1).call(356,1).call(51,1).record("literal")
        .self(false).call(356,1).call(104,1).record("absent").run(context,event);
    check(prompts.locals.size() == 3 && prompts.locals[0].value == 24 &&
          prompts.locals[1].value == 37 && prompts.locals[2].value == 1);
    auto edits = test::Program()
        .eventArg(0).call(286,1).record("before")
        .integer(1).eventArg(0).call(287,2)
        .integer(1).eventArg(0).call(287,2)
        .integer(2).eventArg(1).call(287,2)
        .eventArg(1).call(677,1).record("disabled")
        .eventArg(0).call(286,1).record("first")
        .eventArg(1).call(286,1).record("second")
        .integer(-1).eventArg(0).call(287,2)
        .eventArg(0).call(286,1).record("fallback")
        .integer(2).self().call(287,2)
        .self().call(286,1).record("area")
        .self(false).call(286,1).record("invalid").run(context,event);
    check(!edits.state && !edits.interactive && door.state == 0 && second.state == 1);
    check(edits.placeableStates == std::vector<std::pair<unsigned,int>>{{5,1},{9,2},{5,0}});
    check(edits.interactionChanges == std::vector<std::pair<unsigned,bool>>{{9,false}});
    std::vector<int> reads;
    for (const auto &entry : edits.locals) reads.push_back(entry.value);
    check(reads == std::vector<int>{0,0,1,2,0,-1,-1});
}
} // namespace

void questLog()
{
    Plots data;
    auto add=[&](char id, const char *resource, const char *parent) -> Plot & {
        const std::string guid(32,id);
        auto &plot=data.definitions[guid];
        plot.guid=guid;
        plot.resource=resource;
        plot.parent=parent;
        plot.name=20;
        plot.entryType=1;
        plot.flags[0]={"start",0,100,false};
        plot.flags[1]={"later",0,101,false};
        plot.flags[2]={"silent",0,~0u,false};
        plot.flags[3]={"done",0,103,true};
        plot.flags[200]={"computed",0,104,false};
        return plot;
    };
    add('1',"main","a_group");
    add('2',"side","Main");
    add('3',"deeper","side");
    const std::string main(32,'1'), side(32,'2'), deeper(32,'3');

    const auto bytes=data.encode();
    const auto plots=Plots::decode(bytes);
    check(plots.encode()==bytes && plots.find(side)->parent=="Main");
    check(plots.find(main)->flags.at(3).endsQuest && plots.find(main)->flags.at(1).journal==101);
    // A pack without quest text keeps the old layout.
    auto plain=data;
    for (auto &[guid,plot] : plain.definitions) {
        plot.parent.clear();
        for (auto &[id,flag] : plot.flags) { flag.journal=~0u; flag.endsQuest=false; }
    }
    const auto legacy=plain.encode();
    check(legacy.size()<bytes.size() && std::equal(legacy.begin(),legacy.end(),bytes.begin()));
    for (std::size_t size=legacy.size()+1;size<bytes.size();++size)
        reject([&] { Plots::decode(Bytes(bytes.begin(),bytes.begin()+size)); });

    PlotState state;
    auto set=[&](const std::string &guid,int flag,bool previous=false,bool value=true) {
        state.apply({{guid,flag,0,previous,value}},&plots);
    };
    // Sub-quests wait, hidden, for their parent.
    set(deeper,0);
    set(side,0);
    check(state.quests.entries.size()==2 && state.quests.find(side)->orphan);
    set(main,2); // no journal text
    check(!state.quests.find(main));
    set(main,1);
    check(!state.quests.find(side)->orphan && state.quests.find(main)->flag==1);
    set(main,0); // text follows the order of events, not the flag number
    check(state.quests.find(main)->flag==0);
    set(main,200);
    check(state.quests.find(main)->flag==200 && !state.values.count({main,200}));
    set(main,1,true,true); // already set
    set(main,1,true,false); // cleared
    set("unknown",0);
    check(state.quests.find(main)->flag==200 && state.quests.entries.size()==3);
    set(deeper,1);
    check(state.quests.find(deeper)->flag==1);
    // Ending the main quest closes everything under it, for good.
    // A reference to an empty string neither creates nor rewrites a line.
    auto pruned=plots;
    pruned.dropEmptyJournal([](unsigned id) { return id!=101; });
    PlotState quiet;
    quiet.apply({{main,1,0,false,true}},&pruned);
    check(quiet.quests.entries.empty());
    quiet.apply({{main,0,0,false,true},{main,1,0,false,true}},&pruned);
    check(quiet.quests.find(main)->flag==0);
    set(main,3);
    check(state.quests.find(main)->completed && state.quests.find(side)->completed &&
          state.quests.find(deeper)->completed);
    set(main,0);
    check(state.quests.find(main)->flag==3 && state.quests.find(main)->completed);
}

int main(int argc, char **argv) try
{
    questLog();
    lists();
    scripts();
    areaScripts();
    effectScripts();
    triggerMembership();
    removedItemLocals();
    queuedUse();
    moduleScripts();
    worldMap();
    plotScripts();
    character();
    startup();
    if (argc > 1) bankIO(argv[1]);
    if (argc > 1) worksheetIO(argv[1]);
    return 0;
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
