#include "../area/link.h"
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

void small()
{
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
    if (pack.hasCompanion()) {
        const auto split = pack.member.firstBone;
        pack.member.firstBone = pack.header.bones;
        invalid([&] { pack.validate(); });
        pack.member.firstBone = split;
        const auto pos = pack.meshes.at(pack.member.firstMesh).firstSkin;
        const auto skin = pack.skins.at(pos);
        pack.skins[pos] = {{0,0,0,0},{255,0,0,0}};
        invalid([&] { pack.validate(); });
        pack.skins[pos] = skin;
        pack.validate();
    }
    r.verify = true;
    {
        Scene scene(std::move(pack),r);
        Frame frame;
        scene.prepare(frame,960,544);
        r.render(frame);
        expect(scene.pack().vertices.capacity() == 0 && scene.pack().texels.capacity() == 0,"staging retained");
        const auto rest = r.pose;
        const auto start = scene.physics().feet();
        const auto initial = scene.stats();
        expect(initial.culled && initial.visible && initial.visible + initial.culled == scene.pack().header.instances,
               "bad culling");
        expect(rest && r.animated && initial.playerDraws &&
               initial.playerDraws+initial.companionDraws == r.animated,"player missing");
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
    small();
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
#ifndef _WIN32
    if (argc == 3 && std::strcmp(argv[2],"--listen") == 0) {
        const auto error = linked(directory,renderer,previousCheckpoint(directory));
        if (error) throw std::runtime_error(error);
        return 0;
    }
#endif
    expect(argc == 2,"usage: dao_area_host PACKS [--listen | --write-physics OUTPUT]");
    for (auto a : {AreaId::forest,AreaId::ruins,AreaId::denerim}) exercise(renderer,directory,a);
    return 0;
} catch (const std::exception &e) {
    std::fprintf(stderr,"Area test failed: %s\n",e.what());
    return 1;
}
