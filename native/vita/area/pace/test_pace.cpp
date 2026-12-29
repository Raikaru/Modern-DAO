#include "records.h"
#include "../trial.h"

#include <cmath>
#include <cstdio>
#include <deque>
#include <map>
#include <sstream>

namespace {
using namespace dao::vita;
namespace gfx = dao::gfx;

void expect(bool ok, const char *what)
{
    if (!ok) throw std::runtime_error(what);
}

struct Mock final : Renderer {
    std::deque<Presentation> ready, pending;
    bool present = true, enabled = false, party = false;
    bool inspectViews = false;
    gfx::Matrix priorClip{};
    unsigned viewChanges = 0;
    unsigned submitted = 0, extra = 0;
    std::uint64_t serial = 0x100000000ull;
    texture_cache::Stats cache{};

    void upload(const Upload &u) override
    {
        party = u.header.version == partyAreaVersion;
        if (!u.streamed) return;
        cache.budgetBytes = u.streamed->budgetBytes;
        cache.poolBytes = u.streamed->poolBytes;
        cache.tailBytes = unsigned(u.streamed->resident.size());
        cache.readBytes = cache.tailBytes;
    }

    void resize(unsigned w, unsigned h) override { expect(w == 960 && h == 544,"resolution"); }
    gfx::Usage usage() const override { return {}; }
    texture_cache::Stats textureStats() const override { return cache; }
    void trackPresentation(bool on) override { enabled = on; }

    bool pollPresentation(Presentation &p) override
    {
        if (ready.empty()) return false;
        p = ready.front();
        ready.pop_front();
        return true;
    }

