#include "area.h"
#include "Game/ScriptConstants.h"

namespace dao::vita::campaign {
std::optional<TrainingUpdate> TrainingState::setMode(int requested, int gameMode)
{
    // TutorialControl tests the new mode before marking the old mode
    // complete. Avoid shifting by -1 for the disabled/zero case.
    if (requested < 0 || mode < 0 || mode > 32) throw UnsupportedScript("Invalid tutorial mode");
    if (!showTutorials || requested > 32 ||
        (requested && (completed & (1u << (requested-1))))) requested = 0;
    if (mode == requested) return {};

    TrainingUpdate update;
    update.previous = mode;
    update.mode = requested;
    update.publishSaving = true;
    update.clearHighlights = !requested;
    step = waitEvent = waitArgument = 0;
    if (mode) completed |= 1u << (mode-1);
    mode = requested;
    if (gameMode == ScriptConst::GM_EXPLORE || gameMode == ScriptConst::GM_COMBAT)
        update.paused = mode != 0;
    else if (!mode && (gameMode == ScriptConst::GM_GUI || gameMode == ScriptConst::GM_CHARGEN ||
                       gameMode == ScriptConst::GM_PARTYPICKER)) update.clearPreviousPause = true;
    return update;
}

TrainingUpdate TrainingState::begin(int stepNumber, int event, int argument)
{
    step = stepNumber;
    waitEvent = event;
    waitArgument = argument;
    TrainingUpdate update;
    update.mode = update.previous = mode;
    update.clearHighlights = true;
    return update;
}

void Progression::apply(const AreaEffects &effects)
{
    for (const auto &entry : effects.levelChanges) levels[entry.actor] = entry.state;
    for (const auto &entry : effects.memberships) memberships[entry.object] = entry.next;
    for (const auto &[id,entry] : effects.actorUpdates) {
        if (entry.quickslots) quickslots[id] = *entry.quickslots;
        if (entry.lookAtEnabled) lookAtEnabled[id] = *entry.lookAtEnabled;
    }
    for (const auto &[id,entry] : effects.achievements) achievements[id] = entry;
    story.insert(story.end(),effects.story.begin(),effects.story.end());
    for (const auto &[id,entry] : effects.approvalChanges) approvalChanges[id] = entry;
    if (effects.revealArea) exploredAreas.insert(*effects.revealArea);
    if (effects.training) training = *effects.training;
}
} // namespace dao::vita::campaign
