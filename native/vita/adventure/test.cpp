#include "session.h"
#include "play.h"
#include "caption.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <limits>
#include <stdexcept>

namespace {
using namespace dao::vita;
using namespace dao::vita::adventure;
void check(bool condition, const char *what)
{
    if (!condition) throw std::runtime_error(what);
}

class Observer final : public Renderer {
public:
    void upload(const Upload &u) override
    {
        check(u.vertices && u.meshes && u.header.instances,"empty campaign upload");
        ++uploads;
    }
    void resize(unsigned,unsigned) override {}
    dao::gfx::Usage usage() const override { return {}; }
    dao::gfx::Timing render(const Frame &frame,dao::gfx::Image *) override
    {
        check(!frame.batches.empty(),"empty campaign view");
        for (const auto &batch : frame.batches)
            for (const auto x : batch.clip) check(std::isfinite(x),"nonfinite view");
        ++frames;
        return {};
    }
    unsigned frames=0, uploads=0;
};

void synthetic()
{
    check(caption("You <emp>did</EMP> it!<br />Go <i>north</i>.")=="You did it!\nGo north.",
          "style tags leaked into a caption");
    check(caption("1 < 2 > 0, <stone> and <em")=="1 < 2 > 0, <stone> and <em",
          "unrecognized caption text was discarded");
    check(caption("<emp><FirstName/></emp>, <FIRSTNAME/>!","Ari")=="Ari, Ari!" &&
          caption("<FirstName/>","<br/>")=="<br/>" &&
          caption("<FirstName/> <DogName/>")=="<FirstName/> <DogName/>",
          "hero name substitution dropped or interpreted literal text");
    GameRandom random{{10000000,10000001,10000002,10000003}};
    check(random.next()==3865477441u,"bad first game random word");
    const auto saved=random;
    check(random.next()==1415506698u,"bad next game random word");
    for (unsigned i=2; i<499; ++i) random.next();
    check(random.next()==852051283u,"bad long game random sequence");
    random=saved;
    check(random.next()==1415506698u,"random checkpoint did not restore");
    bool rejected=false;
    try { Session empty(Files{}); }
    catch (const std::runtime_error &) { rejected=true; }
    check(rejected,"no party accepted");
    check(campaign::interactionSmokeTest(),"campaign handler smoke test");
}

void frame(Session &game, Observer &sink)
{
    const auto actor=game.location(game.leaderId());
    const auto p=game.scene().physics().feet();
    const auto facing=game.scene().leaderFacing();
    check(actor && actor->area!=world::unknown && actor->position==campaign::ScriptVector{p.x,p.y,p.z}
          && actor->orientation==campaign::ScriptVector{std::sin(facing),std::cos(facing),0},
          "script player transform is stale");
    check(!game.location(world::unknown),"unknown object has a position");
    Frame frame;
    for (const float t : {.5f,1.f}) {
        game.prepare(frame,960,544,t);
        sink.render(frame,nullptr);
        check(game.location(game.leaderId())==actor,"presentation changed a script transform");
    }
}

std::string current(const Session &game)
{
    const auto &a=game.area();
    return std::string(a.text(a.objects.front().resource));
}

float distance(const world::Object &o, Vec3 feet)
{
    const float x=o.feet.x-feet.x, y=o.feet.y-feet.y;
    return std::hypot(std::hypot(x,y),o.feet.z-feet.z);
}

void menus(Session &game,Observer &sink)
{
    using Key=ui::Panel::Key;
    const auto start=game.scene().physics().feet();
    const auto stream=game.stream().state;
    const auto messages=game.pendingEvents();
    auto draw=[&] {
        Frame f;
        game.prepare(f,720,408,1);
        const auto batches=f.batches.size();
        game.overlay(f);
        check(!f.ui.empty() && f.ui.size()<=4096 && batches==f.batches.size(),"bad campaign panel");
        sink.render(f,nullptr);
    };
    game.pause();
    check(game.paused(),"cannot pause");
    check(game.interactionHint().empty(),"interaction prompt over a menu");
    draw();
    Input movement;
    movement.forward=1;
    movement.inspect=true;
    movement.reset=true;
    for (unsigned i=0;i<120;++i) game.tick(movement);
    game.press(Key::down);
    game.press(Key::confirm);
    check(game.paused(),"missing party screen");
    game.press(Key::pageDown);
    draw();
    game.press(Key::cancel);
    for (unsigned i=0; i<3; ++i) game.press(Key::down);
    game.press(Key::confirm);
    game.press(Key::pageDown);
    check(game.paused(),"missing controls screen");
    draw();
    game.press(Key::cancel);
    if (const auto *state=game.inventory()) {
        const auto &bag=state->holders.at(state->party);
        for (unsigned i=0;i<4;++i) game.press(Key::down);
        game.press(Key::confirm);
        const auto &view=game.activePanel();
        const auto categories=view.rowCount();
        check(categories>=3 && !view.selected(),"missing inventory");
        unsigned opened=0;
        for (std::size_t page=0;page<categories;++page) {
            if (page) game.press(Key::down);
            check(view.selected()==page,"wrong inventory category");
            draw();
            game.press(Key::confirm);
            draw();
            const auto count=view.rowCount();
            if (page<2) {
                const auto size=page ? bag.plot.size() : bag.backpack.size();
                check(count==std::max<std::size_t>(1,size),"wrong backpack count");
            }
            check(count && !view.selected(),"empty inventory panel");
            game.press(Key::pageDown);
            const auto selected=view.selected();
            game.press(Key::confirm);
            if (view.showingText()) {
                draw();
                game.press(Key::cancel);
                check(view.rowCount()==count && view.selected()==selected,"lost item selection");
                ++opened;
            }
            game.press(Key::cancel);
            check(view.rowCount()==categories && view.selected()==page,"lost inventory category");
        }
        check(opened || (bag.backpack.empty() && bag.plot.empty()),"missing item details");
        game.press(Key::cancel);
    }
    game.press(Key::cancel);
    const auto end=game.scene().physics().feet();
    check(!game.paused() && !game.busy() && start.x==end.x && start.y==end.y && start.z==end.z &&
          game.stream().state==stream && game.pendingEvents()==messages && !game.stats().orders,
          "paused world accepted input");
}

void entrances(const Session &game)
{
    const auto &area=game.area();
    for (unsigned i=1; i<area.objects.size(); ++i) {
        const auto &object=area.objects[i];
        const auto link=area.configuredLink(object);
        if (!link || !object.active || !world::equal(link.area,"world_map")) continue;
        float nearest=1.e9f;
        std::string start;
        for (const auto &p : area.objects) {
            if (p.type!=world::Type::waypoint || !p.tag) continue;
            const auto d=distance(p,{object.feet.x,object.feet.y,object.feet.z});
            if (d<nearest) { start=area.text(p.tag); nearest=d; }
        }
        std::printf("object=%u type=%u waypoint=%s distance=%.2f\n",
            i,unsigned(object.type),start.c_str(),nearest);
    }
}

void talk(Session &game,Observer &sink,bool cancel)
{
    using Key=ui::Panel::Key;
    const auto &area=game.area();
    const auto feet=game.scene().physics().feet();
    float best=std::numeric_limits<float>::infinity();
    unsigned target=world::unknown, speakers=0;
    for (unsigned i=1;i<area.objects.size();++i) {
        const auto pos=game.speakerPosition(i);
        const auto *b=area.behavior(i);
        if (!pos || !b || !b->conversation || world::equal(area.text(b->conversation),"none")) continue;
        ++speakers;
        const auto d=std::hypot(feet.x-pos->x,feet.y-pos->y);
        if (d<best) { target=i; best=d; }
    }
    check(speakers,"no bound speakers");
    const auto &p=game.stats();
    bool attempted=false;
    for (unsigned i=0;i<480 && !game.paused() && !game.busy();++i) {
        const auto pos=game.speakerPosition(target);
        check(pos.has_value(),"speaker disappeared");
        const auto player=game.scene().physics().feet();
        const auto angle=std::atan2(pos->x-player.x,pos->y-player.y)-game.scene().heading();
        Input input;
        const auto near=game.nearest();
        if (near && near->visible && near->index==target) {
            const auto before=game.stream().state;
            const auto orders=game.stats().orders;
            check(game.interactionHint().find("Talk")==0 && game.stream().state==before &&
                  game.stats().orders==orders,"speaker hint changed the interaction");
            input.inspect=true;
        }
        else {
            input.forward=std::cos(angle);
            input.right=std::sin(angle);
        }
        game.tick(input);
        if (input.inspect) { attempted=true; break; }
        if (i%6==0) frame(game,sink);
    }
    const auto stopped=game.scene().physics().feet();
    const auto opened=game.stream().state;
    const auto instructions=p.instructions;
    unsigned steps=0;
    for (; steps<128 && game.paused() && game.conversing();++steps) {
        Frame image;
        game.prepare(image,720,408,.5f);
        game.overlay(image);
        check(!image.ui.empty() && image.ui.size()<=4096,"invalid dialogue overlay");
        sink.render(image,nullptr);
        game.tick({1,0});
        game.press(cancel ? Key::cancel : Key::confirm);
        if (p.eventErrors) break;
    }
    std::printf("speakers=%u range=%.2f walked=%.2f inspect=%u conversations=%u lines=%u replies=%u "
                "plots=%u presses=%u\n",speakers,best,game.scene().stats().travelled,
                unsigned(attempted),p.conversations,p.lines,p.replies,p.plotChanges,steps);
    if (!game.lastError().empty()) std::fprintf(stderr,"last handler error: %s\n",game.lastError().c_str());
    check(attempted && p.conversations==1 && p.lines && steps && !game.conversing() &&
          !p.eventErrors && !p.refused,"dialogue did not complete");
    check(stopped.x==game.scene().physics().feet().x && stopped.y==game.scene().physics().feet().y,
          "moved during dialogue");
    if (cancel)
        check(steps==1 && !game.paused() && !p.replies && p.instructions==instructions &&
              game.stream().state==opened,"cancel advanced the conversation");
}

void destination(Session &game, Observer &sink)
{
    const auto &area=game.area();
    const auto start=game.scene().physics().feet();
    unsigned target=0;
    for (unsigned i=1; i<area.objects.size(); ++i) {
        const auto &o=area.objects[i];
        const auto link=area.configuredLink(o);
        if (!link || !o.active || !world::equal(link.area,"world_map")) continue;
        if (!target || distance(o,start)<distance(area.objects[target],start)) target=i;
    }
    check(target,"no map link");
    const auto &object=area.objects[target];
    for (unsigned i=0; i<480 && !game.busy() && !game.paused(); ++i) {
        const auto feet=game.scene().physics().feet();
        const auto angle=std::atan2(object.feet.x-feet.x,object.feet.y-feet.y)-game.scene().heading();
        Input controls;
        if (const auto t=game.nearest(); t && t->index==target && t->visible)
            controls.inspect=!game.stats().orders;
        else {
            controls.forward=std::cos(angle);
            controls.right=std::sin(angle);
        }
        game.tick(controls);
        if (i%6==0) frame(game,sink);
    }
    const auto &p=game.stats();
    std::printf("walked=%.2f orders=%u map=%u picker=%u triggers=%u/%u failures=%u/%u module=%u\n",
                game.scene().stats().travelled,p.orders,game.travel().visible,game.partySelection(),
                p.triggerEntries,p.triggerExits,p.triggerErrors,p.eventErrors,p.moduleEvents);
    if (!game.lastError().empty()) std::fprintf(stderr,"last handler error: %s\n",game.lastError().c_str());
    check(game.paused() && (game.travel().visible || game.partySelection()) && p.moduleEvents,
          "map request did not reach a campaign menu");
    Frame f;
    game.prepare(f,960,544,.5f);
    game.overlay(f);
    check(!f.ui.empty() && f.ui.size()<=4096,"missing travel panel");
    game.press(ui::Panel::Key::cancel);
    check(!game.busy(),"cancelling caused a transition");
}

// Scripted *controls* against live Box3D, never a direct set-position.
// The optional private fixture starts at a reciprocal pair of entrances.
template<class Controls>
void walk(Session &game, Controls &driver, Observer &sink, const std::string &dest, bool refused=false)
{
    auto &area=game.area();
    unsigned index=0;
    auto feet=game.scene().physics().feet();
    for (unsigned i=1; i<area.objects.size(); ++i) {
        const auto &o=area.objects[i];
        const auto link=area.configuredLink(o);
        if (!link || !o.active || world::equal(link.area,"world_map") ||
            (!dest.empty() && !world::equal(link.area,dest))) continue;
        if (!index || distance(o,feet)<distance(area.objects[index],feet)) index=i;
    }
    check(index!=0,"no reciprocal entrance");
    const auto &door=area.objects[index];
    const auto requested=area.configuredLink(door);
    const std::string target(requested.area), waypoint(requested.waypoint);
    const auto first=game.stream().state;
    check(!driver.use(index) && !game.busy() && first==game.stream().state,
          "used remote link or consumed random input");
    for (unsigned i=0; i<480 && !game.busy(); ++i) {
        if (game.conversing()) {
            frame(game,sink);
            driver.press(ui::Panel::Key::confirm);
            continue;
        }
        const auto &scene=game.scene();
        feet=scene.physics().feet();
        const auto near=game.nearest();
        Input controls;
        if (near && near->index==index && near->visible) {
            check(!game.interactionHint().empty(),"missing interaction at an accessible doorway");
            controls.inspect=true;
        }
        else {
            const float bearing=std::atan2(door.feet.x-feet.x,door.feet.y-feet.y)-scene.heading();
            controls.right=std::sin(bearing);
            controls.forward=std::cos(bearing);
        }
        driver.tick(controls);
        if (controls.inspect && !game.busy() && !game.paused()) {
            std::printf("use refused: %s\n",game.message() ? game.message() : "no message");
            break;
        }
        if (!(i%4)) frame(game,sink);
    }
    std::printf("walked=%.2f distance_to_entrance=%.2f blocked=%u orders=%u\n",
                game.scene().stats().travelled,distance(door,game.scene().physics().feet()),
                game.scene().stats().blocked,game.stats().orders);
    check(game.busy(),"failed to reach a scripted departure");
    const auto old=current(game);
    const auto stopped=game.scene().physics().feet();
    driver.tick({1,0});
    check(current(game)==old && stopped.x==game.scene().physics().feet().x &&
          first==game.stream().state,"input or effects committed while staging");
    if (refused) {
        const auto uploads=sink.uploads;
        const auto before=game.stats();
        check(!driver.finish(sink) && !game.busy() && sink.uploads==uploads,
              "failed load replaced the live scene");
        const auto p=game.scene().physics().feet();
        check(current(game)==old && p.x==stopped.x && p.y==stopped.y && p.z==stopped.z &&
              game.stream().state==first && game.stats().arrivals==before.arrivals &&
              game.stats().instructions==before.instructions &&
              game.stats().refused==before.refused+1,"failed load committed game state");
        frame(game,sink);
        check(game.nearest() && game.nearest()->visible,"old world did not survive failed load");
        return;
    }
    check(driver.finish(sink),"failed transition read");
    if (const auto *placed=game.placedInventory()) {
        check(game.inventory() && placed->party==game.inventory()->party,
              "area templates use a different party");
        placed->validate();
        for (const auto &[id,actor] : placed->templateActors)
            check(id==actor.id && id!=placed->party && !game.inventory()->holders.count(id),
                  "placed creature reused a party or saved holder ID");
    }
    check(world::equal(current(game),target),"wrong area");
    const auto *entry=game.area().arrival({target,waypoint});
    check(entry && distance(*entry,game.scene().physics().feet())<1.5f,
          "did not spawn at authored destination");
    frame(game,sink);
}

// Mutate only disposable copies. These checks exercise the real loader,
// not a test hook that manufactures a failed transition.
void failures(Files files)
{
    namespace fs=std::filesystem;
    const fs::path originalAreas=files.areas();
    auto sources=files.catalog;
    const auto source=files.directory;
    const auto key=files.start.resource;
    const auto root=fs::temp_directory_path()/
        ("dao-route-test-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    check(fs::create_directory(root),"cannot create private staging directory");
    struct Cleanup {
        fs::path root;
        ~Cleanup() { std::error_code ignore; fs::remove_all(root,ignore); }
    } cleanup{root};
    fs::permissions(root,fs::perms::owner_all);
    fs::create_directory(root/"areas");
    fs::create_directory(root/"scenes");
    auto copy=[&](const std::string &name, const char *ext) {
        const fs::path dir=sources.empty() ? fs::path(source)/"scenes" : fs::path(sources.at("scene-"+name));
        const auto leaf=name+ext;
        if (std::string_view(ext)!=".dpl" || fs::exists(dir/leaf))
            fs::copy_file(dir/leaf,root/"scenes"/leaf);
    };
    fs::copy_file(originalAreas/(key+".daw"),root/"areas"/(key+".daw"));
    for (const char *ext : {".bin",".dav",".dpl"}) copy(key,ext);
    files.catalog.clear();
    files.directory=root.string();
    // Resolve the real starting position before preparing the disposable
    // two-area campaign. No files in the original installation are changed.
    std::string dest,waypoint;
    {
        Observer preview;
        Session start(std::move(files));
        check(start.finish(preview),"bad fixture start");
        const auto &area=start.area();
        const auto feet=start.scene().physics().feet();
        const world::Object *closest=nullptr;
        for (const auto &o : area.objects) {
            const auto link=area.configuredLink(o);
            if (link && o.active && !world::equal(link.area,"world_map") &&
                (!closest || distance(o,feet)<distance(*closest,feet))) closest=&o;
        }
        check(closest,"no fixture departure");
        const auto link=area.configuredLink(*closest);
        dest=link.area;
        waypoint=link.waypoint;
    }
    for (const char *name : {"start.txt","core.tlk","campaign.tlk","rules.dvi","rules.dva","rules.dvm",
                             "rules.dvp","rules.dvs","rules.dvc","rules.dvg","rules.dvo","rules.dve"}) {
        if (!sources.empty() && !sources.count(name)) continue;
        const auto dir=fs::path(sources.empty() ? source : sources.at(name));
        if (fs::exists(dir/name)) fs::copy_file(dir/name,root/name);
    }
    for (const auto &name : {key,dest}) {
        const auto leaf=name+".dvt";
        if (fs::exists(originalAreas/leaf)) fs::copy_file(originalAreas/leaf,root/"areas"/leaf);
    }
    auto next=world::Area::read(originalAreas.string(),dest);
    const auto *entry=next.arrival({dest,waypoint});
    check(entry,"no fixture arrival");
    auto write=[&] {
        const auto data=next.encode();
        std::ofstream out(root/"areas"/(dest+".daw"),std::ios::binary);
        out.write(reinterpret_cast<const char *>(data.data()),data.size());
        out.close();
        check(bool(out),"cannot write test area");
    };
    write();
    for (const char *ext : {".bin",".dav",".dpl"}) copy(dest,ext);
    Observer sink;
    Play play(Files::read(root.string(),8u<<20),(root/"saves").string());
    check(play.finish(sink) && play.recording(),"cannot start recovery recording");
    auto &game=play.game();
    // Withhold one payload after identifying the complete installation.
    // On replay the storage error will no longer occur.
    const auto dav=fs::path("scenes")/(dest+".dav");
    fs::rename(root/dav,root/"withheld");
    walk(game,play,sink,dest,true);
    const auto before=game.stream().state;
    // A saved WAIT may already have finished and run its completion
    // script during the approach. Only the failed travel must be inert.
    const auto progress=game.stats();
    const auto waiting=game.pendingEvents();
    auto retry=[&](bool enter) {
        Input action;
        action.inspect=true;
        play.tick(action);
        check(game.busy() && play.finish(sink)==enter,"unexpected retry result");
        check(enter || (before==game.stream().state && sink.uploads==1 &&
                        game.stats().arrivals==0 && game.stats().instructions==progress.instructions &&
                        game.stats().randomWords==progress.randomWords &&
                        game.stats().plotChanges==progress.plotChanges &&
                        game.stats().ordersFinished==progress.ordersFinished && game.pendingEvents()==waiting),
              "failed retry committed effects");
        frame(game,sink);
    };
    std::ofstream(root/dav,std::ios::binary).write("short",5);
    retry(false);
    fs::remove(root/dav);
    fs::rename(root/"withheld",root/dav);
    auto &point=next.objects.at(std::size_t(entry-next.objects.data()));
    const auto saved=point.feet;
    point.feet.x+=10000;
    write();
    retry(false);
    point.feet=saved;
    write();
    retry(true);
    check(game.stats().refused==3 && game.stats().arrivals==1 &&
          sink.uploads==2 && world::equal(current(game),dest),"failed to recover after retries");
    const auto stamp=checkpoint::snapshot(game);
    play.save(2);
    play.load(2,sink);
    const auto &restored=play.game();
    check(restored.stats().refused==3 && restored.stats().arrivals==1 &&
          checkpoint::snapshot(restored)==stamp && current(restored)==dest,
          "replay repeated or lost a failed transition");
    std::printf("rejected missing, truncated and blocked destinations, entered once and restored\n");
}

void run(const std::string &folder,const std::string &mode)
{
    const std::filesystem::path location(folder);
    auto files=location.extension()==".idx" ?
        Files::readCache(location.parent_path().string(),location.stem().string(),8u<<20) :
        Files::read(folder,8u<<20);
    if (mode=="--refuse") return failures(std::move(files));
    Observer sink;
    if (mode.rfind("--",0)!=0 && !mode.empty()) {
        files.start.resource=mode;
        files.start.waypoint.clear();
    }
    Session game(std::move(files));
    check(!game.location(game.leaderId()),"player placed before the first load");
    check(game.busy() && game.finish(sink),"initial scene not loaded");
    const auto first=current(game);
    frame(game,sink);
    if (mode=="--menus") {
        menus(game,sink);
    } else if (mode=="--talk" || mode=="--cancel") {
        talk(game,sink,mode=="--cancel");
    } else if (mode=="--entrances") {
        entrances(game);
    } else if (mode=="--travel") {
        destination(game,sink);
    } else if (mode=="--round-trip") {
        walk(game,game,sink,{});
        walk(game,game,sink,first);
        check(current(game)==first && game.stats().arrivals==2 &&
              game.stats().instructions && game.stats().orders==2,"round trip incomplete");
    } else {
        for (unsigned i=0; i<180; ++i) {
            Input controls;
            if (i<120) controls.forward=i<60 ? .6f : -.6f;
            else controls.lookX=i<150 ? .5f : -.5f;
            game.tick(controls);
            frame(game,sink);
        }
        check(game.scene().stats().moves>0,"movement loop did not run");
        std::printf("distance=%.2f blocked=%u\n",game.scene().stats().travelled,game.scene().stats().blocked);
    }
    std::printf("uploads=%u frames=%u arrivals=%u commands=%u instructions=%u random_words=%u\n",
        sink.uploads,sink.frames,game.stats().arrivals,game.stats().orders,game.stats().instructions,
        game.stats().randomWords);
    const auto &p=game.stats();
    if (!game.lastError().empty()) std::fprintf(stderr,"last handler error: %s\n",game.lastError().c_str());
    std::printf("conversations=%u lines=%u replies=%u plot_changes=%u\n",
        p.conversations,p.lines,p.replies,p.plotChanges);
    std::printf("crossings=%u/%u trigger_errors=%u delivered=%u/%u unbound=%u event_errors=%u pending=%zu\n",
        p.triggerEntries,p.triggerExits,p.triggerErrors,p.moduleEvents,p.objectEvents,
        p.pendingReceivers,p.eventErrors,game.pendingEvents());
}
} // namespace

int main(int argc,char **argv) try
{
    synthetic();
    if (argc>1) run(argv[1],argc==3 ? argv[2] : "");
    return 0;
} catch (const std::exception &error) {
    std::fprintf(stderr,"%s\n",error.what());
    return 1;
}
