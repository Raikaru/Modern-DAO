#include "../area/stream.h"
#include "../area/actor_bindings.h"
#include "../area/scene.h"
#include "../area/collision_pack.h"
#include "../world/area.h"
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>

namespace {
using namespace dao::vita;
namespace fs = std::filesystem;
using Bytes = std::vector<std::uint8_t>;

void check(bool ok, const char *why)
{
    if (!ok) throw std::runtime_error(why);
}

struct Scratch {
    fs::path path = fs::temp_directory_path()/
        ("dao-avatar-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Scratch() { check(fs::create_directory(path),"Cannot create test directory"); }
    ~Scratch() {
        std::error_code ignored;
        fs::remove_all(path,ignored);
    }
    void write(const std::string &name, const Bytes &bytes) const
    {
        std::ofstream file(path/name,std::ios::binary);
        file.write(reinterpret_cast<const char *>(bytes.data()),std::streamsize(bytes.size()));
        check(bool(file),"Cannot write fixture");
    }
};

template<class T>
void append(Bytes &bytes, const T &value)
{
    const auto *begin = reinterpret_cast<const std::uint8_t *>(&value);
    bytes.insert(bytes.end(),begin,begin+sizeof(value));
}

void fixture(const Scratch &out, const std::string &name, bool avatar, bool resident, unsigned parts,
             bool placeholder = false)
{
    Header h;
    h.version = resident ? crowdAreaVersion : areaVersion;
    const unsigned first = avatar ? 0 : 1;
    const unsigned heroBones = avatar ? 2 : 1;
    h.meshes = h.instances = h.textures = first+parts+unsigned(resident);
    h.vertices = h.indices = h.meshes*3;
    h.skins = (h.meshes-first)*3;
    h.frames = 3;
    h.bones = heroBones+unsigned(resident);
    h.height = avatar ? 1.55f : 1.8f;
    h.spawn[0] = avatar ? 0 : 19;
    h.fps = avatar ? 15 : 30;
    h.textureBytes = h.textures*4;
    dao::collision::Area world;
    auto &platform = world.actors.emplace_back();
    platform.pose.position = {h.spawn[0],0,-.5f};
    auto &shape = platform.shapes.emplace_back();
    shape.extents = {10,10,.5f};
    shape.mask = 0x20;
    const auto collision = packCollision(world);
    h.collisionBytes = unsigned(collision.size());
    h.collisionCrc32 = crc32(collision.data(),collision.size());
    out.write(name+".bin",collision);
    Bytes data, poses, objects;
    append(data,h);
    for (unsigned i=0; i<h.meshes; ++i) {
        unsigned flags = i<first ? 0u : player;
        if ((i==first && !placeholder) || i==first+parts) flags |= motionSet;
        append(data,Mesh{3*i,3,3*i,3,i,flags,i<first ? noSkin : 3*(i-first)});
        Instance instance{};
        instance.mesh = i;
        append(objects,instance);
    }
    data.insert(data.end(),objects.begin(),objects.end());
    for (unsigned i=0; i<h.textures; ++i) append(data,Texture{1,1,rgba8,1,4*i,4});
    for (unsigned i=0; i<h.vertices; ++i) {
        Vertex v{};
        v.x = float(100*avatar+i);
        append(data,v);
    }
    for (unsigned i=0; i<h.indices; ++i) append(data,std::uint16_t(i%3));
    if (h.indices%2) append(data,std::uint16_t(0));
    for (unsigned i=0; i<h.skins; ++i) {
        Skin s{};
        s.weight[0]=255;
        s.bone[0]=std::uint8_t(avatar);
        append(data,s);
    }
    for (unsigned i=0; i<h.frames*h.bones; ++i) {
        Palette p{};
        p.m[0] = float(100*avatar+i);
        append(poses,p);
    }
    data.insert(data.end(),poses.begin(),poses.end());
    if (resident) {
        Population population{};
        population.count = 1;
        population.residents[0] = {{first+parts,heroBones,{20,0,0},0,1.8f,.35f},1};
        append(data,population);
    }
    data.insert(data.end(),h.textureBytes,avatar ? 56 : 78);
    out.write(name+".dav",data);

    dpl::Header header{};
    header.instanceChecksum = crc32(objects.data(),objects.size());
    dpl::MotionHeader anim{};
    anim.events = anim.tracks = unsigned(!placeholder)+unsigned(resident);
    anim.samples = 2*(placeholder ? 1 : h.bones);
    anim.paletteChecksum = crc32(poses.data(),poses.size());
    Bytes sidecar;
    append(sidecar,header);
    append(sidecar,anim);
    for (unsigned i=0; i<anim.tracks; ++i) {
        dpl::MotionTrack t{};
        t.firstMesh = i || placeholder ? first+parts : first;
        t.firstSample = i ? 2*heroBones : 0;
        t.frames = 2;
        t.bones = i || placeholder ? 1 : heroBones;
        t.firstEvent = i;
        t.events = 1;
        t.seconds = t.linearScale = t.translationScale = 1;
        std::strcpy(t.node,avatar ? "new" : "base");
        std::strcpy(t.resource,"test.ani");
        append(sidecar,t);
    }
    for (unsigned i=0; i<anim.samples; ++i) append(sidecar,dpl::MotionSample{});
    for (unsigned i=0; i<anim.events; ++i) append(sidecar,MotionEvent{.375,1,i,{}});
    header.bytes = unsigned(sidecar.size());
    header.checksum = crc32(sidecar.data()+12,sidecar.size()-12);
    std::memcpy(sidecar.data(),&header,sizeof(header));
    out.write(name+".dpl",sidecar);
}

void replacement()
{
    Scratch files;
    const std::string path = files.path.string();
    const AvatarSelection avatar{path,"new"};
    fixture(files,"new",true,false,2);
    for (bool resident : {false,true}) for (unsigned count : {1u,3u}) {
        fixture(files,"start",false,resident,count);
        auto p = AssetPack::loadResource(path,"start",true,0,avatar);
        p.validate();
        check(p.header.spawn[0]==19 && p.header.height==1.55f && p.header.fps==15 &&
              p.collision==AssetPack::loadResource(path,"start",false).collision &&
              p.population.count==unsigned(resident),"World or capsule mismatch");
        check(p.header.meshes==3+unsigned(resident) && p.meshes[1].firstSkin==0 &&
              p.meshes[2].firstVertex==6 && p.vertices[3].x==100 &&
              p.texels[p.textures[p.meshes[2].texture].offset]==56,"Wrong hero geometry or texture");
        const auto &motions = p.placeables.motions;
        check(motions.tracks.at(0).firstMesh==1 && !std::strcmp(motions.tracks[0].node,"new"),
              "Old action survived");
        if (resident) {
            const auto &rig = p.population.residents[0].actor;
            const auto &track = motions.tracks.at(1);
            check(rig.firstBone==2 && rig.firstMesh==3 && p.meshes[3].firstSkin==6 &&
                  p.palettes[5].m[0]==3 && track.firstMesh==3 && track.firstSample==4 &&
                  track.firstEvent==1 && motions.events[1].target==1,"Damaged resident bindings");
        }
        AreaLoader reader(path,"start",1u<<20,avatar);
        auto streamed = reader.take();
        streamed.validate();
        check(streamed.streamed.attachedBytes==8 && streamed.texels.empty(),"Missing streamed avatar");
        check(AssetPack::loadResource(path,"start",false,0,avatar).header.height==1.55f,
              "Wrong collision-only capsule");
        check(AssetPack::loadResource(path,"start").header.height==1.8f,"Modified source area");
        bool rejected = false;
        try { AssetPack::loadResource(path,"start",true,0,{path,"start"}); }
        catch (const std::runtime_error &) { rejected = true; }
        check(rejected,"Ordinary map accepted as an avatar");
        if (!resident) continue;
        Scene scene(std::move(p));
        const auto feet = scene.residentFeet(0);
        const auto ally = MotionActor::party(1);
        check(feet && scene.playMotion(MotionActor::resident(0),"base") &&
              scene.promoteResident(0) && !scene.promoteResident(0) &&
              scene.partySize()==2 && scene.partyResident(1)==0 && scene.hasMotion(ally,"base") &&
              scene.partyFeet(1).x==feet->x && scene.partyFeet(1).y==feet->y &&
              scene.partyFeet(1).z==feet->z,"Promotion lost position or action");
        check(!scene.setResidentActive(0,false) && !scene.moveResident(0,.1f,0).accepted,
              "Resident control leaked into party");
        for (unsigned i=0; i<48; ++i) scene.tick({0,.8f});
        const auto end = scene.partyFeet(1);
        check(scene.stats().companionTravelled>0 && scene.demoteResident(0) &&
              !scene.demoteResident(0) && scene.partySize()==1 && scene.partyResident(1)==~0u &&
              scene.residentFeet(0)->x==end.x && scene.residentFeet(0)->y==end.y &&
              scene.residentFeet(0)->z==end.z && scene.setResidentActive(0,false) &&
              scene.setResidentActive(0,true),"Demotion lost controller support");
    }
}

void placeholderActions()
{
    Scratch files;
    fixture(files,"base",false,true,1,true);
    fixture(files,"chosen",true,false,2);
    const auto path = files.path.string();
    const auto hero = MotionActor::hero(), npc = MotionActor::resident(0);
    Scene preview(AssetPack::loadResource(path,"base"));
    check(!preview.hasMotion(hero,"base") && preview.hasMotion(npc,"base"),
          "Resident motion was assigned to the preview hero");
    preview.tick({0,.5f});
    AreaLoader reader(path,"base",1u<<20,{path,"chosen"});
    auto pack = reader.take();
    pack.validate();
    const auto &tracks = pack.placeables.motions.tracks;
    check(tracks.size()==2 && tracks[0].firstMesh==1 && tracks[1].firstMesh==3 &&
          tracks[1].firstEvent==1 && tracks[1].firstSample==4,
          "Avatar insertion damaged resident motion offsets");
    Scene game(std::move(pack));
    check(game.playMotion(hero,"new") && game.playMotion(npc,"base"),
          "Inserted avatar and existing resident lost simultaneous playback");
}

void largeResidents()
{
    Scratch files;
    fixture(files,"tall",false,true,1);
    auto pack = AssetPack::loadResource(files.path.string(),"tall");
    auto &resident = pack.population.residents[0].actor;
    resident.height = 6.5f;
    resident.radius = 3;
    pack.validate();
    const auto cap = dao::port::physics::creatureCapsule(resident.height,resident.radius,false);
    const auto invalid = [&] {
        try { pack.validate(); }
        catch (const std::runtime_error &) { return true; }
        return false;
    };
    resident.height = 6.51f;
    check(invalid(),"Oversized height accepted");
    resident.height = 6.5f;
    resident.radius = 3.01f;
    check(invalid(),"Oversized radius accepted");

    // A low beam admits a human and stops a tall capsule in the same
    // static world. Neither staging nor movement may shrink the resident.
    dao::collision::Area area;
    auto &floor = area.actors.emplace_back().shapes.emplace_back();
    floor.local.position.z = -.5f;
    floor.extents = {12,10,.5f};
    floor.mask = 0x20;
    auto &beam = area.actors.emplace_back().shapes.emplace_back();
    beam.local.position.z = 3.85f;
    beam.extents = {.4f,6,.35f};
    beam.mask = 0x01000020;
    Physics physics(area);
    const auto ordinary = dao::port::physics::creatureCapsule(1.6f,.35f,false);
    check(physics.standAt({},ordinary) && !physics.standAt({},cap),
          "Overhead clearance ignored the resident height");
    const auto start = physics.standAt({-5,0,0},cap);
    check(bool(start),"Tall capsule failed to stand on open ground");
    auto feet = *start;
    bool blocked = false;
    for (unsigned i=0; i<30; ++i) {
        const auto step = physics.stepFrom(feet,cap,.2f,0);
        if (step.side) { blocked = true; break; }
        check(step.accepted && step.ground,"Tall capsule left the floor");
        feet = step.feet;
    }
    check(blocked && feet.x>-3 && feet.x<-2,"Tall capsule crossed the beam or stopped early");
}

void travel()
{
    Scratch files;
    const auto path = files.path.string();
    const auto key = templateActorResource("Guide");
    check(key=="ta_guide" && templateActorResource("../file").empty(),"Invalid traveller key");
    fixture(files,"hero",true,false,1);
    fixture(files,key,true,false,1);
    fixture(files,"ta_scout",true,false,1);
    fixture(files,"arrival",false,false,1);
    fixture(files,"origin",false,true,1);
    AvatarSelection party{path,"hero",{{path,key},{path,"ta_scout"}}};
    auto next = AssetPack::loadResource(path,"arrival",true,1u<<20,party);
    next.validate();
    check(next.arrivalPartySize()==3 && next.areaRigs()==0 && next.rigCount()==2 &&
          next.streamed.attachedBytes==12,"Travellers not staged");
    Scene destination(std::move(next),1);
    check(destination.partySize()==3 && destination.partyResident(1)==0 &&
          destination.partyResident(2)==1 && destination.hasMotion(MotionActor::party(2),"new"),
          "Party limited by resident capacity");
    destination.tick({});
    check(destination.demoteResident(0) && destination.partyResident(1)==1 &&
          destination.promoteResident(0) && destination.partyResident(2)==0,"Traveller order after dismissal");

    world::Area placement;
    placement.strings = {0,'g','u','i','d','e',0};
    auto &actor = placement.objects.emplace_back();
    actor.record = 27;
    actor.type = world::Type::creature;
    actor.tag = 1;
    actor.feet = {20,0,0};
    actor.active = 1;
    party.companions.resize(1);
    party.companions.front().sourceRecord = actor.record;
    Scene back(AssetPack::loadResource(path,"origin",true,0,party),1,&placement);
    check(back.partySize()==2 && back.partyResident(1)==0 && !back.residentFeet(1) &&
          back.hasMotion(MotionActor::party(1),"base"),"Duplicate actor on return to original map");
    const auto model=back.partyResident(1);
    const auto where=back.resolveResidentPosition({model,{23,2,.3f},{},true});
    check(where && where->x==23 && where->y==2 && back.canSetResidentPositions({{model,*where}}) &&
          back.demoteResident(model) && back.setResidentPositions({{model,*where}}) &&
          back.residentFeet(model)->x==23 && back.residentFeet(model)->y==2 && back.partySize()==1,
          "Returning recruit lost a scripted position across dismissal");
    bool rejected = false;
    party.companions.front().sourceRecord++;
    try { Scene mismatch(AssetPack::loadResource(path,"origin",true,0,party),1,&placement); }
    catch (const std::runtime_error &) { rejected = true; }
    check(rejected,"Missing original actor accepted");
}

void encounters()
{
    Scratch files;
    const auto path = files.path.string();
    fixture(files,"start",false,true,1);
    fixture(files,"ta_guide",true,false,1);
    fixture(files,"ta_scout",true,false,1);
    world::Area area;
    area.strings = {0,'g','u','i','d','e',0,'s','c','o','u','t',0};
    for (unsigned i=0; i<2; ++i) {
        auto &o = area.objects.emplace_back();
        o.record = 20+i;
        o.type = world::Type::creature;
        o.tag = o.resource = 1+6*i;
        o.feet = {20+2*float(i),0,0};
        o.active = !i;
    }
    AvatarSelection selection;
    for (unsigned i=0; i<2; ++i) {
        const auto candidate = placedEncounter(area,i,path);
        check(bool(candidate),"Missing encounter candidate");
        selection.encounters.push_back(*candidate);
    }
    auto pack = AssetPack::loadResource(path,"start",true,1u<<20,selection);
    pack.validate();
    check(pack.arrivalPartySize()==1 && pack.areaRigs()==1 && pack.rigCount()==2 &&
          pack.encounterRig(1) && pack.streamed.attachedBytes==4 &&
          placedResidentFor(area,1,pack.population)==1,"Duplicate or missing encounter");
    Scene scene(std::move(pack),1,&area);
    check(scene.residentFeet(0) && !scene.residentFeet(1) && scene.setResidentActive(1,true) &&
          scene.residentFeet(1)->x==22 && scene.hasMotion(MotionActor::resident(1),"new") &&
          scene.promoteResident(1) && scene.partyResident(1)==1 &&
          scene.demoteResident(1) && scene.setResidentActive(1,false),
          "Encounter did not preserve the placed actor");
    check(!scene.setRecruits({0,1}) && scene.partySize()==1 && scene.setResidentActive(1,true),
          "Partial recruitment of an inactive group");
    check(scene.setRecruits({1,0}) && scene.partySize()==3 && scene.partyFeet(1).x==22 &&
          scene.partyFeet(2).x==20 && scene.hasMotion(MotionActor::party(2),"base") &&
          scene.setRecruits({0,1}) && scene.partyFeet(1).x==20 && scene.partyFeet(2).x==22 &&
          scene.hasMotion(MotionActor::party(2),"new") && !scene.setRecruits({0,0}) &&
          !scene.setRecruits({1,2}) && scene.partyResident(1)==0 && scene.partyResident(2)==1,
          "Recruit order or validation failed");
    check(scene.setRecruits({1}),"Could not return a recruit to the area");
    Input wait;
    wait.order = true;
    scene.tick(wait);
    // The leader can walk through a waiting follower. Dropping that
    // follower here would place an NPC capsule inside the leader.
    for (unsigned i=0; i<12; ++i) scene.tick({0,1});
    for (unsigned i=0; i<32; ++i) scene.tick({1,0});
    for (unsigned i=0; i<12; ++i) scene.tick({0,-1});
    const auto before = scene.partyFeet(1);
    check(!scene.setRecruits({0}) && scene.partySize()==2 && scene.partyResident(1)==1 &&
          scene.partyFeet(1).x==before.x && !scene.setResidentActive(1,false) &&
          scene.companion().waiting(),"Blocked promotion dropped or moved an existing follower");
    for (unsigned i=0; i<26; ++i) scene.tick({-1,0});
    check(scene.partyFeet(0).x>20 && scene.setRecruits({}) && scene.setResidentActive(1,false),
          "Blocked swap changed resident collision");

    auto invalid = selection;
    invalid.encounters[1].character.sourceRecord++;
    bool rejected = false;
    try { Scene mismatch(AssetPack::loadResource(path,"start",true,0,invalid),1,&area); }
    catch (const std::runtime_error &) { rejected = true; }
    check(rejected,"Encounter accepted a mismatched record");
    selection.companions.push_back(selection.encounters[1].character);
    auto recruited = AssetPack::loadResource(path,"start",true,0,selection);
    check(recruited.rigCount()==2 && recruited.arrivals.size()==1 &&
          recruited.encounters.empty(),"Encounter duplicated a party member");
    area.objects[1].tag = area.objects[0].tag;
    check(!placedEncounter(area,1,path),"Ambiguous tag accepted as an encounter");
    const auto local = placedActorResource("START",21);
    check(local=="ea_start_21" && placedActorResource("../file",21).empty() &&
          placedActorResource("start",~0u).empty() &&
          placedActorResource("12345678901234567890123456789",21).empty(),
          "Invalid local placement key");
    fixture(files,local,true,false,1);
    AvatarSelection byRecord;
    byRecord.encounters.push_back(placedEncounter(area,1,path,"start").value());
    Scene staged(AssetPack::loadResource(path,"start",true,1u<<20,byRecord),1,&area);
    check(!staged.residentFeet(1) && staged.setResidentActive(1,true) &&
          staged.residentFeet(1)->x==22 && staged.playMotion(MotionActor::resident(1),"new") &&
          staged.setResidentActive(1,false) && staged.residentFeet(0)->x==20,
          "Trigger activation used the wrong actor with the same tag");
    auto wrong = byRecord;
    wrong.encounters[0].character.sourceRecord = 20;
    rejected = false;
    try { AssetPack::loadResource(path,"start",true,0,wrong); }
    catch (const std::runtime_error &) { rejected = true; }
    check(rejected,"Foreign placement key accepted");
    const char variable[] = "CREATURE_SPAWN_DEAD";
    const auto field = unsigned(area.strings.size());
    area.strings.insert(area.strings.end(),variable,variable+sizeof(variable));
    area.variables = {{field,world::Value::integer,2}};
    area.objects[1].variables = 1;
    check(bool(placedEncounter(area,1,path,"start")),"Prone local placement unavailable");
    Scene prone(AssetPack::loadResource(path,"start",true,0,byRecord),1,&area);
    check(prone.setResidentActive(1,true) && prone.playMotion(MotionActor::resident(1),"new") &&
          !prone.moveResident(1,.1f,0).accepted && !prone.promoteResident(1),
          "Prone local placement was activated standing");
    area.objects[1].variables = 0;
    auto repeated = area;
    auto copy = area.objects[1];
    copy.record = 22;
    copy.feet.x = 24;
    repeated.objects.push_back(copy);
    byRecord.encounters.push_back(placedEncounter(repeated,2,path,"start").value());
    const auto second = placedActorResource("start",22);
    fixture(files,second,true,false,1);
    auto shared = AssetPack::loadResource(path,"start",true,1u<<20,byRecord);
    shared.validate();
    check(shared.population.count==3 && shared.rigCount()==2 && shared.rigFor(2)==1 &&
          shared.streamed.attachedBytes==4,"identical local rig loaded twice");
    Scene group(std::move(shared),1,&repeated);
    check(group.setResidentsActive({{1,true},{2,true}}) && group.residentFeet(1)->x==22 &&
          group.residentFeet(2)->x==24 && group.playMotion(MotionActor::resident(2),"new") &&
          group.setResidentActive(1,false) && group.residentFeet(2)->x==24,
          "shared encounter lost independent actor state");
    fixture(files,second,true,false,2);
    auto distinct = AssetPack::loadResource(path,"start",true,1u<<20,byRecord);
    check(distinct.rigCount()==3 && distinct.rigFor(2)==2 && distinct.streamed.attachedBytes==12,
          "local equipment override discarded");
    auto overlap = byRecord;
    overlap.encounters[1].feet[0] = overlap.encounters[0].feet[0];
    auto once = AssetPack::loadResource(path,"start",true,1u<<20,overlap);
    once.validate();
    check(once.rigCount()==2 && once.streamed.attachedBytes==4 &&
          once.encounters.front().sourceRecord==21,
          "Coincident staged actors replaced or duplicated the first rig");
    overlap.encounters[1].yaw = 1;
    auto turned = AssetPack::loadResource(path,"start",true,1u<<20,overlap);
    turned.validate();
    check(turned.rigCount()==3 && turned.streamed.attachedBytes==12,
          "A separate actor facing was merged into the first rig");
    area.objects[1].tag = 7;
    area.objects[1].feet = area.objects[0].feet;
    check(!placedEncounter(area,1,path),"Ambiguous location accepted as an encounter");
}

void followerCommands()
{
    Scratch files;
    const auto path = files.path.string();
    fixture(files,"start",false,true,1);
    fixture(files,"ta_scout",true,false,1);
    world::Area area;
    area.strings = {0,'s','c','o','u','t',0};
    area.objects.resize(2);
    auto &guide = area.objects[0];
    guide.type = world::Type::creature;
    guide.feet = {20,0,0};
    auto &scout = area.objects[1];
    scout.type = world::Type::creature;
    scout.tag = scout.resource = 1;
    scout.record = 1;
    scout.feet = {22,0,0};
    AvatarSelection selection;
    selection.encounters.push_back(placedEncounter(area,1,path).value());
    Scene scene(AssetPack::loadResource(path,"start",true,0,selection),1,&area);
    check(scene.setRecruits({0,1}),"Cannot stage follower movement");
    const auto start = scene.partyFeet(2);
    check(!scene.movePartyMember(0,0,1).accepted && !scene.movePartyMember(3,0,1).accepted &&
          !scene.stepPartyFrom(2,start,-4,0).accepted && !scene.moveResident(1,0,1).accepted,
          "Invalid party movement accepted");
    auto prediction = scene.stepPartyFrom(2,start,0,.12f);
    check(prediction.accepted && prediction.feet.y>start.y && scene.partyFeet(2).y==start.y,
          "Follower preview changed the scene");
    auto actual = scene.movePartyMember(2,0,.12f,true);
    check(actual.accepted && actual.feet.y==prediction.feet.y && scene.residentFeet(1)->y==actual.feet.y &&
          scene.setRecruits({1,0}),"Follower move lost its resident binding");
    scene.tick({});
    check(scene.partyFeet(1).y==actual.feet.y && scene.partyFeet(1).x==actual.feet.x &&
          scene.moving(MotionActor::party(1)) && scene.moving(MotionActor::resident(1)),
          "Formation moved the same follower twice");
    check(scene.movePartyMember(1,0,0).accepted,"Follower could not hold");
    scene.tick({});
    check(scene.partyFeet(1).x==actual.feet.x && scene.partyFeet(1).y==actual.feet.y &&
          !scene.moving(MotionActor::party(1)),"Stationary order drifted");
    const auto blocked = scene.movePartyMember(1,-4,0);
    scene.tick({});
    check(!blocked.accepted && blocked.side && scene.partyFeet(1).x==actual.feet.x,
          "Blocked order let formation take over");
    for (unsigned i=0; i<15; ++i) scene.tick({});
    check(scene.partyFeet(1).x<actual.feet.x,"Following did not resume");
}
} // namespace

int main()
{
    try { replacement(); placeholderActions(); largeResidents(); travel(); encounters(); followerCommands(); }
    catch (const std::exception &e) { std::fprintf(stderr,"%s\n",e.what()); return 1; }
}
