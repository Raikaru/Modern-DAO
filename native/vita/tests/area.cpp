#include "../area/link.h"
#include "../area/actor_bindings.h"
#include "../area/collision_pack.h"
#ifdef DAO_AREA_QA_BUILD
#include "../area/qa.h"
#include <csignal>
#endif
#include "../area/trial.h"
#include "../area/stream.h"
#include "../area/simd/simd.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <stdexcept>

namespace {
using namespace dao::vita;
namespace gfx = dao::gfx;

#ifdef DAO_AREA_QA_BUILD
volatile std::sig_atomic_t interrupted = 0;
#endif

void expect(bool ok, const char *what)
{
    if (!ok) throw std::runtime_error(what);
}
template<class Function>
void invalid(Function f)
{
    try { f(); }
    catch (const std::runtime_error &) { return; }
    throw std::runtime_error("invalid asset accepted");
}

void actorBindings()
{
    world::Area area;
    area.strings = {0,'T','a','g',0};
    world::Object actor;
    actor.type = world::Type::creature;
    actor.tag = 1;
    actor.feet = {1,2,3};
    actor.yaw = -.25f;
    area.objects.push_back(actor);
    Population roster;
    roster.count = 1;
    roster.residents[0].actor = {0,0,{1,2,3},-.25f,1.6f,.35f};
    expect(activeActorFor(area,"tag")==0 && residentFor(area,0,roster)==0,"actor identity");
    expect(activeActorFor(area,"")==world::unknown && residentFor(area,1,roster)==world::unknown,
           "missing actor identity");
    area.objects.push_back(actor);
    expect(activeActorFor(area,"tag")==world::unknown && residentFor(area,0,roster)==world::unknown,
           "ambiguous active placement");
    area.objects[1].active = 0;
    expect(activeActorFor(area,"TAG")==0 && residentFor(area,0,roster)==0 &&
           residentFor(area,1,roster)==world::unknown,"inactive duplicate");
    expect(placedResidentFor(area,0,roster)==world::unknown &&
           placedResidentFor(area,1,roster)==world::unknown,"ambiguous saved placement");
    area.objects[0].active = 0;
    area.objects[1].yaw += .01f;
    expect(placedResidentFor(area,0,roster)==0 &&
           residentFor(area,0,roster)==world::unknown,"lost inactive actor");
    area.objects[0].active = 1;
    roster.count = 2;
    roster.residents[1] = roster.residents[0];
    expect(residentFor(area,0,roster)==world::unknown,"ambiguous resident");
    roster.residents[1].actor.yaw += .1f;
    expect(residentFor(area,0,roster)==0,"heading distinction");
    area.objects[0].feet.x += .001f;
    expect(residentFor(area,0,roster)==world::unknown,"accepted a nearby actor");
    const char field[] = "CREATURE_SPAWN_DEAD";
    const auto name = unsigned(area.strings.size());
    area.strings.insert(area.strings.end(),field,field+sizeof(field));
    area.variables = {{name,world::Value::integer,0},{name,world::Value::integer,2}};
    area.objects[0].variables = 2;
    expect(startsProne(area,area.objects[0]),"placement override did not select prone pose");
    area.variables.back().data = 0;
    expect(!startsProne(area,area.objects[0]),"standing actor lost collision");
}

void navigation()
{
    dpl::GridHeader h;
    h.cell = .5f;
    h.padding = .25f;
    h.columns = 3;
    h.rows = 2;
    const dpl::NavigationGrid grid(h,{{0x01,-25},{0x27,4},{0x16,8},{0x21,10}});
    expect(grid.clearHeight(.25f,.25f,.1f)==-1.5625f &&
           grid.clearHeight(.75f,.75f,.1f)==.5f &&
           grid.clearHeight(1.25f,.75f,.1f)==.625f,"cell height, row or kind");
    expect(!grid.clearHeight(.75f,.25f,.01f) && !grid.clearHeight(.45f,.25f,.1f) &&
           !grid.clearHeight(1.5f,.25f,.1f) && !grid.clearHeight(-1,.25f,.1f) &&
           !grid.clearHeight(NAN,0,0),"blocked, adjacent or invalid cell");
    invalid([&] { dpl::NavigationGrid(h,{{0x21,0},{0x41,0}}); });
    invalid([&] { dpl::NavigationGrid(h,{{0x21,0},{0x21,0},{0x21,0}}); });
    invalid([&] { dpl::NavigationGrid(h,{{0x11,0},{0x11,0},{0x21,0},{0x21,0}}); });
    invalid([&] { dpl::NavigationGrid(h,{{0x21,0},{0x11,0}}); });
    // A single resident needs navigation even without any shared actors
    // or doors. Its DPL must still bind to the matching rig descriptor.
    Population roster{};
    roster.count = 1;
    std::vector<Mesh> meshes(1);
    meshes[0].flags = player|navigationGrid;
    dpl::Header prefix{};
    h.count = unsigned(grid.cells().size());
    h.populationChecksum = crc32(&roster,sizeof(roster));
    const auto decode = [&](std::size_t runs) {
        prefix.bytes = unsigned(sizeof(prefix)+sizeof(h)+runs*sizeof(dpl::GridRun));
        std::vector<std::uint8_t> bytes(prefix.bytes);
        std::memcpy(bytes.data()+sizeof(prefix),&h,sizeof(h));
        std::memcpy(bytes.data()+sizeof(prefix)+sizeof(h),grid.cells().data(),runs*sizeof(dpl::GridRun));
        prefix.checksum = crc32(bytes.data()+12,bytes.size()-12);
        std::memcpy(bytes.data(),&prefix,sizeof(prefix));
        return dpl::Data::decode(bytes,meshes,{},roster);
    };
    expect(decode(4).navigation.clearHeight(.25f,.25f,.1f)==-1.5625f,"NAV1 without ACT1");
    invalid([&] { decode(3); });
    ++roster.residents[0].actor.yaw;
    invalid([&] { decode(4); });
    --roster.residents[0].actor.yaw;
    meshes[0].flags = player;
    invalid([&] { decode(4); });
    h.cell = 0;
    invalid([&] { dpl::NavigationGrid(h,{{0x21,0},{0x21,0}}); });
}

void residentPlacement()
{
    dao::collision::Area floor;
    auto &ground = floor.actors.emplace_back().shapes.emplace_back();
    ground.extents = {6,6,.5f};
    ground.local.position.z = -.5f;
    ground.mask = 0x20;
    auto &obstacle = floor.actors.emplace_back().shapes.emplace_back();
    obstacle.extents = {.22f,.22f,.3f};
    obstacle.local.position = {0,2,.4f};
    obstacle.mask = 0x01000020;
    AssetPack pack;
    pack.collision = packCollision(floor);
    pack.header.version = crowdAreaVersion;
    pack.header.frames = 2;
    pack.header.meshes = pack.population.count = 1;
    pack.population.residents[0] = {{0,0,{0,2,0},0,1.6f,.35f},1.f};
    pack.meshes.emplace_back().flags = player;
    auto &instance = pack.instances.emplace_back();
    std::copy(gfx::identity.begin(),gfx::identity.end(),instance.model);
    instance.radius = 1;
    world::Area area;
    auto &o = area.objects.emplace_back();
    o.type = world::Type::creature;
    o.feet.y = 2;
    o.active = 1;
    invalid([&] { Scene rejected(pack,1,&area); });
    dpl::GridHeader h;
    h.cell = .5f;
    h.padding = .25f;
    h.columns = h.rows = 24;
    h.originX = h.originY = -6;
    std::vector<dpl::GridRun> rows(h.rows,{0x171,0});
    pack.placeables.navigation = {h,rows};
    Scene clear(pack,1,&area);
    const auto first = clear.residentFeet(0);
    const auto hit = clear.physics().ray({-.5f,0,.8f},{0,2,0});
    const auto cap = dao::port::physics::creatureCapsule(1.6f,.35f,false);
    expect(first && first->x==-.5f && first->y==1.5f &&
           clear.pack().population.residents[0].actor.spawn[0]==0 &&
           hit && hit->mask==0x10,
           "safe location ring order, placement identity or relocated body");
    expect(!clear.physics().placeResident({0,2,1},cap,pack.placeables.navigation) &&
           !clear.physics().placeResident({0,7,0},cap,pack.placeables.navigation),
           "snap admitted an invalid level or an unsupported seed");
    const Vec3 raised{3,3,.7f};
    const auto landed = clear.physics().placeResident(raised,cap,pack.placeables.navigation);
    auto higher = rows;
    for (auto &row : higher) row.height = 32;
    expect(landed && landed->x==3 && landed->y==3 && std::abs(landed->z)<.01f &&
           !clear.physics().placeResident(raised,cap,{}) &&
           !clear.physics().placeResident(raised,cap,{h,higher}) &&
           !clear.physics().placeResident({3,3,3},cap,pack.placeables.navigation) &&
           !clear.physics().placeResident({3,3,-.7f},cap,pack.placeables.navigation),
           "initial grounding admitted a different floor or rejected a confirmed drop");
    rows[15].lastAndKind = 0x179;
    pack.placeables.navigation = {h,rows};
    Scene alternate(pack,1,&area);
    const auto other = alternate.residentFeet(0);
    expect(other && other->x==-.5f && other->y==2.5f,"grid rejection or alternating pair order");
    o.active = 0;
    Scene dormant(pack,1,&area);
    expect(!dormant.setResidentActive(0,true),"dormant resident was silently moved");
    o.active = 1;
    for (auto &r : rows) r.lastAndKind = 0x179;
    pack.placeables.navigation = {h,rows};
    invalid([&] { Scene rejected(pack,1,&area); });
}

void residentActivation()
{
    dao::collision::Area floor;
    auto &ground = floor.actors.emplace_back().shapes.emplace_back();
    ground.extents = {6,6,.5f};
    ground.local.position.z = -.5f;
    ground.mask = 0x20;
    AssetPack pack;
    pack.collision = packCollision(floor);
    pack.header.version = crowdAreaVersion;
    pack.header.frames = 2;
    world::Area area;
    // Two scripts may swap occupants at a single location. Different
    // headings give the occupants unambiguous placement identities.
    const auto actor = [&](float y, float yaw, bool active) {
        auto &o = area.objects.emplace_back();
        o.type = world::Type::creature;
        o.feet.y = y;
        o.yaw = yaw;
        o.active = active;
        const auto i = pack.population.count++;
        pack.population.residents[i] = {{i,0,{0,y,0},yaw,1.6f,.35f},1.f};
        auto &m = pack.meshes.emplace_back();
        m.flags = player;
        auto &instance = pack.instances.emplace_back();
        instance.mesh = i;
        std::copy(gfx::identity.begin(),gfx::identity.end(),instance.model);
        instance.radius = 1;
    };
    actor(2,0,true);
    actor(2,1,false);
    actor(0,0,false); // player
    actor(20,0,false); // outside the level
    pack.header.meshes = pack.population.count;
    Scene scene(pack,Population::capacity,&area);
    Frame frame;
    const auto drawn = [&](unsigned mesh) {
        scene.prepare(frame,960,544);
        return frame.batches.size()==1 && frame.batches[0].mesh==mesh;
    };
    const auto hit = [&] { return scene.physics().ray({0,0,.8f},{0,4,0}); };
    const auto advance = [&] {
        const auto cap = dao::port::physics::creatureCapsule(1.6f,.35f,true);
        return scene.physics().stepFrom(scene.physics().feet(),cap,0,4);
    };
    expect(scene.residentFeet(0) && !scene.residentFeet(1) && drawn(0) && hit() &&
           advance().feet.y<2,"activation staging");
    unsigned refused = 99;
    const Scene::ResidentChanges blocked{{0,false},{1,true},{2,true}};
    expect(!scene.canSetResidentsActive(blocked,&refused) && refused==2 &&
           !scene.setResidentsActive(blocked) && drawn(0) && hit(),"partial batch activation");
    expect(!scene.canSetResidentActive(1,true) && !scene.setResidentActive(1,true),
           "occupied resident spawn");
    expect(!scene.setResidentActive(3,true) && !scene.setResidentActive(4,false),
           "missing floor or out-of-range resident");
    const Scene::ResidentChanges swap{{1,true},{0,true},{0,false},{2,true},{2,false}};
    expect(scene.canSetResidentsActive(swap) && drawn(0) && scene.setResidentsActive(swap) &&
           !scene.residentFeet(0) && scene.residentFeet(1) && drawn(1) && hit(),
           "resident exchange or last write order");
    expect(scene.setResidentActive(1,false) && !hit() && advance().feet.y>3.9f,
           "disabled capsule still blocks movement or ray");
    scene.prepare(frame,960,544);
    expect(frame.batches.empty() && frame.contacts.count==0,"disabled resident still visible");
    expect(!scene.setResidentsActive({{0,true},{1,true}}) && !hit(),"simultaneous collision");
    expect(scene.setResidentActive(0,true) && drawn(0) && hit() && advance().feet.y<2,"reactivation");
    area.objects[3].active = 1;
    invalid([&] { Scene rejected(pack,Population::capacity,&area); });
    area.objects[3].active = 0;
    area.objects[0].active = 0;
    Scene restored(std::move(pack),Population::capacity,&area);
    expect(!restored.residentFeet(0) && restored.setResidentActive(0,true),
           "inactive saved actor could not reappear");
}

void placeableActivation()
{
    dao::collision::Area floor;
    auto &ground = floor.actors.emplace_back().shapes.emplace_back();
    ground.extents = {6,6,.5f};
    ground.local.position.z = -.5f;
    ground.mask = 0x20;
    AssetPack pack;
    pack.collision = packCollision(floor);
    pack.header.version = crowdAreaVersion;
    pack.header.frames = 2;
    pack.header.meshes = pack.header.instances = 2;
    pack.population.count = 1;
    pack.population.residents[0] = {{1,0,{0,2,0},0,1.6f,.35f},1};
    for (unsigned i=0; i<2; ++i) {
        pack.meshes.emplace_back().flags = i==0 ? placeable : player;
        auto &v = pack.instances.emplace_back();
        v.mesh = i;
        std::copy(gfx::identity.begin(),gfx::identity.end(),v.model);
        v.radius = 2;
    }
    // The door and an initially dormant actor share a position. Both can
    // be enabled in the same script only if the door is also opened.
    auto &d = pack.placeables;
    d.objects = {{7,0,0,1,0,{0,2,0},0,3}};
    d.models = {{10,1,2,0,0,2,0,1}};
    d.samples = {{{0,0,0},{0,0,0,1},1},{{0,0,0},{0,0,.70710678f,.70710678f},1}};
    d.tracks = {{0,1,1,0},{0,2,0,1},{},{1,1,0,0}};
    d.points = {{0,-.8f,0},{0,.8f,0}};
    d.boxes = {{{{0,0,1},{0,0,0,1},1},{1.2f,.1f,1.f},0x81000004u}};
    world::Area area;
    auto &door = area.objects.emplace_back();
    door.type = world::Type::placeable;
    door.record = 7;
    door.appearance = 10;
    door.feet.y = 2;
    door.state = 0;
    auto &actor = area.objects.emplace_back();
    actor.type = world::Type::creature;
    actor.record = 8;
    actor.feet.y = 2;
    actor.active = 0;
    Scene scene(pack,Population::capacity,&area);
    Frame frame;
    const auto pose = [&] {
        scene.prepare(frame,960,544);
        expect(!frame.batches.empty() && frame.batches[0].mesh==0,"missing door");
        return frame.batches[0].model;
    };
    const auto hit = [&] { return scene.physics().ray({0,0,.8f},{0,4,0},4); };
    const auto advance = [&] {
        const auto cap = dao::port::physics::creatureCapsule(1.6f,.35f,true);
        return scene.physics().stepFrom(scene.physics().feet(),cap,0,4);
    };
    const auto points = scene.placeableUsePoints(7);
    const auto visible = [&](unsigned record, unsigned slot = world::unknown) {
        return scene.interactionVisible({0,0,.8f},{0,4,0},record,slot);
    };
    expect(visible(7) && !visible(8,0) &&
           !scene.interactionVisible({0,0,.8f},{0,0,-2},7,0),
           "only the selected door can terminate a sight line");
    expect(scene.hasPlaceable(7) && !scene.hasPlaceable(8) && hit() && advance().feet.y<2 &&
           points.size()==2 && std::abs(points[0].y-1.2f)<.001f && std::abs(points[1].y-2.8f)<.001f &&
           pose()[13]==2 && pose()[1]==0,"closed door or authored use points");
    expect(!scene.setResidentActive(0,true) && !scene.setPlaceableState(7,2) &&
           !scene.setPlaceableActive(8,false) && hit(),"invalid placement changed state");
    expect(scene.setPlaceableState(7,1) && !hit() && advance().feet.y>3.9f && pose()[1]==0,
           "door opening was not applied at the simulation boundary");
    expect(visible(8,0),"clear sight line was rejected");
    for (int i=0; i<15; ++i) scene.tick({});
    const auto mid = pose();
    expect(std::abs(mid[1]-.70710678f)<.001f && mid==pose(),"door redraw advanced the animation");
    for (int i=0; i<15; ++i) scene.tick({});
    expect(std::abs(pose()[1]-1)<.001f && scene.setPlaceableState(7,0) && hit(),
           "door did not settle or close");
    expect(scene.applyChanges({{0,true}},{{7,0,{}},{7,1,{}}}) && scene.residentFeet(0) && !hit(),
           "simultaneous actor and door change");
    expect(visible(8,0) && !visible(8) && !visible(7),"selected resident blocked its own sight line");
    unsigned resident = 99, record = 99;
    expect(!scene.canApplyChanges({},{{7,0,{}}},&resident,&record) && resident==0 && record==7 &&
           !scene.setPlaceableState(7,0) && !hit() && scene.residentFeet(0),
           "closing on a resident did not roll back");
    expect(scene.applyChanges({},{{7,0,{}}},nullptr,nullptr,{{0,{2,2,0}}}) && hit() &&
           !scene.setResidentPositions({{0,{0,2,0}}}) && scene.residentFeet(0)->x==2 &&
           scene.applyChanges({},{{7,1,{}}},nullptr,nullptr,{{0,{0,2,0},{},true}}) &&
           scene.residentFeet(0)->x==0 && !hit(),"door collision used old occupant or old state");
    expect(scene.applyChanges({{0,false}},{{7,0,{}}}) && hit() &&
           scene.setPlaceableActive(7,false) && !hit() && scene.placeableUsePoints(7).empty(),
           "hidden door retained collision or use points");
    scene.prepare(frame,960,544);
    expect(frame.batches.empty(),"hidden door retained a draw");
    expect(scene.setPlaceableActive(7,true) && hit() &&
           !scene.applyChanges({},{{7,{},{},true},{8,0,{}}}) && hit(),
           "rejected destruction cleared collision");
    expect(scene.applyChanges({},{{7,{},{},true}}) && !hit() && advance().feet.y>3.9f &&
           scene.placeableUsePoints(7).size()==2 && pose()[13]==2,
           "destroyed door lost its model or retained collision");
    expect(scene.setPlaceableState(7,1) && scene.setPlaceableState(7,0) && !hit(),
           "door state change restored destroyed collision");
    area.objects[0].appearance = 11;
    invalid([&] { Scene wrongOwner(pack,Population::capacity,&area); });
    area.objects[0].appearance = 10;
    pack.header.spawn[1] = 2;
    invalid([&] { Scene occupied(pack,Population::capacity,&area); });
    Scene cleared(pack,Population::capacity,&area,{7});
    expect(!cleared.physics().ray({0,0,.8f},{0,4,0},4) && cleared.placeableUsePoints(7).size()==2,
           "arrival did not restore destroyed collision before checking spawn");
    area.objects[0].active = 0;
    Scene saved(pack,Population::capacity,&area);
    expect(!saved.setPlaceableActive(7,true),"door activated over the player");
}

void sharedActors()
{
    dao::collision::Area floor;
    auto &ground = floor.actors.emplace_back().shapes.emplace_back();
    ground.extents = {12,12,.5f};
    ground.local.position.z = -.5f;
    ground.mask = 0x20;
    AssetPack pack;
    pack.collision = packCollision(floor);
    pack.header.version = crowdAreaVersion;
    pack.header.frames = 2;
    pack.header.meshes = pack.header.instances = 1;
    pack.meshes.emplace_back().flags = player|sharedResident|bodyLod2;
    auto &part = pack.instances.emplace_back();
    std::copy(gfx::identity.begin(),gfx::identity.end(),part.model);
    part.radius = 1;
    world::Area area;
    area.strings = {0,'r','i','g',0};
    for (unsigned i=0; i<20; ++i) {
        auto &o = area.objects.emplace_back();
        o.type = world::Type::creature;
        o.record = i+10;
        o.resource = 1;
        o.feet = {float(i%5)-2,float(i/5)+4,0};
        o.yaw = .01f*i;
        pack.population.residents[i] = {{0,0,{o.feet.x,o.feet.y,0},o.yaw,1.6f,.35f},1};
        ++pack.population.count;
        if (i) pack.placeables.actors.push_back({o.record,10,0,1,{o.feet.x,o.feet.y,0},o.yaw});
    }
    Scene scene(pack,1,&area);
    Frame frame;
    expect(scene.modelLod(MotionActor::resident(0))==2 && scene.modelLod(MotionActor::resident(19))==2 &&
           scene.modelLod(MotionActor::resident(20))==3,"shared rig lost its converted body LOD");
    scene.prepare(frame,960,544);
    expect(scene.pack().rigCount()==1 && scene.stats().residents==1 &&
           scene.stats().residentActors==20 && scene.stats().residentDraws==20 &&
           frame.contacts.count==GroundContacts::capacity && scene.stats().culled==0,
           "shared actor count, contact budget or culling");
    expect(scene.setResidentYaw(1,1.57079633f) && !scene.setResidentYaw(1,NAN) &&
           !scene.setResidentYaw(20,0),"resident heading validation");
    scene.prepare(frame,960,544);
    unsigned turned=0;
    for (const auto &draw : frame.batches) if (draw.model[4]>.99f) {
        expect(draw.model[12]==-1 && draw.model[13]==4,"rotation leaked to another shared rig");
        ++turned;
    }
    expect(turned==1 && scene.residentFeet(1)->x==-1,"resident turn changed supported feet");
    expect(scene.setResidentActive(0,false) && !scene.residentFeet(0) &&
           !scene.setResidentYaw(0,1) &&
           scene.residentFeet(19) && scene.interactionVisible({-1,3,.8f},{0,1.4f,0},11,1) &&
           !scene.interactionVisible({-1,3,.8f},{0,1.4f,0},12,2),
           "disabling the original removed a shared body or changed its identity");
    for (unsigned i=0; i<16; ++i) scene.tick({});
    scene.prepare(frame,960,544);
    expect(frame.batches.size()==19 && scene.stats().residentUpdates==1 &&
           scene.stats().culled==1,"inactive original suppressed shared animation");
    for (const auto &draw : frame.batches)
        expect(draw.model[12]!=-2 || draw.model[13]!=4,"inactive original still drawn");
    const auto feet=scene.physics().feet();
    const auto heading=scene.heading();
    Input turn;
    turn.face=scene.leaderFacing()+.4f;
    scene.tick(turn);
    expect(scene.physics().feet().x==feet.x && scene.physics().feet().y==feet.y &&
           scene.heading()==heading && std::abs(*turn.face-scene.leaderFacing())<1.e-5f,
           "turn order moved the actor or rotated the camera");
    Scene capped(pack,0,&area);
    capped.prepare(frame,960,544);
    expect(frame.batches.empty() && !capped.residentFeet(19),"rig limit leaked a shared placement");
    area.objects[19].record = 999;
    invalid([&] { Scene wrongOwner(pack,1,&area); });
}

struct DryRun final : Renderer {
    unsigned w = 960, h = 544;
    std::vector<Mesh> meshes;
    unsigned animated = 0, batches = 0;
    std::uint32_t pose = 0;
    bool verify = true;

