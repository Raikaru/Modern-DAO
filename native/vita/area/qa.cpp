#include "qa.h"
#include "preset.h"

#include <cerrno>
#include <cstdio>
#include <sys/stat.h>
#include <unistd.h>

// Reference the marker itself so the verifier can find the compiled identity
// even in the stripped, uncompressed eboot.bin. This ID is public.
extern "C" const char daoQaBuildMarker[] = "DAOQA1-BUILD-" DAO_AREA_QA_BUILD;

namespace dao::vita {
namespace {
constexpr auto build = daoQaBuildMarker + sizeof("DAOQA1-BUILD-") - 1;
static_assert(sizeof(daoQaBuildMarker) == sizeof("DAOQA1-BUILD-") + idSize);

bool discard(const std::string &path)
{
    return ::unlink(path.c_str()) == 0 || errno == ENOENT;
}

bool absent(const std::string &path)
{
    struct stat s{};
    return ::stat(path.c_str(),&s) != 0 && errno == ENOENT;
}

bool readRequest(const std::string &path, Preset &req)
{
#ifndef DAO_VITA
    struct stat info{};
    if (::lstat(path.c_str(),&info) || !S_ISREG(info.st_mode)) return false;
#endif
    auto *file = std::fopen(path.c_str(),"rb");
    if (!file) return false;
    char bytes[1536];
    const auto size = std::fread(bytes,1,sizeof bytes,file);
    const bool ok = size < sizeof bytes && std::feof(file) && !std::ferror(file);
    if (std::fclose(file) || !ok) return false;
    const std::string_view line(bytes,size);
    constexpr std::string_view tag = "DAOQA1 ";
    constexpr auto job = tag.size(), version = job + idSize + 1, command = version + idSize + 1;
    if (size <= command+1 || line.substr(0,job) != tag || line.back() != '\n' ||
        line[version-1] != ' ' || line[command-1] != ' ' || line.substr(version,idSize) != build ||
        !hexId(bytes+job) || line.substr(job,idSize).find_first_not_of('0') == std::string_view::npos)
        return false;
    req.id.assign(bytes+job,idSize);
    return parsePreset(line.substr(command,size-command-1),req);
}

// Publish by same-directory rename after checking both the writes and close.
// A screen capture is already in memory. Do not allocate a second copy.
bool publish(const std::string &temp, const std::string &path, const Reply &reply)
{
    if (!discard(temp)) return false;
    auto *file = std::fopen(temp.c_str(),"wb");
    if (!file) return false;
    const auto &pixels = reply.rgba;
    const bool ok = std::fwrite(reply.text.data(),1,reply.text.size(),file) == reply.text.size() &&
        (pixels.empty() || std::fwrite(pixels.data(),1,pixels.size(),file) == pixels.size()) &&
        !std::fflush(file) && !::fsync(::fileno(file));
    if (!std::fclose(file) && ok && !std::rename(temp.c_str(),path.c_str())) return true;
    discard(temp);
    return false;
}
} // namespace

int qaMailbox(const std::string &packs, const std::string &mailbox,
              std::unique_ptr<Renderer> (*makeRenderer)(), bool (*stopRequested)(bool active)) try
{
    const auto path = [&](const char *name) { return mailbox + "/" + name; };
#ifndef DAO_VITA
    // The handheld uses distinct fixed directories. Reject an accidental
    // alias in the Linux harness before consuming anything from the packs.
    struct stat dir{}, data{}, stage{};
    if (::stat(mailbox.c_str(),&dir) || !S_ISDIR(dir.st_mode) ||
        (!::stat(packs.c_str(),&data) && dir.st_dev == data.st_dev && dir.st_ino == data.st_ino) ||
        (!::lstat(path("stage.bin").c_str(),&stage) && !S_ISREG(stage.st_mode))) return 1;
#endif
    const auto pause = path("paused.txt");
    bool stopped = false;
    const auto cancelled = [&](bool active = true) {
        if (!stopped && stopRequested(active)) {
            stopped = true;
            publish(path("qa-pause.tmp"),pause,{"PAUSED\n",{}});
        }
        return stopped;
    };
    if (!absent(pause) || cancelled(false)) return 0;

    // Never resume an abandoned claim. No request means the relay can still
    // collect a complete result, even if the title was launched a second time.
    const auto claim = path("qa-active.tmp");
    if (!discard(claim)) return 1;
    if (std::rename(path("request.txt").c_str(),claim.c_str())) return errno == ENOENT ? 0 : 1;
    const auto done = path("done.txt"), result = path("result.bin");
    if (!discard(done) || !discard(result)) return 1;
    Preset req;
    const bool valid = readRequest(claim,req);
    if (!discard(claim)) return 1;
    if (!valid || cancelled()) return 0;

    const auto previous = previousCheckpoint(mailbox);
    const auto phase = req.phase();
    Reply reply;
    bool failed = false;
    try {
        if (req.command != Command::status) checkpoint(mailbox,phase,req.area);
        auto renderer = makeRenderer();
        const Benchmark job{packs,req.id,req.area,cancelled,[&](const char *text, int percent) {
            checkpoint(mailbox,phase,req.area,unsigned(percent));
            Frame frame;
            drawPage(frame,areaTitle(req.area),text,"LOCAL QA TEST IN PROGRESS","CIRCLE  STOP",percent);
            renderer->render(frame);
        },req.trial ? &*req.trial : nullptr};
        reply = execute(req,job,*renderer,previous);
    } catch (const std::exception &) {
        if (cancelled()) return 0;
        if (req.command == Command::status) return 1;
        failed = true;
        reply = {req.failure(),{}};
    }
    if (cancelled()) return 0;
    // Preserve complete measurements, including rows reporting failed
    // checks. A receipt confirms delivery, independent of the verdict.
    if (req.command == Command::status)
        checkpoint(mailbox,previous.phase,previous.area,previous.progress);
    else if (failed || reply.text.find(",FAIL\n") != std::string::npos)
        checkpoint(mailbox,Phase::failure,req.area,unsigned(phase));
    else
        checkpoint(mailbox,Phase::clean,req.area);

    if (!publish(path("qa-result.tmp"),result,reply)) return 1;
    if (cancelled()) return 0;
    const auto bytes = reply.text.size() + reply.rgba.size();
    const auto receipt = "DAOQA1 " + req.id + " " + build + " " + platform + " " + std::to_string(bytes) + "\n";
    return publish(path("qa-done.tmp"),done,{receipt,{}}) ? 0 : 1;
} catch (const std::exception &) {
    // File or allocation errors before completion must never manufacture a receipt.
    return 1;
}
} // namespace dao::vita
