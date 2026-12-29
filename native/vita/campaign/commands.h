#pragma once
#include "binding.h"
#include "CVirtualMachine.h"
#include "CVirtualMachineCmdImplementer.h"
#include "Scripting/VMOpcodes.h"
#include <stdexcept>

namespace dao::vita::campaign::detail {
// A portable execution context owns its VM and borrows one event. The VM
// may copy this event around its stack but must never take ownership of it.
class ScriptCommands : public CVirtualMachineCmdImplementer {
    const void *handle;

protected:
    using ECString = ECBase::ECString;
    CVirtualMachine vm{L".ncs", L".nss", L".ndb"};
    bool failed{};
    unsigned count{};

    explicit ScriptCommands(const void *event) : handle(event)
    {
        vm.levelBaseDepth = 0;
        vm.SetCommandImplementer(this);
    }
    [[noreturn]] static void invalid() { throw std::runtime_error("Unexpected campaign script argument"); }
    void pushEvent() { vm.StackPushEngineStructure(0, const_cast<void *>(handle)); }
    void popEvent()
    {
        void *ref = nullptr;
        if (!vm.StackPopEngineStructure(0, &ref) || ref != handle) invalid();
    }
    void pushText(const ECString &s) { vm.StackPushString(&s); }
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

    // Events are immutable borrowed handles. The RunScript invocation and all
    // of its script/stack copies finish before the event goes out of scope.
    void *CopyGameDefinedStructure(int type, void *p) override
    {
        if (type != 0 || (p && p != handle)) invalid();
        return p;
    }
    void DestroyGameDefinedStructure(int, void *) override {}
    int CompareGameDefinedStructure(int, void *a, void *b) override { return a == b; }
    void InitializeCommands() override {}
    void ReportMessage(const ECString *) override {}
    void ReportError(ECString *, int) override { failed = true; }

    // The portable interpreter does not expose persistence or a debugger.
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
} // namespace dao::vita::campaign::detail
