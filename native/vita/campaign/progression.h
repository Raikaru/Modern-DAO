#pragma once

#include "hostility.h"
#include "approval.h"
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace dao::vita::campaign {
struct AreaEffects;

struct ActorQuickslot {
    int ability{};
    std::string tag, resource;
};
using Quickslots = std::map<int,ActorQuickslot>;

struct LevelState {
    std::optional<int> autoLevel;
    std::optional<bool> canLevelUp;
    bool notification{};
};
struct LevelChange {
    unsigned actor;
    LevelState state;
};
struct MembershipChange {
    unsigned object;
    GroupMember previous, next;
};

struct AchievementProgress {
    int count{};
    bool unlocked{};
};

struct TrainingUpdate {
    int previous{}, mode{};
    bool clearHighlights{}, publishSaving{}, clearPreviousPause{};
    std::optional<bool> paused; // only exploration and combat change pause immediately
    std::optional<std::pair<int,int>> highlight; // GUI element and argument
};
// The first two options live in the client profile, outside the saved
// game. Their defaults match CClientOptions when no INI is present.
// The remaining fields are transient TutorialControl state.
struct TrainingState {
    bool showTutorials{true};
    unsigned completed{};
    int mode{}, step{}, waitEvent{}, waitArgument{};
    std::optional<TrainingUpdate> setMode(int requested, int gameMode);
    TrainingUpdate begin(int stepNumber, int event, int argument);
    bool accepts(int event, int argument) const
    {
        return mode && event == waitEvent && (!argument || argument == waitArgument);
    }
};

// The deterministic part of SavegameStorySoFarEventList. The script log
// command supplies no screenshot. A wall clock belongs to a save exporter.
struct StoryEvent {
    unsigned id, playSeconds;
};

// Live changes over the immutable actor snapshot and authored area data.
// The host applies these only after a successful complete event or turn.
struct Progression {
    std::map<unsigned, LevelState> levels;
    std::map<unsigned, GroupMember> memberships;
    std::map<unsigned, Quickslots> quickslots;
    TrainingState training;
    std::map<unsigned,AchievementProgress> achievements;
    std::vector<StoryEvent> story;
    ApprovalChanges approvalChanges;
    std::set<unsigned> exploredAreas; // full-map reveals keyed by live area ID
    std::map<unsigned,bool> lookAtEnabled;
    void apply(const AreaEffects &);
};
} // namespace dao::vita::campaign
