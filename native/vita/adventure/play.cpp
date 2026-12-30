#include "play.h"
#include "checkpoint/identity.h"
#include "checkpoint/snapshot.h"

#include <stdexcept>
#include <utility>

namespace dao::vita::adventure {
namespace {
namespace cp=checkpoint;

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
    const auto accepted=active->finish(renderer);
    if (!journal && !disabled) {
        try {
            journal.emplace(identity,active->acceptedDraft);
        } catch (const std::exception &) {
            disableRecording();
        }
    }
    record([&](auto &log) {
        log.transition(active->name(),accepted,cp::snapshot(*active));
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
    return storage.inspect(slot,identity);
}

bool Play::savable() const
{
    const auto &p=active->stats();
    return journal && active->current && !active->busy() && !active->creator() &&
           !p.pendingReceivers && !p.eventErrors && !p.triggerErrors;
}

std::uint64_t Play::save(unsigned slot) const
{
    if (!savable()) throw std::runtime_error("Cannot save an incomplete campaign");
    return storage.save(slot,*journal,cp::snapshot(*active));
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

void Play::load(unsigned slot,Renderer &renderer,bool previous,const ProgressCallback &poll)
{
    auto saved=storage.load(slot,identity,previous);
    auto &log=saved.journal;
    if (poll) poll(0,log.events());
    auto source=reopen();
    require(cp::identify(source,revision)==identity);
    auto restored=std::make_unique<Session>(std::move(source));
    restored->slotsEnabled=true;
    require(bool(restored->creator())==bool(log.draft()));
    if (log.draft()) restored->confirmHero(*log.draft());
    cp::Cursor cursor(log);
    cp::Event entry;
    unsigned done=0;
    while (cursor.next(entry)) {
        require(restored->busy()==(entry.kind==cp::Kind::transition));
        switch (entry.kind) {
        case cp::Kind::tick: {
            Input in;
            entry.controls.apply(in);
            require(!restored->paused());
            restored->tick(in);
            break;
        }
        case cp::Kind::pause:
            require(!restored->paused());
            restored->pause();
            require(restored->paused());
            break;
        case cp::Kind::key:
            require(restored->paused() && entry.key<=unsigned(Key::cancel));
            restored->press(Key(entry.key));
            break;
        case cp::Kind::attack:
            require(restored->attack(entry.index)==entry.accepted);
            break;
        case cp::Kind::use:
            require(restored->use(entry.index,entry.slot)==entry.accepted);
            break;
        case cp::Kind::transition:
            require(restored->finishTransition(nullptr)==entry.committed && restored->name()==entry.area);
            require(cp::snapshot(*restored)==entry.stamp);
            break;
        }
        ++done;
        if (poll && (done%128==0 || entry.kind==cp::Kind::transition)) poll(done,log.events());
    }
    require(done==log.events() && restored->current && !restored->busy());
    require(!restored->stats().triggerErrors && !restored->stats().eventErrors &&
            !restored->stats().pendingReceivers && cp::snapshot(*restored)==saved.finalStamp);
    if (poll) poll(done,done);
    restored->current->upload(renderer);
    journal.emplace(std::move(log));
    active=std::move(restored);
    disabled=false;
    autosaves=active->stats().autosaveRequests;
    active->say(saved.recovered ? "PREVIOUS SAVE RECOVERED" : "GAME LOADED");
}
} // namespace dao::vita::adventure
