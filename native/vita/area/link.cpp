#include "link.h"
#include "pace/pace.h"
#include "trial.h"
#include "../transport.h"

#include <array>
#include <cstdio>
#include <cstring>
#include <string_view>

namespace dao::vita {
namespace {
using Session = smoke::Session;
constexpr std::size_t idSize = 32;
constexpr std::size_t lineLimit = 1536;
constexpr std::size_t maxJobs = 32;
#ifdef DAO_VITA
constexpr const char *platform = "vita";
#else
constexpr const char *platform = "host";
#endif

template<std::size_t N> struct Local {
    char data[N]{};
    ~Local()
    {
        volatile char *bytes = data;
        for (unsigned i = 0; i < N; ++i) bytes[i] = 0;
    }
};
using Key = Local<idSize>;

bool readExact(const std::string &path, void *dst, std::size_t size)
{
    auto *file = std::fopen(path.c_str(),"rb");
    if (!file) return false;
    const bool ok = std::fread(dst,1,size,file) == size && std::fgetc(file) == EOF && !std::ferror(file);
    return !std::fclose(file) && ok;
}

bool writeFile(const std::string &path, const void *data, std::size_t size)
{
    auto *file = std::fopen(path.c_str(),"wb");
    if (!file) return false;
    const bool ok = std::fwrite(data,1,size,file) == size && !std::fflush(file);
    return !std::fclose(file) && ok;
}

bool hexId(const char *data)
{
    for (unsigned i = 0; i < idSize; ++i)
        if (!(data[i] >= '0' && data[i] <= '9') && !(data[i] >= 'a' && data[i] <= 'f')) return false;
    return true;
}

enum class Command { ping, status, physics, render, shot, walk, pace, photo, tour };
struct Request {
    Command command{};
    AreaId area = AreaId::forest;
    std::string id;
    std::optional<Trial> trial;
};

// Fixed tests or bounded stick recordings. No paths, executable content
// or clock controls enter the app through this protocol.
bool request(Session &session, const Key &key, Request &result)
{
    Local<lineLimit+1> line;
    std::size_t n = 0;
    const auto *s = line.data;
    if (!session.readLine(line.data,sizeof(line.data),n) || n < 77 || n > lineLimit ||
        std::memcmp(s,"DAOV1 ",6) || s[38] != ' ' || s[71] != ' ' || s[n-1] != '\n') return false;
    unsigned diff = 0, distinct = 0;
    for (unsigned i = 0; i < idSize; ++i) {
        diff |= unsigned(s[6+i] ^ key.data[i]);
        distinct |= unsigned(s[39+i] ^ key.data[i]);
    }
    if (diff || !distinct || !hexId(s+39)) return false;
    result.id.assign(s+39,idSize);
    const std::string_view preset(s+72,n-73);
    if (preset == "ping") { result.command = Command::ping; return true; }
    if (preset == "status") { result.command = Command::status; return true; }
    const auto dash = preset.find('-');
    if (dash == std::string_view::npos) return false;
    const auto area = preset.substr(0,dash), task = preset.substr(dash+1);
    if (area == "forest") result.area = AreaId::forest;
    else if (area == "ruins") result.area = AreaId::ruins;
    else if (area == "denerim") result.area = AreaId::denerim;
    else return false;
    if (task.substr(0,6) == "photo " || task.substr(0,5) == "tour ") {
        const bool photo = task[0] == 'p';
        result.command = photo ? Command::photo : Command::tour;
        result.trial = Trial::parse(task.substr(photo ? 6 : 5));
        return result.trial.has_value();
    }
    if (task == "physics") result.command = Command::physics;
    else if (task == "render") result.command = Command::render;
    else if (task == "shot") result.command = Command::shot;
    else if (task == "walk") result.command = Command::walk;
    else if (task == "pace") result.command = Command::pace;
    else return false;
    return true;
}

bool send(Session &session, const std::string &data)
{
    return session.reply(data.data(),data.size());
}

void page(Renderer &renderer, const char *title, const char *detail, const char *hint,
          int percent = -1)
{
    Frame frame;
    drawPage(frame,title,detail,hint,"CIRCLE  RETURN TO THE AREA",percent);
    renderer.render(frame);
}

void serve(Session &session, const Request &req, const std::string &directory,
           Renderer &renderer, Checkpoint previous)
{
    const auto command = req.command;
    const std::string prefix = "DAOV1 " + req.id + " " + platform + " ";
    if (command == Command::status) {
        const auto m = sampleMemory();
        send(session,prefix + "status " + std::to_string(unsigned(previous.phase)) + " " +
             areaName(previous.area) + " " + std::to_string(previous.progress) + " " +
             std::to_string(m.heapUsed) + " " + std::to_string(m.userFree) + " " +
             std::to_string(m.cdramFree) + " " + std::to_string(m.phycontFree) + "\n");
        return;
    }
    const bool imageRequest = command == Command::shot || command == Command::walk || command == Command::photo;
    const bool paced = command == Command::pace || command == Command::tour;
    const bool video = command == Command::render || paced;
    const auto phase = imageRequest ? Phase::capture : video ? Phase::render : Phase::physics;
    const Benchmark job{directory,req.id,req.area,[&] { return session.stopped(); },
        [&](const char *text, int percent) {
            checkpoint(directory,phase,req.area,unsigned(percent));
            page(renderer,areaTitle(req.area),text,"LOCAL BENCHMARK IN PROGRESS",percent);
        }, req.trial ? &*req.trial : nullptr};
    bool ok = false;
    const char *outcome = "CONNECTION INTERRUPTED";
    try {
        if (imageRequest) {
            const bool walk = command == Command::walk;
            auto image = screenshot(job,renderer,walk);
            const auto *suffix = command == Command::photo ? "-photo" : walk ? "-walk" : "-shot";
            ok = send(session,prefix + areaName(req.area) + suffix + " 960 544\n") &&
                 session.reply(reinterpret_cast<const char *>(image.rgba.data()),image.rgba.size());
            if (ok) outcome = "AREA SCREENSHOT SENT";
        } else {
            const auto csv = paced ? pace::benchmark(job,renderer) :
                             video ? graphicsBenchmark(job,renderer) : physicsBenchmark(job);
            const bool saved = req.trial ? writeFile(directory + "/" + areaName(req.area) + "-tour.csv",
                                                      csv.data(),csv.size())
                                         : saveReport(directory,req.area,video,csv,paced);
            ok = send(session,csv);
            if (ok) outcome = !saved ? "SENT   LOCAL SAVE FAILED" :
                              csv.find(",FAIL\n") != std::string::npos ?
                              "REPORT SENT   CHECK FAILURES" : "REPORT SENT AND SAVED";
        }
    } catch (const std::exception &e) {
        if (!session.stopped()) {
            send(session,prefix + "failed " + std::to_string(unsigned(phase)) + "\n");
            checkpoint(directory,Phase::failure,req.area,unsigned(phase));
            page(renderer,"TEST INTERRUPTED",e.what(),"STILL LINKED");
        }
        return;
    }
    if (!session.stopped()) {
        checkpoint(directory,Phase::linked,req.area);
        page(renderer,areaTitle(req.area),outcome,"READY FOR THE NEXT TEST");
    }
}
} // namespace

Checkpoint previousCheckpoint(const std::string &directory)
{
    unsigned char v[5];
    if (!readExact(directory + "/stage.bin",v,sizeof v) || v[0] != 'T' || v[1] != 1 ||
        v[2] > unsigned(Phase::failure) || v[3] > unsigned(AreaId::denerim) || v[4] > 100)
        return {};
    return {Phase(v[2]),AreaId(v[3]),v[4]};
}

void checkpoint(const std::string &directory, Phase phase, AreaId area, unsigned percent)
{
    // A last-stage marker can indicate an interruption. It cannot tell a
    // crash from a power cut or the user closing the app from LiveArea.
    const unsigned char v[] = {'T',1,static_cast<unsigned char>(phase),static_cast<unsigned char>(area),
                               static_cast<unsigned char>(percent)};
    writeFile(directory + "/stage.bin",v,sizeof v);
}

bool saveReport(const std::string &directory, AreaId area, bool graphics, const std::string &csv, bool paced)
{
    const auto path = directory + "/" + areaName(area) +
                      (paced ? "-pace.csv" : graphics ? "-render.csv" : "-physics.csv");
    return writeFile(path,csv.data(),csv.size());
}

const char *linked(const std::string &directory, Renderer &renderer, Checkpoint previous)
{
    const auto pairing = directory + "/link.txt";
    Key key;
    if (!readExact(pairing,key.data,idSize) || !hexId(key.data)) return "TRANSFER A NEW PAIRING WITH VITA-LINK";
    Session session;
    if (!session.open()) return "PRIVATE WIFI UNAVAILABLE";
    if (std::remove(pairing.c_str())) return "UNABLE TO CONSUME LINK.TXT";
    checkpoint(directory,Phase::linked,AreaId::forest);
    page(renderer,"WAITING FOR VITA-LINK","KEEP THE WINDOWS HELPER OPEN","PRIVATE WIFI   TWO HOUR LIMIT");
#ifndef DAO_VITA
    std::puts("Loopback ready");
    std::fflush(stdout);
#endif
    bool paired = false;
    unsigned jobs = 0;
    while (!session.stopped() && jobs < maxJobs) {
        if (!session.nextClient()) continue;
        Request req;
        if (request(session,key,req)) {
            if (req.command == Command::ping) {
                if (send(session,"READY DAOV1\n") && !paired) {
                    paired = true;
                    page(renderer,"LINKED","READY FOR THE NEXT TEST","KEEP VITA-LINK OPEN");
                }
            } else {
                ++jobs;
                serve(session,req,directory,renderer,previous);
            }
        }
        session.closeClient();
    }
    return jobs >= maxJobs ? "SESSION TEST LIMIT REACHED" : session.reason;
}
} // namespace dao::vita
