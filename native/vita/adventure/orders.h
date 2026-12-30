#pragma once

#include "projectile.h"
#include "campaign/combat.h"
#include "campaign/inventory.h"

#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <vector>

namespace dao::vita::campaign { struct AreaEffects; }

namespace dao::vita::adventure {

// The attack command ends at the blend point. The mesh can keep playing
// the last part of the clip while the next command is chosen.
struct SwingTiming {
    unsigned durationMs = 0;
    float speed = 1;
    static SwingTiming fromClip(unsigned originalMs,int requestedMs);
    bool cueDue(std::uint64_t ticks,double sourceSeconds) const;
};

// UseAbilityStart delays the cast by a lead-in plus a requested hold or
// a table-defined number of loop repetitions. Zero means immediate cast.
unsigned conjurationMs(unsigned leadMs,unsigned loopMs,int loops,float requestedSeconds);

// Queued commands and the active subaction are distinct in CCObject.
// Scripts query the current and previous commands independently of the
// number waiting. The simulation advances only on fixed gameplay ticks.
struct RunningOrder {
    campaign::ActorCommand command;
    std::uint64_t started;
    bool protectedAction=false;
    enum class Stage { begin, approach, pending, playing, aiming, holding, firing, withdrawing, complete,
                       casting, conjuring };
    Stage stage=Stage::begin;
    unsigned nextCue=0;
    SwingTiming timing;
    float bestGap=0;
    float speed=0;
    bool moving=false, run=false, nearTarget=false;
    std::uint64_t lastProgress=0;
    int playing=0;
    bool manual=false, clearTemporaryTrees=false;
    unsigned elapsedOffset=0;
    unsigned arrow=~0u;
    std::vector<campaign::SavedSubAction> subactions;
    // A saved command can have a pending subaction that is not in an
    // older pack. Keep it inspectable until its executor can resume it.
    bool suspended=false;
    RunningOrder(campaign::ActorCommand value,std::uint64_t start) :
        command(std::move(value)), started(start) {}

    double elapsed(std::uint64_t tick) const
    {
        return tick>started ? double(tick-started)/30. : 0.;
    }
    bool elapsedMs(std::uint64_t tick, unsigned duration) const
    {
        return tick>=started && tick-started >= (std::uint64_t(duration)*30+999)/1000;
    }
};

struct ActorOrders {
    std::deque<campaign::ActorCommand> waiting;
    std::optional<RunningOrder> action;
    std::optional<campaign::ActorCommand> previous;

    std::optional<campaign::ActorCommand> get(bool old) const;
    bool start(std::uint64_t tick);
    void finish();
    bool clear(bool hard,bool includeCurrentStatic=false);
    bool add(const campaign::CommandRequest &request, campaign::CommandClear mode);
};

std::optional<campaign::Signal> commandComplete(unsigned actor,const campaign::ActorCommand &command,
                                                 int result);
bool deactivatesOnEnd(unsigned actor,const campaign::ActorCommand &command,
                      const std::vector<campaign::Actor> &party);

// Resolve an entire handler against copies of only the queues it affects.
// A rejected command cannot discard an earlier order or advance the VM.
class Orders {
public:
    using Queues=std::map<unsigned,ActorOrders>;
    struct Update {
        Queues edited;
        std::vector<unsigned> interrupted;
        std::optional<unsigned> sequence;
        void notifyInterruptions(campaign::AreaEffects &effects,
                                 const std::vector<campaign::Actor> &party) const;
    };

    const ActorOrders *find(unsigned id) const;
    void restore(const campaign::Inventory &snapshot,std::uint64_t tick);
    void bind(campaign::AreaContext &context) const;
    Update prepare(const campaign::AreaEffects &effects, const campaign::Worksheets &rules,
                   const campaign::CombatState &state) const;
    void commit(Update update);
    unsigned sequence() const { return next; }
    Queues actors;
private:
    unsigned next=1;
};
} // namespace dao::vita::adventure
