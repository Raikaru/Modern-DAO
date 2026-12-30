// Offline campaign QA. Only a typed, immutable data release can be opened.
// The owner can interrupt loading, play or readback with the normal QA stop.
#include "session.h"
#include "creation_input.h"
#include "saves.h"
#include "area/preset.h"
#include "area/pace/pace.h"
#include "area/simd/simd.h"
#ifdef DAO_QA_ORIGIN_INPUT
#include "origin_recording.h"
#include "route_stage.h"
#endif
#ifdef DAO_QA_ENCOUNTER
#include "engagement.h"
#include "encounter_recording.h"
#endif

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace dao::vita {
namespace {
using adventure::Session;
using Key=ui::Panel::Key;

void poll(const Benchmark &job)
{
    if (job.cancel && job.cancel()) throw std::runtime_error("CANCELLED");
}

struct Checks {
    std::string prefix, data;
    unsigned sequence=1, phase=0, version=2;
    explicit Checks(const Preset &request) :
        prefix(request.id+","+platform+","+request.release+",") {}
    std::string report() const {
        return "run_id,platform,release,sequence,kind,code,value,status\n"+prefix+
               "0,world,4,"+std::to_string(version)+",PASS\n"+data;
    }
    void record(const char *kind, unsigned code, std::int64_t value, bool valid=true)
    {
        data+=prefix+std::to_string(sequence++)+","+kind+","+std::to_string(code)+","+
              std::to_string(std::max<std::int64_t>(-1,value))+(valid ? ",PASS\n" : ",FAIL\n");
    }
    void memory(unsigned offset)
    {
        const auto sample=sampleMemory();
        const auto clk=clocks();
        unsigned n=offset;
        for (auto value : {sample.heapUsed,sample.heapFree,sample.heapBlocks,sample.largestFree,
                          sample.userFree,sample.cdramFree,sample.phycontFree,sample.allocations,
                          sample.allocatedBytes}) record("memory",n++,value);
        n=offset;
        for (auto value : {clk.arm,clk.gpu,clk.bus,clk.crossbar,clk.batteryTemp,clk.batteryPercent})
            record("clock",n++,value);
    }
};

float distance(const world::Object &object,Vec3 point)
{
    return std::hypot(object.feet.x-point.x,object.feet.y-point.y,object.feet.z-point.z);
}

void render(Session &game, Renderer &renderer, Frame &frame, unsigned w, unsigned h)
{
    game.prepare(frame,w,h,1.f);
    drawHud(frame,game.scene(),{Overlay::Mode::minimal,w,h});
    game.combatOverlay(frame);
    game.overlay(frame);
    renderer.render(frame);
}

#ifdef DAO_QA_ENCOUNTER
// This optional QA title adds a fixed approach and one ordinary menu
// choice before the signed trial. It never changes the gameplay build,
// warps an actor, or supplies a hit result or damage value.
void approachEncounter(Session &game,const Benchmark &job,Checks &out)
{
    using namespace adventure::engagement;
    out.phase=31;
    const auto begin=micros();
    for (auto stick : approach) {
        poll(job);
        game.tick(stick.input(),micros);
        requireActive(game);
    }
    out.record("timing",4,micros()-begin);
    out.record("motion",40,checksum);
    out.record("motion",41,approach.size());
    out.record("motion",42,choice);
    out.record("motion",43,std::llround(game.scene().stats().travelled*1000.));
    out.phase=32;
    select(game,choice);
}

void verifyEncounter(Session &game,Renderer &renderer,const Benchmark &job,Checks &out)
{
    // Sparse views keep this a correctness trace. Use the separate
    // campaign-tour command for uninterrupted measured display intervals.
    Frame frame;
    out.phase=33;
    const auto begin=micros();
    constexpr unsigned duration=900;
    for (unsigned i=0;i<duration;++i) {
        poll(job);
        game.tick({},micros);
        if (game.busy() || game.paused()) throw std::runtime_error("INTERRUPTED ENCOUNTER");
        if (i%15==0 || i+1==duration) render(game,renderer,frame,960,544);
    }
    out.record("timing",5,micros()-begin);
    out.record("motion",44,duration);
    const auto &p=game.stats();
    out.record("script",0,p.instructions,p.instructions>0);
    out.record("script",1,p.randomWords);
    out.record("script",2,p.triggerEntries);
    out.record("script",3,p.triggerExits);
    out.record("script",4,p.triggerErrors,!p.triggerErrors);
    out.record("script",5,p.eventErrors,!p.eventErrors);
    out.record("script",8,p.attackOrders,p.attackOrders==1);
    out.record("script",9,p.actorEvents,p.actorEvents>0);
    out.record("script",10,p.ordersStarted);
    out.record("script",11,p.ordersFinished);
    out.record("script",12,p.ordersDeferred,!p.ordersDeferred);
    out.record("script",13,p.windups);
    out.record("script",14,p.loadedArrows);
    out.record("script",15,p.shots);
    out.record("script",16,p.impacts,p.impacts>p.npcImpacts);
    out.record("script",17,p.misses);
    out.record("script",18,p.blockedShots);
    out.record("script",19,p.healthDrops,p.healthDrops>0);
    out.record("script",20,std::llround(1000.*p.healthLost),p.healthLost>0);
    out.record("script",21,p.combatTransitions);
    out.record("script",22,p.npcAttacks,p.npcAttacks>0);
    out.record("script",23,p.npcImpacts,p.npcImpacts>0);
    out.record("script",24,p.npcMoves,p.npcMoves>0);
    out.record("script",25,p.npcBlocked);
    out.record("script",26,p.modeChanges);
    out.record("script",27,game.mode());
    out.record("script",28,game.pendingEvents());
    out.record("render",30,renderer.textureStats().errors,!renderer.textureStats().errors);
    out.memory(20);
}
#endif

// Drive ordinary controller movement and the inspect button. Never teleport
// across a level, select a hardcoded object, or write a hidden quest flag.
void cross(Session &game, Renderer &renderer, const Benchmark &job, Checks &out,
           unsigned side, const std::string &destination)
{
    const auto &area=game.area();
    const auto initial=game.scene().walkCacheStats();
    const auto start=game.scene().physics().feet();
    unsigned index=0;
    for (unsigned i=1;i<area.objects.size();++i) {
        const auto &object=area.objects[i];
        const auto link=area.configuredLink(object);
        if (!link || !object.active || world::equal(link.area,"world_map") ||
            (!destination.empty() && !world::equal(link.area,destination))) continue;
        if (!index || distance(object,start)<distance(area.objects[index],start)) index=i;
    }
    if (!index) throw std::runtime_error("NO RECIPROCAL LINK");
    const auto &door=area.objects[index];
    const auto requested=area.configuredLink(door);
    const std::string target(requested.area), waypoint(requested.waypoint);
    const auto before=game.stream().state;
    if (game.use(index) || game.busy() || before!=game.stream().state)
        throw std::runtime_error("EXPECTED A DISTANT ENTRANCE");
    out.phase=10+side*10;
    Frame frame;
    std::uint64_t movement=0;
    unsigned inputs=0, turns=0;
    for (unsigned i=0;i<480 && !game.busy();++i) {
        poll(job);
        if (game.conversing()) {
            render(game,renderer,frame,960,544);
            game.press(Key::confirm);
            ++turns;
            continue;
        }
        const auto &scene=game.scene();
        const auto p=scene.physics().feet();
        const auto near=game.nearest();
        Input controls;
        if (near && near->index==index && near->visible) controls.inspect=true;
        else {
            const float bearing=std::atan2(door.feet.x-p.x,door.feet.y-p.y)-scene.heading();
            controls.right=std::sin(bearing);
            controls.forward=std::cos(bearing);
        }
        game.tick(controls,micros);
        ++inputs;
        movement+=game.scene().physicsUs();
        if (controls.inspect && !game.busy() && !game.paused()) break;
        if (!game.busy()) render(game,renderer,frame,960,544);
    }
    const auto &stats=game.scene().stats();
    const auto base=side*10;
    out.record("motion",base,inputs,inputs!=0);
    out.record("motion",base+1,std::lround(stats.travelled*1000),stats.travelled>0);
    out.record("motion",base+2,stats.blocked);
    out.record("motion",base+3,game.busy(),game.busy());
    out.record("timing",base+1,movement);
    out.record("dialog",base+3,turns);
    out.record("render",base,stats.playerDraws,stats.playerDraws!=0);
    out.record("render",base+1,stats.residents);
    out.record("render",base+2,stats.residentDraws);
    out.record("render",base+3,stats.companionDraws);
    const auto cache=game.scene().walkCacheStats();
    out.record("render",base+4,cache.bytes);
    out.record("render",base+5,cache.meshes);
    out.record("render",base+6,cache.eligible,cache.meshes<=cache.eligible);
    out.record("render",base+7,cache.hits-initial.hits,cache.hits>=initial.hits);
    out.record("render",base+8,cache.misses-initial.misses,cache.misses>=initial.misses);
    if (!game.busy()) throw std::runtime_error("NO DEPARTURE");
    out.phase++;
    poll(job);
    if (job.progress) job.progress("ENTERING NEXT AREA",side ? 80 : 45);
    const auto arrival=micros();
    if (!game.finish(renderer)) throw std::runtime_error("LOAD FAILED");
    out.record("timing",base+2,micros()-arrival);
    const auto *entry=game.area().arrival({target,waypoint});
    const bool correct=world::equal(game.scene().pack().campaignArea,target) && entry &&
        distance(*entry,game.scene().physics().feet())<1.5f;
    out.record("world",base+1,correct,correct);
    if (!correct) throw std::runtime_error("INCORRECT ARRIVAL");
    render(game,renderer,frame,960,544);
    out.memory(20+base);
}

// Navigate the same panels and button edges as the interactive VPK.
// Report only counts. Names, item IDs and save contents stay on device.
void verifyNewGame(adventure::Play &play,Renderer &renderer,const Benchmark &job,Checks &out,
                   const adventure::CreationInput &keys)
{
    auto &game=play.game();
    out.phase=43;
    const auto &p=game.stats();
    const auto &party=game.party();
    const auto &hero=party.party.at(0);
    const auto &profile=*game.character();
    const auto &area=game.area();
    const auto &scene=game.scene();
    const auto *gear=game.inventory();
    const auto *placed=game.placedInventory();
    out.record("party",6,party.party.size(),party.party.size()==1);
    out.record("party",7,hero.gender,hero.gender==keys.gender);
    out.record("party",8,profile.identity.classId,profile.identity.classId==keys.classId);
    out.record("party",9,hero.abilities.size(),!hero.abilities.empty());
    out.record("party",10,gear ? gear->items.size() : 0,gear && !gear->items.empty());
    out.record("party",11,profile.quickslots.size(),!profile.quickslots.empty());
    out.record("party",12,hero.saved.size(),!hero.saved.empty());
    out.record("party",13,keys.presses,keys.presses>0);
    out.record("party",14,keys.screens,keys.screens>0);
    out.record("world",5,world::equal(party.area,area.text(area.objects.front().resource)));
    out.record("world",6,placed ? placed->templateActors.size() : 0,
               placed && !placed->templateActors.empty());
    const auto pos=scene.physics().feet();
    const auto gap=hero.position ? std::hypot(pos.x-hero.position->at(0),pos.y-hero.position->at(1)) : -1.f;
    out.record("world",7,std::llround(1000*gap),gap>=0 && gap<.5f);
    out.record("script",30,p.openingEvents,p.openingEvents>=4);
    out.record("script",31,p.openingInstructions,p.openingInstructions>0);
    out.record("script",32,p.skippedCutscenes);
    out.record("script",33,p.creationRequests,p.creationRequests==1);
    out.record("script",34,p.createdHeroes,p.createdHeroes==1);
    out.phase=44;
    Frame frame;
    render(game,renderer,frame,960,544);
    out.record("render",31,keys.previewDraws,keys.previewDraws>0);
    out.record("render",32,scene.stats().playerDraws,scene.stats().playerDraws>0);
    out.record("render",33,scene.stats().residentDraws);
    if (out.version>=7) return;
    out.phase=45;
    if (out.version>=5) {
        out.phase=46;
        const auto opening=adventure::answerOpening(game,play,[&] {
            poll(job);
            render(game,renderer,frame,960,544);
        });
        out.record("dialog",3,opening.buttons);
        out.record("dialog",4,opening.choices);
        out.record("dialog",5,opening.pages);
        out.record("dialog",6,p.silentCuts);
        out.record("party",15,opening.items);
        out.record("script",35,p.areaEnter,p.areaEnter==1);
        out.record("script",36,p.areaSpecial,p.areaSpecial==1);
        out.record("script",37,p.areaPreExit,p.areaPreExit==1);
        out.record("script",38,p.areaPostExit,p.areaPostExit==1);
        out.record("script",39,p.pendingReceivers,!p.pendingReceivers);
        out.record("script",40,p.actorEvents,p.actorEvents>0);
        out.phase=47;
    }
    unsigned steps=0;
    Input input;
    input.forward=.75f;
    const auto begin=micros();
    const unsigned duration=out.version>=5 ? 15 : 90;
    while (steps<duration && !game.busy() && !game.paused()) {
        poll(job);
        play.tick(input,micros);
        ++steps;
        if (steps%15==0 || game.paused()) render(game,renderer,frame,960,544);
    }
    out.record("timing",6,micros()-begin);
    out.record("motion",50,steps);
    out.record("motion",51,std::llround(scene.stats().travelled*1000.));
    out.record("script",0,p.instructions,p.instructions>=p.openingInstructions);
    out.record("script",1,p.randomWords);
    out.record("script",2,p.triggerEntries);
    out.record("script",3,p.triggerExits);
    out.record("script",4,p.triggerErrors,!p.triggerErrors);
    out.record("script",5,p.eventErrors,!p.eventErrors);
    out.record("script",6,p.plotChanges);
    out.record("dialog",0,p.conversations);
    out.record("dialog",1,p.lines);
    out.record("dialog",2,p.replies);
    out.record("render",30,renderer.textureStats().errors,!renderer.textureStats().errors);
    out.memory(20);
}

#ifdef DAO_QA_ORIGIN_INPUT
// The recording is built privately from menu edges and analog controller
// samples. It contains no object indices, map names or scripted outcomes.
void followRoute(adventure::Play &play,Renderer &renderer,const Benchmark &job,Checks &out)
{
    namespace route=adventure::route;
    const auto start=micros();
    unsigned previousStamp=0,previousEvents=0;
    if (route::priorSteps) {
        if (job.progress) job.progress("RESUMING JOURNEY",6);
        play.load(1,renderer,false,[&](unsigned,unsigned) { poll(job); });
        if (!route::matchesPrefix(play.recordedInputs()))
            throw std::runtime_error("SAVED JOURNEY INPUT MISMATCH");
        previousStamp=adventure::checkpoint::snapshot(play.game());
        previousEvents=play.events();
    }
    auto &game=play.game();
    Frame frame;
    unsigned steps=route::priorTicks,buttons=route::priorSteps-route::priorTicks,followerMoves=0;
    // The restored scene already includes motion since its last entrance.
    // Exclude that partial area from the new segment's measurements.
    const auto existing=route::priorSteps ? game.scene().stats().companionMoves : 0;
    double distance=route::priorSteps ? -double(game.scene().stats().travelled) : 0.;
    auto measure=[&] {
        distance+=game.scene().stats().travelled;
        followerMoves+=game.scene().stats().companionMoves;
    };
    std::uint64_t total=0,done=0;
    for (const auto &span : route::recording) total+=span.count;
    unsigned last=0;
    out.phase=51;
    for (const auto &span : route::recording) {
        for (unsigned n=0;n<span.count;++n) {
            if (done<route::priorSteps) { ++done; continue; }
            poll(job);
            if (span.input<2) {
                if (game.paused()) throw std::runtime_error("UNEXPECTED PANEL");
                Input input;
                input.right=span.right/1000.f;
                input.forward=span.forward/1000.f;
                input.inspect=span.input==1;
                play.tick(input,micros);
                ++steps;
            } else if (span.input==9) {
                if (!play.quickAttack()) throw std::runtime_error("ATTACK REJECTED");
                ++buttons;
            } else if (span.input==8) {
                if (game.paused()) throw std::runtime_error("ALREADY PAUSED");
                play.pause();
                ++buttons;
            } else {
                if (!game.paused() || play.press(Key(span.input-2))!=adventure::Play::Action::none)
                    throw std::runtime_error("UNEXPECTED MENU ACTION");
                ++buttons;
            }
            const bool travel=game.busy();
            // Report coarse progress even if this leg is entirely combat.
            // The station stores the last completed step range on timeout.
            const auto progress=unsigned(10+50*(++done)/std::max<std::uint64_t>(1,total));
            if (job.progress && (travel || progress>=last+2)) {
                job.progress(travel ? "ENTERING NEXT AREA" : "PLAYING JOURNEY",progress);
                last=progress;
            }
            if (travel) {
                out.phase=52;
                measure();
                frame={};
                if (!play.finish(renderer)) throw std::runtime_error("ROUTE TRANSITION");
            }
            if (game.paused() || travel || steps%60==0)
                render(game,renderer,frame,960,544);
            const auto &p=game.stats();
            if (p.eventErrors || p.triggerErrors || p.ordersDeferred || p.pendingReceivers) {
                out.record("motion",50,steps);
                throw std::runtime_error("INCOMPLETE ORIGIN EVENT");
            }
            out.phase=51;
        }
    }
    measure();
    if (followerMoves<existing) throw std::runtime_error("RESET FOLLOWER COUNTER");
    followerMoves-=existing;
    out.record("timing",6,micros()-start);
    out.record("motion",40,route::checksum);
    out.record("motion",50,steps,steps==route::ticks);
    out.record("motion",51,std::llround(distance*1000.),distance>0);
    out.record("motion",55,buttons,buttons>0);
    out.record("motion",56,followerMoves,followerMoves>0 || (out.version==11 && route::priorSteps));
    if (out.version==11) {
        out.record("world",14,previousStamp);
        out.record("world",15,adventure::checkpoint::Digest{}.text(game.party().area).value());
        out.record("motion",59,route::previous);
        out.record("motion",60,route::priorTicks);
        out.record("motion",61,previousEvents);
        out.record("motion",62,play.lastLoadReplayedTicks());
        out.record("motion",63,play.cachedTicks());
        out.record("script",65,game.stats().departed);
        out.record("script",66,game.stats().motionFallbacks);
    }
}

// Long journeys have separate signed launches for writing and reading.
// This reader cannot create a character or substitute a missing save.
#if defined(DAO_QA_JOURNEY_MANUAL) || defined(DAO_QA_JOURNEY_AUTOMATIC)
void verifyColdJourney(adventure::Play &play,Renderer &renderer,const Benchmark &job,
                       Checks &out,unsigned index)
{
    namespace cp=adventure::checkpoint;
    out.phase=index==1 ? 53 : 54;
    const auto slot=play.inspect(index);
    if (slot.status!=cp::Status::ready || !slot.hasDraft || !slot.events || !slot.ticks)
        throw std::runtime_error("NO SAVED JOURNEY");
    const auto start=micros();
    unsigned last=0;
    play.load(index,renderer,false,[&](unsigned done,unsigned total) {
        poll(job);
        const unsigned percent=10+unsigned(85ull*done/std::max(1u,total));
        if (percent!=last && job.progress) job.progress("LOADING JOURNEY",percent);
        last=percent;
    });
    out.record("timing",3,micros()-start);
    out.memory(10);
    auto &game=play.game();
    const auto &p=game.stats();
    out.record("motion",40,adventure::route::checksum);
    out.record("motion",50,slot.ticks,slot.ticks<=adventure::route::ticks);
    out.record("motion",52,play.events(),play.events()==slot.events);
    out.record("motion",53,play.bytes(),play.bytes()>0);
    out.record("world",12,index);
    out.record("world",13,cp::snapshot(game));
    if (play.cachedTicks()) {
        out.version=12;
        out.record("motion",62,play.lastLoadReplayedTicks());
        out.record("motion",63,play.cachedTicks());
    }
    const auto size=game.party().party.size();
    out.record("party",16,size,size>0 && size==game.scene().partySize());
    const bool valid=world::equal(game.party().area,game.scene().pack().campaignArea);
    out.record("world",11,valid,valid);
    out.record("script",4,p.triggerErrors,!p.triggerErrors);
    out.record("script",5,p.eventErrors,!p.eventErrors);
    out.record("script",12,p.ordersDeferred,!p.ordersDeferred);
    out.record("script",39,p.pendingReceivers,!p.pendingReceivers);
    out.record("dialog",0,p.conversations);
    Frame frame;
    render(game,renderer,frame,960,544);
    out.record("render",30,renderer.textureStats().errors,!renderer.textureStats().errors);
    const auto draws=game.scene().stats().playerDraws;
    out.record("render",35,draws,draws>0);
    out.memory(20);
    // Preserve an open dialogue instead of issuing unintended answers.
    const bool paused=game.paused();
    const auto before=game.scene().stats().travelled;
    Input input;
    input.forward=.75f;
    if (!paused) for (int i=0;i<3 && !game.paused() && !game.busy();++i) play.tick(input);
    if (game.busy()) throw std::runtime_error("UNEXPECTED TRAVEL");
    out.record("dialog",7,paused);
    const auto moved=game.scene().stats().travelled-before;
    out.record("motion",54,std::lround(moved*1000),paused || moved>0);
    const auto errors=p.eventErrors+p.triggerErrors+p.ordersDeferred+p.pendingReceivers;
    out.record("script",41,errors,!errors);
    out.memory(30);
}
#endif

void verifyRoute(adventure::Play &play,Renderer &renderer,const Benchmark &job,Checks &out)
{
    namespace cp=adventure::checkpoint;
    const std::string origin=play.game().scene().pack().campaignArea;
    const auto prior=play.inspect(adventure::Play::automatic).generation;
    const auto initial=play.game().experience(play.game().leaderId());
    const bool fight=out.version>=8;
    followRoute(play,renderer,job,out);
    out.phase=52;
    {
        const auto &game=play.game();
        const auto &p=game.stats();
        const auto &party=game.party().party;
        const auto *items=game.inventory();
        out.record("party",15,items ? items->items.size() : 0,items!=nullptr);
        // A companion can legitimately leave at the end of an origin.
        // Record the real roster. Prior stages retain recruitment evidence.
        const bool solo=out.version==11 && party.size()==1 && p.departed;
        out.record("party",16,party.size(),party.size()>=2 || solo);
        out.record("party",17,game.scene().partySize(),game.scene().partySize()==party.size());
        const auto *member=party.size()>1 ? &party[1] : nullptr;
        const auto *slots=member ? game.quickslots(member->id) : nullptr;
        const bool equipped=items && member && items->holders.count(member->id);
        out.record("party",18,equipped ? items->holders.at(member->id).equipped.size() : 0,solo || equipped);
        out.record("party",19,member ? member->abilities.size() : 0,solo || (member && !member->abilities.empty()));
        out.record("party",20,slots ? slots->size() : 0,solo || (slots && !slots->empty()));
        out.record("world",0,p.arrivals,fight || p.arrivals>0);
        const bool sameArea=world::equal(origin,game.scene().pack().campaignArea);
        const bool consistent=world::equal(game.party().area,game.scene().pack().campaignArea) &&
            (p.arrivals>1 || (p.arrivals==1 && !sameArea) || (fight && !p.arrivals && sameArea));
        out.record("world",1,consistent,consistent);
        out.record("world",2,p.refused,!p.refused);
        out.record("script",0,p.instructions);
        out.record("script",1,p.randomWords);
        out.record("script",2,p.triggerEntries);
        out.record("script",3,p.triggerExits);
        out.record("script",4,p.triggerErrors,!p.triggerErrors);
        out.record("script",5,p.eventErrors,!p.eventErrors);
        out.record("script",6,p.plotChanges);
        out.record("script",12,p.ordersDeferred,!p.ordersDeferred);
        out.record("script",35,p.areaEnter);
        out.record("script",36,p.areaSpecial);
        out.record("script",37,p.areaPreExit);
        out.record("script",38,p.areaPostExit);
        out.record("script",39,p.pendingReceivers,!p.pendingReceivers);
        out.record("script",40,p.actorEvents);
        out.record("script",42,p.joined,p.joined>0);
        out.record("script",43,p.heartbeats,p.heartbeats>0);
        out.record("script",44,p.autosaveRequests,p.autosaveRequests>0);
        out.record("script",45,p.areaExit);
        if (fight) {
            const auto now=game.experience(game.leaderId());
            const float delta=initial && now ? *now-*initial : 0.f;
            const bool gained=std::isfinite(delta) && delta>=1.f && delta<2147483648.f;
            out.record("script",46,p.perceptionChecks,p.perceptionChecks>0);
            out.record("script",47,p.appearances,p.appearances>0);
            out.record("script",48,p.npcMoves);
            out.record("script",49,p.npcBlocked);
            out.record("script",50,p.npcAttacks,p.npcAttacks>0);
            out.record("script",51,p.npcImpacts);
            out.record("script",52,p.attackOrders,p.attackOrders>0);
            out.record("script",53,p.impacts,p.impacts>0);
            out.record("script",54,p.damageIndicators);
            out.record("script",55,p.healthDrops,p.healthDrops>0);
            out.record("script",56,p.hostileDeaths,p.hostileDeaths>0);
            out.record("script",57,p.partyDeaths);
            out.record("script",58,gained ? std::llround(delta) : 0,gained);
            out.record("script",59,p.casts);
            out.record("script",60,p.castImpacts);
            out.record("script",61,p.weaponChanges);
            out.record("script",62,game.mode(),game.mode()==0);
            out.record("script",63,game.incapacitated(game.leaderId()),!game.incapacitated(game.leaderId()));
            out.record("script",64,p.combatTransitions,p.combatTransitions>0);
        }
        out.record("dialog",0,p.conversations);
        out.record("dialog",1,p.lines);
        out.record("dialog",2,p.replies);
        out.record("dialog",6,p.silentCuts);
        out.record("render",30,renderer.textureStats().errors,!renderer.textureStats().errors);
        out.memory(20);
    }
    out.phase=53;
    // Report progress inside the two replays, not just the current slot.
    // The USB station retains the last checkpoint even on interruption.
    unsigned last=0;
    auto progress=[&](unsigned done,unsigned total) {
        poll(job);
        const bool manual=out.phase==53;
        const auto base=manual ? 66u : 89u;
        const auto scale=manual ? 17u : 6u;
        const auto percent=base+unsigned(done!=0)+unsigned(std::uint64_t(done)*scale/
                                                         std::max(total,1u));
        if (job.progress && percent!=last) {
            last=percent;
            job.progress(manual ? "RESTORING JOURNEY" : "RESTORING AUTOSAVE",percent);
        }
    };
    const auto saved=cp::snapshot(play.game());
    const auto events=play.events();
    const auto write=micros();
    play.save(1);
    const auto slot=play.inspect(1);
    out.record("timing",7,micros()-write);
    out.record("world",8,slot.status==cp::Status::ready,slot.status==cp::Status::ready);
    out.record("motion",52,events,events && events==slot.events);
    out.record("motion",53,play.bytes(),play.bytes()>0);
    if (out.version==9 || out.version==11) {
        const auto autosave=play.inspect(adventure::Play::automatic);
        const bool valid=autosave.status==cp::Status::ready && autosave.generation>prior &&
                         autosave.events>0 && autosave.events<events;
        out.record("world",10,valid,valid);
        out.record("world",13,saved);
        out.record("motion",57,autosave.ticks,autosave.ticks && autosave.ticks<slot.ticks);
        out.record("motion",58,autosave.events);
        out.memory(30);
        return;
    }
    if (job.progress) job.progress("RELOADING JOURNEY",65);
    const auto read=micros();
    play.load(1,renderer,false,progress);
    out.record("timing",8,micros()-read);
    if (job.progress) job.progress("CHECKING PARTY",85);
    const bool same=events==play.events() && saved==cp::snapshot(play.game());
    out.record("world",9,same,same);
    {
        Frame frame;
        render(play.game(),renderer,frame,960,544);
        out.record("render",35,play.game().scene().stats().playerDraws);
    }
    out.phase=54;
    constexpr auto automatic=adventure::Play::automatic;
    const auto autosave=play.inspect(automatic);
    const bool valid=autosave.status==cp::Status::ready && autosave.generation>prior &&
                     autosave.events>0 && autosave.events<events;
    out.record("world",10,valid,valid);
    if (!valid) throw std::runtime_error("MISSING AUTOSAVE");
    if (job.progress) job.progress("RELOADING AUTOSAVE",88);
    const auto resume=micros();
    play.load(automatic,renderer,false,progress);
    out.record("timing",9,micros()-resume);
    if (job.progress) job.progress("CHECKING MOVEMENT",97);
    auto &game=play.game();
    const bool joined=game.party().party.size()>=2 && game.scene().hasCompanion() &&
                      world::equal(fight ? game.party().area : origin,game.scene().pack().campaignArea);
    out.record("world",11,joined,joined);
    const auto start=game.scene().stats().travelled;
    Input controls;
    controls.forward=.75f;
    for (int n=0;n<3;++n) play.tick(controls);
    Frame frame;
    render(game,renderer,frame,960,544);
    const auto moved=game.scene().stats().travelled-start;
    const auto &p=game.stats();
    out.record("motion",54,std::lround(moved*1000),moved>0);
    const auto failed=p.eventErrors+p.triggerErrors+p.pendingReceivers+p.ordersDeferred;
    out.record("script",41,failed,!failed);
    out.record("render",34,renderer.textureStats().errors,!renderer.textureStats().errors);
    out.memory(30);
}
#endif

// Use the dedicated QA directory, never an interactive save slot. Only
// aggregate counters are returned through the linked campaign protocol.
void verifyResume(adventure::Play &play,Renderer &renderer,const Benchmark &job,Checks &out)
{
    using adventure::Saves;
    using Action=adventure::Play::Action;
    namespace cp=adventure::checkpoint;
    auto open=[&](unsigned row,Action action) {
        play.pause();
        const auto &panel=play.game().activePanel();
        for (unsigned n=0;n<16 && panel.selected()!=row;++n) play.press(Key::down);
        if (panel.selected()!=row || play.press(Key::confirm)!=action)
            throw std::runtime_error("CHECKPOINT MENU");
    };
    auto pick=[&](Saves::Mode mode,Saves::Result expected) {
        Saves slots(play,mode);
        Frame page;
        slots.panel().draw(page);
        if (page.ui.empty()) throw std::runtime_error("EMPTY SLOTS");
        renderer.render(page);
        if (mode==Saves::Mode::load) slots.press(Key::down);
        slots.press(Key::confirm);
        if (slots.result()==Saves::Result::browsing) {
            slots.press(Key::down);
            slots.press(Key::confirm);
        }
        if (slots.result()!=expected || slots.slot()!=1 || slots.previous())
            throw std::runtime_error("CHECKPOINT PICKER");
    };
    poll(job);
    out.phase=48;
    open(6,Action::save);
    pick(Saves::Mode::save,Saves::Result::save);
    const auto saved=cp::snapshot(play.game());
    const auto events=play.events();
    const auto write=micros();
    play.save(1);
    const auto slot=play.inspect(1);
    out.record("timing",7,micros()-write);
    out.record("world",8,slot.status==cp::Status::ready,slot.status==cp::Status::ready);
    out.record("motion",52,events,events>0 && events==slot.events);
    out.record("motion",53,play.bytes(),play.bytes()>0);
    play.tick({});
    if (saved==cp::snapshot(play.game())) throw std::runtime_error("EXPECTED CHANGED STATE");
    out.phase=49;
    open(7,Action::load);
    pick(Saves::Mode::load,Saves::Result::load);
    const auto read=micros();
    play.load(1,renderer,false,[&](unsigned,unsigned) { poll(job); });
    out.record("timing",8,micros()-read);
    const bool restored=events==play.events() && saved==cp::snapshot(play.game());
    out.record("world",9,restored,restored);
    out.phase=50;
    const float start=play.game().scene().stats().travelled;
    Input controls;
    controls.forward=.75f;
    for (int n=0;n<3;++n) play.tick(controls);
    Frame frame;
    render(play.game(),renderer,frame,960,544);
    const auto &p=play.game().stats();
    const auto moved=play.game().scene().stats().travelled-start;
    out.record("motion",54,std::lround(moved*1000),moved>0);
    out.record("script",41,p.eventErrors+p.triggerErrors+p.pendingReceivers,
               !p.eventErrors && !p.triggerErrors && !p.pendingReceivers);
    out.record("render",34,renderer.textureStats().errors,!renderer.textureStats().errors);
    out.memory(30);
}

void checkMenus(Session &game,Renderer &renderer,const Benchmark &job,Checks &out)
{
    Frame frame;
    const auto &view=game.activePanel();
    auto draw=[&] {
        poll(job);
        render(game,renderer,frame,960,544);
        if (!game.paused() || frame.ui.empty()) throw std::runtime_error("MISSING MENU");
    };
    auto choose=[&](unsigned index) {
        for (unsigned i=0;i<index;++i) game.press(Key::down);
        game.press(Key::confirm);
        draw();
    };
    choose(1);
    out.record("party",2,view.rowCount(),view.rowCount()>0);
    game.press(Key::cancel);
    choose(3);
    out.record("party",3,view.showingText(),view.showingText());
    game.press(Key::cancel);
    std::size_t categories=0,details=0;
    if (game.inventory()) {
        choose(4);
        categories=view.rowCount();
        if (categories<3 || categories>64) throw std::runtime_error("BAD INVENTORY INDEX");
        for (std::size_t page=0;page<categories;++page) {
            if (page) game.press(Key::down);
            if (view.selected()!=page) throw std::runtime_error("MISSING INVENTORY CATEGORY");
            choose(0);
            const auto count=view.rowCount();
            game.press(Key::pageDown);
            const auto selected=view.selected();
            game.press(Key::confirm);
            if (view.showingText()) {
                draw();
                ++details;
                game.press(Key::cancel);
            }
            if (!count || view.rowCount()!=count || view.selected()!=selected)
                throw std::runtime_error("LOST ITEM SELECTION");
            game.press(Key::cancel);
            if (view.rowCount()!=categories || view.selected()!=page)
                throw std::runtime_error("LOST INVENTORY CATEGORY");
        }
        game.press(Key::cancel);
    }
    out.record("party",4,categories);
    out.record("party",5,details);
}

[[maybe_unused]] void verify(Session &game, Renderer &renderer, const Benchmark &job, Checks &out)
{
    const auto origin=game.scene().pack().campaignArea;
    out.phase=4;
    Frame frame;
    render(game,renderer,frame,960,544);
    game.pause();
    const auto start=game.scene().physics().feet();
    const auto stream=game.stream().state;
    const auto queued=game.pendingEvents();
    render(game,renderer,frame,960,544);
    game.tick({0,1});
    checkMenus(game,renderer,job,out);
    const auto end=game.scene().physics().feet();
    const bool paused=game.paused() && !frame.ui.empty() && stream==game.stream().state &&
                      queued==game.pendingEvents() && !game.stats().orders &&
                      start.x==end.x && start.y==end.y && start.z==end.z;
    out.record("party",0,paused,paused);
    game.press(Key::cancel);
    if (!paused || game.paused()) throw std::runtime_error("INVALID PAUSE");
    out.phase=5;
    cross(game,renderer,job,out,0,{});
    out.phase=15;
    cross(game,renderer,job,out,1,origin);
    const auto &stats=game.stats();
    out.record("world",0,stats.arrivals,stats.arrivals==2);
    out.record("world",2,stats.refused,!stats.refused);
    out.record("script",0,stats.instructions,stats.instructions>0);
    out.record("script",1,stats.randomWords);
    out.record("script",2,stats.triggerEntries);
    out.record("script",3,stats.triggerExits);
    out.record("script",4,stats.triggerErrors,!stats.triggerErrors);
    out.record("script",5,stats.eventErrors,!stats.eventErrors);
    out.record("script",6,stats.plotChanges);
    out.record("script",7,stats.orders,stats.orders>=2);
    out.record("dialog",0,stats.conversations);
    out.record("dialog",1,stats.lines);
    out.record("dialog",2,stats.replies);
    out.record("render",30,renderer.textureStats().errors,!renderer.textureStats().errors);
}
} // namespace

Reply executeCampaign(const Preset &req, const Benchmark &job, Renderer &renderer)
{
    Checks out(req);
    const auto *trial=job.trial;
    const auto w=trial ? trial->width() : 960u, h=trial ? trial->height() : 544u;
    try {
        out.phase=1;
        poll(job);
#ifdef DAO_QA_ENCOUNTER
        out.version=3;
#endif
        out.memory(0);
        selectNeon(neonAvailable() && (!trial || trial->autoKernel()));
        renderer.resize(w,h);
        if (job.progress) job.progress("READING CAMPAIGN",0);
        const auto start=micros();
        auto files=adventure::Files::readCache(job.directory+"/qa-cache",req.release,
                                              trial ? trial->budget() : textureBudget);
        if (files.templates) out.version=files.rules.itemTemplates.empty() ? 4 : 6;
#ifdef DAO_QA_ORIGIN_INPUT
        if (files.templates && out.version==6) out.version=adventure::route::combat ? 8 : 7;
#endif
        if (trial) files.maxActors=trial->actorLimit();
        out.record("world",3,files.saved.has_value());
        out.record("party",1,files.party.party.size());
        out.record("timing",0,micros()-start);
        out.phase=2;
        poll(job);
        if (job.progress) job.progress("PREPARING WORLD",10);
        const auto loaded=micros();
        std::unique_ptr<adventure::Play> recording;
        std::unique_ptr<Session> direct;
        if (files.templates && (req.command==Command::campaignCheck ||
                               (out.version>=7 && req.command==Command::photo)))
            recording=std::make_unique<adventure::Play>(std::move(files),job.directory+"/qa-replay");
        else direct=std::make_unique<Session>(std::move(files));
#ifdef DAO_QA_ORIGIN_INPUT
        if (recording && req.command==Command::campaignCheck) {
#if defined(DAO_QA_JOURNEY_MANUAL) || defined(DAO_QA_JOURNEY_AUTOMATIC)
            out.version=10;
#ifdef DAO_QA_JOURNEY_MANUAL
            constexpr unsigned index=1;
#else
            constexpr unsigned index=adventure::Play::automatic;
#endif
            verifyColdJourney(*recording,renderer,job,out,index);
            return {out.report(),{}};
#elif defined(DAO_QA_JOURNEY_STAGE)
            if (out.version!=8) throw std::runtime_error("COMBAT ROUTE REQUIRED");
            out.version=11;
#elif defined(DAO_QA_JOURNEY_SAVE)
            if (out.version!=8) throw std::runtime_error("COMBAT ROUTE REQUIRED");
            out.version=9;
#endif
        }
#endif
        bool restored=false;
#ifdef DAO_QA_RESTORE_PHOTO
        if (req.command==Command::photo) {
            // Each QA launch handles a single request. Nothing here can
            // create a character or write a substitute for a missing slot.
            if (!recording || !trial) throw std::runtime_error("NO QA CAMPAIGN");
            const auto slot=recording->inspect(1);
            if (slot.status!=adventure::checkpoint::Status::ready || !slot.hasDraft || !slot.events)
                throw std::runtime_error("PREVIOUS QA SAVE REQUIRED");
            if (job.progress) job.progress("LOADING PRIOR JOURNEY",25);
            recording->load(1,renderer,false,[&](unsigned,unsigned) { poll(job); });
            if (recording->events()!=slot.events || !recording->game().stats().arrivals)
                throw std::runtime_error("EXPECTED SAVED JOURNEY");
            restored=true;
        }
#endif
        auto &game=recording ? recording->game() : *direct;
        adventure::CreationInput keys;
        if (game.creator()) {
            out.phase=41;
            if (job.progress) job.progress("CREATING CHARACTER",20);
            keys=adventure::createThroughMenus(game,renderer,creation::female,creation::rogue,
                                               [&] { poll(job); });
            out.phase=42;
        }
        out.phase=3;
        if (!restored && !(recording ? recording->finish(renderer) : game.finish(renderer)))
            throw std::runtime_error("INITIAL AREA");
        out.record("timing",3,micros()-loaded);
        out.memory(10);
        poll(job);
#ifdef DAO_QA_ENCOUNTER
        if (!game.character()) approachEncounter(game,job,out);
#endif
        if (req.command==Command::campaignCheck) {
            if (recording) {
                verifyNewGame(*recording,renderer,job,out,keys);
#ifdef DAO_QA_ORIGIN_INPUT
                if (out.version>=7) verifyRoute(*recording,renderer,job,out);
#endif
                if (out.version==6) verifyResume(*recording,renderer,job,out);
            }
#ifdef DAO_QA_ENCOUNTER
            else verifyEncounter(game,renderer,job,out);
#else
            else verify(game,renderer,job,out);
#endif
            return {out.report(),{}};
        }
        if (!trial) throw std::invalid_argument("MISSING INPUT");
        if (req.command==Command::tour) {
            const auto tick=[&](Input controls) {
                game.tick(controls,micros);
                if (game.busy() || game.paused() || game.stats().triggerErrors || game.stats().eventErrors)
                    throw std::runtime_error("INCOMPLETE CAMPAIGN TOUR");
            };
            const auto prepare=[&](Frame &frame,float alpha) {game.prepare(frame,w,h,alpha);};
            return {pace::campaign(job,renderer,{game.scene(),tick,prepare}),{}};
        }
        if (req.command!=Command::photo) throw std::invalid_argument("BAD CAMPAIGN PRESET");
#ifdef DAO_QA_ORIGIN_INPUT
        if (recording && !restored) followRoute(*recording,renderer,job,out);
#endif
        Frame frame;
        for (unsigned i=0;i<trial->ticks() && !game.paused();++i) {
            poll(job);
            game.tick(trial->frame(i));
            if (game.busy()) throw std::runtime_error("CAPTURE DURING TRANSITION");
            if (i+1<trial->ticks()) game.prepare(frame,w,h,1.f);
        }
        game.prepare(frame,w,h,1.f);
        drawHud(frame,game.scene(),{Overlay::Mode::minimal,w,h});
        game.combatOverlay(frame);
        game.overlay(frame);
        auto image=captureFrame(job,renderer,frame);
        return {"DAOV1 "+req.id+" "+platform+" campaign-photo 960 544\n",std::move(image.rgba)};
    } catch (const std::exception &) {
        if (req.command!=Command::campaignCheck) throw;
        out.record("error",out.phase,1,false);
        return {out.report(),{}};
    }
}
} // namespace dao::vita
