#pragma once

#include "item.h"

#include <array>
#include <functional>
#include <map>
#include <optional>
#include <stdexcept>
#include <string_view>

namespace dao::vita::campaign {
// A known gap in the portable command surface. Replay tools may count
// these separately. Malformed input and consistency failures remain fatal.
struct UnsupportedScript : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// Each dispatch operates on a snapshot. A consumer may commit its effects
// only when the complete script, including all HANDLEEVENT calls, succeeds.
struct Locals {
    std::map<std::string, int> integers;
    std::map<std::string, std::string> strings, resources;
    std::map<std::string, unsigned> objects;
    std::map<std::string, float> reals;
};
struct ScriptObject : Object {
    ScriptObject() { id = ~0u; }
    int type{};                 // ScriptConst::OBJECT_TYPE_*
    bool active{};
    Locals locals;
};
struct AreaEvent {
    int type{};                 // ScriptConst::EVENT_TYPE_*
    unsigned creator{~0u};
    std::vector<int> integers;
    unsigned target{~0u};
    std::vector<unsigned> objects;
    std::vector<std::string> strings;
    std::string script;
};
struct Signal {
    unsigned source, recipient;
    AreaEvent event;
    float delay{};
};
// As in the PC state table, each of two actions carries a normal and
// alternate destination. A destination of 0xffff leaves the state alone.
struct InteractionAction {
    std::uint16_t id{}, normal{0xffff}, alternate{0xffff};
};
using InteractionState = std::array<InteractionAction, 2>;
struct Placeable {
    int baseType{}, state{}, action{};
    bool interactive{}, plot{};
    int pickLock{10};
    bool keyRequired{}, autoRemoveKey{true};
    std::string keyName;
    const std::vector<InteractionState> *states{};
};
struct Transition {
    std::string area, waypoint;
    unsigned source;
};
struct LoadHint {
    int id, table;
};
struct ActionResult {
    int action;
    bool updateState, variation;
};
struct AreaContext {
    ScriptObject owner, area, module;
    std::string handler;        // Compiled script resource without extension
    Placeable placeable;
    std::vector<Object> party;  // Active actors
    std::vector<unsigned> selected;
    unsigned hero{~0u}, controlled{~0u}, leader{~0u};
    int gameMode{};
    // Query only, never move the player inside a script. Missing queries
    // cause an error when the command is executed.
    std::function<bool(const Transition &)> canEnter;
    std::function<float(unsigned actor, int id, int mode)> property;
    std::function<bool(unsigned actor, int ability)> modalActive;
    std::function<const std::vector<int> &(int, std::string_view)> rowIds;
    // Pre-recorded random words. Advance the caller's RNG only on commit.
    std::vector<unsigned> random;
    void (*observe)(int command, int argc){};
};
struct LocalWrite {
    unsigned object;
    std::string name;
    int value;
};
struct AreaEffects {
    unsigned instructions{}, commands{}, scripts{}, randomConsumed{};
    std::vector<LocalWrite> locals;
    std::vector<Signal> queued;
    std::optional<Transition> transition;
    std::optional<LoadHint> hint;
    std::optional<ActionResult> action;
    std::optional<int> state;
    std::optional<bool> interactive;
};

// Only trusted unmodified compiled scripts from the local game installation.
// The original VM runs each handler. Unsupported calls throw and produce
// no effects. The caller retains ownership of the area and activation state.
class Scripts {
    std::map<std::string, std::vector<std::uint8_t>> programs_;
public:
    void add(std::string name, std::vector<std::uint8_t> ncs);
    const auto &resources() const { return programs_; }
    const std::vector<std::uint8_t> &find(std::string name) const;
    AreaEffects dispatch(const AreaContext &context, const AreaEvent &event) const;
};
} // namespace dao::vita::campaign
