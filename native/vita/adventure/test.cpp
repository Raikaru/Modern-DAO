#include "session.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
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
    Frame frame;
    for (const float t : {.5f,1.f}) {
        game.prepare(frame,960,544,t);
        sink.render(frame,nullptr);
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

// Scripted *controls* against live Box3D, never a direct set-position.
// The optional private fixture starts at a reciprocal pair of entrances.
void walk(Session &game, Observer &sink, const std::string &dest, bool refused=false)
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
    check(!game.use(index) && !game.busy() && first==game.stream().state,
          "used remote link or consumed random input");
    for (unsigned i=0; i<480 && !game.busy(); ++i) {
        const auto &scene=game.scene();
        feet=scene.physics().feet();
        const auto near=game.nearest();
        Input controls;
        if (near && near->index==index && near->visible) controls.inspect=true;
        else {
            const float bearing=std::atan2(door.feet.x-feet.x,door.feet.y-feet.y)-scene.heading();
            controls.right=std::sin(bearing);
            controls.forward=std::cos(bearing);
        }
        game.tick(controls);
        if (controls.inspect && !game.busy()) {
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
    game.tick({1,0});
    check(current(game)==old && stopped.x==game.scene().physics().feet().x &&
          first==game.stream().state,"input or effects committed while staging");
    if (refused) {
        const auto uploads=sink.uploads;
        const auto before=game.stats();
        check(!game.finish(sink) && !game.busy() && sink.uploads==uploads,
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
    check(game.finish(sink),"failed transition read");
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
    const fs::path source=files.directory;
    const auto &key=files.start.resource;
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
    auto copy=[&](const fs::path &p) { fs::copy_file(source/p,root/p); };
    copy(fs::path("areas")/(key+".daw"));
    for (const char *ext : {".bin",".dav"}) copy(fs::path("scenes")/(key+ext));
    files.directory=root.string();
    Observer sink;
    Session game(std::move(files));
    check(game.finish(sink),"bad fixture start");
    const auto &area=game.area();
    const auto feet=game.scene().physics().feet();
    const world::Object *closest=nullptr;
    for (const auto &o : area.objects) {
        const auto link=area.configuredLink(o);
        if (link && o.active && !world::equal(link.area,"world_map") &&
            (!closest || distance(o,feet)<distance(*closest,feet))) closest=&o;
    }
    check(closest,"no fixture departure");
    const auto link=area.configuredLink(*closest);
    const std::string dest(link.area);
    auto next=world::Area::read((source/"areas").string(),dest);
    const auto *entry=next.arrival(link);
    check(entry,"no fixture arrival");
    auto write=[&] {
        const auto data=next.encode();
        std::ofstream out(root/"areas"/(dest+".daw"),std::ios::binary);
        out.write(reinterpret_cast<const char *>(data.data()),data.size());
        out.close();
        check(bool(out),"cannot write test area");
    };
    write();
    // Missing target scene. The old scene must remain ready to render.
    walk(game,sink,dest,true);
    const auto before=game.stream().state;
    auto retry=[&](bool enter) {
        Input action;
        action.inspect=true;
        game.tick(action);
        check(game.busy() && game.finish(sink)==enter,"unexpected retry result");
        check(enter || (before==game.stream().state && sink.uploads==1 &&
                        game.stats().arrivals==0 && game.stats().instructions==0),
              "failed retry committed effects");
        frame(game,sink);
    };
    const auto dav=fs::path("scenes")/(dest+".dav");
    copy(fs::path("scenes")/(dest+".bin"));
    copy(dav);
    fs::resize_file(root/dav,32);
    retry(false);
    fs::remove(root/dav);
    copy(dav);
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
    std::printf("rejected missing, truncated and blocked destinations, then entered once\n");
}

void run(const std::string &folder,const std::string &mode)
{
    auto files=Files::read(folder,8u<<20);
    if (mode=="--refuse") return failures(std::move(files));
    Observer sink;
    if (mode!="--round-trip" && !mode.empty()) {
        files.start.resource=mode;
        files.start.waypoint.clear();
    }
    Session game(std::move(files));
    check(game.busy() && game.finish(sink),"initial scene not loaded");
    const auto first=current(game);
    frame(game,sink);
    if (mode=="--round-trip") {
        walk(game,sink,{});
        walk(game,sink,first);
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
