#include "pack.h"
#include "area_actors.h"
#include "party.h"
#include "character.h"
#include "headgear.h"
#include "material_culling.h"
#include "preset.h"
#include "../area/avatar.h"
#include "data/dds.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <stdexcept>

namespace dao::vita::convert {
namespace {
void check(bool ok, const char *why)
{
    if (!ok) throw std::runtime_error(why);
}

void sleepingActors()
{
    MotionRequest request;
    request.combat = true;
    request.names = {"scripted"};
    request.poseFps = 13;
    request.animationRows = {{"pause",1},{"dieloop",3}};
    const auto held = placedMotions(request,true,true);
    const auto corpse = placedMotions(request,true,false);
    const auto contains = [](const auto &clips, const char *name) {
        return std::find(clips.names.begin(),clips.names.end(),name)!=clips.names.end();
    };
    check(held.combat && held.animationRows==request.animationRows &&
          held.poseFps==13 && corpse.poseFps==13 && placedMotions({},false,false).poseFps==30 &&
          contains(held,"pause") && contains(held,"walkf") && contains(held,"runf") &&
          contains(held,"dieloop") && contains(held,"scripted") &&
          !corpse.combat && !contains(corpse,"pause") && contains(corpse,"dieloop") &&
          placedMotions(request,false,true).names==request.names &&
          placedMotions({},true,true).empty(),"Incorrect sleeping and dead actor clips");
}

void pairedMotions()
{
    MotionRequest request;
    request.combat = true;
    request.names.emplace_back("walkf");
    ActorClips clips{true,{"walkf","pause"}};
    clips.apply(request);
    check(request.names==std::vector<std::string>{"walkf","pause"} && request.paired,
          "A placed action displaced a shared clip or duplicated a name");
    auto corpse = placedMotions(request,true,false);
    clips.apply(corpse);
    check(!corpse.paired && corpse.names==std::vector<std::string>{"die","dieloop"},
          "Placed actions changed a permanent corpse");
    for (Word row : {263,268,270,278,283,336,338,341,343,364,366,2019,2053,2054,2055,2056,2057})
        check(pairedAnimation(row),"Missing get-up, deathblow or Overwhelm track");
    for (Word row : {0,3,107,250,264,271,277,284,335,346,363,367,2021,2058})
        check(!pairedAnimation(row),"Unrelated action added to paired tracks");
    dpl::MotionTrack track{};
    for (const auto weapon : {WeaponTrack::common,WeaponTrack::primary,WeaponTrack::alternate}) {
        for (Word partner : {0u,1u,dpl::MotionTrack::partnerLimit-1u,data::nullRef}) {
            track.bind(Motion::named,weapon,partner);
            check(track.kind()==Motion::named && track.weapon()==weapon && track.partner()==partner,
                  "Paired track lost its appearance or weapon selection");
        }
        track.bind(Motion::hit,weapon);
        check(track.partner()==data::nullRef && track.kind()==Motion::hit &&
              Word(track.action)==(Word(weapon)|Word(Motion::hit)),"Legacy action coding changed");
    }
}

void motionEvents()
{
    dpl::Motions out;
    dpl::MotionTrack track{};
    track.seconds = 1.83333f;
    check(appendMotionEvent(out,track,{.37,9,2,{}},"Left") &&
          !appendMotionEvent(out,track,{2.33,14,2,{}},"") &&
          appendMotionEvent(out,track,{1.835,10,2,{}},"") &&
          track.events==2 && out.events.size()==2 &&
          out.events[0].value()=="Left" && out.events[0].seconds==.37 &&
          out.events[1].seconds==1.835,"Clip events lost timing or gained an unreachable trigger");
    for (double t : {-1.,std::numeric_limits<double>::quiet_NaN(),std::numeric_limits<double>::infinity()}) {
        bool failed = false;
        try { appendMotionEvent(out,track,{t,9,2,{}},""); }
        catch (const std::runtime_error &) { failed = true; }
        check(failed && track.events==2 && out.events.size()==2,"Invalid time escaped validation");
    }
    std::string flags;
    for (unsigned i=0;i<32;++i) flags += "|Left";
    flags += "|Scuff";
    check(appendMotionEvent(out,track,{.27,14,2,{}},flags) &&
          out.events.back().value()=="|Left|Scuff" && out.events.back().seconds==.27 &&
          appendMotionEvent(out,track,{.33,14,2,{}},"|Left|Left") &&
          out.events.back().value()=="|Left|Left","Footstep flags lost a cue or changed a short record");
    for (const auto &event : {MotionEvent{.5,7,2,{}},MotionEvent{.5,14,2,{}}}) {
        bool rejected = false;
        try { appendMotionEvent(out,track,event,event.type==7 ? flags : std::string(128,'x')); }
        catch (const std::runtime_error &) { rejected = true; }
        check(rejected && track.events==4 && out.events.size()==4,
              "Excess animation event text was silently truncated");
    }
}

void headPresets()
{
    const auto read = [](const std::string &xml) {
        return dalishPresets(Bytes(xml.begin(),xml.end()));
    };
    const std::string prefix = "<morph_config><heads><human_male><resource name='ignore.mop'/></human_male>"
                               "<elf_male><resource name='EM_FIRST.mop'/>";
    const std::string end = "</elf_male><elf_female><resource name='ef_other.mop'/></elf_female></heads>"
                            "<tattoo_colors><resource name='Ink'/><resource name='Wrong'/></tattoo_colors>"
                            "</morph_config>";
    const auto config = read(prefix+"<resource name='em_second.mop'/>"+end);
    check(config.tattoo=="ink" && config.heads.size()==3 && config.heads[0].resource=="em_first" &&
          config.heads[1].resource=="em_second" && config.heads[1].gender==1 &&
          config.heads[2].gender==2,"Creation preset order or gender");
    check(avatarResource(1,"em_first")==avatarResource(3,"em_first") &&
          avatarResource(1,"em_first")!=avatarResource(1,"ef_other"),"Dalish starting sets");
    const auto present = [](const std::string &key) { return key=="av3em_first"; };
    check(avatarResource(3,"em_first",present)=="av3em_first" &&
          avatarResource(1,"em_first",present)=="av0em_first" &&
          avatarResource(2,"em_first",present).empty() &&
          armedAvatarResource(1,"ef_other")=="av1ef_other",
          "Alternate weapon set bound to the wrong class");
    for (auto name : {"em_first.mop","../head.mop","file.mor","missing"}) {
        bool rejected = false;
        try { read(prefix+"<resource name='"+name+"'/>"+end); }
        catch (const std::runtime_error &) { rejected = true; }
        check(rejected,"Invalid preset accepted");
    }
    using Positions = std::vector<glm::vec3>;
    const glm::vec3 a(1,2,3), b(4,5,6), c(8,9,10), d(12,13,14);
    const Positions base{a,a,b,c,c}, first{b,c,c,d}, second{b,b,c,d,d};
    auto result = base;
    check(applyTarget(result,base,first,2.f) && applyTarget(result,base,second,-1.f) &&
          result==second,"Morph seam positions or negative corrective weights");
    check(!applyTarget(result,base,{a,a,b},1.f) && result==second,"Incompatible target changed face");
}

void materialCulling()
{
    using gfx::Cull;
    const std::string common =
        "<DeviceState State='DS_ALPHABLENDENABLE' Value='FALSE'/>"
        "<DeviceState State='DS_ALPHATESTENABLE' Value='FALSE'/>"
        "<DeviceState State='DS_ZENABLE' Value='ZBUFFERENABLE_TRUE'/>"
        "<DeviceState State='DS_ZWRITEENABLE' Value='TRUE'/>"
        "<DeviceState State='DS_ZFUNC' Value='CMP_LESSEQUAL'/>";
    const auto state = [&](std::string discard) {
        return "<MaterialState>"+common+"<DeviceState State='DS_CULLMODE' Value='"+discard+"'/></MaterialState>";
    };
    auto semantic = [](std::string name, std::string passes, std::string category="Opaque,Static") {
        return "<Semantic Name='"+name+"' RenderClass='"+category+"'><Logic><Technique>"+
               passes+"</Technique></Logic></Semantic>";
    };
    const std::string cw = "<Pass State='Left.STA'/>", ccw = "<Pass State='right.sta'/>";
    std::map<std::string,std::string> files{
        {"wall.mat.xml","<Material>"+
            semantic("main",cw+cw)+semantic("reverse",ccw)+semantic("conflict",cw+ccw)+
            semantic("two","<Pass State='both.sta'/>")+semantic("absent",cw+"<Pass State='missing.sta'/>")+
            semantic("trans",cw,"Transparent,Static")+semantic("partial",cw+"<Pass/>")+
            semantic("broken","<Pass State='invalid.sta'/>")+semantic("empty","")+cw+
            semantic("duplicate",cw)+semantic("duplicate",ccw)+"</Material>"},
        {"left.sta.xml",state("CULL_CW")},{"right.sta.xml",state("CULL_CCW")},
        {"both.sta.xml",state("CULL_NONE")},{"invalid.sta.xml","<MaterialState>"},
        {"bad.mat.xml","<Material>"+semantic("main",cw)}
    };
    auto read = [&](const std::string &name) {
        const auto &s = files[name];
        return data::Bytes(s.begin(),s.end());
    };
    MaterialCulling materials(read);
    check(materials.front("Wall.mat","MAIN")==Cull::frontCCW &&
          materials.front("wall.mat","reverse")==Cull::frontCW,"Discarded the authored front side");
    for (const auto name : {"conflict","two","absent","trans","partial","broken","empty","duplicate","","other"})
        check(materials.front("wall.mat",name)==Cull::none,"Unconfirmed pass became single sided");
    check(materials.front("bad.mat","main")==Cull::none && materials.front("other.mat","main")==Cull::none,
          "Missing or malformed library accepted");
    for (const auto key : {"DS_ALPHABLENDENABLE","DS_ALPHATESTENABLE","DS_ZENABLE","DS_ZWRITEENABLE","DS_ZFUNC"}) {
        auto &s = files["left.sta.xml"] = state("CULL_CW");
        const auto start = s.find("Value='",s.find(key))+7;
        s.replace(start,s.find('\'',start)-start,"other");
        check(MaterialCulling(read).front("wall.mat","main")==Cull::none,"Incompatible pass state accepted");
    }
}

void headgear()
{
    const std::string model = "xx_eye_basa_0.mmh";
    for (unsigned slot=0; slot<6; ++slot) {
        check(headPartModel(model,slot,HeadCover::none)==model,"Uncovered head changed");
        check(headPartModel(model,slot,HeadCover::open)==(slot==2 ? "" : model),
              "Open helmet changed a non-hair part");
        const std::string expected = slot==1 ? "xx_eye_bas2a_0.mmh" : slot==4 ? model : "";
        check(headPartModel(model,slot,HeadCover::full)==expected,
              "Wrong visor eye model or visible face slot");
    }
    bool rejected = false;
    try { headPartModel("bad.mmh",1,HeadCover::full); }
    catch (const std::runtime_error &) { rejected=true; }
    check(rejected,"Malformed visor eye model was accepted");
}

void localIndices()
{
    gfx::Geometry source;
    std::vector<Skin> weights;
    // Fill the first draw exactly. The next triangle shares two vertices.
    for (Word i = 0; i <= maxMeshVertices; ++i) {
        source.vertices.push_back({float(i),0,0,0,0,0,0,1});
        weights.push_back({{std::uint8_t(i%11),0,0,0},{255,0,0,0}});
        if (i>=2) source.indices.insert(source.indices.end(),{i-2,i-1,i});
    }
    Pack out;
    std::vector<Word> local(source.vertices.size(),data::nullRef);
    out.geometry(source,0,Word(source.indices.size()),0,player,local,&weights);
    check(out.meshes.size()==2 && out.meshes[0].vertexCount==maxMeshVertices &&
          out.meshes[1].vertexCount==3,"Unexpected mesh split");
    check(out.indices.size()==source.indices.size(),"Missing split triangles");
    for (const auto &m : out.meshes) {
        for (Word j = 0; j < m.indexCount; ++j) {
            const auto index = out.indices.at(m.firstIndex+j);
            const auto original = source.indices.at(m.firstIndex+j);
            check(index < m.vertexCount && out.vertices.at(m.firstVertex+index).x==float(original),
                  "Incorrect local triangle");
            check(out.skins.at(m.firstSkin+index).bone[0]==original%11,"Incorrect split skin");
        }
    }
    check(std::all_of(local.begin(),local.end(),[](auto i){ return i==data::nullRef; }),
          "Vertex remap survived a draw");
}

void textureLevels()
{
    // Exercise rectangular padding, 1xN and sub-block levels. Reuse the PC
    // DDS decoder to check BC1 and BC3 independently from the encoder.
    for (bool alpha : {false,true}) {
        gfx::Image source{2,8,{}};
        for (int i = 0; i < 16; ++i) {
            const auto a = std::uint8_t(alpha && (i&1) ? 0 : 255);
            source.rgba.insert(source.rgba.end(),{255,0,0,a});
        }
        Pack raw, bc;
        bc.compressed = true;
        raw.texture(source,8,alpha);
        bc.texture(source,8,alpha);
        const auto &t = bc.textures.front();
        check(t.levels==4 && t.bytes==(alpha ? 80u : 40u) && t.format==(alpha ? bc3 : bc1),
              "Incorrect block mip lengths");
        size_t rawAt = 0, blockAt = 0;
        Word w = t.width, h = t.height;
        for (Word level = 0; level < t.levels; ++level) {
            const size_t bytes = ((w+3)/4)*((h+3)/4)*(alpha ? 16 : 8);
            Bytes dds(128);
            auto put = [&](size_t at, Word value){ std::memcpy(dds.data()+at,&value,4); };
            std::memcpy(dds.data(),"DDS ",4);
            put(4,124); put(12,h); put(16,w); put(28,1);
            put(76,32); put(80,4); put(84,alpha ? 0x35545844 : 0x31545844);
            dds.insert(dds.end(),bc.pixels.begin()+blockAt,bc.pixels.begin()+blockAt+bytes);
            const auto decoded = data::decodeDds({dds.data(),dds.size()},true);
            check(std::equal(decoded.rgba.begin(),decoded.rgba.end(),raw.pixels.begin()+rawAt),
                  "Block round trip changed pixels");
            blockAt += bytes;
            rawAt += decoded.rgba.size();
            w = std::max(1u,w/2);
            h = std::max(1u,h/2);
        }
        check(rawAt==raw.pixels.size() && blockAt==bc.pixels.size(),"Unclaimed mip bytes");
    }
}

Instance placement(Word mesh, Word room, float x)
{
    Instance draw{};
    draw.mesh = mesh;
    draw.roomMask = room;
    draw.model[0] = draw.model[5] = draw.model[10] = draw.model[15] = 1;
    draw.model[12] = draw.center[0] = x;
    draw.radius = 2;
    return draw;
}

void spatialBatches()
{
    Pack out;
    out.vertices = {{0,0,0,0xffffffffu,0,0,0,0,127,0},
                    {1,0,0,0xffffffffu,0,0,0,0,127,0},
                    {0,1,0,0xffffffffu,0,0,0,0,127,0}};
    out.indices = {0,1,2};
    out.meshes.push_back({0,3,0,3,0,0});
    out.instances = {placement(0,1,1),placement(0,1,3),placement(0,2,1),placement(0,1,21)};
    out.simplify();
    check(out.instances.size()==3,"Wrong cell/room batching");
    const auto &merged = out.meshes.at(out.instances.front().mesh);
    check(merged.vertexCount==6 && out.vertices.at(merged.firstVertex).x==1 &&
          out.vertices.at(merged.firstVertex+3).x==3,"Merged transforms are incorrect");
    const auto before = out.instances.size();
    auto &near = out.instances.emplace_back(placement(0,0,50));
    near.farDistance = 85;
    out.meshes.push_back({Word(out.vertices.size()),3,Word(out.indices.size()),3,1,billboard});
    for (Word j = 0; j < 3; ++j) {
        const auto corner = out.vertices.at(j);
        out.vertices.push_back(corner);
        out.indices.push_back(std::uint16_t(j));
    }
    auto &far = out.instances.emplace_back(placement(Word(out.meshes.size()-1),0,50));
    far.nearDistance = 85;
    far.center[2] = 1;
    out.simplify();
    check(out.instances.size()==before+2,"Tree placement disappeared");
    const auto &a = out.instances[0], &b = out.instances[1];
    check(a.farDistance==b.nearDistance && a.farDistance<85 && a.center[2]==b.center[2],
          "Billboard transition mismatch");
}

Pack animated(Word count, float x)
{
    Pack out;
    out.compressed = true;
    out.texture(gfx::Image{1,1,{248,0,0,255}},1,false);
    out.header.bones = count;
    out.header.frames = 3;
    out.header.spawn[0] = x;
    out.header.yaw = .25f;
    out.header.height = 1.6f;
    out.header.radius = .35f;
    for (Word i = 0; i < count*out.header.frames; ++i) {
        Palette pose{};
        pose.m[0] = pose.m[5] = pose.m[10] = 1;
        pose.m[3] = x + float(i);
        out.palettes.push_back(pose);
    }
    out.vertices = {{0,0,0,0xffffffffu,0,0,0,0,127,0},
                    {1,0,0,0xffffffffu,0,0,0,0,127,0},
                    {0,1,0,0xffffffffu,0,0,0,0,127,0}};
    out.indices = {0,1,2};
    out.meshes.push_back({0,3,0,3,0,player|twoSided,0});
    out.instances.push_back(placement(0,0,0));
    out.skins.assign(3,Skin{{0,std::uint8_t(count-1),0,0},{64,191,0,0}});
    return out;
}

void party()
{
    Header leader{};
    leader.spawn[0] = 11;
    leader.spawn[1] = 42;
    leader.spawn[2] = -3;
    leader.yaw = 1.57079633f;
    Header member{};
    member.spawn[0] = 105;
    member.spawn[1] = 200;
    member.spawn[2] = 90;
    data::Character start{};
    start.feet = {100,200,90};
    atArrival(leader,start,member);
    check(std::abs(member.spawn[0]-11)<.001f && std::abs(member.spawn[1]-40.65f)<.001f &&
          member.spawn[2]==-3 && member.yaw==leader.yaw,"Relocated party formation changed");
    start.feet = {member.spawn[0],member.spawn[1],member.spawn[2]};
    atArrival(leader,start,member);
    check(std::abs(member.spawn[1]-41.1f)<.001f,"Coincident companion not separated");
    auto area = animated(2,10);
    const auto guest = animated(3,20);
    const auto firstBytes = area.pixels.size();
    attachCompanion(area,guest);
    check(area.header.version==partyAreaVersion && guest.header.version==areaVersion &&
          area.member.firstMesh==1 && area.member.firstBone==2 &&
          area.member.spawn[0]==20 && area.member.yaw==guest.header.yaw &&
          area.member.height==guest.header.height && area.member.radius==guest.header.radius,
          "Party descriptor lost the saved pose");
    const auto &m = area.meshes.at(1);
    check(m.firstSkin==3 && m.firstIndex==3 && m.firstVertex==3 && m.texture==1 &&
          area.instances.at(1).mesh==1 && area.indices.at(5)==2 &&
          area.textures.at(1).offset==firstBytes && area.pixels.size()==firstBytes+guest.pixels.size(),
          "Combined party data has invalid ranges");
    const auto &skin = area.skins.at(3);
    check(skin.bone[0]==2 && skin.bone[1]==4 && !skin.bone[2] &&
          skin.weight[0]==64 && skin.weight[1]==191 && guest.skins[0].bone[0]==0,
          "Companion weights or bone indices changed");
    check(area.header.bones==5 && area.palettes.size()==15,"Wrong combined palette dimensions");
    for (Word frame = 0; frame < 3; ++frame) {
        check(area.palettes[frame*5+1].m[3]==float(11+frame*2) &&
              area.palettes[frame*5+4].m[3]==float(22+frame*3),"Party palettes must be frame-major");
    }
    auto boundary = animated(253,1);
    attachCompanion(boundary,guest);
    check(boundary.skins.back().bone[1]==255,"Last legal byte bone index was lost");
    const auto reject = [&](auto modify) {
        Pack bad = guest, original = animated(2,10);
        modify(bad);
        try {
            attachCompanion(original,bad);
        } catch (const std::exception &) {
            check(original.header.version==areaVersion && original.meshes.size()==1 &&
                  original.skins.size()==3 && original.palettes.size()==6,"Rejected party mutated area");
            return;
        }
        throw std::runtime_error("Invalid party input accepted");
    };
    reject([](Pack &p){ p = animated(255,1); });
    reject([](Pack &p){ p.header.frames = 1; });
    reject([](Pack &p){ p.header.fps *= 2; });
    reject([](Pack &p){ p.header.spawn[1] = std::numeric_limits<float>::quiet_NaN(); });
    reject([](Pack &p){ p.header.height = 0; });
    reject([](Pack &p){ p.header.radius = -1; });
    reject([](Pack &p){ p.header.collisionBytes = 16; });
    reject([](Pack &p){ p.palettes.pop_back(); });
    reject([](Pack &p){ p.palettes[0].m[0] = std::numeric_limits<float>::infinity(); });
    reject([](Pack &p){ p.meshes[0].flags |= billboard; });
    reject([](Pack &p){ p.meshes[0].firstVertex = data::nullRef; });
    reject([](Pack &p){ p.instances[0].roomMask = 1; });
    reject([](Pack &p){ p.textures[0].offset = 1; });
    reject([](Pack &p){ p.indices[0] = 3; });
    reject([](Pack &p){ p.skins[1].bone[0] = 3; });
    reject([](Pack &p){ p.skins[1].weight[0] = 63; });
    reject([](Pack &p){ p.placeables.motions.tracks.resize(dpl::Motions::limit+1); });

    auto actions = animated(2,10), extra = animated(3,20);
    for (auto *pack : {&actions,&extra}) {
        pack->meshes.front().flags |= motionSet;
        auto &motion = pack->placeables.motions;
        auto &track = motion.tracks.emplace_back();
        track.bones = pack->header.bones;
        track.frames = 2;
        track.animationRow = 107;
        track.events = 1;
        motion.events.push_back({.5,1,1,"|Left"});
        motion.samples.resize(track.bones*track.frames);
        motion.samples.front().m[3] = std::int16_t(track.bones);
    }
    attachCompanion(actions,extra);
    attachResident(actions,extra,float(extra.header.frames-1)/extra.header.fps);
    const auto &motion = actions.placeables.motions;
    check(motion.tracks.size()==3 && motion.samples.size()==16 &&
          motion.tracks[1].firstMesh==1 && motion.tracks[1].firstSample==4 &&
          motion.tracks[2].firstMesh==2 && motion.tracks[2].firstSample==10 &&
          motion.tracks[2].animationRow==107 && motion.samples[10].m[3]==3 &&
          motion.tracks[2].firstEvent==2 && motion.events.size()==3 && motion.events[2].value()=="|Left" &&
          !extra.placeables.motions.tracks[0].firstSample,"Actor motions were not rebased independently");
}

void savedRoster()
{
    struct Worn { Word id, slot, set; };
    PartyIdentity hero;
    hero.id = 17;
    hero.activeSet = 1;
    check(hero.add(11,0,0) && hero.add(13,0,1) && hero.add(16,19,0) &&
          !hero.add(14,0,1) && !hero.add(15,20,1),"Invalid equipment acceptance");
    std::vector<Worn> worn = {{13,0,1},{16,19,0},{11,0,0}};
    check(hero.matches(17,1,worn) && !hero.matches(17,0,worn) && !hero.matches(18,1,worn),
          "Equipment matching depends on item order or ignored active set");
    worn.back().id = 14;
    check(!hero.matches(17,1,worn),"Inactive equipment mutation was ignored");

    auto area = animated(127,0);
    startRoster(area,hero);
    auto guest = animated(129,1);
    const auto reject = [&](const PartyIdentity &id) {
        const auto count=area.roster.count;
        try { attachPartyMember(area,guest,id); }
        catch (const std::invalid_argument &) {
            check(area.roster.count==count && area.meshes.size()==count,"Rejected party mutated area");
            return;
        }
        throw std::runtime_error("Invalid saved party accepted");
    };
    reject(hero);
    reject(PartyIdentity{});
    PartyIdentity actor;
    actor.id = 18;
    attachPartyMember(area,guest,actor);
    reject(actor);
    actor.id = 19;
    attachPartyMember(area,animated(256,2),actor);
    actor.id = 20;
    attachPartyMember(area,guest,actor);
    actor.id = 21;
    reject(actor);
    check(area.header.version==rosterAreaVersion && area.roster.count==4 &&
          area.roster.extra[0].firstBone==256 && area.roster.extra[1].firstBone==512 &&
          area.roster.actors[3].id==20 && area.skins[3].bone[1]==255 &&
          area.skins[6].bone[0]==0 && area.skins[6].bone[1]==255 &&
          area.skins[9].bone[0]==0 && area.skins[9].bone[1]==128,"Extra party palette indexing");
    attachResident(area,guest,float(guest.header.frames-1)/guest.header.fps);
    check(area.header.version==populatedRosterVersion && area.population.count==1 &&
          area.population.residents[0].actor.firstBone==641 &&
          area.population.residents[0].actor.firstMesh==4,"Resident overlaps saved party");
}

void rotations()
{
    const std::map<Word,Word> nodes{{0,7},{3,9},{5,11}};
    check(paletteBone(5,3,6,nodes)==5,"Named bone replaced");
    check(paletteBone(4,3,6,nodes)==3,"Missing node did not select the local root");
    check(paletteBone(6,3,6,nodes)==0,"Out-of-range index did not select zero");
    check(paletteBone(7,3,6,{{3,9}})==3,"Missing zero node did not select the local root");
    bool rejected=false;
    try { paletteBone(4,2,6,nodes); }
    catch (const std::runtime_error &) { rejected=true; }
    check(rejected,"Unresolved palette root accepted");

    // Encode independent analytic test rotations in each packed layout.
    for (unsigned missing=0; missing<4; ++missing) {
        const double c[]{-.21,.36,.08};
        std::array<std::uint16_t,3> words{};
        double remaining = 1;
        for (unsigned i=0; i<3; ++i) {
            const double v = (.5+c[i]/std::sqrt(2.))*65535.;
            if (i==2) words[i] = std::uint16_t(std::lround(v));
            else words[i] = std::uint16_t(2*std::lround(v/2)+((missing>>(1-i))&1));
            remaining -= c[i]*c[i];
        }
        const auto q = decodeRotation48(words);
        unsigned next = 0;
        for (unsigned i=0; i<4; ++i) {
            const double expected = i==missing ? std::sqrt(remaining) : c[next++];
            check(std::abs(q[i]-expected)<.00004,"48-bit quaternion field mismatch");
        }
    }
    for (unsigned width : {32u,64u}) for (unsigned missing = 0; missing < 4; ++missing) {
        const double components[3] = {-.21,.36,.08};
        std::uint64_t bits = 0;
        double remaining = 1;
        for (unsigned j = 0; j < 3; ++j) {
            const auto n = width==32 ? 10u : (j==2 ? 20u : 21u);
            const double unit = .5+components[j]/std::sqrt(2.);
            const auto value = std::uint64_t(std::llround(unit*((1u<<n)-1)));
            bits = (bits<<n)|value;
            remaining -= components[j]*components[j];
        }
        const auto q = decodeRotation((bits<<2)|missing,width);
        unsigned next = 0;
        for (unsigned j = 0; j < 4; ++j) {
            const double expected = j==missing ? std::sqrt(remaining) : components[next++];
            check(std::abs(expected-q[j])<(width==32 ? .002 : .000002),"Quaternion field mismatch");
        }
    }
}

void residentPalettes()
{
    Pack area = animated(255,0);
    auto first = animated(256,1000);
    first.header.fps = .2f;
    attachResident(area,first,10);
    auto second = animated(2,2000);
    second.header.fps = .4f;
    attachResident(area,second,5);
    const auto &roster = area.population;
    check(area.header.version==crowdAreaVersion && area.header.bones==513 && roster.count==2 &&
          roster.residents[0].actor.firstBone==255 && roster.residents[0].actor.firstMesh==1 &&
          roster.residents[1].actor.firstBone==511 && roster.residents[1].actor.firstMesh==2 &&
          roster.residents[0].seconds==10 && roster.residents[1].seconds==5,
          "Incorrect resident palette ranges or independent timing");
    check(area.skins[3].bone[0]==0 && area.skins[3].bone[1]==255 &&
          area.skins[6].bone[0]==0 && area.skins[6].bone[1]==1,
          "Resident indices must stay local to each actor");
    for (Word frame = 0; frame < 3; ++frame) {
        const auto offset = frame*area.header.bones;
        check(area.palettes[offset].m[3]==float(frame*255) &&
              area.palettes[offset+510].m[3]==float(1000+frame*256+255) &&
              area.palettes[offset+511].m[3]==float(2000+frame*2),"Interleaved resident frame mismatch");
    }
    const auto reject = [](Pack &target, const Pack &guest, float duration) {
        const auto previous = target.population.count;
        try {
            attachResident(target,guest,duration);
        } catch (const std::invalid_argument &) {
            check(target.population.count==previous,"Rejected character changed population");
            return;
        }
        throw std::runtime_error("Invalid resident input accepted");
    };
    reject(area,second,0);
    reject(area,second,std::numeric_limits<float>::infinity());
    reject(area,second,2);
    while (area.population.count<Population::capacity) attachResident(area,second,5);
    reject(area,second,5);
    Pack full = animated(256,0);
    for (int i = 0; i < 7; ++i) attachResident(full,first,10);
    check(full.header.bones==2048,"Failed to reach legal palette limit");
    reject(full,second,5);
    auto partyArea = animated(1,0);
    attachCompanion(partyArea,animated(1,0));
    attachResident(partyArea,second,5);
    attachResident(partyArea,first,10);
    check(partyArea.header.version==populatedPartyVersion &&
          partyArea.member.firstMesh==1 && partyArea.member.firstBone==1 &&
          partyArea.population.count==2 && partyArea.header.bones==260 &&
          partyArea.population.residents[0].actor.firstMesh==2 &&
          partyArea.population.residents[0].actor.firstBone==2 &&
          partyArea.population.residents[1].actor.firstMesh==3 &&
          partyArea.population.residents[1].actor.firstBone==4,
          "Incorrect populated party boundaries");
    check(partyArea.skins[3].bone[0]==1 && partyArea.skins[6].bone[0]==0 &&
          partyArea.skins[9].bone[1]==255,"Combined roster changed skin addressing");
    for (Word frame = 0; frame < 3; ++frame) {
        const auto offset = frame*partyArea.header.bones;
        check(partyArea.palettes[offset+1].m[3]==float(frame) &&
              partyArea.palettes[offset+3].m[3]==float(2000+frame*2+1) &&
              partyArea.palettes[offset+259].m[3]==float(1000+frame*256+255),
              "Combined roster changed frame addressing");
    }
    auto broken = animated(1,0);
    broken.header.version = populatedPartyVersion;
    reject(broken,second,5);
}

void distantMesh()
{
    Pack out;
    constexpr Word side = 18;
    gfx::Geometry grid;
    for (Word y = 0; y < side; ++y) for (Word x = 0; x < side; ++x) {
        grid.vertices.push_back({.025f*x,.025f*y,0,0,0,0,0,1});
        const auto j = y*side+x;
        if (x && y) grid.indices.insert(grid.indices.end(),{j-side-1,j-side,j,j-side-1,j,j-1});
    }
    std::vector<Word> local(grid.vertices.size(),data::nullRef);
    out.geometry(grid,0,Word(grid.indices.size()),0,0,local);
    out.instances.push_back(placement(0,1,0));
    out.simplify();
    check(out.instances.size()==2 && out.meshes.size()==2 &&
          out.instances[0].farDistance==out.instances[1].nearDistance &&
          out.meshes[1].indexCount<out.meshes[0].indexCount,"Distant geometry was not reduced");
    const auto &m = out.meshes[1];
    const float edge = .025f*(side-1);
    unsigned boundary = 0;
    for (Word i = 0; i < m.vertexCount; ++i) {
        const auto &p = out.vertices[m.firstVertex+i];
        boundary += p.x==0 || p.y==0 || p.x==edge || p.y==edge;
    }
    check(boundary>=4*(side-1),"Open boundary vertices disappeared");
    for (Word i = 0; i < m.indexCount; i+=3) {
        auto corner = [&](Word j){ return out.vertices.at(m.firstVertex+out.indices.at(m.firstIndex+i+j)); };
        const auto a = corner(0), b = corner(1), c = corner(2);
        check((b.x-a.x)*(c.y-a.y) > (b.y-a.y)*(c.x-a.x),"Distant face flipped");
    }
}
} // namespace
} // namespace dao::vita::convert

int main()
{
    try {
        using namespace dao::vita::convert;
        sleepingActors();
        pairedMotions();
        motionEvents();
        headPresets();
        materialCulling();
        headgear();
        localIndices();
        textureLevels();
        spatialBatches();
        party();
        savedRoster();
        rotations();
        residentPalettes();
        distantMesh();
        return 0;
    } catch (const std::exception &e) {
        std::fprintf(stderr,"%s\n",e.what());
        return 1;
    }
}
