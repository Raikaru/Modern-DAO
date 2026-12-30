#pragma once

#include "campaign/combat.h"

#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <vector>

namespace dao::vita::campaign { struct AreaEffects; }

namespace dao::vita::adventure {

// Queued commands and the active subaction are distinct in CCObject.
// Scripts query the current and previous commands independently of the
// number waiting. The simulation advances only on fixed gameplay ticks.
struct RunningOrder {
    campaign::ActorCommand command;
    std::uint64_t started;
    bool protectedAction=false;
    enum class Stage { begin, approach, playing, complete };
    Stage stage=Stage::begin;
    unsigned nextCue=0;
    double seconds=0;
    float initialGap=0;
    std::uint64_t lastProgress=0;
    // A saved command can have a pending subaction that is not in an
    // older pack. Keep it inspectable until its executor can resume it.
    bool suspended=false;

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
    bool clear(bool hard);
    bool add(const campaign::CommandRequest &request, campaign::CommandClear mode);
};

// Resolve an entire handler against copies of only the queues it affects.
// A rejected command cannot discard an earlier order or advance the VM.
class Orders {
public:
    using Queues=std::map<unsigned,ActorOrders>;
    struct Update {
        Queues edited;
        std::vector<unsigned> interrupted;
        std::optional<unsigned> sequence;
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
