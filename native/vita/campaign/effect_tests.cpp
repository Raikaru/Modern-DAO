#include "area.h"
#include "catalog.h"
#include "pages.h"
#include "Game/ScriptConstants.h"
#include "Scripting/VMOpcodes.h"

#include <cstdio>
#include <cstring>
#include <stdexcept>

namespace {
using namespace dao::vita::campaign;
using Bytes = std::vector<std::uint8_t>;
namespace op = Scripting::VMOpcode;
namespace tag = Scripting::ScriptType;

void check(bool ok, const char *message)
{
    if (!ok) throw std::runtime_error(message);
}

template<class F> void reject(F f)
{
    try { f(); } catch (const std::exception &) { return; }
    throw std::runtime_error("Expected rejection of malformed effect data");
}

int evaluate(const AreaContext &context, std::initializer_list<std::uint8_t> program)
{
    Bytes code{'N','C','S',' ','V','1','.','0','B',0,0,0,0};
    code.insert(code.end(),program);
    code.insert(code.end(), {op::Const,tag::String,0,1,'x', op::Const,tag::Object,0,0,0,0,
                             op::Action,0,0,64,3, op::Return,0});
    check(code.size() < 256,"Oversized test program");
    code[12] = std::uint8_t(code.size());
    Scripts scripts;
    scripts.add("effects",code);
    auto out = scripts.dispatch(context, {1,2});
    check(out.locals.size() == 1 && out.applications.empty() && !out.nextEffectId,
          "Effect query changed simulation state");
    return out.locals.front().value;
}

void synthetic()
{
    ActiveEffects state;
    state.area = 9;
    ScriptEffect effect;
    effect.id = 20;
    effect.type = 17;
    effect.ability = 12;
    effect.creator = 18;
    effect.durationType = 3;
    auto &list = state.byOwner[18];
    list.push_back(effect);
    effect.id = 21;
    effect.invalid = true;
    list.push_back(effect);
    effect.id = 22;
    effect.invalid = false;
    effect.ability = 13;
    list.push_back(effect);
    effect.id = 25;
    state.byOwner[9].push_back(effect);
    effect.id = 27;
    state.byOwner[16].push_back(effect);
    AreaContext input;
    input.owner.id = 18;
    input.owner.type = ScriptConst::OBJECT_TYPE_CREATURE;
    input.area.id = state.area;
    input.handler = "effects";
    input.effects = &state;
    input.effectOwners = [](unsigned creator) {
        check(creator == 18, "Incorrect creator");
        return std::vector<unsigned>{16,18,9};
    };
    // GetEffects counts valid effects, treats an ability of -1 as a wildcard,
    // and preserves order when reading an indexed value out of the VM array.
    check(evaluate(input, {
        op::Const,tag::Int,255,255,255,255, op::Const,tag::Int,0,0,0,17,
        op::Const,tag::Object,0,0,0,0, op::Action,0,2,200,3,
        op::Action,0,2,196,1}) == 2, "Effect count");
    check(evaluate(input, {
        op::Const,tag::Int,0,0,0,0, op::Const,tag::Int,0,0,0,0,
        op::Const,tag::Object,0,0,0,0, op::Action,0,2,200,3,
        op::Const,tag::Int,0,0,0,1, op::ReadArray,0,255,255,255,248,0,4,
        op::Action,0,2,102,1}) == 22, "Effect order");
    check(evaluate(input, {
        op::Const,tag::Int,0,0,0,20, op::Const,tag::Int,0,0,0,3,
        op::Const,tag::Object,0,0,0,0, op::Const,tag::Int,0,0,0,12,
        op::Const,tag::Int,0,0,0,17, op::Const,tag::Object,0,0,0,0,
        op::Action,0,0,177,6}) == 1, "Complete effect filter");
    check(evaluate(input, {
        op::Const,tag::Int,0,0,0,21, op::Const,tag::Int,0,0,0,3,
        op::Const,tag::Object,0,0,0,0, op::Const,tag::Int,0,0,0,12,
        op::Const,tag::Int,0,0,0,17, op::Const,tag::Object,0,0,0,0,
        op::Action,0,0,177,6}) == 0, "Invalid effect matched");
    check(evaluate(input, {
        op::Const,tag::Int,0,0,0,17, op::Const,tag::Int,0,0,0,13,
        op::Const,tag::Object,0,0,0,0, op::Action,0,2,201,3,
        op::Const,tag::Int,0,0,0,0, op::ReadArray,0,255,255,255,248,0,4,
        op::Action,0,2,102,1}) == 27, "Creator area order");
    check(evaluate(input, {
        op::Const,tag::Int,255,255,255,255, op::Const,tag::Object,0,0,0,0,
        op::Action,0,2,201,2, op::Action,0,2,196,1}) == 0, "Creator ability of -1");
    check(evaluate(input, {
        op::ReserveSpace,tag::EngineStructureArray+3, op::Action,0,2,196,1}) == 0, "New effect array");
    input.effects = nullptr;
    reject([&] { evaluate(input, {
        op::Const,tag::Int,0,0,0,0, op::Const,tag::Int,0,0,0,0, op::Const,tag::Object,0,0,0,0,
        op::Action,0,0,177,3}); });
}

void installed(const char *path, const char *party)
{
    auto file = std::make_unique<detail::Pages>(party);
    check(file->size() <= (8u<<20), "Invalid party pack size");
    Bytes raw(file->size());
    file->copy(0,raw.data(),file->size());
    const auto actors = Replay::decode(raw);
    const auto slots = unsigned(actors.saves.size());
    unsigned count{}, queries{}, digest = 2166136261u;
    auto mix = [&](unsigned value) { digest = (digest ^ value) * 16777619u; };
    for (unsigned i=0; i<slots; ++i) {
        const auto state = ActiveEffects::read(path,i);
        check(state.module == actors.saves.at(i).moduleId && state.area == actors.saves.at(i).areaId,
              "Effect and actor saves mismatch");
        mix(state.nextId);
        for (const auto &[id, list] : state.byOwner) {
            AreaContext input;
            input.owner.id = id;
            input.owner.type = ScriptConst::OBJECT_TYPE_CREATURE;
            input.handler = "effects";
            input.effects = &state;
            check(evaluate(input, {
                op::Const,tag::Int,0,0,0,0, op::Const,tag::Int,0,0,0,0,
                op::Const,tag::Object,0,0,0,0, op::Action,0,2,200,3,
                op::Action,0,2,196,1}) == int(list.size()), "Effect count differs from save");
            ++queries;
            mix(id);
            for (const auto &e : list) {
                ++count;
                mix(e.id);
                mix(e.creator);
                mix(e.ability);
                mix(e.durationType);
                mix(e.type);
                for (auto n : e.integers) mix(n);
                for (auto n : e.floats) {
                    unsigned bits;
                    std::memcpy(&bits,&n,4);
                    mix(bits);
                }
                for (auto n : e.objects) mix(n);
                for (auto &s : e.strings) for (unsigned char c : s) mix(c);
            }
        }
    }
    reject([&] { ActiveEffects::read(path, slots); });
    std::printf("effect_snapshots=%u effect_queries=%u effects=%u check=%08x\n", slots,queries,count,digest);
}
} // namespace

int main(int argc, char **argv) try
{
    synthetic();
    if (argc == 3) installed(argv[1],argv[2]);
    else if (argc != 1) return 2;
    return 0;
} catch (const std::exception &e) {
    std::fprintf(stderr,"%s\n",e.what());
    return 1;
}
