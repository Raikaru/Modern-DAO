#include "test_program.h"
#include "Game/ScriptConstants.h"
#include "worksheet_writer.h"

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <limits>

namespace {
using namespace dao::vita::campaign;
using test::Program;

void check(bool ok, const char *why)
{
    if (!ok) throw std::runtime_error(why);
}

AreaContext source()
{
    AreaContext ctx;
    ctx.handler = "query";
    ctx.owner.id = 17;
    ctx.owner.type = ScriptConst::OBJECT_TYPE_CREATURE;
    ctx.controlled = ctx.hero = 17;
    ctx.party = {{17,"hero"}};
    ctx.gameMode = ScriptConst::GM_EXPLORE;
    return ctx;
}

void approval()
{
    auto ctx = source();
    Inventory saved;
    Progression progress;
    ctx.inventory = &saved;
    ctx.progression = &progress;
    std::vector<PoolMember> members{{{17,"hero"}},{{23,"follower"}}};
    ctx.pool = &members;
    AreaEvent event{1,17};
    event.objects = {23,24};
    auto empty = Program().integer(9).eventArg(0).call(324,2)
        .eventArg(0).call(622,1).record("initial").run(ctx,event);
    check(empty.locals[0].value == 0 && empty.approvalChanges.empty(),
          "New party members start without approval records");
    saved.approvals[23] = {90,~0u,"old description"};
    auto raised = Program().integer(1).eventArg(0).call(382,2)
        .eventArg(0).call(622,1).record("saved")
        .integer(1).integer(30).eventArg(0).call(324,3)
        .integer(312).eventArg(0).call(829,2)
        .eventArg(0).call(622,1).record("capped")
        .integer(1).integer(-5).eventArg(1).call(324,3).run(ctx,event);
    check(raised.locals[0].value == 90 && raised.locals[1].value == 100 &&
          raised.approvalNotices == std::vector<std::pair<unsigned,int>>{{23,30}} &&
          progress.approvalChanges.empty(),"Only pool members notify and saved levels survive re-enable");
    progress.apply(raised);
    const auto &updated = progress.approvalChanges.at(23);
    check(updated && updated->description == 312 && updated->literal.empty() && updated->level == 100,
          "A committed change replaces the saved descriptor");
    auto disabled = Program().integer(std::numeric_limits<int>::min()).eventArg(0).call(324,2)
        .eventArg(0).call(622,1).record("minimum").integer(0).eventArg(0).call(382,2)
        .eventArg(0).call(622,1).record("disabled").run(ctx,event);
    check(disabled.locals[0].value == -100 && disabled.locals[1].value == 0,
          "Approval clamps before an in-event disable");
    progress.apply(disabled);
    auto reset = Program().eventArg(0).call(622,1).record("cleared")
        .integer(1).eventArg(0).call(382,2)
        .integer(4).eventArg(0).call(324,2).run(ctx,event);
    check(reset.locals[0].value == 0 && reset.approvalChanges.at(23)->level == 4 &&
          reset.approvalChanges.at(23)->description == ~0u && saved.approvals.at(23).level == 90,
          "Disabled saved entries remain hidden and re-enable at zero");
}

void levels()
{
    auto ctx = source();
    Actor saved;
    saved.canLevelUp = false;
    saved.autoLevel = 2;
    ctx.savedActor = [&](unsigned id) -> const Actor * { return id == 17 ? &saved : nullptr; };
    std::array<float,3> points{0,0,2};
    ctx.property = [&](unsigned id, int prop, int mode) {
        check(id == 17 && mode == ScriptConst::PROPERTY_VALUE_TOTAL, "Point lookup");
        return points.at(unsigned(prop)-0x22);
    };
    Progression state;
    ctx.progression = &state;
    auto status = Program().self().call(384,1).record("auto")
                           .integer(0).self().call(760,2)
                           .self().call(633,1).record("can")
                           .integer(-9).self().call(385,2)
                           .self().call(384,1).record("new").run(ctx);
    check(status.locals.at(0).value == 2 && status.locals.at(1).value == 1 &&
          status.locals.at(2).value == -9 && status.levelChanges.size() == 2 &&
          status.levelChanges[0].state.notification && status.levelChanges[1].state.notification,
          "Unspent point state");
    check(state.levels.empty() && saved.autoLevel == 2, "Premature level mutation");
    state.apply(status);
    check(Program().self().call(760,1).run(ctx).levelChanges.empty(), "Duplicate notification");
    points = {0,0,0};
    auto clear = Program().self().call(760,1).self().call(633,1).record("can").run(ctx);
    check(clear.locals.at(0).value == 0 && !clear.levelChanges.at(0).state.notification,
          "Level-up clear");
    state.apply(clear);
    points = {1,0,0};
    ctx.party.clear();
    auto npc = Program().self().call(760,1).run(ctx);
    check(npc.levelChanges.at(0).state.canLevelUp == true && !npc.levelChanges.at(0).state.notification,
          "NPC notification");
    auto missing = Program().self(false).call(633,1).record("invalid")
                            .self(false).call(760,1).run(ctx);
    check(!missing.locals.at(0).value && missing.levelChanges.empty(), "Missing actor state");
}

void groups()
{
    auto ctx = source();
    std::vector<PoolMember> pool{{{17,"hero"},1,true},{{33,"reserve"},2,false}};
    ctx.pool = &pool;
    Progression state;
    ctx.progression = &state;
    Hostility hostility;
    hostility.set(1,3,1);
    ctx.hostility = &hostility;
    ctx.groupMember = [](unsigned id) { return GroupMember{id == 17 ? 1u : 3u}; };
    AreaEvent event{1,17};
    event.objects = {33};
    auto changed = Program()
        .eventArg(0).call(129,1).record("reserve")
        .self().eventArg(0).call(468,2).record("initial")
        .integer(0).self().call(471,2)
        .self().eventArg(0).call(468,2).record("neutral")
        .self().call(669,1)
        .self().eventArg(0).call(468,2).record("reset")
        .integer(3).self().call(470,2)
        .self().call(469,1).record("new")
        .self().eventArg(0).call(468,2).record("same")
        .run(ctx,event);
    check(changed.locals.at(0).value == 0 && changed.locals.at(1).value == 1 &&
          changed.locals.at(2).value == 0 && changed.locals.at(3).value == 1 &&
          changed.locals.at(4).value == 3 && changed.locals.at(5).value == 0 &&
          changed.memberships.size() == 3, "Membership visibility");
    state.apply(changed);
    auto later = Program().self().call(469,1).record("new")
                          .integer(3).self().call(470,2)
                          .self(false).call(469,1).record("invalid").run(ctx);
    check(later.memberships.empty() && later.locals.at(0).value == 3 &&
          later.locals.at(1).value == -1 && ctx.groupMember(17).group == 1,
          "Preserved membership state");
    auto cleared = Program().integer(1).self().call(538,2).record("hard")
                            .integer(2).self().call(538,2).record("soft")
                            .integer(1).self(false).call(538,2).record("invalid").run(ctx);
    check(cleared.clearCommands == std::vector<std::pair<unsigned,bool>>{{17,true},{17,false}} &&
          cleared.locals.at(0).value && cleared.locals.at(1).value && !cleared.locals.at(2).value,
          "Command clear flags");
}

void tutorial()
{
    auto ctx = source();
    Scripts rules;
    rules.add("query",Program().integer(32).call(842,1)
                               .call(108,0).call(111,1).record("restored").bytes());
    rules.add("genev_tutorial",Program().call(108,0).call(111,1).record("type")
                                        .integer(0).call(108,0).call(113,2).record("mode")
                                        .call(108,0).call(126,1).call(500,1).record("player")
                                        .integer(9).integer(42).integer(5).call(843,3)
                                        .integer(8).integer(22).call(848,2)
                                        .scalar(0.25f).call(849,1).bytes());
    auto first = rules.dispatch(ctx,{20,1});
    check(first.scripts == 2 && first.training && first.training->mode == 32 &&
          first.trainingUpdates.size() == 3 && first.trainingUpdates.front().paused == true &&
          first.trainingUpdates[1].clearHighlights && first.training->step == 5 &&
          first.trainingUpdates.back().highlight == std::make_pair(22,8) &&
          first.cameraZoomTarget == -.5f &&
          first.training->accepts(42,0) && first.training->accepts(42,9) &&
          !first.training->accepts(42,7) && !first.training->accepts(40,9) &&
          first.locals.at(0).value == ScriptConst::EVENT_TYPE_TRAINING_BEGIN &&
          first.locals.at(1).value == 32 && first.locals.at(2).value == 1 &&
          first.locals.at(3).value == 20,
          "Nested tutorial event with fresh settings");
    Progression state;
    state.apply(first);
    ctx.progression = &state;
    auto repeated = rules.dispatch(ctx,{20,1});
    check(!repeated.training && repeated.scripts == 1, "Repeated tutorial mode");
    auto exit = Program().integer(0).call(842,1).run(ctx);
    check(exit.training->mode == 0 && exit.training->step == 0 && exit.training->completed == 0x80000000u &&
          exit.trainingUpdates.front().paused == false && exit.trainingUpdates.front().clearHighlights,
          "Complete tutorial mode 32");
    state.apply(exit);
    check(!rules.dispatch(ctx,{20,1}).training, "Completed tutorial was reopened");
    state.training.completed = 0;
    state.training.showTutorials = false;
    check(!rules.dispatch(ctx,{20,1}).training, "Disabled tutorials ran");
    state.training.showTutorials = true;
    check(!Program().integer(33).call(842,1).run(ctx).training, "Unsupported training mode ran");
    state.training.mode = 2;
    ctx.gameMode = ScriptConst::GM_CHARGEN;
    auto stop = Program().integer(0).call(842,1).run(ctx);
    check(stop.trainingUpdates.front().clearPreviousPause && !stop.trainingUpdates.front().paused,
          "Character generation pause restoration");
}

void achievements()
{
    worksheet::Book book;
    book[0x10c] = {"Awards",{{worksheetHash("id"),false},{0xbb263395,true},{0xe43d219b,false}},
                  {{2,{2u,"score",3u}},{4,{4u,"quest",1u}},{7,{7u,"story",1u}}}};
    const auto bytes = worksheet::encode(book);
    const auto suffix = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const auto path = std::filesystem::temp_directory_path()/("dao-achievements-"+suffix+".dvg");
    struct Clean {
        std::filesystem::path name;
        ~Clean() { std::error_code ec; std::filesystem::remove(name,ec); }
    } clean{path};
    {
        std::ofstream file(path,std::ios::binary);
        check(bool(file.write(reinterpret_cast<const char *>(bytes.data()),std::streamsize(bytes.size()))),
              "Achievement worksheet fixture");
    }
    Worksheets tables(path.string());
    Progression state;
    auto ctx = source();
    ctx.progression = &state;
    ctx.worksheets = &tables;
    auto changes = Program()
        .integer(2).call(603,1).record("before")
        .integer(2).integer(2).call(617,2).record("partial")
        .integer(2).call(618,1).record("count")
        .integer(4).integer(2).call(617,2).record("award")
        .text("score").call(629,1).record("after")
        .integer(4).call(616,1).text("story").call(638,1)
        .integer(401).call(616,1).run(ctx);
    check(state.achievements.empty() && changes.achievements.size() == 3 &&
          !changes.locals.at(0).value && !changes.locals.at(1).value &&
          changes.locals.at(2).value == 2 && changes.locals.at(3).value && changes.locals.at(4).value,
          "Staged achievement threshold, identifier and name");
    state.apply(changes);
    auto again = Program().integer(1).integer(2).call(617,2).record("again")
        .integer(2).call(618,1).record("final").text("quest").call(629,1).record("quest")
        .integer(7).call(603,1).record("story").text("Quest").call(629,1).record("case").run(ctx);
    check(!again.locals.at(0).value && again.locals.at(1).value == 3 &&
          again.locals.at(2).value && again.locals.at(3).value && !again.locals.at(4).value,
          "Achievement increments cap at the threshold without repeat awards");
}

void storyEvents()
{
    auto ctx = source();
    Progression state;
    ctx.progression = &state;
    ctx.worldSeconds = 153;
    auto turn = Program().integer(-1).call(837,1).integer(43).call(837,1)
                         .integer(0).call(837,1).integer(43).call(837,1).run(ctx);
    check(state.story.empty() && turn.story.size()==2 && turn.captures.empty(),
          "Positive story entries stage independently of screenshots");
    state.apply(turn);
    ctx.worldSeconds = 181;
    state.apply(Program().integer(51).call(837,1).run(ctx));
    check(state.story.size()==3 && state.story.at(0).id==43 && state.story[1].id==43 &&
          state.story[1].playSeconds==153 && state.story[2].id==51 &&
          state.story[2].playSeconds==181,"Story log preserves order, duplicates and playing time");
}

void exploration()
{
    auto ctx = source();
    ctx.area.id = 61;
    ctx.location = [](unsigned id) -> std::optional<ScriptLocation> {
        if (id == 17) return ScriptLocation{62,{},{1,0,0}};
        return std::nullopt;
    };
    Progression state;
    ctx.progression = &state;
    auto change = Program().call(332,0).integer(0).self().call(805,2).run(ctx);
    check(state.exploredAreas.empty() && state.lookAtEnabled.empty() && change.clearCommands.empty(),
          "Reveal and look-at updates are staged without interrupting orders");
    state.apply(change);
    check(state.exploredAreas == std::set<unsigned>{62} && !state.lookAtEnabled.at(17),
          "Reveal the controlled creature's current map and reset actor gaze");
    ctx.controlled = ~0u;
    auto reset = Program().call(332,0).integer(-1).self().call(805,2).self(false).call(805,1).run(ctx);
    state.apply(reset);
    check(!reset.revealArea && state.lookAtEnabled.size() == 1 && state.lookAtEnabled.at(17),
          "Missing controlled actor and gaze target do not alter map exploration");
}

void conversions()
{
    const auto powers=Program().scalar(3).scalar(2).call(35,2).text("power").self().call(67,3)
        .scalar(-1).scalar(0).call(35,2).text("singular").self().call(67,3)
        .scalar(-1).scalar(2).call(35,2).text("fraction").self().call(67,3).run(source());
    check(powers.reals.size()==3 && powers.reals[0].value==8 && powers.reals[1].value==0 &&
          powers.reals[2].value==.5f,"Power argument order and zero handling");
    auto folded=Program().text("Az-_01.B").call(98,1).text("lower").self().call(70,3)
        .text("Az-_01.b").call(97,1).text("upper").self().call(70,3)
        .text("").call(98,1).text("empty").self().call(70,3).run(source());
    check(folded.strings.at(0).value=="az-_01.b" && folded.strings.at(1).value=="AZ-_01.B" &&
          folded.strings.at(2).value.empty(),"Script ASCII conversion and punctuation");
    auto sides = Program().integer(3).text("guard01").call(99,2).text("end").self().call(70,3)
        .integer(3).text("guard01").call(100,2).text("start").self().call(70,3)
        .integer(0).text("abc").call(99,2).text("zero").self().call(70,3)
        .integer(10).text("abc").call(99,2).text("long").self().call(70,3)
        .integer(-1).text("abc").call(99,2).text("negative").self().call(70,3).run(source());
    check(sides.strings.at(0).value == "d01" && sides.strings.at(1).value == "gua" &&
          sides.strings.at(2).value.empty() && sides.strings.at(3).value == "abc" &&
          sides.strings.at(4).value == "abc", "StringRight and StringLeft clamp unsigned counts");
    auto magnitude = Program{}.scalar(-2.5f).call(27,1).text("x").self().call(67,3).run(source());
    check(magnitude.reals.at(0).value == 2.5f, "Floating-point absolute value");
    auto hex = Program{}.integer(-1).call(57,1).text("a").self().call(70,3)
                        .integer(26).call(57,1).text("b").self().call(70,3).run(source());
    check(hex.strings.at(0).value == "0xffffffff" && hex.strings.at(1).value == "0x0000001a",
          "IntToHexString uses eight lower-case hexadecimal digits");
    auto out = Program().text(" -0x12extra").call(51,1).record("hex")
                        .text("0179").call(58,1).record("octal")
                        .text("2147483648").call(51,1).record("high")
                        .text("-2147483649").call(51,1).record("low")
                        .text("none").call(51,1).record("none").run(source());
    check(out.locals.at(0).value == -302 && out.locals.at(1).value == 15 &&
          out.locals.at(2).value == std::numeric_limits<int>::max() &&
          out.locals.at(3).value == std::numeric_limits<int>::min() &&
          out.locals.at(4).value == 0, "WideToLongSigned conversion");
}
} // namespace

int main() try
{
    levels();
    approval();
    groups();
    tutorial();
    achievements();
    storyEvents();
    exploration();
    conversions();
    return 0;
} catch (const std::exception &e) {
    std::fprintf(stderr,"%s\n",e.what());
    return 1;
}
