#include "smoke.h"
#include "transport.h"
#include <cstdio>
#include <cstring>
#include <string_view>
#ifdef DAO_VITA
#include "vita.h"
#endif

namespace smoke {
namespace {
constexpr size_t idSize = 32;
constexpr size_t minRequest = 77, maxRequest = 81;

// Pairing and received lines are disposable. Neither is copied into the
// report. Only the distinct run ID and a fixed enum leave the parser.
template<size_t N>
struct Buffer {
    char bytes[N]{};
    ~Buffer()
    {
        volatile char *p = bytes;
        for (size_t i = 0; i < N; ++i) p[i] = 0;
    }
};
using Key = Buffer<idSize>;

bool isId(const char *p)
{
    for (size_t i = 0; i < idSize; ++i)
        if (!(p[i] >= '0' && p[i] <= '9') && !(p[i] >= 'a' && p[i] <= 'f')) return false;
    return true;
}

bool loadKey(const char *path, Key &key)
{
    auto *file = std::fopen(path, "rb");
    if (!file) return false;
    const bool ok = std::fread(key.bytes, 1, idSize, file) == idSize &&
                    std::fgetc(file) == EOF && !std::ferror(file) && isId(key.bytes);
    return std::fclose(file) == 0 && ok;
}

struct Request {
    char runId[idSize+1]{};
    Preset preset = Preset::standard;
    const char *name = nullptr;
    bool ping = false;
};

bool parse(const char *line, size_t n, const Key &key, Request &job)
{
    if (n < minRequest || n > maxRequest || line[n-1] != '\n' ||
        std::memcmp(line, "DAOB1 ", 6) != 0 || line[38] != ' ' || line[71] != ' ') return false;
    const char *run = line+39;
    unsigned mismatch = 0, distinct = 0;
    for (size_t i = 0; i < idSize; ++i) {
        mismatch |= unsigned(key.bytes[i] ^ line[6+i]);
        distinct |= unsigned(key.bytes[i] ^ run[i]);
    }
    if (mismatch || !isId(run)) return false;
    const std::string_view preset(line+72, n-73);
    if (preset == "ping") {
        job.ping = true;
        return true;
    }
    if (!distinct) return false;
    constexpr struct { const char *name; Preset value; } choices[] = {
        {"standard", Preset::standard}, {"crowd", Preset::crowd},
        {"cloth", Preset::cloth}, {"queries", Preset::queries}
    };
    for (const auto &choice : choices) {
        if (preset != choice.name) continue;
        std::memcpy(job.runId, run, idSize);
        job.preset = choice.value;
        job.name = choice.name;
        return true;
    }
    return false;
}

bool readRequest(Session &session, const Key &key, Request &job)
{
    Buffer<maxRequest+1> line;
    size_t n = 0;
    return session.readLine(line.bytes, sizeof(line.bytes), n) && parse(line.bytes, n, key, job);
}

void serve(Session &session, const Key &key, const char *output)
{
    Request job;
    if (!readRequest(session, key, job)) return;
    if (job.ping) {
        constexpr char ready[] = "READY DAOB1\n";
        session.reply(ready, sizeof(ready)-1);
        return;
    }
#ifdef DAO_VITA
    device::job(job.name);
#endif
    const auto report = measure(job.preset, job.runId, [&] { return session.stopped(); });
    if (report.csv.empty() || session.stopped()) return;
    const bool saved = save(output, report.csv);
    const bool sent = session.reply(report.csv.data(), report.csv.size());
#ifdef DAO_VITA
    device::ready(report.passed, sent, saved);
#else
    if (!saved || !sent) std::fprintf(stderr, "Report %s\n", !saved ? "save failed" : "send failed");
#endif
}

const char *runSession(const std::string &directory)
{
    const auto pairing = directory + "/link.txt", output = directory + "/results.csv";
    Key key;
    if (!loadKey(pairing.c_str(), key)) return "LINK.TXT MISSING OR INVALID";
    Session session;
    if (!session.open()) return "PRIVATE LAN UNAVAILABLE";
    // Consume the single-session pairing before handling any requests.
    if (std::remove(pairing.c_str()) != 0) return "CANNOT REMOVE LINK.TXT";
#ifdef DAO_VITA
    device::listening(session.address(), Session::port);
#else
    std::printf("Listening on %s:%u\n", session.address(), Session::port);
    std::fflush(stdout);
#endif
    while (!session.stopped()) {
        if (!session.nextClient()) continue;
        serve(session, key, output.c_str());
        session.closeClient();
    }
    return session.reason;
}
} // namespace

int linked(const char *directory)
{
    // Sockets are closed and the in-memory pairing is cleared before
    // displaying a session-end notice or waiting for any button.
    const char *reason = runSession(directory);
    if (!reason) return 0;
#ifdef DAO_VITA
    device::stopped(reason);
#else
    std::fprintf(stderr, "%s\n", reason);
#endif
    return 2;
}
} // namespace smoke