    void upload(const Upload &u) override
    {
        meshes.assign(u.meshes,u.meshes+u.header.meshes);
        expect(!meshes.empty() && u.header.instances && u.header.textures,"empty upload");
    }
    void resize(unsigned width, unsigned height) override
    {
        w = width;
        h = height;
        expect(w*544 == h*960 && (w == 960 || w == 720 || w == 480),"layout dimensions");
    }
    gfx::Usage usage() const override { return {}; }

    gfx::Timing render(const Frame &frame, gfx::Image *image = nullptr) override
    {
        gfx::Timing t;
        animated = pose = 0;
        for (const auto &b : frame.batches) {
            const auto &m = meshes.at(b.mesh);
            expect(bool(b.animated) == (m.firstSkin != noSkin),"unposed mesh");
            if (verify) for (float v : b.clip) expect(std::isfinite(v),"clip coordinates");
            if (b.animated) {
                ++animated;
                // A zero revision requests a fresh upload for a per-actor
                // motion. Two actors can share a mesh with different poses.
                if (verify) {
                    for (unsigned i = 0; i < m.vertexCount; ++i) {
                        const auto &p = b.animated[i];
                        expect(std::isfinite(p.x+p.y+p.z),"animation coordinates");
                    }
                    pose ^= crc32(b.animated, m.vertexCount*sizeof(Vertex));
                }
            }
            t.triangles += m.indexCount/3;
            ++t.draws;
        }
        batches = t.draws;
        expect(frame.ui.size() < 4096,"HUD over budget");
        for (auto r : frame.ui) expect(r.w && r.h && r.x+r.w <= 960 && r.y+r.h <= 544,"HUD bounds");
        if (image) {
            // Exercise the wire format only. Never label this a real render.
            image->width = 960;
            image->height = 544;
            image->rgba.assign(960*544*4,255);
        }
        return t;
    }
};

AssetPack combatScene(world::Area &area, unsigned partySize)
{
    dao::collision::Area floor;
    auto &ground = floor.actors.emplace_back().shapes.emplace_back();
    ground.extents = {12,12,.5f};
    ground.local.position.z = -.5f;
    ground.mask = 0x20;
    AssetPack pack;
    pack.collision = packCollision(floor);
    auto &h = pack.header;
    const bool extended = partySize!=2;
    h.version = extended ? populatedRosterVersion : populatedPartyVersion;
    h.collisionBytes = unsigned(pack.collision.size());
    h.meshes = h.instances = h.bones = partySize+1;
    h.vertices = h.indices = h.skins = 3*h.meshes;
    h.frames = 2;
    h.textures = 1;
    h.textureBytes = 4;
    pack.textures = {{1,1,rgba8,1,0,4}};
    pack.texels.resize(4,255);
    if (partySize>=2) pack.member = {1,1,{-1,0,0},0,1.6f,.35f};
    if (extended) {
        pack.roster.count = partySize;
        for (unsigned slot=0; slot<partySize; ++slot) pack.roster.actors[slot].id=100+slot;
        if (partySize>=3) pack.roster.extra[0] = {2,2,{1,0,0},.5f,1.6f,.35f};
        if (partySize==4) pack.roster.extra[1] = {3,3,{0,1,0},-.5f,1.6f,.35f};
    }
    pack.fileSize = sizeof(Header)+h.meshes*(sizeof(Mesh)+sizeof(Instance))+sizeof(Texture)+
                    h.vertices*(sizeof(Skin)+sizeof(Vertex))+(h.indices+h.indices%2)*sizeof(std::uint16_t)+
                    h.bones*h.frames*sizeof(Palette)+sizeof(PartyMember)+sizeof(Population)+
                    (extended ? sizeof(PartyRoster) : 0)+4;
    auto &motions = pack.placeables.motions;
    for (unsigned i=0; i<h.meshes; ++i) {
        pack.meshes.push_back({3*i,3,3*i,3,0,player|motionSet,3*i});
        auto &instance = pack.instances.emplace_back();
        instance.mesh = i;
        std::copy(gfx::identity.begin(),gfx::identity.end(),instance.model);
        instance.radius = 1;
        for (unsigned j=0; j<3; ++j) {
            pack.vertices.push_back({0,0,float(j),0xff778899u,0,0,0,127,0,0});
            pack.skins.push_back({{std::uint8_t(i==1 && partySize>=2),0,0,0},{255,0,0,0}});
            pack.indices.push_back(std::uint16_t(j));
        }
        for (int sign : {1,-1}) {
            auto &track = motions.tracks.emplace_back();
            track.firstMesh = i;
            track.firstSample = unsigned(motions.samples.size());
            track.frames = 2;
            track.bones = 1;
            track.action = sign==1 ? Motion::attack : Motion::hit;
            track.animationRow = sign==1 ? 107 : 141;
            track.firstEvent = unsigned(motions.events.size());
            if (sign==1) {
                track.events = 2;
                motions.events.push_back({.20,2,1,""});
                motions.events.push_back({.43,1,1,"|Left"});
            }
            track.seconds = 1;
            track.translationScale = track.linearScale = .01f;
            std::strcpy(track.node,sign==1 ? "attack_node" : "hit_node");
            std::strcpy(track.resource,sign==1 ? "sample.swing.ani" : "sample.hit.ani");
            auto &p = pack.palettes.emplace_back();
            p.m[0] = p.m[5] = p.m[10] = 1;
            for (int x : {100,300}) {
                auto &sample = motions.samples.emplace_back();
                sample.m[0] = sample.m[5] = sample.m[10] = 100;
                sample.m[3] = std::int16_t(x*sign);
            }
        }
    }
    pack.meshes[partySize].flags |= sharedResident;
    area.strings = {0,'r',0};
    for (unsigned i=0; i<3; ++i) {
        auto &o = area.objects.emplace_back();
        o.type = world::Type::creature;
        o.record = 10+i;
        o.resource = 1;
        o.feet = {float(i),4,0};
        pack.population.residents[i] = {{partySize,partySize,{o.feet.x,4,0},0,1.6f,.35f},1};
        ++pack.population.count;
        if (i) pack.placeables.actors.push_back({o.record,10,0,1,{o.feet.x,4,0},0});
    }
    pack.validate();
    return pack;
}

void savedParty()
{
    for (const auto count : {1u,3u}) {
        world::Area placements;
        Scene smaller(combatScene(placements,count),1,&placements);
        expect(smaller.partySize()==count && smaller.hasCompanion()==(count>1) &&
               smaller.hasMotion(MotionActor::party(count-1),107u) &&
               !smaller.hasMotion(MotionActor::party(count),107u) &&
               smaller.hasMotion(MotionActor::resident(0),107u),"partial roster changed motion slots");
    }
    world::Area area;
    auto pack = combatScene(area,4);
    pack.meshes[2].flags |= bodyLod2;
    pack.meshes[3].flags |= bodyLod3;
    expect(pack.partySize()==4 && pack.partyBones()==2 && pack.partySlot(0)==0 &&
           pack.partySlot(2)==2 && pack.partySlot(3)==3 && pack.partySlot(4)==~0u &&
           pack.bonesFor(3).first==3 && pack.bonesFor(3).count==1 &&
           pack.partyIdentity(3)->id==103 && !pack.partyIdentity(4),"invalid roster addressing");
    const auto reject = [&](auto change) {
        auto bad = pack;
        change(bad);
        invalid([&] { bad.validate(); });
    };
    reject([](auto &p) { p.roster.count=5; });
    reject([](auto &p) { p.roster.count=0; });
    reject([](auto &p) { p.roster.actors[2].activeSet=2; });
    reject([](auto &p) { p.roster.actors[2].id=p.roster.actors[3].id; });
    reject([](auto &p) { p.roster.extra[0].firstMesh=1; });
    reject([](auto &p) { p.roster.extra[1].firstMesh=4; });
    reject([](auto &p) { p.roster.extra[0].firstBone=1; });
    reject([](auto &p) { p.roster.extra[1].firstBone=2; });
    reject([](auto &p) { p.roster.extra[1].yaw=NAN; });
    reject([](auto &p) { p.skins[6].bone[0]=1; });
    reject([](auto &p) { p.placeables.motions.tracks[6].bones=2; });
    Scene scene(pack,1,&area);
    expect(scene.partySize()==4 && scene.partyFeet(0).x==scene.physics().feet().x &&
           scene.partyFeet(1).x==scene.companion().feet().x && scene.partyYaw(2)==.5f &&
           scene.partyYaw(3)==-.5f && scene.modelLod(MotionActor::party(2))==2 &&
           scene.modelLod(MotionActor::party(3))==3,"saved party inputs");
    expect(scene.walkCacheStats().eligible==4 && scene.playMotion(MotionActor::party(2),107u) &&
           scene.playMotion(MotionActor::party(3),Motion::hit,2) &&
           scene.playMotion(MotionActor::resident(0),Motion::hit) &&
           !scene.playMotion(MotionActor::party(4),Motion::attack),"motion slot overlap");
    for (unsigned i=0; i<15; ++i) scene.tick({});
    Frame frame;
    scene.prepare(frame,960,544);
    const auto x = [&](unsigned mesh) {
        for (const auto &draw : frame.batches)
            if (draw.mesh==mesh && (mesh!=4 || draw.model[12]==0)) return draw.animated[0].x;
        throw std::runtime_error("saved party draw missing");
    };
    expect(x(0)==0 && x(1)==0 && x(2)==2 && x(3)==-1.5f && x(4)==-2 &&
           scene.stats().companionDraws==3 && frame.contacts.count==7,"independent party animations");
    scene.stopMotion(MotionActor::party(2));
    scene.prepare(frame,960,544);
    expect(x(2)==0 && x(3)==-1.5f && x(4)==-2,"stopped motion affected other placements");

    // A narrow arrival can project several saved positions onto one side.
    // Resolve those slots without overlapping the other followers.
    for (auto &member : pack.roster.extra) {
        member.spawn[0]=pack.member.spawn[0];
        member.spawn[1]=pack.member.spawn[1];
    }
    pack.arrive({0,0,0},0);
    Scene entering(pack,1,&area);
    Input forward;
    forward.forward = -1;
    forward.order = true;
    entering.tick(forward);
    forward.order = false;
    for (unsigned i=0; i<15; ++i) entering.tick(forward);
    expect(!entering.stats().companionMoves,"wait order ignored by party");
    forward.order = true;
    entering.tick(forward);
    forward.order = false;
    const auto cap=dao::port::physics::creatureCapsule(1.6f,.35f,true);
    for (unsigned i=0; i<48; ++i) {
        entering.tick(forward);
        for (unsigned j=1; j<4; ++j) for (unsigned k=1; k<j; ++k)
            expect(!capsulesOverlap(entering.partyFeet(j),cap,entering.partyFeet(k),cap),
                   "followers overlapped after arrival");
    }
    for (unsigned i=1; i<4; ++i) expect(entering.partyFeet(i).y<-2,"party member lost track");
    Scene solo(pack,0,&area);
    solo.prepare(frame,960,544);
    expect(solo.partySize()==1 && frame.batches.size()==1 && !solo.hasMotion(MotionActor::party(1),107u),
           "solo test mode leaked party actors");
}

void scriptPositions()
{
    world::Area area;
    auto pack = combatScene(area,1);
    dpl::GridHeader h;
    h.cell = .5f;
    h.columns = h.rows = 48;
    h.originX = h.originY = -12;
    pack.placeables.navigation = {h,std::vector<dpl::GridRun>(h.rows,{0x2f1,0})};
    Scene scene(std::move(pack),1,&area);
    unsigned refused = ~0u;
    const Scene::ResidentPositions swap{{0,{1,4,0},.5f},{1,{0,4,0}}};
    expect(scene.canSetResidentPositions(swap) && scene.residentFeet(0)->x==0 &&
           scene.setResidentPositions(swap) && scene.residentFeet(0)->x==1 &&
           scene.residentFeet(1)->x==0 && *scene.residentYaw(0)==.5f,"script swap lost pose");
    expect(!scene.setResidentPositions({{0,{6,4,0}},{1,{NAN,4,0}}},&refused) && refused==1 &&
           !scene.setResidentPositions({{0,{2,4,0}}}) && !scene.setResidentPositions({{3,{}}}) &&
           !scene.canSetResidentPositions({{0,{1,4,0},NAN}}) && scene.residentFeet(0)->x==1,
           "invalid position changed the scene");
    const Scene::ResidentPosition search{0,{-1,4,.4f},{},true};
    const auto first = scene.resolveResidentPosition(search);
    const auto next = scene.resolveResidentPosition(search,{{1,{-1,4,0}}});
    expect(first && next && first->x==-1 && std::abs(first->z)<.00001f &&
           next->x==-1.5f && next->y==3.5f &&
           scene.setResidentPositions({{1,{-1,4,0}},search}) && scene.residentFeet(0)->x==next->x,
           "pending occupants or search order incorrect");
    const Scene::ResidentPosition miss{0,{30,30,0},1.f,true};
    expect(!scene.resolveResidentPosition(miss) && scene.setResidentPositions({miss}) &&
           scene.residentFeet(0)->x==next->x && *scene.residentYaw(0)==.5f,
           "failed search changed position or heading");
    expect(scene.setResidentActive(0,false) && scene.applyChanges({{0,true}},{},nullptr,nullptr,
           {{0,{6,4,.2f},.1f},{0,{7,4,.3f}}}) && scene.residentFeet(0)->z==.3f &&
           *scene.residentYaw(0)==.1f && scene.pack().population.residents[0].actor.spawn[0]==0,
           "ordered exact positions lost height, orientation or spawn identity");
    expect(scene.promoteResident(2) && scene.setResidentPositions({{2,{3,4,0},.2f}}) &&
           scene.partyFeet(1).x==3 && scene.partyYaw(1)==.2f && scene.demoteResident(2) &&
           scene.residentFeet(2)->x==3,"recruit placement lost its party or resident binding");

    world::Area sleeping;
    auto other = combatScene(sleeping,1);
    const char field[] = "CREATURE_SPAWN_DEAD";
    const auto name = unsigned(sleeping.strings.size());
    sleeping.strings.insert(sleeping.strings.end(),field,field+sizeof(field));
    sleeping.variables = {{name,world::Value::integer,2}};
    for (auto &actor : sleeping.objects) actor.variables = 1;
    Scene prone(std::move(other),1,&sleeping);
    expect(prone.setResidentPositions({search}) && prone.residentFeet(0)->x==-1 &&
           !prone.moveResident(0,0,1).accepted && !prone.promoteResident(0) &&
           !prone.physics().ray({-1,2,.8f},{0,3,0}),"prone actor gained a standing collider");
}

void deathCollision()
{
    world::Area area;
    Scene scene(combatScene(area,1),1,&area);
    const auto fallen=MotionActor::resident(0);
    const auto other=MotionActor::resident(1);
    const auto blocked=[&](float x) { return bool(scene.physics().ray({x,2,.8f},{0,3,0})); };
    expect(blocked(0) && blocked(1) && !scene.setControllerReleased(MotionActor::resident(3),true),
           "missing initial resident obstacle");
    expect(scene.pauseMotion(fallen,true) && blocked(0) && scene.pauseMotion(fallen,false) &&
           scene.playMotion(fallen,141u,1,true),"paused actor lost its controller");
    expect(scene.setControllerReleased(fallen,true) && !blocked(0) && blocked(1) &&
           !scene.controllerReleased(other) && scene.animationActive(fallen,141u) &&
           scene.residentFeet(0) && !scene.moveResident(0,0,.1f).accepted,
           "death removed the actor, its pose or another instance's obstacle");
    expect(scene.canSetResidentPositions({{1,{0,4,0}}}) &&
           scene.setResidentActive(0,false) && scene.setResidentActive(0,true) && !blocked(0) &&
           scene.setControllerReleased(fallen,false) && blocked(0) &&
           !scene.canSetResidentPositions({{1,{0,4,0}}}),
           "activation or revival lost the controller state");
    expect(scene.promoteResident(0) && scene.setControllerReleased(MotionActor::party(1),true) &&
           !scene.movePartyMember(1,0,.1f).accepted && scene.demoteResident(0) && !blocked(0) &&
           scene.setControllerReleased(fallen,false) && blocked(0),
           "promotion changed the identity of the released controller");
}

void wakingResidents()
{
    world::Area area;
    auto pack = combatScene(area,1);
    const char field[] = "CREATURE_SPAWN_DEAD";
    const auto name = unsigned(area.strings.size());
    area.strings.insert(area.strings.end(),field,field+sizeof(field));
    area.variables = {{name,world::Value::integer,2},{name,world::Value::integer,1}};
    for (auto &o : area.objects) o.variables = 1;
    area.objects[2].firstVar = 1;
    Scene missing(pack,1,&area);
    expect(!missing.wakeResident(0) && missing.isResidentProne(0),
           "legacy prone pack lacks a standing animation");
    auto &idle = pack.placeables.motions.tracks.back();
    idle.action = Motion::named;
    std::strcpy(idle.node,"pause");
    pack.validate();
    Scene scene(std::move(pack),1,&area);
    const auto blocked = [&](float x) { return bool(scene.physics().ray({x,3,.8f},{0,2,0})); };
    unsigned invalid = ~0u;
    expect(!blocked(0) && !blocked(1) && !blocked(2) && !scene.isResidentProne(3) &&
           !scene.applyChanges({},{},&invalid,nullptr,{},{0,2}) && invalid==2 &&
           !scene.wakeResident(3) && !scene.wakeResident(2) && scene.isResidentProne(0),
           "a corpse or invalid index changed the ambush");
    const Scene::ResidentWakes both{0,1};
    expect(!scene.canApplyChanges({},{},&invalid,nullptr,{{0,{1,4,0}}},both) &&
           !scene.applyChanges({},{},&invalid,nullptr,{{0,{0,0,0}}},both) &&
           !scene.applyChanges({},{},&invalid,nullptr,{{0,{30,4,0}}},both) &&
           scene.isResidentProne(0) && scene.isResidentProne(1) && !blocked(0) &&
           scene.residentFeet(0)->x==0,"blocked wake moved or activated a controller");
    const auto actor = MotionActor::resident(0);
    expect(scene.playMotion(actor,107u,0,true) &&
           scene.canApplyChanges({},{},nullptr,nullptr,{},both) && !blocked(0) &&
           scene.applyChanges({{1,false}},{},nullptr,nullptr,{{1,{-1,4,0},.7f}},both) &&
           !scene.isResidentProne(0) && !scene.isResidentProne(1) && scene.isResidentProne(2) &&
           blocked(0) && !blocked(-1) && !blocked(2) &&
           scene.setResidentActive(1,true) && blocked(-1) && *scene.residentYaw(1)==.7f &&
           scene.animationActive(actor,141u) && !scene.animationActive(MotionActor::resident(2),141u),
           "revival lost collision, idle, activity or another placement's posture");
    expect(scene.playMotion(actor,107u) && scene.wakeResident(0) && scene.animationActive(actor,107u) &&
           scene.moveResident(0,0,.1f).accepted && !scene.moveResident(2,0,.1f).accepted,
           "a repeated wake cancelled an attack or woke a shared corpse");
    Frame frame;
    for (unsigned i=0; i<31; ++i) {
        scene.tick({});
        scene.prepare(frame,960,544);
    }
    expect(scene.animationActive(actor,141u) && scene.promoteResident(0) &&
           scene.animationActive(MotionActor::companion(),141u),"awake actor fell back to a prone pose");
}

void loopingAction()
{
    world::Area area;
    Scene scene(combatScene(area,1),1,&area);
    const auto fallen = MotionActor::resident(0);
    const auto other = MotionActor::resident(1);
    expect(scene.playMotion(fallen,141u),"missing reaction");
    for (unsigned i=0; i<29; ++i) {
        expect(!scene.motionEnding(fallen,141u),"early end of reaction");
        scene.tick({});
    }
    Frame frame;
    for (float fraction : {1.f,.25f,1.f}) {
        scene.prepare(frame,960,544,fraction);
        expect(scene.motionEnding(fallen,141u) && !scene.motionEnding(fallen,107u) &&
               !scene.motionEnding(other,141u),"rendering changed action clock");
    }
    scene.tick({});
    expect(!scene.motionEnding(fallen,141u) && !scene.animationActive(fallen,141u) &&
           scene.playMotion(fallen,107u,.25f,true),"reaction did not end");
    for (unsigned i=0; i<84; ++i) {
        scene.tick({});
        scene.prepare(frame,960,544);
        expect(scene.animationActive(fallen,107u) && !scene.motionEnding(fallen,107u) &&
               !scene.animationActive(other,107u),"loop ended or affected shared actors");
    }
    expect(scene.playMotion(fallen,141u,.01f) && scene.motionEnding(fallen,141u),
           "loop survived replacement by short reaction");
    scene.stopMotion(fallen);
    expect(!scene.motionEnding(fallen,141u),"stopped action still ending");
}

void statues()
{
    world::Area area;
    Scene scene(combatScene(area,2),1,&area);
    const auto hero = MotionActor::hero(), ally = MotionActor::companion();
    const auto first = MotionActor::resident(0), second = MotionActor::resident(1);
    expect(!scene.setStatue(MotionActor::resident(3),true) && !scene.isStatue(first) &&
           scene.playMotion(first,107u) && scene.playMotion(second,141u) &&
           scene.playMotion(hero,107u),"statue setup");
    for (unsigned i=0; i<15; ++i) scene.tick({});
    const auto original = scene.partyFeet(1);
    expect(scene.setStatue(first,true) && scene.setStatue(first,true) && scene.isStatue(first) &&
           !scene.isStatue(second) && scene.setStatue(hero,true) && scene.setStatue(ally,true) &&
           !scene.playMotion(first,141u) && !scene.faceResident(0,{1,0,0}) &&
           !scene.moveResident(0,-1,0).accepted && !scene.faceParty(1,{1,0,0}) &&
           !scene.movePartyMember(1,-1,0).accepted,"statue accepted movement or new action");
    Frame frame;
    Input input;
    input.forward = 1;
    for (unsigned i=0; i<45; ++i) {
        scene.tick(input);
        scene.prepare(frame,960,544,(i%3)*.5f);
        unsigned seen = 0;
        for (const auto &d : frame.batches) if (!d.mesh || (d.mesh==2 && d.model[12]==0)) {
            ++seen;
            expect(d.animated && d.animated[0].x==2,"held actor shared another pose or interpolated");
        }
        expect(seen==2 && scene.animationActive(first,107u) && !scene.motionEnding(first,107u) &&
               !scene.moving(hero) && scene.partyFeet(0).y==0 && scene.residentFeet(0)->x==0,
               "statue moved or finished playing");
    }
    expect(!scene.animationActive(second,141u) && scene.setStatue(hero,false) &&
           scene.setStatue(first,false),"shared motion did not progress independently");
    for (unsigned i=0; i<14; ++i) scene.tick(input);
    expect(scene.motionEnding(first,107u) && scene.partyFeet(0).y>1 &&
           scene.partyFeet(1).x==original.x && scene.partyFeet(1).y==original.y &&
           scene.setStatue(ally,false) && scene.moveResident(0,-1,0).accepted,
           "release failed to resume the correct clock");
    scene.tick({});
    expect(!scene.animationActive(first,107u) && scene.moving(first),"statue remained held");

    world::Area other;
    auto pack = combatScene(other,1);
    pack.placeables.motions = {};
    for (auto &m : pack.meshes) m.flags &= ~motionSet;
    pack.validate();
    Scene legacy(std::move(pack),1,&other);
    expect(legacy.setStatue(second,true) && legacy.promoteResident(1) &&
           legacy.isStatue(ally) && !legacy.movePartyMember(1,1,0).accepted,
           "promotion lost the held pose on a pack without action tracks");
    legacy.tick(input);
    legacy.prepare(frame,960,544);
    expect(legacy.setStatue(ally,false) && !legacy.isStatue(second),"recruit did not release");
}

void motionPauses()
{
    world::Area area;
    Scene scene(combatScene(area,2),1,&area);
    const auto hero = MotionActor::hero();
    const auto ally = MotionActor::companion();
    const auto resident = MotionActor::resident(0);
    expect(scene.playMotion(hero,107u) && scene.playMotion(resident,107u),"pause motion setup");
    for (unsigned i=0; i<15; ++i) scene.tick({});
    expect(scene.pauseMotion(hero,true) && scene.pauseMotion(hero,true) && !scene.isStatue(hero) &&
           scene.setStatue(resident,true) && scene.pauseMotion(resident,true) &&
           scene.setStatue(resident,false) && !scene.isStatue(resident) &&
           scene.pauseMotion(ally,true) && scene.setStatue(ally,true) && scene.pauseMotion(ally,false),
           "independent effect and statue holds");
    Input input;
    input.forward = 1;
    for (unsigned i=0; i<45; ++i) scene.tick(input);
    expect(scene.motionPaused(hero) && scene.motionPaused(resident) && !scene.motionPaused(ally) &&
           scene.partyFeet(0).y==0 && !scene.moving(hero) && !scene.playMotion(hero,141u) &&
           scene.animationActive(hero,107u) && scene.animationActive(resident,107u) &&
           !scene.moveResident(0,-1,0).accepted && !scene.movePartyMember(1,-1,0).accepted &&
           scene.isStatue(ally),"a remaining hold allowed animation or movement");
    expect(scene.pauseMotion(hero,false) && scene.pauseMotion(resident,false) &&
           scene.setStatue(ally,false),"pause release");
    for (unsigned i=0; i<14; ++i) scene.tick(input);
    expect(scene.motionEnding(hero,107u) && scene.motionEnding(resident,107u) &&
           scene.partyFeet(0).y>1,"paralyze restarted the clip or left controls blocked");
    expect(scene.pauseMotion(hero,true) && scene.setStatue(resident,true),"pause before reset");
    scene.reset();
    expect(scene.playMotion(hero,107u) && !scene.isStatue(resident) &&
           scene.playMotion(resident,107u),"pause leaked through scene reset");
}

void weaponSets()
{
    world::Area area;
    auto pack = combatScene(area,1);
    for (auto flag : {primaryWeapon,alternateWeapon}) {
        auto mesh = pack.meshes[1];
        mesh.flags = player|flag;
        auto instance = pack.instances[1];
        instance.mesh = unsigned(pack.meshes.size());
        pack.meshes.push_back(mesh);
        pack.instances.push_back(instance);
        ++pack.header.meshes;
        ++pack.header.instances;
        pack.fileSize += sizeof(mesh)+sizeof(instance);
    }
    auto &motions = pack.placeables.motions;
    // Same attack row and name, different weapon, pose and event time.
    motions.tracks.at(2).bind(Motion::attack,WeaponTrack::primary);
    auto attack = motions.tracks.at(2);
    attack.bind(Motion::attack,WeaponTrack::alternate);
    std::strcpy(attack.resource,"sample.slash.ani");
    attack.seconds = .5f;
    attack.firstSample = unsigned(motions.samples.size());
    attack.firstEvent = unsigned(motions.events.size());
    attack.events = 1;
    motions.events.push_back({.14,1,1,""});
    for (int x : {500,700}) motions.samples.emplace_back().m[3] = std::int16_t(x);
    motions.tracks.push_back(attack);
    pack.validate();
    invalid([&] {
        auto bad = pack;
        bad.meshes.back().flags = player;
        bad.validate();
    });
    invalid([&] {
        auto bad = pack;
        bad.placeables.motions.tracks.back().bind(Motion::attack,WeaponTrack::primary);
        bad.validate();
    });
    invalid([&] {
        auto bad = pack;
        bad.meshes[2].flags = bad.meshes[3].flags = player;
        bad.validate();
    });
    Scene scene(std::move(pack),1,&area);
    const auto first = MotionActor::resident(0), second = MotionActor::resident(1);
    expect(!scene.setWeaponSet(MotionActor::hero(),1) && !scene.setWeaponSet(first,2) &&
           !scene.setWeaponSet(MotionActor::resident(3),1) && !scene.weaponSet(first) &&
           scene.setWeaponSet(first,1) && scene.weaponSet(first)==1 && !scene.weaponSet(second),
           "Weapon selection leaked to another placement");
    expect(scene.motionDuration(first,Motion::attack)==.5f &&
           scene.motionDuration(first,107u)==.5f && scene.motionDuration(first,"attack_node")==.5f &&
           !scene.hasMotion(first,"sample.swing.ani") && scene.hasMotion(first,"sample.slash.ani") &&
           !scene.hasMotion(second,"sample.slash.ani") && scene.hasMotion(second,"sample.swing.ani") &&
           scene.motionDuration(first,Motion::hit)==1 && scene.motionDuration(second,107u)==1 &&
           scene.motionEvents(first,Motion::attack).begin()->seconds==.14 &&
           scene.motionEvents(second,107u).begin()->seconds==.20 &&
           scene.playMotion(first,Motion::attack),"Weapon tree or common track lookup");
    Frame frame;
    scene.prepare(frame,960,544);
    unsigned firstCount = 0, secondCount = 0;
    for (const auto &d : frame.batches) if (d.mesh==2 || d.mesh==3) {
        if (d.model[12]==0) {
            expect(d.mesh==3 && d.animated && d.animated[0].x==5,"Incorrect alternate weapon pose");
            ++firstCount;
        }
        if (d.model[12]==1) {
            expect(d.mesh==2,"Incorrect primary weapon");
            ++secondCount;
        }
    }
    expect(firstCount==1 && secondCount==1 && scene.promoteResident(0) &&
           scene.weaponSet(MotionActor::party(1))==1 && scene.setWeaponSet(MotionActor::party(1),0) &&
           scene.weaponSet(first)==0 && scene.motionDuration(first,107u)==1,
           "Recruitment lost the active set or rendered both sets");
}

void pairedMotions()
{
    world::Area area;
    auto pack = combatScene(area,1);
    auto &motions = pack.placeables.motions;
    auto paired = motions.tracks.at(3);
    paired.bind(Motion::named,WeaponTrack::common,0);
    paired.seconds = .5f;
    paired.firstSample = unsigned(motions.samples.size());
    paired.firstEvent = unsigned(motions.events.size());
    paired.events = 1;
    std::strcpy(paired.resource,"sample.paired.ani");
    motions.events.push_back({.1,7,0,""});
    for (int x : {400,600}) motions.samples.emplace_back().m[3] = std::int16_t(x);
    motions.tracks.push_back(paired);
    pack.validate();
    invalid([&] {
        auto bad = pack;
        bad.placeables.motions.tracks.back().bind(Motion::hit,WeaponTrack::common,0);
        bad.validate();
    });
    invalid([&] {
        auto bad = pack;
        bad.placeables.motions.tracks.back().animationRow = ~0u;
        bad.validate();
    });
    Scene scene(std::move(pack),1,&area);
    const auto actor = MotionActor::resident(0), other = MotionActor::resident(1);
    expect(scene.hasMotion(actor,141u,0) && scene.motionDuration(actor,141u,0)==.5f &&
           scene.motionDuration(actor,141u)==1 && scene.motionDuration(actor,141u,5)==1 &&
           scene.motionDuration(actor,Motion::hit)==1 && scene.motionDuration(actor,"hit_node")==1 &&
           !scene.hasMotion(actor,"sample.paired.ani") && scene.motionEvents(actor,141u).empty() &&
           scene.motionEvents(actor,141u,0).size()==1 && scene.motionEvents(actor,141u,0).begin()->type==7,
           "Partner clip overrides must be scoped to an appearance");
    expect(scene.playMotion(actor,141u,0,false,0) && scene.playMotion(other,141u),
           "Failed to start paired and ordinary reactions on a shared rig");
    for (unsigned i=0; i<16; ++i) scene.tick({});
    expect(!scene.animationActive(actor,141u) && scene.animationActive(other,141u),
           "Reaction durations crossed placements");
}

void localPaths()
{
    const auto npc = MotionActor::resident(0);
    const auto ally = MotionActor::companion();
    const auto cap = dao::port::physics::creatureCapsule(1.6f,.35f,false);
    const auto gap = [](Vec3 a, Vec3 b) { return std::hypot(a.x-b.x,a.y-b.y); };
    constexpr float speed = .12f;
    const Vec3 goal{4,4,0};
    world::Area area;
    Scene scene(combatScene(area,2),1,&area);
    const auto before = *scene.residentFeet(0);
    const auto direct = scene.stepResidentFrom(0,before,speed,0);
    expect(!scene.moveToward(MotionActor::hero(),goal,speed).accepted &&
           !scene.moveToward(MotionActor::resident(3),goal,speed).accepted &&
           !scene.moveToward(npc,goal,-1).accepted &&
           !scene.moveToward(npc,{NAN,4,0},speed).accepted &&
           scene.setStatue(npc,true) && !scene.moveToward(npc,goal,speed).accepted &&
           scene.setStatue(npc,false) && scene.residentFeet(0)->x==before.x,
           "invalid, frozen or player path accepted");
    bool diverted = false;
    for (unsigned i=0; i<100 && gap(*scene.residentFeet(0),goal)>.01f; ++i) {
        const auto origin = *scene.residentFeet(0);
        const auto step = scene.moveToward(npc,goal,speed,true);
        const auto feet = *scene.residentFeet(0);
        expect(gap(feet,origin)<=speed+.0001f && (!step.accepted || gap(feet,step.feet)==0) &&
               !capsulesOverlap(feet,cap,*scene.residentFeet(1),cap) &&
               !capsulesOverlap(feet,cap,*scene.residentFeet(2),cap),
               "detour exceeded budget or crossed a neighbour");
        if (!i) expect(direct.accepted && gap(feet,direct.feet)==0,"changed unobstructed move");
        if (!diverted && std::abs(feet.y-4)>.1f) {
            // A live neighbour enters the chosen side after planning.
            diverted = true;
            const float side = feet.y>4 ? 1.f : -1.f;
            expect(scene.setResidentPositions({{2,{1.35f,4+.7f*side,0}}}),
                   "could not place late blocker");
        }
        scene.tick({});
    }
    expect(diverted && gap(*scene.residentFeet(0),goal)<.01f && scene.residentFeet(1)->x==1 &&
           scene.residentFeet(2)->x==1.35f,"failed to pass a live obstacle");

    // The leader is a controller, not a Box3D scene body.
    const Vec3 destination{1.8f,0,0};
    for (unsigned i=0; i<80 && gap(scene.partyFeet(1),destination)>.01f; ++i) {
        const auto origin = scene.partyFeet(1);
        scene.moveToward(ally,destination,speed);
        scene.tick({});
        expect(gap(origin,scene.partyFeet(1))<=speed+.0001f &&
               !capsulesOverlap(scene.partyFeet(1),cap,scene.partyFeet(0),cap),
               "party detour crossed leader or exceeded speed");
    }
    expect(gap(scene.partyFeet(1),destination)<.01f,"party path did not pass leader");

    for (bool closed : {false,true}) {
        world::Area placements;
        auto pack = combatScene(placements,1);
        dao::collision::Area room;
        auto &ground = room.actors.emplace_back().shapes.emplace_back();
        ground.extents = {12,12,.5f};
        ground.local.position.z = -.5f;
        ground.mask = 0x20;
        auto &wall = room.actors.emplace_back().shapes.emplace_back();
        wall.extents = {.1f,closed ? 18.f : .55f,.9f};
        wall.local.position = {2.6f,4,.9f};
        wall.mask = 0x20;
        pack.collision = packCollision(room);
        pack.header.collisionBytes = unsigned(pack.collision.size());
        Scene corner(std::move(pack),1,&placements);
        expect(corner.setResidentActive(1,false) && corner.setResidentActive(2,false),
               "failed to clear approach to wall");
        for (unsigned i=0; i<80 && gap(*corner.residentFeet(0),goal)>.01f; ++i) {
            const auto origin = *corner.residentFeet(0);
            corner.moveToward(npc,goal,speed);
            const auto p = *corner.residentFeet(0);
            expect(gap(p,origin)<=speed+.0001f && std::abs(p.z)<.01f &&
                   (std::abs(p.x-2.6f)>.1f || (!closed && std::abs(p.y-4.f)>.55f)),
                   "detour passed through wall or left the floor");
            corner.tick({});
        }
        const auto feet = *corner.residentFeet(0);
        expect(closed ? feet.x<2.5f && std::abs(feet.y-4)<.1f : gap(feet,goal)<.01f,
               "NPC did not distinguish a corner from a closed wall");
    }
}

void movingResidents()
{
    world::Area area;
    Scene scene(combatScene(area,4),1,&area);
    const auto actor = MotionActor::resident(0);
    const auto original = *scene.residentFeet(0);
    Vec3 start{-1,4,.8f}, delta{3,0,0};
    expect(!scene.interactionVisible(start,delta,~0u,1) &&
           scene.interactionVisible(start,delta,~0u,1,0) &&
           !scene.interactionVisible(start,delta,~0u,2,0) &&
           !scene.interactionVisible(start,delta,~0u,1,3),"resident sight-line self exclusion");
    expect(scene.canStandResident(0,original) && !scene.canStandResident(0,scene.partyFeet(2)) &&
           !scene.canStandResident(0,*scene.residentFeet(1)) && !scene.canStandResident(0,{0,20,0}) &&
           !scene.canStandResident(3,original),"resident standing filter");
    expect(!scene.stepResidentFrom(0,original,0,-6).accepted &&
           !scene.stepResidentFrom(3,original,.1f,0).accepted &&
           !scene.moveResident(0,NAN,0).accepted,"unsafe resident preview");
    const auto blocked = scene.stepResidentFrom(0,original,2,0);
    expect(!blocked.accepted || (blocked.side && blocked.feet.x<.7f),"walked through a shared actor");
    const auto sample = scene.stepResidentFrom(0,original,-1,0);
    const auto hit = [&](float x) { return scene.physics().ray({x,2,.8f},{0,3,0}); };
    expect(sample.accepted && std::abs(sample.feet.x+1)<.001f &&
           scene.residentFeet(0)->x==original.x && hit(0) && !hit(-1),"preview moved the collider");
    const auto step = scene.moveResident(0,-1,0);
    expect(step.accepted && step.feet.x==sample.feet.x && step.feet.y==sample.feet.y &&
           step.feet.z==sample.feet.z && !hit(0) && hit(-1) && scene.residentFeet(1)->x==1 &&
           scene.pack().population.residents[0].actor.spawn[0]==0 && !scene.moving(actor),
           "preview mismatch, stale blocker or changed original placement");
    expect(std::abs(*scene.residentYaw(0)+1.57079633f)<1e-5f &&
           scene.faceResident(0,{-1,5,0}) && std::abs(*scene.residentYaw(0))<.001f &&
           !scene.faceResident(0,step.feet) && !scene.faceResident(3,{}) &&
           !scene.faceParty(0,{}) && !scene.faceParty(4,{}) && scene.faceParty(2,{2,0,0}),
           "facing request validation");
    expect(scene.playMotion(actor,107u) && scene.animationActive(actor,107u) &&
           !scene.animationActive(actor,141u) && !scene.animationActive(MotionActor::resident(1),107u),
           "action state leaked through a shared rig");
    scene.tick({});
    expect(scene.moving(actor) && !scene.moving(MotionActor::resident(1)) &&
           !scene.moving(MotionActor::party(2)) && std::abs(scene.partyYaw(2)-1.57079633f)<1e-5f,
           "resident movement or party turn missed the tick");
    Frame frame;
    const auto drawnX = [&](float fraction) {
        scene.prepare(frame,960,544,fraction);
        for (const auto &draw : frame.batches)
            if (draw.mesh==4 && draw.model[12]<.5f) return draw.model[12];
        throw std::runtime_error("missing moving resident");
    };
    expect(std::abs(drawnX(.5f)+.5f)<.001f && std::abs(drawnX(1)+1)<.001f &&
           std::abs(drawnX(.5f)+.5f)<.001f && scene.residentFeet(0)->x==step.feet.x &&
           scene.moving(actor) && scene.animationActive(actor,107u),"view changed resident gameplay");
    Input walk;
    walk.forward = -1;
    scene.tick(walk);
    expect(scene.moving(MotionActor::hero()) && !scene.moving(actor) &&
           std::abs(drawnX(.5f)+1)<.001f,"movement latched beyond one tick");
    for (unsigned i=2; i<30; ++i) scene.tick({});
    expect(!scene.animationActive(actor,107u) && !scene.moving(MotionActor::hero()) &&
           scene.setResidentActive(0,false) && !scene.moveResident(0,.1f,0).accepted &&
           !scene.residentYaw(0) && !hit(-1) && scene.setResidentActive(0,true) && hit(-1),
           "resident endpoint, activation or duration mismatch");
}

void residentGaits()
{
    for (const bool both : {false,true}) {
        world::Area area;
        auto pack = combatScene(area,2);
        auto &motions = pack.placeables.motions;
        for (const bool run : {false,true}) {
            if (run && !both) break;
            auto track = motions.tracks.back();
            track.action = Motion::named;
            track.firstSample = unsigned(motions.samples.size());
            track.animationRow = run ? 70 : 56;
            std::strcpy(track.node,run ? "runf" : "walkf");
            std::strcpy(track.resource,run ? "sample.run.ani" : "sample.walk.ani");
            motions.tracks.push_back(track);
            for (const int x : {0,300}) {
                auto &sample = motions.samples.emplace_back();
                sample.m[0] = sample.m[5] = sample.m[10] = 100;
                sample.m[3] = std::int16_t((run ? 600 : 400)+x);
            }
        }
        pack.validate();
        DryRun renderer;
        Scene scene(std::move(pack),renderer,1,&area);
        const auto actor = MotionActor::resident(0);
        Frame frame;
        auto check = [&](unsigned row, float x) {
            scene.prepare(frame,960,544);
            renderer.render(frame);
            expect(scene.animationActive(actor,row) && !scene.animationActive(MotionActor::resident(1),row),
                   "gait failed or leaked to shared placement");
            for (const auto &draw : frame.batches)
                if (draw.mesh==2 && draw.model[12]<0 && draw.animated && !draw.poseRevision &&
                    std::abs(draw.animated[0].x-x)<.001f) return;
            throw std::runtime_error("stale gait sample");
        };
        auto step = [&](bool run) {
            expect(scene.moveResident(0,-.02f,0,run).accepted,"gait movement failed");
            scene.tick({});
        };
        step(false);
        check(56,4.1f);
        step(true);
        check(both ? 70 : 56,both ? 6.1f : 4.1f);
        for (unsigned i=0; i<30; ++i) step(true);
        check(both ? 70 : 56,both ? 6.1f : 4.1f);
        expect(scene.playMotion(actor,107u),"action over moving actor");
        step(true);
        check(107,1+2.f/30);
        scene.stopMotion(actor);
        check(both ? 70 : 56,both ? 6.2f : 4.2f);
        scene.tick({});
        expect(!scene.animationActive(actor,56u) && !scene.animationActive(actor,70u),"gait never stopped");
    }
}

void combatMotions()
{
    world::Area area;
    auto pack = combatScene(area,2);
    expect(!pack.partyIdentity(0) && pack.partySize()==2,"legacy pack acquired an identity");
    const auto reject = [&](auto change) {
        auto bad = pack;
        change(bad.placeables.motions);
        invalid([&] { bad.validate(); });
    };
    reject([](auto &m) { m.tracks[1].frames = ~0u; });
    reject([](auto &m) { m.tracks[2].linearScale = NAN; });
    reject([](auto &m) { m.tracks[5].firstSample = 0; });
    reject([](auto &m) { m.tracks[3].action = Motion::attack; });
    reject([](auto &m) { m.tracks[3].animationRow = 107; });
    reject([](auto &m) { m.tracks[3].firstEvent = 2; });
    reject([](auto &m) { m.tracks[0].events = ~0u; });
    reject([](auto &m) { m.events[0].seconds = NAN; });
    reject([](auto &m) { m.events[0].seconds = 1.25; });
    reject([](auto &m) { std::memset(m.events[2].text,'x',sizeof(m.events[2].text)); });
    reject([](auto &m) { m.events.pop_back(); });
    reject([](auto &m) { m.samples.pop_back(); });
    reject([](auto &m) { m.tracks[0].bones = 2; });
    reject([](auto &m) { std::memset(m.tracks[4].resource,'x',sizeof(m.tracks[4].resource)); });

    Scene reference(pack,1,&area);
    DryRun renderer;
    Scene scene(std::move(pack),renderer,1,&area);
    const auto walk = scene.walkCacheStats();
    expect(walk.eligible==2 && walk.hits+walk.misses==2,"Walk telemetry included a resident or skipped a mover");
#ifdef DAO_AREA_WALK_CACHE_MIB
    expect(walk.meshes==2 && walk.bytes==4*sizeof(skinning::detail::WalkBlock) && !walk.misses,
           "Small party did not fit walk cache");
#else
    expect(!walk.meshes && !walk.bytes && !walk.hits,"Walk cache unexpectedly active");
#endif
    const auto hero = MotionActor::hero(), companion = MotionActor::companion();
    const auto a = MotionActor::resident(0), b = MotionActor::resident(1);
    const auto events = scene.motionEvents(a,Motion::attack);
    expect(events.size()==2 && events.begin()[1].type==1 && events.begin()[1].target==1 &&
           events.begin()[1].value()=="|Left" && events.begin()[1].seconds==.43 &&
           scene.motionEvents(b,107u).begin()==events.begin() &&
           scene.motionEvents(hero,"attack_node").size()==2 &&
           scene.motionEvents(b,Motion::hit).empty() && scene.motionEvents(a,0u).empty(),
           "Event range or original impact time changed");
    expect(scene.hasMotion(a,Motion::attack) && scene.motionDuration(b,"sample.HIT.ani")==1 &&
           scene.motionDuration(hero,107u)==1 && !scene.hasMotion(hero,~0u) && scene.hasMotion(b,141u) &&
           !scene.playMotion(a,88u) && !scene.playMotion(hero,~0u) &&
           scene.motionDuration(companion,"ATTACK_NODE")==1 && !scene.hasMotion(hero,"missing") &&
           !scene.playMotion(MotionActor::resident(3),Motion::attack) &&
           !scene.playMotion(hero,Motion::hit,NAN) && !scene.playMotion(b,Motion::hit,-1),
           "motion availability or validation");
    expect(scene.playMotion(hero,107u) && scene.playMotion(companion,"sample.hit.ani") &&
           scene.playMotion(a,"ATTACK_NODE") && scene.playMotion(b,Motion::hit,2),
           "independent motion starts");
    Frame frame;
    const auto x = [&](unsigned mesh, float slot=0) {
        for (const auto &draw : frame.batches) {
            if (draw.mesh!=mesh || (mesh==2 && draw.model[12]!=slot)) continue;
            expect(draw.animated && draw.animated[0].rgba==0xff778899u,"motion lost vertex metadata");
            return draw.animated[0].x;
        }
        throw std::runtime_error("missing motion draw");
    };
    for (unsigned i=0; i<15; ++i) {
        scene.tick({});
        reference.tick({});
    }
    scene.prepare(frame,960,544);
    expect(x(0)==2 && x(1)==-2 && x(2)==2 && x(2,1)==-1.5f && x(2,2)==0,
           "crossed party palettes, speeds or shared residents");
    scene.prepare(frame,960,544,.5f);
    expect(std::abs(x(0)-(2.f-1.f/30))<.0001f,"fractional motion sample");
    scene.prepare(frame,960,544);
    expect(x(0)==2 && x(2,1)==-1.5f,"repainting advanced an action");
    scene.stopMotion(hero);
    expect(scene.setResidentActive(0,false) && !scene.playMotion(a,Motion::hit) &&
           scene.setResidentActive(0,true),"inactive resident accepted an action");
    scene.prepare(frame,960,544);
    expect(x(0)==0 && x(2)==0 && x(2,1)==-1.5f,"stopped motion leaked or removed another");
    for (unsigned i=0; i<15; ++i) {
        scene.tick({});
        reference.tick({});
    }
    scene.prepare(frame,960,544);
    const auto settled = scene.companion().feet(), expected = reference.companion().feet();
    expect(x(1)==0 && x(2,1)==-2 && settled.x==expected.x && settled.y==expected.y &&
           settled.z==expected.z && scene.leaderFacing()==reference.leaderFacing(),
           "native duration or simulation changed");
    scene.reset();
    scene.prepare(frame,960,544);
    expect(x(2,1)==0,"reset retained an action");
}

void small()
{
    constexpr auto steps = "720 8 1 0 4 72,0,625,0,0,0 72,0,-625,0,0,0 36,0,0,1000,-500,0";
    const auto trial = Trial::parse(steps);
    expect(trial && trial->actorLimit() == 4 && trial->budget()==(8u<<20) && trial->autoKernel() &&
           !trial->displayPacer() && trial->width()==720 && trial->height()==408 &&
           trial->ticks()==180 && trial->crc()==crc32(steps,std::strlen(steps)),"trial settings");
    expect(trial->frame(71).forward == .625f && trial->frame(72).forward == -.625f &&
           trial->frame(144).lookY == -.5f && trial->frame(179).lookX == 1 &&
           trial->frame(180).forward == .625f,"trial replay");
    for (const char *bad : {"","480 4 0 0 0","480 4 0 0 0 1,0,0,0,0,-0",
             "480 8 0 0 0 1,0,0,0,0,0 ","480 8 0 1 0 1,0,0,0,0,0\n",
             "480 4 1 1 1 1,0,0,0,0,+1","480 4 1 1 1 01,0,0,0,0,0",
             "480 4 2 0 0 1,0,0,0,0,0","480 4 0 2 0 1,0,0,0,0,0",
             "480 4 0 0 13 1,0,0,0,0,0","960 8 0 0 0 1,0,0,-1001,0,0",
             "960 16 0 1 0 1800,0,0,0,0,0 1,0,0,0,0,0","960 5 0 0 0 1,0,0,0,0,0",
             "480 4 0 0 0 0,0,0,0,0,0","961 8 0 0 0 1,0,0,0,0,0"})
        expect(!Trial::parse(bad),"invalid trial accepted");
    std::string maxPlan = "960 16 1 1 12";
    for (int i=0; i<32; ++i) maxPlan += " 56,-1000,-1000,-1000,-1000,-1000";
    expect(Trial::parse(maxPlan).has_value() && !Trial::parse(maxPlan+" 1,0,0,0,0,0"),"segment limit");
    const auto d = distribution({8,2,11,1});
    expect(d.mean == 5.5 && d.median == 5 && d.worst == 11 && d.p95 == 11 && d.p99 == 11,"quartet");
    std::vector<std::uint64_t> seq;
    for (unsigned i = 1; i <= 101; ++i) seq.push_back(i);
    const auto f = distribution(seq);
    expect(f.mean == 51 && f.median == 51 && f.p95 == 96 && f.p99 == 100 && f.slowestPercent == 100.5,
           "nearest rank and slowest 1 percent");
    expect(distribution({33333,33334}).late == 1,"frame threshold");
    expect(crc32("123456789",9) == 0xcbf43926u,"collision checksum");
    Frame page;
    drawPage(page,"TITLE","DETAIL","BENCHMARK","CIRCLE  RETURN TO THE AREA",100);
    expect(!page.ui.empty() && page.batches.empty(),"page state");
    DryRun{}.render(page);
    AssetPack pack;
    invalid([&] { pack.validate(); });
    invalid([&] { pack.upload(); });
}

void exercise(DryRun &r, const std::string &directory, AreaId id)
{
    selectNeon(false);
    AreaLoader reader(directory,id);
    auto pack = reader.take();
    expect(reader.ready() && pack.header.skins && pack.header.frames > 1,"animated pack");
    const auto old = pack.indices[pack.meshes.front().firstIndex];
    pack.indices[pack.meshes.front().firstIndex] = 65535;
    invalid([&] { pack.validate(); });
    pack.indices[pack.meshes.front().firstIndex] = old;
    const auto weight = pack.skins.front().weight[0];
    pack.skins.front().weight[0] ^= 1;
    invalid([&] { pack.validate(); });
    pack.skins.front().weight[0] = weight;
    const auto bytes = pack.textures[0].bytes;
    ++pack.textures[0].bytes;
    invalid([&] { pack.validate(); });
    pack.textures[0].bytes = bytes;
    if (!pack.rooms.empty()) {
        auto mask = pack.rooms[0].visibleMask;
        pack.rooms[0].visibleMask = 0;
        invalid([&] { pack.validate(); });
        pack.rooms[0].visibleMask = mask;
    }
    pack.validate();
    if (pack.population.count) {
        const auto roster = pack.population;
        pack.population.count = Population::capacity+1+unsigned(pack.placeables.actors.size());
        invalid([&] { pack.validate(); });
        pack.population = roster;
        auto &actor = pack.population.residents[0];
        actor.seconds = 0;
        invalid([&] { pack.validate(); });
        pack.population = roster;
        actor.actor.firstBone = 257;
        invalid([&] { pack.validate(); });
        pack.population = roster;
        const auto offset = pack.meshes.at(actor.actor.firstMesh).firstSkin;
        const auto original = pack.skins.at(offset);
        if (pack.bonesFor(actor.actor.firstMesh).count < 256) {
            pack.skins[offset] = {{255,0,0,0},{255,0,0,0}};
            invalid([&] { pack.validate(); });
            pack.skins[offset] = original;
        }
        pack.validate();
    }
    if (pack.hasCompanion()) {
        const auto originalHeader = pack.header;
        const auto originalMember = pack.member;
        const auto originalParty = pack.roster;
        const auto originalRoster = pack.population;
        pack.arrive({1,2,3},.5f);
        const auto gap = std::hypot(pack.member.spawn[0]-1,pack.member.spawn[1]-2);
        expect(pack.waypointArrival && gap > pack.header.radius+pack.member.radius && pack.member.spawn[2] == 3 &&
               !std::memcmp(&pack.population,&originalRoster,sizeof(originalRoster)),
               "arrival changed resident positions or overlapped the moving party");
        pack.header = originalHeader;
        pack.member = originalMember;
        pack.roster = originalParty;
        pack.waypointArrival = false;
        const auto split = pack.member.firstBone;
        pack.member.firstBone = pack.header.bones;
        invalid([&] { pack.validate(); });
        pack.member.firstBone = split;
        const auto pos = pack.meshes.at(pack.member.firstMesh).firstSkin;
        const auto skin = pack.skins.at(pos);
        pack.skins[pos] = {{0,0,0,0},{255,0,0,0}};
        invalid([&] { pack.validate(); });
        pack.skins[pos] = skin;
        if (pack.population.count) {
            const auto &resident = pack.population.residents[0].actor;
            const auto end = pack.partySize()>2 ? pack.follower(2).firstBone : resident.firstBone;
            expect((pack.header.version == populatedPartyVersion || pack.header.version == populatedRosterVersion) &&
                   pack.companionMesh(pack.member.firstMesh) && !pack.companionMesh(resident.firstMesh) &&
                   pack.partyBones() == end && pack.partyBones() <= 256,
                   "combined roster boundaries");
            const auto member = pack.member;
            pack.member.firstMesh = resident.firstMesh;
            invalid([&] { pack.validate(); });
            pack.member = member;
            pack.member.firstBone = resident.firstBone;
            invalid([&] { pack.validate(); });
            pack.member = member;
            if (resident.firstBone < 256) {
                // In range for the whole palette and in the guest half,
                // but a resident's palette is not shared with the party.
                pack.skins[pos] = {{std::uint8_t(resident.firstBone),0,0,0},{255,0,0,0}};
                invalid([&] { pack.validate(); });
                pack.skins[pos] = skin;
            }
        }
        pack.validate();
    }
    r.verify = true;
    {
        Scene scene(std::move(pack),r);
        Frame frame;
        expect(!scene.residentFeet(scene.pack().population.count),"out-of-bounds resident");
        scene.prepare(frame,960,544);
        r.render(frame);
        for (const auto &b : frame.batches)
            expect(!b.animated || b.poseRevision,"missing idle pose revision");
        expect(scene.pack().vertices.capacity() == 0 && scene.pack().skins.capacity() == 0 &&
               scene.pack().texels.capacity() == 0,"staging retained");
        const auto rest = r.pose;
        const auto start = scene.physics().feet();
        const auto initial = scene.stats();
        expect(initial.culled && initial.visible && initial.visible + initial.culled == scene.pack().header.instances,
               "bad culling");
        expect(rest && r.animated && initial.playerDraws &&
               initial.playerDraws+initial.companionDraws+initial.residentDraws == r.animated,"player missing");
        expect(frame.contacts.count == 1 + unsigned(initial.companionDraws != 0) + initial.residents,"floor contacts");
        for (unsigned i = 0; i < frame.contacts.count; ++i) {
            const auto &disc = frame.contacts.discs[i];
            expect(disc.radius > 0 && disc.opacity > 0 && disc.normal[2] >= .5f,"invalid contact");
        }
        if (initial.residents) {
            unsigned sampled = 0;
            for (unsigned i=0; i<60; ++i) {
                scene.tick({});
                scene.prepare(frame,960,544);
                sampled += scene.stats().residentUpdates;
                expect(scene.stats().residentUpdates <= 1,"resident budget");
                scene.prepare(frame,960,544);
                expect(!scene.stats().residentUpdates,"redraw consumed a second resident pose");
            }
            r.render(frame);
            expect(sampled && r.pose != rest && !scene.stats().moves,"stationary scene idle loop");
            scene.reset();
        }
#ifdef DAO_AREA_INTERPOLATED_POSES
        // Sample a midpoint twice and then revisit the two endpoints.
        // Only the display pose can change. Input, collision and the
        // animation clocks must remain untouched by redraws.
        scene.tick({0,.6f});
        const auto travelled = scene.stats().travelled;
        const auto motion = scene.physics().feet();
        const auto readPose = [&](float fraction) {
            scene.prepare(frame,960,544,fraction);
            r.render(frame);
            return r.pose;
        };
        expect(readPose(0) == rest,"interpolation lost starting pose");
        const auto mid = readPose(.5f);
        expect(readPose(.5f) == mid,"midpoint is not repeatable");
        const auto full = readPose(1);
        if (travelled > .001f)
            expect(mid != rest && mid != full && full != rest,"missing intermediate pose");
        expect(readPose(.5f) == mid && readPose(1) == full,"out-of-order redraw moved playhead");
        const auto after = scene.physics().feet();
        expect(motion.x == after.x && motion.y == after.y && motion.z == after.z &&
               scene.stats().travelled == travelled,"interpolation advanced gameplay");
        scene.reset();
#endif
        for (unsigned i = 0; i < 25; ++i) scene.tick({0,.6f});
        for (unsigned m = 0; m < 4; ++m) {
            scene.prepare(frame,720,408);
            drawHud(frame,scene,{Overlay::Mode(m),720,408,30,33,2,3});
            r.render(frame);
            expect((m == 3) == frame.ui.empty(),"HUD mode");
        }
        expect(scene.stats().travelled > .5f && r.pose != rest && r.animated,"walking");
        scene.tick({0,0,.5f,0,.5f,true});
        expect(*scene.message() && std::isfinite(scene.heading()),"inspect");
        scene.reset();
        scene.prepare(frame,480,272);
        r.render(frame);
        const auto end = scene.physics().feet();
        expect(std::abs(end.x-start.x)+std::abs(end.y-start.y)+std::abs(end.z-start.z) < .001f &&
               rest == r.pose && !*scene.message(),"scene reset");
        if (scene.hasCompanion()) {
            const auto initialFeet = scene.companion().feet();
            Input command;
            command.order = true;
            scene.tick(command);
            expect(scene.companion().waiting() && *scene.message(),"wait order");
            for (int i = 0; i < 50; ++i) scene.tick({0,.6f});
            expect(!scene.stats().companionMoves && scene.stats().companionTravelled == 0,"waiting drift");
            scene.tick(command);
            for (int i = 0; i < 100; ++i) scene.tick({});
            expect(!scene.companion().waiting() && scene.stats().companionTravelled > .5f,"follow order");
            const auto last = scene.companion().feet();
            expect(scene.physics().terrain(last).has_value(),"party unsupported");
            scene.reset();
            const auto back = scene.companion().feet();
            expect(initialFeet.x == back.x && initialFeet.y == back.y && initialFeet.z == back.z &&
                   scene.stats().companionMoves == 0 && !scene.companion().waiting(),"party reset");
        }
        std::printf("%s %u visible %u culled %u triangles %zu shapes %u animated\n",
                    areaName(id),initial.visible,initial.culled,initial.triangles,scene.physics().shapeCount(),r.animated);
    }
    r.verify = false;
    if (id == AreaId::denerim || id == AreaId::forest) {
        Scene solo(AssetPack::load(directory,id),r,0);
        Frame f;
        solo.prepare(f,960,544);
        expect(!solo.hasCompanion() && !solo.stats().residents && solo.stats().playerDraws,
               "solo variant includes ambient actors");
    }
    const Benchmark job{directory,std::string(32,'a'),id,{},{}};
    const auto report = physicsBenchmark(job);
    expect(std::count(report.begin(),report.end(),'\n') == (neonAvailable() ? 21 : 11) &&
           report.find(",FAIL\n") == std::string::npos,"area physics failed");
    const auto video = graphicsBenchmark(job,r);
    expect(std::count(video.begin(),video.end(),'\n') == 4 &&
           video.find(",FAIL\n") == std::string::npos,"route exercise failed");
    expect(screenshot(job,r).rgba.size() == 960*544*4,"mock capture dimensions");
}
} // namespace

