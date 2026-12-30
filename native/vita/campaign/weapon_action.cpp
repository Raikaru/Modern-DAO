#include "weapon_action.h"
#include "area.h"
#include "Game/ScriptConstants.h"

namespace dao::vita::campaign {
bool HandPosture::event(int type)
{
    // CCCreature::UpdateWeaponTrees. The off-hand may use another cue.
    switch (type) {
    case 3: main = true; break;
    case 4: off = true; break;
    case 5: main = false; break;
    case 6: off = false; break;
    default: return false;
    }
    return true;
}

bool HandPosture::drawn(const AttackSetup &gear) const
{
    // The weapon-and-shield and one-weapon records share a style, but
    // CCCombatData::WeaponsDrawn requires both cues only for the former.
    const bool both = gear.style == ScriptConst::WEAPONSTYLE_DUAL ||
                      (gear.style == ScriptConst::WEAPONSTYLE_SINGLE && gear.offHand != ~0u);
    return main && (!both || off);
}

std::vector<SavedSubAction> beginWeaponAction(const ActorCommand &command)
{
    if (command.type != 0x27) throw UnsupportedScript("Expected weapon posture command");
    std::vector<SavedSubAction> steps(2);
    steps[0].type = 0x24;
    steps[0].integers = {command.integers.size() > 1 ? command.integers[1] : 0};
    steps[1].type = 0x30;
    steps[1].uninterruptible = true;
    static_cast<ActionData &>(steps[1]) = command;
    return steps;
}

WeaponAction resolveWeaponAction(const SavedSubAction &step, const WeaponPlayback &state)
{
    if (step.type != 0x30) throw UnsupportedScript("Expected weapon posture subaction");
    WeaponAction result;
    // IsInCombat() tests state 1, while the later clip selection checks
    // the raw combat state for any nonzero value.
    if (!step.flags.empty() && step.flags[0] == 1 && state.combatState == 1) return result;
    const int mode = step.integers.empty() ? 0 : step.integers.front();
    const bool draw = mode == 0 ? false : mode == 1 ? true : !state.drawn;
    if (draw == state.drawn || (draw ? state.drawing : state.sheathing)) return result;
    if (!state.hasAnimation) throw UnsupportedScript("Missing weapon animation lookup");

    const int primary = state.combatState ? (draw ? 177 : 178) : (draw ? 100 : 101);
    auto play = [&](int id) {
        auto &clip = result.play.emplace();
        clip.type = 0x25;
        clip.uninterruptible = true;
        clip.integers = {id};
        clip.flags = {0,0,0,1};
    };
    if (state.hasAnimation(primary)) {
        play(primary);
        result.clearTemporaryTrees = true;
    } else {
        // DrawOrSheathe updates both hands immediately when the primary
        // clip is missing. Only the normal pair defines fallback clips.
        result.drawn = draw;
        const int fallback = draw ? 110 : 111;
        if (!state.combatState && state.hasAnimation(fallback)) play(fallback);
        else result.combatTrees = draw;
    }
    return result;
}
} // namespace dao::vita::campaign
