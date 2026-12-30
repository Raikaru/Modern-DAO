#pragma once

#include "session.h"
#include "checkpoint/journal.h"

namespace dao::vita::adventure {
// Input boundary for the handheld and private route tests. Only external
// actions enter the journal. Commands, RNG and area events are regenerated
// from the original rules during load, never copied out of the simulation.
class Play {
public:
    using Key=ui::Panel::Key;
    using ProgressCallback=std::function<void(unsigned done,unsigned count)>;
    enum class Action { none, save, load };
    // Slot 0 is reserved for autosaves explicitly requested by scripts.
    static constexpr unsigned automatic=0;
    static constexpr unsigned revision=2; // live perception, combat, death and regeneration

    Play(Files files,std::string localDirectory);
    Session &game() { return *active; }
    const Session &game() const { return *active; }
    bool finish(Renderer &renderer);
    void tick(Input input,Physics::Clock clock=nullptr);
    void pause();
    Action press(Key button);
    bool use(unsigned index,unsigned slot=0);
    bool attack(unsigned index);
    bool quickAttack();

    bool recording() const { return bool(journal); }
    unsigned events() const { return journal ? journal->events() : 0; }
    unsigned bytes() const { return journal ? journal->bytes() : 0; }
    checkpoint::Info inspect(unsigned slot) const;
    std::uint64_t save(unsigned slot) const;
    // Verifies the whole replay before uploading the final scene. Rejected
    // data leaves the current scene live. GPU allocation can require reload.
    void load(unsigned slot,Renderer &renderer,bool previous=false,const ProgressCallback &poll={});

private:
    std::string directory,release;
    unsigned budget,maxActors;
    checkpoint::Identity identity;
    checkpoint::Store storage;
    std::unique_ptr<Session> active;
    std::optional<checkpoint::Journal> journal;
    unsigned autosaves=0;
    bool disabled=false;

    template<class F> void record(F write)
    {
        if (!journal) return;
        try {
            write(*journal);
        } catch (const std::exception &) {
            // Never let a truncated recording overwrite an earlier save.
            disableRecording();
        }
    }
    void disableRecording();
    void serviceAutosave();
    bool savable() const;
    Files reopen() const;
};
} // namespace dao::vita::adventure
