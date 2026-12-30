#include "play.h"
#include "checkpoint/entry.h"
#include "checkpoint/identity.h"
#include "checkpoint/snapshot.h"
#include "Game/ScriptConstants.h"

#include <stdexcept>
#include <utility>

namespace dao::vita::adventure {
namespace {
namespace cp=checkpoint;
constexpr unsigned legacyRevision=1;

void require(bool ok)
{
    if (!ok) throw std::runtime_error("Save replay does not match this campaign");
}
} // namespace

Play::Play(Files files,std::string path) :
    directory(files.directory),release(files.release),budget(files.budget),maxActors(files.maxActors),
    identity(cp::identify(files,revision)),storage(std::move(path)),
    active(std::make_unique<Session>(std::move(files)))
{
    active->slotsEnabled=true;
}

Files Play::reopen() const
{
    auto source=release.empty() ? Files::read(directory,budget) : Files::readCache(directory,release,budget);
    source.maxActors=maxActors;
    return source;
}

void Play::disableRecording()
{
    disabled=true;
    journal.reset();
    active->say("RECORDING STOPPED. PREVIOUS SAVES KEPT");
}

bool Play::finish(Renderer &renderer)
{
    cp::Arrival fresh;
    const auto accepted=active->finishTransition(&renderer,disabled ? nullptr : &fresh);
    if (!journal && !disabled) {
        try {
            journal.emplace(identity,active->acceptedDraft);
        } catch (const std::exception &) {
            disableRecording();
        }
    }
    record([&](auto &log) {
        const auto stamp=cp::snapshot(*active);
        log.transition(active->name(),accepted,stamp);
        if (!fresh.data.empty()) {
            fresh.stamp=stamp;
            fresh.events=log.events();
            fresh.ticks=log.ticks();
            arrival=std::move(fresh);
        }
    });
    serviceAutosave();
    return accepted;
}

void Play::tick(Input input,Physics::Clock clock)
{
    if (active->busy() || active->paused() || !active->current) return;
    active->tick(input,clock);
    record([&](auto &log) { log.tick(input); });
    serviceAutosave();
}

void Play::pause()
{
    if (active->paused()) return;
    active->pause();
    if (active->paused()) record([](auto &log) { log.pause(); });
}

Play::Action Play::press(Key button)
{
    if (!active->paused()) return Action::none;
    Action action=Action::none;
    // Loading and then cancelling must leave the defeat screen in place.
    if (button==Key::confirm && active->menu==Session::Menu::defeat &&
        active->panel.selected()==0) return Action::load;
    if (button==Key::confirm && active->menu==Session::Menu::pause) {
        if (active->panel.selected()==6) action=Action::save;
        if (active->panel.selected()==7) action=Action::load;
        // Slot selection is an external operation. Restore its underlying
        // gameplay state just as if the user had closed the pause screen.
        if (action!=Action::none) button=Key::cancel;
    }
    active->press(button);
    record([&](auto &log) { log.key(unsigned(button)); });
    serviceAutosave();
    return action;
}

bool Play::use(unsigned index,unsigned slot)
{
    const auto result=active->use(index,slot);
    record([&](auto &log) { log.use(index,slot,result); });
    serviceAutosave();
    return result;
}

bool Play::quickAttack()
{
    try {
        const auto target=active->attackTarget();
        if (target) return attack(*target);
        active->say("NO VISIBLE ENEMY");
    } catch (const campaign::UnsupportedScript &error) {
        active->say(error.what());
    }
    return false;
}

bool Play::attack(unsigned index)
{
    const auto result=active->attack(index);
    record([&](auto &log) { log.attack(index,result); });
    serviceAutosave();
    return result;
}

cp::Info Play::inspect(unsigned slot) const
{
    return storage.inspect(slot,identity,legacyRevision);
}

cp::SlotSummary Play::describe(unsigned slot) const
{
    auto result=storage.describe(slot,identity,legacyRevision);
    // An imported campaign has no creation draft. Only use its own saved
    // hero, never the selected companion or a different created character.
    if (active->files.saved && !active->files.party.party.empty()) {
        if (const auto *items=active->inventory()) {
            const auto found=items->holders.find(active->leaderId());
            if (found!=items->holders.end()) {
                const auto &name=found->second.nameOverride;
                if (result.info.status==cp::Status::ready && result.current.hero.empty())
                    result.current.hero=name;
                if (result.info.hasPrevious && result.previous.hero.empty())
                    result.previous.hero=name;
            }
        }
    }
    return result;
}

bool Play::savable() const
{
    const auto &p=active->stats();
    return journal && active->current && !active->busy() && !active->creator() &&
           active->mode()!=ScriptConst::GM_DEAD &&
           !p.pendingReceivers && !p.eventErrors && !p.triggerErrors && !p.ordersDeferred;
}

std::uint64_t Play::save(unsigned slot) const
{
    if (!savable()) throw std::runtime_error("Cannot save an incomplete campaign");
    return storage.save(slot,*journal,cp::snapshot(*active),arrival ? &*arrival : nullptr);
}

void Play::serviceAutosave()
{
    const auto count=active->stats().autosaveRequests;
    if (autosaves==count || !savable() || active->paused() || active->requestedDialog) return;
    autosaves=count;
    try {
        save(automatic);
        active->say("GAME AUTOSAVED");
    } catch (const std::exception &) {
        active->say("AUTOSAVE FAILED");
    }
}

std::unique_ptr<Session> Play::replay(const cp::Saved &saved,const cp::Arrival *image,
                                      cp::Journal *upgraded,const ProgressCallback &poll) const
{
    const auto &log=saved.journal;
    const auto recorded=log.identity().revision;
    auto source=reopen();
    require(cp::identify(source,revision)==identity);
    auto restored=std::make_unique<Session>(std::move(source));
    restored->slotsEnabled=true;
    require(bool(restored->creator())==bool(log.draft()));
    if (log.draft()) restored->confirmHero(*log.draft(),image!=nullptr);
    cp::Cursor cursor(log);
    cp::Event entry;
    unsigned done=0,replayedTicks=0;
    const unsigned originalTicks=upgraded ? log.ticks() : log.legacyTicks();
    if (image) {
        // Match a real journal boundary. No data from the image can
        // select an arbitrary scene or skip the final state check.
        for (;done<image->events;++done) {
            require(cursor.next(entry));
            if (entry.kind==cp::Kind::tick) ++replayedTicks;
        }
        require(entry.kind==cp::Kind::transition && entry.committed &&
                entry.stamp==image->stamp && replayedTicks==image->ticks);
        cp::restoreEntry(*restored,*image,entry.area);
        require(restored->name()==entry.area && cp::snapshot(*restored,recorded)==entry.stamp);
        if (poll) poll(done,log.events());
    }
    while (cursor.next(entry)) {
        require(restored->busy()==(entry.kind==cp::Kind::transition));
        switch (entry.kind) {
        case cp::Kind::tick: {
            Input in;
            entry.controls.apply(in);
            require(!restored->paused());
            restored->replayingLegacyTick=replayedTicks++<originalTicks;
            restored->tick(in);
            restored->replayingLegacyTick=false;
            if (upgraded) upgraded->tick(entry.controls);
            break;
        }
        case cp::Kind::pause:
            require(!restored->paused());
            restored->pause();
            require(restored->paused());
            if (upgraded) upgraded->pause();
            break;
        case cp::Kind::key:
            require(restored->paused() && entry.key<=unsigned(Key::cancel));
            restored->press(Key(entry.key));
            if (upgraded) upgraded->key(entry.key);
            break;
        case cp::Kind::attack:
            require(restored->attack(entry.index)==entry.accepted);
            if (upgraded) upgraded->attack(entry.index,entry.accepted);
            break;
        case cp::Kind::use:
            require(restored->use(entry.index,entry.slot)==entry.accepted);
            if (upgraded) upgraded->use(entry.index,entry.slot,entry.accepted);
            break;
        case cp::Kind::transition:
            if (entry.committed) {
                require(restored->finishTransition(nullptr));
            } else {
                // An earlier I/O failure need not recur. Discard precisely
                // that pending stage, then still check its area and stamp.
                // The initial scene cannot have a recoverable refusal.
                require(restored->current && restored->busy());
                restored->refuseTransition();
            }
            require(restored->name()==entry.area);
            require(cp::snapshot(*restored,recorded)==entry.stamp);
            if (upgraded) upgraded->transition(entry.area,entry.committed,cp::snapshot(*restored));
            break;
        }
        ++done;
        if (poll && (done%128==0 || entry.kind==cp::Kind::transition)) poll(done,log.events());
    }
    require(done==log.events() && restored->current && !restored->busy());
    require(!restored->stats().triggerErrors && !restored->stats().eventErrors &&
            !restored->stats().pendingReceivers && !restored->stats().ordersDeferred &&
            cp::snapshot(*restored,recorded)==saved.finalStamp);
    require(replayedTicks==log.ticks());
    if (upgraded) {
        require(upgraded->events()==done);
        upgraded->finishLegacyReplay();
    }
    return restored;
}

void Play::load(unsigned slot,Renderer &renderer,bool previous,const ProgressCallback &poll)
{
    auto saved=storage.load(slot,identity,previous,legacyRevision);
    auto &log=saved.journal;
    std::optional<cp::Journal> upgraded;
    if (log.identity().revision!=revision) upgraded.emplace(identity,log.draft());

    // A failed attempt never uploads an unverified scene. Progress
    // callbacks may cancel loading and must not be retried on failure.
    if (poll) poll(0,log.events());
    auto image=!upgraded && log.draft() ? storage.arrival(slot,saved) : std::nullopt;
    std::unique_ptr<Session> restored;
    if (image) {
        bool polling=false;
        try {
            restored=replay(saved,&*image,nullptr,[&](unsigned done,unsigned count) {
                polling=true;
                if (poll) poll(done,count);
                polling=false;
            });
        } catch (const std::exception &) {
            if (polling) throw;
            image.reset();
            if (poll) poll(0,log.events());
        }
    }
    if (!restored) restored=replay(saved,nullptr,upgraded ? &*upgraded : nullptr,poll);
    if (poll) poll(log.events(),log.events());
    restored->current->upload(renderer);
    lastReplay=log.ticks()-(image ? image->ticks : 0);
    arrival=std::move(image);
    journal.emplace(upgraded ? std::move(*upgraded) : std::move(log));
    active=std::move(restored);
    disabled=false;
    autosaves=active->stats().autosaveRequests;
    active->say(saved.recovered ? "PREVIOUS SAVE RECOVERED" : "GAME LOADED");
}
} // namespace dao::vita::adventure