    gfx::Timing render(const Frame &frame, gfx::Image *image) override
    {
        expect(!image && !frame.batches.empty() && !frame.ui.empty(),"unexpected frame");
        if (inspectViews && enabled && submitted >= pace::warmupFrames) {
            const auto &clip = frame.contacts.clip;
            if (clip != priorClip) ++viewChanges;
            priorClip = clip;
        }
        gfx::Timing t;
        t.serial = ++serial;
        t.cpuMs = .75;
        t.waitMs = .125;
        t.draws = unsigned(frame.batches.size());
        if (cache.poolBytes) {
            cache.visible = 4;
            cache.full = 3;
            cache.pending = 1;
            cache.readBytes += 256;
            ++cache.loads;
        }
        // Two submissions behind the application, even at block boundaries.
        if (pending.size() == 2 || (!enabled && !pending.empty())) {
            ready.push_back(pending.front());
            pending.pop_front();
        }
        if (enabled) {
            if (present) pending.push_back({t.serial,250,3000,submitted ? 16667u : 0u,submitted ? 1u : 0u,0});
            ++submitted;
        } else ++extra;
        return t;
    }
};

void timeline()
{
    Mock r;
    pace::detail::Timeline t;
    constexpr unsigned warm = pace::warmupFrames;
    constexpr unsigned scored = pace::measuredFrames;
    for (unsigned i = 0; i < warm + scored; ++i) {
        const auto serial = ++r.serial;
        t.put(serial,33000);
        if (i == warm + graphicsSamples) continue; // one missed callback
        const bool spike = i == warm;
        r.ready.push_back({serial,400,800,i ? (spike ? 50000u : 33333u) : 0u,
                           i ? (spike ? 3u : 2u) : 0u,unsigned(i == warm+graphicsSamples+1)});
        if (i == warm) r.ready.push_back(r.ready.back()); // duplicate
        t.poll(r);
    }
    const auto a = t.cadence(0,warm,true);
    const auto b = t.cadence(warm,graphicsSamples,true);
    const auto c = t.cadence(warm+graphicsSamples,graphicsSamples,true);
    const auto d = t.cadence(warm,scored,false);
    expect(a.complete && a.intervals == warm-1 && a.lost == 0,"warmup interval");
    expect(b.complete && b.lost == 1 && b.presentations == graphicsSamples &&
           b.displayed.slowestPercent == 41666.5 && b.displayed.late == 1,"slow tail");
    expect(!c.complete && c.presentations == graphicsSamples-1 && c.dropped == 1,"missing presentation");
    expect(!d.complete && d.lost == scored && d.process.mean == 33000 && !t.pending(),"total source");
    const std::string empty;
    try {
        pace::benchmark({empty,"invalid,id",AreaId::forest,{},{}},r,false);
        throw std::runtime_error("unsafe run identifier accepted");
    } catch (const std::invalid_argument &) {}
}

std::vector<std::string> split(const std::string &line)
{
    std::vector<std::string> parts;
    std::istringstream in(line);
    for (std::string s; std::getline(in,s,',');) parts.push_back(s);
    return parts;
}

void fullRefresh(const std::string &dir)
{
    using namespace pace;
    Mock r;
    r.inspectViews = true;
    // One complete camera rotation sequence per 180 *simulation* ticks.
    const auto trial = Trial::parse("960 8 1 0 1 90,0,0,600,0,0 90,0,0,-600,0,0");
    expect(bool(trial),"full-rate plan");
    const Benchmark job{dir,std::string(32,'a'),AreaId::forest,{},{},&*trial};
    benchmark(job,r,false);
    expect(r.submitted == measuredFrames + warmupFrames && r.viewChanges == measuredFrames,
           "repeated view at 60 Hz");
    // Two views per movement tick. Include a button-free stationary
    // section so the second half can catch a plan-indexing error.
    const auto walk = Trial::parse("960 8 1 0 1 72,0,625,0,0,0 72,0,-625,0,0,0 36,0,0,0,0,0");
    expect(bool(walk),"walking plan");
    Mock moving;
    auto output = benchmark({dir,job.run,job.area,{},{},&*walk},moving,false);
    auto lines = std::istringstream(output);
    std::string line;
    std::getline(lines,line);
    auto header = split(line);
    for (unsigned i = 0; i <= blocks+1; ++i) {
        expect(bool(std::getline(lines,line)),"missing full refresh block");
        const auto values = split(line);
        expect(values.size()==header.size(),"wire format changed");
        if (i != blocks+1) continue;
        std::map<std::string,std::string> fields;
        for (unsigned j=0; j<header.size(); ++j) fields.emplace(header[j],values[j]);
        expect(fields.at("moves")=="720" && fields.at("lost_vblanks")=="0" &&
               fields.at("display_pacer")=="0" && fields.at("status")=="PASS" &&
               fields.at("revision")=="102","display rate changed simulation or format");
    }
    Scene scene(AssetPack::load(dir,AreaId::forest,true,8<<20),moving);
    const auto feet = scene.physics().feet();
    Frame frame;
    scene.prepare(frame,960,544);
    const auto start = frame.contacts.clip;
    scene.tick({0,0,.5f,0,0});
    scene.prepare(frame,960,544,0);
    expect(frame.contacts.clip == start,"incorrect prior camera");
    scene.prepare(frame,960,544,.5f);
    const auto half = frame.contacts.clip;
    scene.prepare(frame,960,544);
    expect(frame.contacts.clip != start && half != start && half != frame.contacts.clip,
           "camera failed to interpolate");
    expect(scene.physics().feet().x==feet.x && scene.physics().feet().y==feet.y &&
           scene.physics().feet().z==feet.z && scene.stats().moves==0,"render changed movement");
    scene.reset();
    scene.prepare(frame,960,544,.5f);
    expect(frame.contacts.clip == start,"blended across reset");
}

void profile(const std::string &dir, AreaId area, bool present)
{
    Mock r;
    r.present = present;
    const Benchmark job{dir,std::string(32,'a'),area,{},{}};
    const auto result = pace::benchmark(job,r,false);
    expect(!r.enabled && r.pending.empty() && r.extra == (present ? 2 : 0),"late callback drain");
    expect(r.submitted == pace::warmupFrames + pace::measuredFrames,"frame count");
    std::istringstream lines(result);
    std::string header;
    std::getline(lines,header);
    const auto keys = split(header);
    expect(header == pace::columns && keys.size() == 97,"header");
    unsigned row = 0;
    for (std::string line; std::getline(lines,line); ++row) {
        const auto cols = split(line);
        expect(cols.size() == keys.size(),"column count");
        std::map<std::string,std::string> fields;
        for (unsigned i = 0; i < keys.size(); ++i) {
            const auto &s = cols[i];
            expect(!s.empty() && (s.front() != '-' || s == "-1" || s == "-1.000"),"negative field");
            if (s.find('.') != std::string::npos)
                expect(s.size() - s.find('.') == 4 && std::isfinite(std::stod(s)),"float format");
            fields.emplace(keys[i],s);
        }
        const bool total = row == pace::blocks+1;
        const auto count = total ? pace::measuredFrames : row ? graphicsSamples : pace::warmupFrames;
        expect(fields.at("block") == (total ? "total" : row ? std::to_string(row) : "warmup"),"block");
        expect(fields.at("status") == "PASS" && fields.at("run_id") == job.run &&
               fields.at("samples") == std::to_string(count),"score");
        expect(fields.at("source") == (present ? "display" : "process") &&
               fields.at("missing") == std::to_string(present ? 0 : count),"fallback");
        expect(fields.at("submit_us") == "750.000" && fields.at("wait_us") == "125.000" &&
               fields.at("pace_us") == "0.000" && fields.at("gpu_us") == "-1.000","components");
        expect(fields.at("moves") == std::to_string(total ? 1440 : row ? 144 : 0) &&
               fields.at("companion") == (r.party ? "1" : "0"),"movement and party");
        if (r.party && total) {
            std::printf("%s long walk  player %s m  party %s m  moves %s  blocked %s\n",
                        areaName(area),fields.at("distance").c_str(),fields.at("companion_distance").c_str(),
                        fields.at("companion_moves").c_str(),fields.at("companion_blocked").c_str());
            expect(std::stod(fields.at("companion_distance")) > 1 &&
                   std::stod(fields.at("companion_draws")) > 0,"stationary or invisible companion");
        }
        if (present)
            expect(fields.at("display_us") == "16667.000" && fields.at("low1_fps") == "59.999" &&
                   fields.at("intervals") == std::to_string(count - !row),"display timing");
        if (r.cache.poolBytes)
            expect(fields.at("read_bytes") == std::to_string(256*count) &&
                   fields.at("full_pct") == "75.000","stream coverage");
        else expect(fields.at("full_pct") == "100.000","eager coverage");
    }
    expect(row == pace::blocks+2,"CSV rows");
}
} // namespace

int main(int argc, char **argv) try
{
    timeline();
    if (argc > 1) {
        const std::string dir = argv[1];
        for (auto id : {AreaId::forest, AreaId::ruins, AreaId::denerim}) profile(dir,id,true);
        profile(dir,AreaId::forest,false);
        fullRefresh(dir);
        Mock r;
        try {
            pace::benchmark({dir,"cancel",AreaId::forest,[&] { return r.submitted == 3; },{}},r,false);
            throw std::runtime_error("ignored cancellation");
        } catch (const std::runtime_error &e) {
            expect(std::string(e.what()) == "CANCELLED" && !r.enabled,"tracking after cancellation");
        }
    }
    return 0;
} catch (const std::exception &e) {
    std::fprintf(stderr,"%s\n",e.what());
    return 1;
}
