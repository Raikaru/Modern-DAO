#include "test_program.h"
#include <cmath>
#include <cstdio>

namespace {
using namespace dao::vita::campaign;
using test::Program;
namespace tag = Scripting::ScriptType;
namespace op = Scripting::VMOpcode;
namespace aux = Scripting::VMAuxCode;

void check(bool ok, const char *why)
{
    if (!ok) throw std::runtime_error(why);
}
template<class F> void missing(F f)
{
    try { f(); } catch (const UnsupportedScript &) { return; }
    throw std::runtime_error("Expected a missing location binding");
}
void geometry()
{
    auto straight = ScriptLocation::placed(7,{3,4,5},0);
    check(straight.orientation == ScriptVector{0,1,0}, "Authored yaw");
    check(straight == ScriptLocation::rotated(7,{3,4,5},{0,0,0,1}), "Saved rotation");
    check(ScriptLocation::rotated(7,{},{.5f,.5f,.5f,.5f}).orientation == ScriptVector{0,0,1},
          "Saved pitch");
    check(!ScriptLocation{7}.valid(7) && straight.valid(7) && !straight.valid(8), "Area validity");
    auto heading = ScriptVector::fromAngle(90,true);
    check(std::abs(heading.x+1) < .00001f && std::abs(heading.angle(true)-90) < .0001f, "Script angle");
    check(ScriptVector{0,0,.00001f}.normalized() == ScriptVector{1,0,0}, "Short vector");
}
void scripts()
{
    AreaContext ctx;
    ctx.owner.id = ctx.controlled = 5;
    ctx.area.id = 7;
    ctx.handler = "position";
    AreaEvent event{1,2};
    event.objects = {6,7,8};
    missing([&] { Program().self().call(457,1).run(ctx,event); });
    ctx.location = [](unsigned id) -> std::optional<ScriptLocation> {
        if (id == 5) return ScriptLocation{7,{3,4,0},{0,-1,0}};
        if (id == 6) return ScriptLocation{7,{3,0,3},{},false};
        return std::nullopt;
    };
    auto test = [&](Program code) { return code.record("x").run(ctx,event).locals.at(0).value; };
    check(test(Program().text("hall").call(96,1)) == 4,"Sound tag length");
    auto equals = [&](Program code, float expected) {
        return test(code.scalar(expected).op(op::Equal,aux::FloatFloat));
    };
    check(test(Program().self().call(457,1).call(455,1)), "Saved location");
    check(!test(Program().self(false).call(457,1).call(455,1)), "Invalid object");
    check(!test(Program().op(op::ReserveSpace,tag::Location).call(455,1)), "Empty location");
    check(equals(Program().self().call(21,1).call(42,1),5), "Position");
    check(equals(Program().self().call(457,1).call(459,1).call(42,1),5), "Location position");
    check(equals(Program().self().call(656,1).call(42,1),1), "Orientation");
    check(equals(Program().eventArg(0).self().call(37,2),5), "Object distance");
    check(test(Program().eventArg(0).self().call(161,2).call(49,1)) == 323, "Signed 3D target angle");
    check(equals(Program().self(false).self().call(161,2),0), "Missing target angle");
    check(equals(Program().scalar(5).scalar(2).op(op::Div,aux::FloatFloat),2.5f) &&
          equals(Program().integer(5).scalar(2).op(op::Div,aux::IntFloat),2.5f) &&
          equals(Program().scalar(5).integer(2).op(op::Div,aux::FloatInt),2.5f), "Float division");
    missing([&] { Program().self().eventArg(0).call(161,2).run(ctx,event); });
    check(equals(Program().eventArg(0).call(457,1).self().call(457,1).call(38,2),5), "Location distance");
    check(equals(Program().self(false).self().call(37,2),-1), "Missing position");
    check(equals(Program().self().call(457,1).eventArg(2).self().call(457,1).call(462,2).call(38,2),-1),
          "Cross-area distance");
    check(equals(Program().scalar(0).scalar(0).scalar(0).scalar(0).eventArg(1).call(454,3).call(463,1),0),
          "Created location");
    check(equals(Program().scalar(0).eventArg(0).call(457,1).call(658,2).call(463,1),0), "Restored heading");
    check(test(Program().self().call(457,1).self().call(457,1).op(op::Equal,aux::EngineStructure+1)),
          "Location equality");
    check(test(Program().op(op::ReserveSpace,tag::EngineStructureArray+1).call(708,1)) == 0,
          "Location array size");
    check(test(Program().op(op::ReserveSpace,tag::EngineStructureArray+1).self().call(457,1)
                  .writeIndex(0).readIndex(0).call(455,1)), "Location array entry");
    check(test(Program().scalar(0).scalar(1).scalar(2).call(41,3).call(43,1).call(40,1)),
          "Planar vector normalization command");
    check(equals(Program().scalar(0).scalar(0).scalar(0).self().call(457,1).call(465,2)
                  .call(464,1).call(42,1),1), "Setter normalization");
    missing([&] { Program().eventArg(0).call(457,1).call(463,1).run(ctx,event); });
    const auto requests = Program().text("cue").call(484,1).text("cue").call(485,1)
                             .integer(-1).text("wind").call(487,2)
                             .integer(5).text("hall").call(488,2).run(ctx,event).audio;
    check(requests.size() == 2 && requests[0].tag == "wind" && requests[0].area == 7 &&
          requests[0].value == 1 && requests[1].kind == AreaAudioChange::Kind::musicVolume &&
          requests[1].value == 5, "Area audio requests");
    ctx.controlled = ~0u;
    check(Program().integer(1).text("wind").call(487,2).run(ctx,event).audio.empty(), "No controlled actor");
}
} // namespace

int main() try
{
    geometry();
    scripts();
    return 0;
} catch (const std::exception &e) {
    std::fprintf(stderr,"%s\n",e.what());
    return 1;
}
