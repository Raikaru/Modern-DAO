#include "binding.h"
#include "CVirtualMachine.h"
#include "CVirtualMachineCmdImplementer.h"
#include "Game/ScriptConstants.h"
#include "ScriptStackValue.h"
#include "Scripting/VMOpcodes.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <memory>
#include <stdexcept>

namespace dao::vita::campaign {
namespace {
using ECBase::ECString;
using namespace Scripting;

[[noreturn]] void invalid()
{
    throw std::runtime_error("Unexpected item script argument");
}

// This command table is deliberately confined to a single immutable event.
// No world mutation occurs until a valid result is returned to the caller.
class Commands final : public CVirtualMachineCmdImplementer {
    CVirtualMachine vm{L".ncs", L".nss", L".ndb"};
    const UseEvent &event;
    bool written{}, accepted{}, failed{};
    unsigned count{};

    int integer()
    {
        int value;
        if (!vm.StackPopInteger(&value)) invalid();
        return value;
    }
    unsigned object()
    {
        int value;
        if (!vm.StackPopObject(&value)) invalid();
        return unsigned(value);
    }
    bool isActor() { return object() == event.actor.id; }
    void pushText(const ECString &s) { vm.StackPushString(&s); }
    void pushTag(unsigned id)
    {
        if (id == event.actor.id) pushText(event.actor.tag.c_str());
        else if (id == event.hero.id) pushText(event.hero.tag.c_str());
        else if (id == event.item.id) pushText(event.item.tag.c_str());
        else pushText(L"");
    }
    void pushStringValue()
    {
        ScriptStackValue value;
        if (!vm.StackPopValue(&value)) invalid();
        if (value.tag == ScriptType::Object) {
            pushTag(value.value.u);
        } else if (value.tag == ScriptType::Int) {
            char text[24];
            std::snprintf(text, sizeof text, "%d", value.value.i);
            pushText(text);
        } else invalid();
    }
    void pushProperty()
    {
        const bool found = isActor();
        const int id = integer(), mode = integer();
        if (!found) { vm.StackPushFloat(-1.f); return; }
        const auto &rows = event.actor.properties;
        const auto it = std::find_if(rows.begin(), rows.end(), [=](const auto &v){ return v.id == id; });
        if (it == rows.end()) invalid();
        switch (mode) {
        case ScriptConst::PROPERTY_VALUE_BASE: vm.StackPushFloat(it->base); break;
        case ScriptConst::PROPERTY_VALUE_MODIFIER: vm.StackPushFloat(it->modifier); break;
        case ScriptConst::PROPERTY_VALUE_CURRENT: vm.StackPushFloat(it->current); break;
        case ScriptConst::PROPERTY_VALUE_TOTAL: vm.StackPushFloat(it->total); break;
        default: invalid();
        }
    }

public:
    explicit Commands(const UseEvent &e) : event(e)
    {
        vm.levelBaseDepth = 0;
        vm.SetCommandImplementer(this);
    }
    Decision run(const ItemScript &script)
    {
        if (!vm.RunScript(ECString(script.name().c_str()), int(event.actor.id), 1,
                          ScriptConst::EVENT_TYPE_ITEM_ONTEST_USABLE) || failed || !written)
            throw std::runtime_error("No usable item decision from campaign script");
        return {accepted, unsigned(vm.instructionCount), count};
    }
    int ExecuteCommand(int id, int) override
    {
        ++count;
        const auto &actor = event.actor;
        switch (id) {
        case CurrentEvent:
            vm.StackPushEngineStructure(0, const_cast<UseEvent *>(&event));
            break;
        case EventObject: {
            void *ref = nullptr;
            if (!vm.StackPopEngineStructure(0, &ref) || ref != &event) invalid();
            const int index = integer();
            if (index != 0 && index != 1) invalid();
            vm.StackPushObject(int(index == 0 ? event.item.id : actor.id));
            break;
        }
        case FollowerState: vm.StackPushInteger(isActor() ? actor.followerState : 0); break;
        case GetRace: vm.StackPushInteger(isActor() ? actor.race : -1); break;
        case IsHero: vm.StackPushInteger(object() == event.hero.id); break;
        case GetHero: vm.StackPushObject(int(event.hero.id)); break;
        case IsFollower: vm.StackPushInteger(isActor() && actor.active); break;
        case GetTag: pushTag(object()); break;
        case HasAbility: {
            const bool found = isActor();
            const int ability = integer();
            const auto &known = actor.abilities;
            vm.StackPushInteger(found && ability > 0 &&
                std::find(known.begin(), known.end(), ability) != known.end());
            break;
        }
        case CreatureProperty: pushProperty(); break;
        case FloatToInt: {
            float value;
            if (!vm.StackPopFloat(&value) || !std::isfinite(value) ||
                value < std::numeric_limits<int>::min() ||
                double(value) > std::numeric_limits<int>::max()) invalid();
            vm.StackPushInteger(int(value));
            break;
        }
        case CurrentScriptName: pushText(vm.scripts[vm.nestingLevel].name); break;
        case ToString: pushStringValue(); break;
        case SetCanUseItem:
            if (!isActor()) invalid();
            accepted = integer() != 0;
            written = true;
            break;
        default: return VMError::InvalidCommand;
        }
        return VMError::Success;
    }

    // Events are immutable borrowed handles. The RunScript invocation and all
    // of its script/stack copies finish before the event goes out of scope.
    void *CopyGameDefinedStructure(int type, void *p) override
    {
        if (type != 0 || (p && p != &event)) invalid();
        return p;
    }
    void DestroyGameDefinedStructure(int, void *) override {}
    int CompareGameDefinedStructure(int, void *a, void *b) override { return a == b; }
    void InitializeCommands() override {}
    void ReportMessage(const ECString *) override {}
    void ReportError(ECString *, int) override { failed = true; }

    // The restricted item grammar cannot request persistence or a debugger.
    void *CreateGameDefinedStructure(int) override { invalid(); }
    int SaveGameDefinedStructure(int, void *, CResGFF *, unsigned *) override { return 0; }
    int LoadGameDefinedStructure(int, void **, CResGFF *, unsigned *) override { return 0; }
    ECString GetGameDefinedStructureName(int) override { invalid(); }
    ECString GetGameDefinedStructureDisplayName(int) override { invalid(); }
    void DescribeGameDefinedStructure(int, void *, int *, ECString **, ECString **) override { invalid(); }
    void DescribeObject(unsigned, int *, ECString **, ECString **) override { invalid(); }
    int ConnectDebugger() override { return 0; }
    void DisconnectDebugger() override {}
    void SendToDebugger(char *, int) override { invalid(); }
    int ReceiveFromDebugger(char **, int *) override { return 0; }
    void vf64() override { invalid(); }
};
} // namespace

Decision ItemScript::run(const UseEvent &event) const
{
    if (event.actor.id == ~0u || event.hero.id == ~0u || event.item.id == ~0u ||
        event.item.id == event.actor.id || event.item.id == event.hero.id) invalid();
    Resource binding(*this);
    // The desktop VM owns ten script records. Keep them off the Vita's
    // application stack and retain no state between independent item tests.
    return std::make_unique<Commands>(event)->run(*this);
}
} // namespace dao::vita::campaign