int main(int argc, char **argv) try
{
#ifdef DAO_AREA_QA_BUILD
    if (argc == 4 && std::strcmp(argv[2],"--qa") == 0) {
        std::signal(SIGINT,[](int) { interrupted = 1; });
        return qaMailbox(argv[1],argv[3],[]() -> std::unique_ptr<Renderer> {
            auto renderer = std::make_unique<DryRun>();
            renderer->verify = false;
            return renderer;
        },[](bool) { return interrupted != 0; });
    }
#endif
    small();
    actorBindings();
    navigation();
    residentPlacement();
    residentActivation();
    placeableActivation();
    sharedActors();
    savedParty();
    scriptPositions();
    deathCollision();
    wakingResidents();
    loopingAction();
    statues();
    motionPauses();
    movingResidents();
    weaponSets();
    pairedMotions();
    localPaths();
    residentGaits();
    combatMotions();
    if (argc == 1) return 0;
    DryRun renderer;
    const std::string directory = argv[1];
    if (argc == 4 && std::strcmp(argv[2],"--write-physics") == 0) {
        // Host and QEMU reports remain tagged as host even on ARM.
        for (auto id : {AreaId::forest,AreaId::ruins,AreaId::denerim}) {
            const Benchmark job{directory,std::string(32,'0'),id,{},{}};
            const auto csv = physicsBenchmark(job);
            const auto path = std::string(argv[3]) + "/" + areaName(id) + "-physics.csv";
            std::ofstream file(path,std::ios::binary);
            file << csv;
            file.close();
            expect(bool(file),"writing physics CSV");
            expect(csv.find(",FAIL\n") == std::string::npos,"failed host workload");
        }
        return 0;
    }
#if defined(DAO_AREA_QA_BUILD)
    expect(argc == 2,"usage: dao_area_host PACKS [--qa DIRECTORY | --write-physics OUTPUT]");
#else
#ifndef _WIN32
    if (argc == 3 && std::strcmp(argv[2],"--listen") == 0) {
        const auto error = linked(directory,renderer,previousCheckpoint(directory));
        if (error) throw std::runtime_error(error);
        return 0;
    }
#endif
    expect(argc == 2,"usage: dao_area_host PACKS [--listen | --write-physics OUTPUT]");
#endif
    for (auto a : {AreaId::forest,AreaId::ruins,AreaId::denerim}) exercise(renderer,directory,a);
    return 0;
} catch (const std::exception &e) {
    std::fprintf(stderr,"Area test failed: %s\n",e.what());
    return 1;
}
