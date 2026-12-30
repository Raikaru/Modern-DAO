#include "wire.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>

namespace dao::vita::adventure::checkpoint {
namespace {
namespace fs = std::filesystem;
using Bytes = std::vector<wire::Byte>;
const Identity identity{std::string(32,'a'),17,{21,34,55,89}};

void check(bool condition,const char *message)
{
    if (!condition) throw std::runtime_error(message);
}
template<class Action> void rejected(Action action)
{
    try { action(); }
    catch (const std::exception &) { return; }
    throw std::runtime_error("Invalid checkpoint operation succeeded");
}

struct Scratch {
    fs::path path;
    explicit Scratch(const fs::path &base)
    {
        const auto id = std::chrono::steady_clock::now().time_since_epoch().count();
        path = base/("checkpoint-tests-"+std::to_string(id));
        check(fs::create_directory(path),"Cannot create unique test directory");
    }
    ~Scratch()
    {
        std::error_code error;
        fs::remove_all(path,error);
    }
};
Bytes read(const fs::path &file)
{
    std::ifstream stream(file,std::ios::binary);
    check(bool(stream),"Missing test file");
    return Bytes(std::istreambuf_iterator<char>{stream},{});
}
void write(const fs::path &file,const Bytes &bytes)
{
    std::ofstream stream(file,std::ios::binary|std::ios::trunc);
    stream.write(reinterpret_cast<const char *>(bytes.data()),std::streamsize(bytes.size()));
    stream.close();
    check(bool(stream),"Cannot write test file");
}

creation::Draft draft()
{
    creation::Draft result;
    result.identity = {2,2,3,1,"A\xc3\xab","ef_test",16};
    result.spent = {1,3,0,0,1,0};
    result.skills = {100100};
    result.talents = {100075,6};
    return result;
}

void primitives()
{
    check(Digest().bytes("123456789",9).value() == 0xcbf43926u,"CRC32 differs");
    const unsigned char raw[]{0x12,0x34,0x56,0x78};
    check(Digest().bytes(raw,4).value() == Digest().word(0x78563412).value(),"Host endian leak");
    check(Digest().scalar(-0.f).value() != Digest().scalar(0.f).value(),"Signed zero lost");
    check(Digest().text("x").text("y").value() != Digest().text("xy").value(),"Ambiguous text");
    auto invalid = identity;
    invalid.content[3] = 'Z';
    rejected([&]{ Journal j(invalid); });
    auto unsafe = draft();
    unsafe.identity.name = "\xc0\x80";
    rejected([&]{ Journal j(identity,unsafe); });
    unsafe = draft();
    unsafe.identity.preset = "../bad";
    rejected([&]{ Journal j(identity,unsafe); });
    unsafe = draft();
    unsafe.talents.front() = unsafe.skills.front();
    rejected([&]{ Journal j(identity,unsafe); });
    Journal j(identity);
    Controls controls;
    controls.face = std::numeric_limits<float>::infinity();
    rejected([&]{ j.tick(controls); });
    rejected([&]{ j.key(6); });
    rejected([&]{ j.use(1,2,true); });
    rejected([&]{ j.transition("",true,0); });
    rejected([&]{ j.transition("invalid.area",false,0); });
    check(!j.events() && !j.bytes(),"Rejected inputs altered the journal");
    Cursor active(j);
    j.pause();
    Event event;
    rejected([&]{ active.next(event); });
}

// A small deterministic state machine exercises actual pause, menu,
// interaction, attack and area commit ordering across a reload.
struct Simulation {
    float x{}, y{}, facing{}, zoom{};
    unsigned ticks{}, choice{}, uses{}, attackTarget{};
    bool paused{};
    std::string area;
    void tick(const Controls &input)
    {
        check(!paused,"Simulation advanced while paused");
        x += input.right;
        y += input.forward;
        facing = input.face.value_or(facing+input.lookX-input.lookY);
        zoom += input.zoom;
        if (input.inspect) ++uses;
        if (input.order) attackTarget = 19;
        if (input.reset) { facing = 0; zoom = 0; }
        ++ticks;
    }
    bool use(unsigned index,unsigned slot)
    {
        if (index != 17 || slot != 1 || paused) return false;
        ++uses;
        return true;
    }
    bool attack(unsigned index)
    {
        if (index >= 50 || paused) return false;
        attackTarget = index;
        return true;
    }
    unsigned stamp() const
    {
        return Digest().scalar(x).scalar(y).scalar(facing).scalar(zoom).word(ticks)
                       .word(choice).word(uses).word(attackTarget).word(paused).text(area).value();
    }
    void replay(const Saved &save)
    {
        Cursor cursor(save.journal);
        Event event;
        unsigned events = 0;
        while (cursor.next(event)) {
            ++events;
            switch (event.kind) {
            case Kind::tick: {
                Controls controls;
                event.controls.apply(controls);
                tick(controls);
                break;
            }
            case Kind::pause: paused = true; break;
            case Kind::key:
                check(paused,"Stray menu input");
                if (event.key == 1) ++choice;
                if (event.key == 4) paused = false;
                break;
            case Kind::use:
                check(use(event.index,event.slot) == event.accepted,"Use result diverged");
                break;
            case Kind::attack:
                check(attack(event.index) == event.accepted,"Attack result diverged");
                break;
            case Kind::transition:
                if (event.committed) area = event.area;
                check(event.stamp == stamp(),"Area commit diverged");
                break;
            }
        }
        check(events == save.journal.events() && ticks == save.journal.ticks(),"Replay counts changed");
        check(save.finalStamp == stamp(),"Restored state differs");
    }
};

void arrivals(const fs::path &root)
{
    Store store(root.string());
    Journal log(identity,draft());
    log.transition("second_area",true,42);
    const Arrival entry{1,0,42,{1,2,3,4}};
    store.save(2,log,42,&entry);
    auto first=store.load(2,identity);
    const auto cache=store.arrival(2,first);
    check(cache && cache->data==entry.data && cache->stamp==42,"No arrival for generation one");
    store.save(2,log,43,&entry);
    auto next=store.load(2,identity);
    check(bool(store.arrival(2,next)) && bool(store.arrival(2,first)),"Lost previous arrival");
    const auto path=root/"slot2-b.arrival";
    auto data=read(path);
    data.at(data.size()-5)^=1;
    write(path,data);
    check(!store.arrival(2,next) && store.load(2,identity).finalStamp==43,"Cache damaged journal");
    write(path,read(root/"slot2-a.arrival"));
    check(!store.arrival(2,next),"Accepted stale arrival");
    write(path,Bytes{1});
    check(!store.arrival(2,next),"Accepted truncated arrival");
    fs::remove(path);
    check(!store.arrival(2,next),"Expected journal-only save");
}

void scripted(const fs::path &root)
{
    Store store(root.string());
    auto input = draft();
    Journal journal(identity,input);
    Simulation game;
    game.area = "starting_area";
    journal.transition(game.area,true,game.stamp());
    Controls controls;
    for (unsigned i = 0; i < 3500; ++i) {
        controls.right = float(i%11)*.0625f;
        controls.forward = -float(i%13)*.03125f;
        controls.lookX = float(i%5)*.125f;
        controls.lookY = float(i%17)*.015625f;
        controls.zoom = i%20 ? -0.f : 1.f;
        controls.inspect = i%23 == 0;
        controls.order = i%29 == 0;
        controls.reset = i%67 == 0;
        if (i%7) controls.face = float(i%3)*.25f;
        else controls.face.reset();
        game.tick(controls);
        journal.tick(controls);
        if (i%77 == 0) {
            game.paused = true;
            journal.pause();
            ++game.choice;
            journal.key(1);
            game.paused = false;
            journal.key(4);
        }
    }
    for (int n = 0; n < 42; ++n) { game.tick(controls); journal.tick(controls); }
    journal.use(17,1,game.use(17,1));
    journal.use(19,0,game.use(19,0));
    journal.attack(15,game.attack(15));
    journal.attack(50,game.attack(50));
    journal.transition("unavailable",false,game.stamp());
    game.area = "finish_area";
    journal.transition(game.area,true,game.stamp());
    store.save(7,journal,game.stamp());
    auto saved = store.load(7,identity);
    const auto &actual = saved.journal.draft().value();
    const auto &a = actual.identity;
    const auto &b = input.identity;
    check(a.race == b.race && a.classId == b.classId && a.gender == b.gender &&
          a.background == b.background && a.name == b.name && a.preset == b.preset &&
          a.soundset == b.soundset && actual.spent == input.spent &&
          actual.skills == input.skills && actual.talents == input.talents,"Draft changed");
    Simulation{}.replay(saved);
    std::printf("script_ticks=%u events=%u payload_bytes=%u final_crc=%08x\n",
                journal.ticks(),journal.events(),journal.bytes(),saved.finalStamp);
    ++saved.finalStamp;
    rejected([&]{ Simulation{}.replay(saved); });
    --saved.finalStamp;
    game.tick(controls);
    saved.journal.tick(controls);
    store.save(7,saved.journal,game.stamp());
    Simulation{}.replay(store.load(7,identity));
}

void boundaries(const fs::path &root)
{
    Store store(root.string());
    Journal journal(identity);
    for (unsigned i = 0; i < wire::pageBytes-13; ++i) journal.pause();
    struct External : Controls {} input;
    input.right = -0.f;
    input.face = -0.f;
    journal.tick(input);
    journal.tick(input);
    store.save(4,journal,11);
    auto resume = store.load(4,identity);
    for (unsigned i = 0; i < 15; ++i) resume.journal.tick(input);
    input.face.reset();
    resume.journal.tick(input);
    store.save(4,resume.journal,22);
    auto back = store.load(4,identity);
    Cursor cursor(back.journal);
    Event event;
    unsigned ticks = 0;
    while (cursor.next(event)) if (event.kind == Kind::tick) {
        ++ticks;
        check(std::signbit(event.controls.right),"Axis bits changed");
        check(ticks == 18 ? !event.controls.face :
              event.controls.face && std::signbit(*event.controls.face),"Face flag or bits changed");
    }
    check(ticks == 18 && back.journal.ticks() == ticks,"Run failed after append");
    Journal idle(identity);
    for (unsigned i = 0; i < maxTicks; ++i) idle.tick({});
    check(idle.ticks() == maxTicks && idle.bytes() == 7,"Unexpected idle run size");
    store.save(5,idle,42);
    auto max = store.load(5,identity);
    check(max.journal.events() == maxTicks && max.finalStamp == 42,"Lost long run");
    rejected([&]{ idle.tick({}); });
    rejected([&]{ store.save(5,idle,7); });
    check(store.load(5,identity).finalStamp == 42,"Overflow replaced valid slot");
    Journal changing(identity);
    Controls all;
    rejected([&]{
        for (unsigned i = 0; i < maxTicks; ++i) {
            all.right = all.forward = all.lookX = all.lookY = all.zoom = i%2 ? 1.f : -1.f;
            all.face = all.right;
            changing.tick(all);
        }
    });
    check(changing.ticks() < maxTicks && changing.bytes() <= wire::maxPayload &&
          changing.bytes()+26 > wire::maxPayload,"File bound failed");
    rejected([&]{ store.save(5,changing,3); });
}

void slotTitles(const fs::path &root)
{
    Store store(root.string());
    auto hero=draft();
    Journal first(identity,hero);
    first.transition("first_area",true,1);
    first.transition("blocked",false,1);
    store.save(6,first,1);

    auto name=hero.identity.name;
    hero.identity.name="Other";
    Journal second(identity,hero);
    second.transition("first_area",true,1);
    second.tick({});
    second.transition("second_area",true,2);
    store.save(6,second,2);

    auto slots=store.describe(6,identity);
    check(slots.current.hero=="Other" && slots.current.area=="second_area" &&
          slots.previous.hero==name && slots.previous.area=="first_area",
          "Save list mixed two generations or kept a rejected area");
    auto wrong=identity;
    ++wrong.seed[0];
    auto foreign=store.describe(6,wrong);
    check(foreign.info.status==Status::incompatible && foreign.current.hero.empty() &&
          foreign.previous.area.empty(),"Incompatible save exposed local details");

    const auto path=root/"slot6-b.dvj";
    auto bytes=read(path);
    // Interrupt publication just before the checksum, after both the new
    // name and its last transition are already present in the file.
    bytes.pop_back();
    write(path,bytes);
    auto restored=store.describe(6,identity);
    check(restored.info.recovered && restored.info.generation==1 &&
          restored.current.hero==name && restored.current.area=="first_area" &&
          !restored.info.hasPrevious && restored.previous.hero.empty(),
          "Interrupted save supplied the visible slot title");
    write(root/"slot6-a.dvj",bytes);
    auto broken=store.describe(6,identity);
    check(broken.info.status==Status::corrupt && broken.current.hero.empty() &&
          broken.current.area.empty(),"Exposed details from a broken journal");
}

void recovery(const fs::path &root)
{
    Store store(root.string());
    check(store.inspect(0,identity).status == Status::empty,"New slot is occupied");
    rejected([&]{ store.load(0,identity); });
    rejected([&]{ store.inspect(slotCount,identity); });
    Journal journal(identity);
    store.save(0,journal,1);
    check(!store.load(0,identity).journal.draft(),"Imported party gained creator inputs");
    journal.tick({});
    journal.tick({});
    store.save(0,journal,2);
    auto info = store.inspect(0,identity);
    check(info.status == Status::ready && info.hasPrevious && info.generation == 2 &&
          info.ticks == 2 && !info.hasDraft,"Wrong generation metadata");
    const auto first = root/"slot0-a.dvj", second = root/"slot0-b.dvj", temp = root/"slot0.tmp";
    const auto a = read(first), b = read(second);
    // Simulate interruption before close, after close, and during the
    // alternate-name replacement. The newest published file survives.
    write(temp,Bytes(b.begin(),b.begin()+16));
    check(store.load(0,identity).generation == 2,"Partial staging file selected");
    write(temp,b);
    check(store.load(0,identity,true).generation == 1,"Rollback generation unavailable");
    fs::remove(first);
    check(store.load(0,identity).generation == 2,"Current generation removed during rollover");
    fs::remove(temp);
    fs::create_directory(temp);
    rejected([&]{ store.save(0,journal,3); });
    check(read(second) == b,"Failed write damaged current generation");
    fs::remove(temp);
    write(first,a);
    for (std::size_t cut : {std::size_t(0),std::size_t(20),std::size_t(512),b.size()-1}) {
        write(second,Bytes(b.begin(),b.begin()+cut));
        auto fallback = store.load(0,identity);
        check(fallback.recovered && fallback.generation == 1 && fallback.finalStamp == 1,
              "Interrupted update did not roll back");
    }
    for (auto offset : {0u,8u,12u,32u,40u,wire::headerBytes,unsigned(b.size()-1)}) {
        auto bad = b;
        bad[offset] ^= 1;
        write(second,bad);
        check(store.load(0,identity).generation == 1,"Damaged header or payload accepted");
    }
    // CRC alone does not establish valid compressed counts or opcodes.
    for (auto offset : {24u,28u,wire::headerBytes,wire::headerBytes+3}) {
        auto bad = b;
        bad[offset] = 0xff;
        const auto crc = Digest().bytes(bad.data(),bad.size()-4).value();
        wire::Writer{bad.data()+bad.size()-4,4}.word(crc);
        write(second,bad);
        check(store.load(0,identity).generation == 1,"Malformed event stream accepted");
    }
    write(first,Bytes{1,2,3});
    check(store.inspect(0,identity).status == Status::corrupt,"Corrupt slot reported empty");
    rejected([&]{ store.load(0,identity); });
    write(first,a);
    write(second,b);
    auto changed = identity;
    ++changed.revision;
    check(store.inspect(0,changed).status == Status::incompatible,"Revision mismatch ignored");
    changed = identity;
    ++changed.seed[2];
    rejected([&]{ store.load(0,changed); });
    changed = identity;
    changed.content = std::string(64,'b');
    store.save(0,Journal(changed),3);
    check(store.load(0,changed).generation == 3,"New manifest did not commit");
    check(store.inspect(0,identity).hasPrevious,"Compatible rollback was lost");
    rejected([&]{ store.load(0,identity); });
    check(store.load(0,identity,true).generation == 2,"Manual rollback failed");
    write(root/"slot1-a.dvj",b);
    check(store.inspect(1,identity).status == Status::corrupt,"Wrong slot ID accepted");
}
} // namespace
} // namespace dao::vita::adventure::checkpoint

int main(int argc,char **argv) try
{
    using namespace dao::vita::adventure::checkpoint;
    if (argc != 2) return 2;
    Scratch scratch(argv[1]);
    primitives();
    scripted(scratch.path/"scripted");
    arrivals(scratch.path/"arrivals");
    boundaries(scratch.path/"bounds");
    slotTitles(scratch.path/"titles");
    recovery(scratch.path/"recovery");
    std::puts("Checkpoint replay, limits and interrupted generations passed");
    return 0;
} catch (const std::exception &error) {
    std::fprintf(stderr,"%s\n",error.what());
    return 1;
}
