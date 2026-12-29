#include "link.h"
#include "../transport.h"

#include <cstdio>
#include <cstring>
#include <string_view>

namespace dao::vita {
namespace {
using Session = smoke::Session;
constexpr std::size_t lineLimit = 1536;
constexpr std::size_t maxJobs = 32;

template<std::size_t N> struct Local {
    char data[N]{};
    ~Local()
    {
        volatile char *bytes = data;
        for (unsigned i = 0; i < N; ++i) bytes[i] = 0;
    }
};
using Key = Local<idSize>;

// Fixed tests or bounded stick recordings. No paths, executable content
// or clock controls enter the app through this protocol.
bool request(Session &session, const Key &key, Preset &result)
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
    return parsePreset(preset,result);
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

void serve(Session &session, const Preset &req, const std::string &directory,
           Renderer &renderer, Checkpoint previous)
{
    const auto phase = req.phase();
    const Benchmark job{directory,req.id,req.area,[&] { return session.stopped(); },
        [&](const char *text, int percent) {
            checkpoint(directory,phase,req.area,unsigned(percent));
            page(renderer,areaTitle(req.area),text,"LOCAL BENCHMARK IN PROGRESS",percent);
        }, req.trial ? &*req.trial : nullptr};
    const char *outcome = "CONNECTION INTERRUPTED";
    try {
        const auto reply = execute(req,job,renderer,previous);
        if (req.command == Command::status) {
            send(session,reply.text);
            return;
        }
        if (phase == Phase::capture) {
            const bool ok = send(session,reply.text) &&
                 session.reply(reinterpret_cast<const char *>(reply.rgba.data()),reply.rgba.size());
            if (ok) outcome = "AREA SCREENSHOT SENT";
        } else {
            const auto &csv = reply.text;
            const bool saved = req.trial ? writeFile(directory + "/" + areaName(req.area) + "-tour.csv",
                                                      csv.data(),csv.size())
                                         : saveReport(directory,req.area,phase == Phase::render,csv,req.paced());
            if (send(session,csv)) {
                outcome = !saved ? "SENT   LOCAL SAVE FAILED" :
                          csv.find(",FAIL\n") != std::string::npos ?
                          "REPORT SENT   CHECK FAILURES" : "REPORT SENT AND SAVED";
            }
        }
    } catch (const std::exception &e) {
        if (!session.stopped()) {
            if (req.command == Command::status) throw;
            send(session,req.failure());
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
        Preset req;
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
