#include "dialog.h"
#include "area.h"
#include "party.h"
#include "test_program.h"
#include "Game/ScriptConstants.h"
#include "Scripting/VMOpcodes.h"

#include <cstdio>
#include <stdexcept>

namespace {
using namespace dao::vita::campaign;
void check(bool ok)
{
    if (!ok) throw std::runtime_error("Conversation test failed");
}
template<class F> void rejected(F work)
{
    try { work(); }
    catch (const std::exception &) { return; }
    throw std::runtime_error("Expected rejection");
}

struct Host final : DialogHost {
    std::set<unsigned> history;
    std::vector<int> trace;
    bool hasText(unsigned id) const override { return id != ~0u; }
    bool seen(unsigned id) const override { return history.count(id); }
    void markSeen(unsigned id) override { history.insert(id); }
    bool condition(const DialogAction &gate, bool) override
    {
        trace.push_back(gate.parameter);
        return gate.value;
    }
    void action(const DialogAction &action, bool) override { trace.push_back(action.parameter); }
    void activate(std::string_view actor, bool active) override
    {
        check(actor == "observer");
        trace.push_back(active ? 100 : 101);
    }
};

void branches()
{
    Dialog graph;
    graph.starts = {0,1,5};
    graph.lines.resize(7);
    auto &lines = graph.lines;
    lines[0].condition = {"deny", {}, 10, -1, false};
    lines[1].text = 1;
    lines[1].visibility = 2;
    lines[1].children = {2,3,4};
    lines[1].switches = {{"observer",1},{"observer",4}};
    lines[1].action = {"enter", {}, 11};
    lines[2].reply = lines[3].reply = lines[4].reply = true;
    lines[2].children = {0}; // suppressed empty reply
    lines[3].text = 3;
    lines[3].condition = {"allow", {}, 12, -1, true};
    lines[3].action = {"take", {}, 14};
    lines[3].children = {1,5};
    lines[4].text = 4;
    lines[4].condition = {"deny", {}, 13, -1, false};
    lines[5].skip = true;
    lines[5].text = 5;
    lines[5].visibility = 1;
    lines[5].action = {"silent", {}, 15};
    lines[5].children = {5,6};
    lines[6].cut = true;
    lines[6].noVoice = true;
    graph.end = {"end", {}, 16};
    const auto encoded = graph.encode();
    auto data = std::make_shared<Dialog>(Dialog::decode(encoded));
    check(data->encode() == encoded);
    for (std::size_t n = 0; n < encoded.size(); ++n)
        rejected([&] { Dialog::decode({encoded.begin(), encoded.begin() + n}); });
    graph.starts.push_back(30);
    rejected([&] { Dialog::decode(graph.encode()); });
    graph.starts.pop_back();
    lines[1].children.push_back(30);
    rejected([&] { Dialog::decode(graph.encode()); });

    Host host;
    Conversation conversation(data);
    conversation.begin(host);
    check(conversation.current() == 1 && conversation.choices() == std::vector<unsigned>{3});
    check((host.trace == std::vector<int>{10,100,11,12,13}));
    rejected([&] { conversation.choose(host, 2); });
    rejected([&] { conversation.choose(host, 4); });
    rejected([&] { conversation.choose(host, Conversation::proceed); });
    check(conversation.current() == 1 && host.seen(1));
    conversation.choose(host, 3);
    check(conversation.current() == 6 && conversation.waitsForInput());
    check((host.trace == std::vector<int>{10,100,11,12,13,101,14,15}));
    conversation.choose(host, Conversation::proceed);
    conversation.finish(host);
    check(conversation.ended() && host.trace.size() == 9 && host.trace.back() == 16);
    rejected([&] { conversation.begin(host); });
    rejected([&] { conversation.choose(host, 3); });
    Conversation repeat(data);
    repeat.begin(host);
    check(repeat.current() == 6);
    Conversation overrideLine(data);
    overrideLine.begin(host, 1);
    check(overrideLine.current() == 1);
}

void fallback(bool ambient)
{
    auto graph = std::make_shared<Dialog>();
    graph->starts = {0};
    graph->lines.resize(3);
    auto &lines = graph->lines;
    lines[0].text = 0;
    lines[0].ambient = lines[2].ambient = ambient;
    lines[0].children = {1};
    lines[1].reply = true;
    lines[1].children = {2};
    lines[1].action = {"onEmpty", {}, 1};
    lines[2].text = 2;
    Host host;
    Conversation play(graph);
    play.begin(host);
    check(play.ambient() == ambient && play.current() == 0);
    check(play.choices() == std::vector<unsigned>{Conversation::proceed});
    play.choose(host, Conversation::proceed);
    check(play.current() == 2 && host.trace == std::vector<int>{1});
    play.choose(host, Conversation::proceed);
    check(play.ended());
}

void silentLoop()
{
    auto graph = std::make_shared<Dialog>();
    graph->starts = {0};
    graph->lines.resize(1);
    graph->lines[0].children = {0};
    graph->lines[0].action = {"loop", {}, 1};
    Host host;
    Conversation play(graph);
    play.begin(host);
    check(play.ended() && host.trace.size() <= 1000 && !host.trace.empty());
}

void scriptedTurn()
{
    namespace op = Scripting::VMOpcode;
    namespace tag = Scripting::ScriptType;
    Scripts scripts;
    auto add = [&](const char *name, std::initializer_list<std::uint8_t> body) {
        std::vector<std::uint8_t> bytes{'N','C','S',' ','V','1','.','0','B',0,0,0,0};
        bytes.insert(bytes.end(), body);
        bytes[12] = std::uint8_t(bytes.size());
        scripts.add(name, std::move(bytes));
    };
    add("parameter", {op::Action,0,1,187,0, op::Return,0});
    add("ambient", {op::Action,0,1,88,0, op::Return,0});
    add("set", {
        op::Const,tag::Int,0,0,0,0, op::Const,tag::Int,0,0,0,1, op::Const,tag::Int,0,0,0,2,
        op::Const,tag::String,0,1,'g', op::Const,tag::Object,0,0,0,0,
        op::Action,0,2,149,5, op::Return,0});
    add("nested", {
        op::Action,0,0,108,0, op::Action,0,0,111,1,
        op::Const,tag::String,0,1,'e', op::Const,tag::Object,0,0,0,0,
        op::Action,0,0,64,3, op::Return,0});
    add("missing", {op::Action,0,255,255,0, op::Return,0});
    Plots plots;
    auto &plot = plots.definitions["g"];
    plot.guid = "g";
    plot.script = "nested";
    plot.flags[1] = {};
    plot.flags[2] = {};
    plot.flags[129] = {};
    PlotState live;
    AreaContext context;
    context.owner.id = 97;
    context.owner.type = ScriptConst::OBJECT_TYPE_CREATURE;
    context.party = {{1,"hero"}, {2,"friend"}};
    context.controlled = context.leader = 1;
    ScriptObject hero;
    hero.id = context.controlled;
    hero.type = ScriptConst::OBJECT_TYPE_CREATURE;
    context.lookupObject = [&](unsigned id) { return id == hero.id ? &hero : nullptr; };
    context.plots = &plots;
    context.livePlots = &live;
    auto graph = std::make_shared<Dialog>();
    graph->starts = {0,1};
    graph->lines.resize(5);
    auto &lines = graph->lines;
    lines[0].condition = {"parameter","g",0,1,false};
    lines[1].condition = {"parameter","g",1,1,false};
    lines[1].action = {"set","g",0,1,true};
    lines[1].visibility = 2;
    lines[1].text = 11;
    lines[1].children = {2,3};
    lines[1].switches = {{"friend",1},{"friend",4}};
    lines[2].reply = true;
    lines[2].text = 12;
    lines[2].condition = {{},"g",0,2,true};
    lines[2].action = {{},"g",0,1,false};
    lines[2].children = {4};
    lines[3].reply = true;
    lines[3].text = 13;
    lines[3].action = {"missing",{},0};
    lines[4].ambient = true;
    lines[4].text = 14;
    lines[4].condition = {"ambient","g",0,1,false};
    graph->end = {{},"g",0,129,true};
    Conversation cursor(graph);
    std::set<unsigned> history;
    DialogTurn turn;
    turn.history = &history;
    turn.hasText = [](unsigned id) { return id != ~0u; };
    auto effects = scripts.converse(context, cursor, turn);
    check(cursor.current() == 1 && cursor.choices().size() == 2);
    check(effects.plotReads == 3 && effects.plotScripts == 4 && effects.plotChanges.size() == 2);
    check(effects.actorSwitches.size() == 1 && effects.actorSwitches.front().active);
    check(effects.locals.size() == 4 && effects.locals[2].object == context.controlled &&
          effects.locals[2].value == 27 && effects.locals[3].value == 28);
    check(effects.seenLines == std::vector<unsigned>{11} && history.empty() && live.values.empty());
    live.apply(effects.plotChanges);
    history.insert(11);
    check(live.values.size() == 2 && live.values.at({"g",1}) && live.values.at({"g",2}));
    turn.kind = DialogTurn::Kind::choose;
    turn.reply = 3;
    rejected([&] { scripts.converse(context, cursor, turn); });
    check(cursor.current() == 1 && cursor.choices().size() == 2);
    turn.reply = 2;
    effects = scripts.converse(context, cursor, turn);
    check(cursor.current() == 4 && cursor.ambient() && effects.plotChanges.size() == 1);
    check(effects.plotChanges.front().previous && !effects.plotChanges.front().value);
    check(effects.actorSwitches.size() == 1 && !effects.actorSwitches.front().active);
    live.apply(effects.plotChanges);
    turn.reply = Conversation::proceed;
    effects = scripts.converse(context, cursor, turn);
    check(cursor.ended() && effects.plotScripts == 1 && effects.plotChanges.size() == 1);
    live.apply(effects.plotChanges);
    check(live.values.size() == 2 && !live.values.at({"g",1}));
    DialogNearest nearest = [](unsigned id, auto name, bool inactive) {
        check(id == 97 && name == "other" && inactive);
        return 55u;
    };
    check(dialogActor(context, "OWNER", false, {}) == 97);
    check(dialogActor(context, "PLAYER", false, {}) == 1);
    check(dialogActor(context, "HENCH:friend", false, {}) == 2);
    check(dialogActor(context, "HENCH_IDX1", false, {}) == 2);
    check(dialogActor(context, "ot-her", true, nearest) == 55);
    check(dialogSpeaker(context, lines[1], {}) == 97 && dialogListener(context, lines[1], 7, {}) == 7);
}

void mixedText()
{
    namespace op = Scripting::VMOpcode;
    namespace tag = Scripting::ScriptType;
    namespace aux = Scripting::VMAuxCode;
    auto run = [&](unsigned first, unsigned second, unsigned compare) {
        std::vector<std::uint8_t> code{'N','C','S',' ','V','1','.','0','B',0,0,0,0,
            op::Const,std::uint8_t(first),0,2,'T','a',
            op::Const,std::uint8_t(second),0,2,'t','A',
            std::uint8_t(compare),aux::StringString,
            op::Const,tag::String,0,1,'a',op::Const,tag::Object,0,0,0,0,
            op::Action,0,0,64,3,op::Return,0};
        code[12] = std::uint8_t(code.size());
        Scripts scripts;
        scripts.add("compare", std::move(code));
        AreaContext context;
        context.owner.id = 80;
        context.handler = "compare";
        return scripts.dispatch(context, {}).locals.at(0).value;
    };
    check(!run(tag::Resource, tag::String, op::NotEqual));
    check(run(tag::String, tag::Resource, op::Equal));
    rejected([&] { run(tag::Resource, tag::Int, op::NotEqual); });
    rejected([&] { run(tag::Int, tag::String, op::Equal); });
}

void approvalTurn()
{
    using test::Program;
    Scripts scripts;
    scripts.add("reward",Program().integer(7).self().call(324,2).bytes());
    scripts.add("reject",Program().integer(4).self().call(324,2).call(65535,0).bytes());
    scripts.add("approved",Program().self().call(622,1).bytes());
    Inventory saved;
    saved.approvals[9] = {};
    Progression live;
    AreaContext context;
    context.owner.id = 9;
    context.owner.type = ScriptConst::OBJECT_TYPE_CREATURE;
    context.inventory = &saved;
    context.progression = &live;
    auto graph = std::make_shared<Dialog>();
    graph->starts = {0};
    graph->lines.resize(5);
    auto &lines = graph->lines;
    for (unsigned i = 0; i < lines.size(); ++i) lines[i].text = i+1;
    lines[0].children = {1,2};
    lines[1].reply = lines[2].reply = true;
    lines[1].action.script = "reward";
    lines[2].action.script = "reject";
    lines[1].children = lines[2].children = {3,4};
    lines[3].condition.script = "approved";
    Conversation cursor(graph);
    DialogTurn turn;
    std::set<unsigned> history;
    turn.history = &history;
    turn.hasText = [](unsigned) { return true; };
    scripts.converse(context,cursor,turn);
    check(cursor.current()==0 && cursor.choices().size()==2);
    turn.kind = DialogTurn::Kind::choose;
    turn.reply = 2;
    rejected([&] { scripts.converse(context,cursor,turn); });
    check(cursor.current()==0 && live.approvalChanges.empty());
    turn.reply = 1;
    const auto chosen = scripts.converse(context,cursor,turn);
    check(cursor.current()==3 && chosen.approvalChanges.at(9)->level==7);
    live.apply(chosen);
    check(live.approvalChanges.at(9)->level==7 && !saved.approvals.at(9).level);
}

void storyFeedback()
{
    namespace op = Scripting::VMOpcode;
    namespace tag = Scripting::ScriptType;
    std::vector<std::uint8_t> code{'N','C','S',' ','V','1','.','0','B',0,0,0,0,
        op::Const,tag::String,0,1,'x', op::Action,0,3,60,1,
        op::Const,tag::Object,0,0,0,0, op::Action,0,2,239,2,
        op::Const,tag::Int,0,0,0,7, op::Action,0,0,48,1,
        op::Const,tag::Int,0,0,0,4, op::Const,tag::Int,0,0,0,3,
        op::Const,tag::Int,0,0,0,2, op::Const,tag::Int,0,0,0,1,
        op::Const,tag::Int,0,0,0,9, op::Action,0,0,179,1, op::Action,0,0,102,3,
        op::Const,tag::Object,0,0,0,0, op::Action,0,2,232,5,
        op::Const,tag::String,0,1,'v', op::Const,tag::Int,0,0,0,3,
        op::Const,tag::Int,0,0,0,2, op::Const,tag::Int,0,0,0,1,
        op::Const,tag::Int,0,0,0,1, op::Action,0,2,87,5, op::Return,0};
    code[12] = std::uint8_t(code.size());
    Scripts scripts;
    scripts.add("feedback", std::move(code));
    AreaContext context;
    context.owner.id = 17;
    context.handler = "feedback";
    context.localized = [](unsigned id) { check(id == 9); return "x\xf0\x9f\x8c\x81z"; };
    auto result = scripts.dispatch(context, {});
    check(result.captures.empty() && result.plotGivers.size() == 1 &&
          result.plotGivers.front().first == 17 && !result.plotGivers.front().second);
    check(result.floating.size() == 1);
    const auto &message = result.floating.front();
    check(message.text == "\xf0\x9f\x8c\x81" && message.object == 17 &&
          message.duration == 7 && message.style == 3 && message.color == 4);
    context.controlled = 13;
    const auto hud = test::Program{}.integer(0xffffff).text("status").call(747,2)
        .integer(0x123456).text("portrait").self().call(770,3).run(context);
    check(hud.floating.size() == 2 && hud.floating[0].kind == FloatingText::Kind::status &&
          hud.floating[0].object == 13 && hud.floating[0].text == "status" &&
          hud.floating[0].color == 0xffffff && hud.floating[1].kind == FloatingText::Kind::portrait &&
          hud.floating[1].object == 17 && hud.floating[1].text == "portrait" &&
          hud.floating[1].color == 0x123456);
    const auto alerts = test::Program{}.text("north").call(723,1)
        .text("landmark").text("gate").call(723,2).run(context);
    check(alerts.floating.size()==2 && alerts.floating[0].kind==FloatingText::Kind::areaUnlocked &&
          alerts.floating[0].object==13 && alerts.floating[0].text=="north" && alerts.floating[0].icon.empty() &&
          alerts.floating[1].text=="gate" && alerts.floating[1].icon=="landmark" &&
          alerts.map.empty() && alerts.plotChanges.empty());
    context.autoScreenshots = true;
    AddInStatus record{true,true,false,true,true};
    context.addIn = [&](std::string_view key) { check(key == "x"); return record; };
    result = scripts.dispatch(context, {});
    check(!result.plotGivers.front().second && result.captures.size() == 1);
    const auto &capture = result.captures.front();
    check(capture.hideInterface && capture.event == "v" && capture.title == 1 &&
          capture.description == 2 && capture.category == 3);
    record.authorized = true;
    check(scripts.dispatch(context, {}).plotGivers.front().second);
    record.moduleMounted = false;
    check(!scripts.dispatch(context, {}).plotGivers.front().second);
}

void localizedInventory()
{
    namespace op = Scripting::VMOpcode;
    namespace tag = Scripting::ScriptType;
    std::vector<std::uint8_t> code{'N','C','S',' ','V','1','.','0','B',0,0,0,0,
        op::Const,tag::Int,0,0,0,5, op::Action,0,0,179,1,
        op::Const,tag::String,0,1,'s', op::Const,tag::Object,0,0,0,0, op::Action,0,0,70,3,
        op::Const,tag::Int,0,0,0,0, op::Const,tag::String,0,1,'z',
        op::Const,tag::String,0,1,'s', op::Const,tag::Object,0,0,0,0, op::Action,0,0,69,2,
        op::Action,0,0,103,3, op::Const,tag::String,0,1,'p',
        op::Const,tag::Object,0,0,0,0, op::Action,0,0,64,3,
        op::Const,tag::Int,0,0,0,7, op::Action,0,1,246,0, op::Action,0,0,252,2,
        op::Action,0,1,246,0, op::Const,tag::Int,0,0,0,3, op::Action,0,1,150,3,
        op::Action,0,1,246,0, op::Action,0,1,152,1,
        op::Const,tag::String,0,1,'g', op::Const,tag::Object,0,0,0,0, op::Action,0,0,64,3,
        op::Action,0,2,255,0, op::Return,0};
    code[12] = std::uint8_t(code.size());
    Scripts scripts;
    scripts.add("check", std::move(code));
    Snapshot snapshot;
    snapshot.party.resize(1);
    snapshot.party.front().id = 25;
    snapshot.party.front().abilities = {7};
    AreaContext context;
    bindParty(context, snapshot);
    context.handler = "check";
    context.owner.id = 31;
    const std::string sample = "a\xc3\xa9\xf0\x9f\x8c\x81z";
    context.localized = [&](unsigned id) { check(id == 5); return sample; };
    context.money = [&](unsigned id) { check(id == 25); return 11; };
    auto effects = scripts.dispatch(context, {});
    check(effects.strings.size() == 1 && effects.strings.front().value == sample);
    check(effects.locals.size() == 2 && effects.locals[0].value == 4 && effects.locals[1].value == 14);
    check(effects.moneyChanges.size() == 1 && effects.moneyChanges.front().notify);
    check(effects.floatSeed == 0x269ec3u);
    context.localized = [](unsigned) { return std::string("\xf0\x80"); };
    rejected([&] { scripts.dispatch(context, {}); });
}
} // namespace

int main() try
{
    branches();
    fallback(false);
    fallback(true);
    silentLoop();
    scriptedTurn();
    mixedText();
    approvalTurn();
    storyFeedback();
    localizedInventory();
    return 0;
} catch (const std::exception &e) {
    std::fprintf(stderr, "%s\n", e.what());
    return 1;
}
