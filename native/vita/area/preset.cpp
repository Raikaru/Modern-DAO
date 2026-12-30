#include "preset.h"
#include "pace/pace.h"
#ifdef DAO_AREA_QA_SCRIPTS
#include "campaign/smoke.h"
#include "campaign/interaction.h"
#endif
#include <cstdio>
#include <stdexcept>
#include <utility>

namespace dao::vita {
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
    // The USB station reads this file while the app runs. Overwrite in place:
    // truncating first exposes an empty file, which the station rejects.
    const auto path = directory + "/stage.bin";
    if (auto *file = std::fopen(path.c_str(),"r+b")) {
        std::fwrite(v,1,sizeof v,file);
        std::fclose(file);
    } else writeFile(path,v,sizeof v);
}

bool parsePreset(std::string_view preset, Preset &result)
{
    if (preset == "status") { result.command = Command::status; return true; }
    const auto dash = preset.find('-');
    if (dash == std::string_view::npos) return false;
    const auto area = preset.substr(0,dash), task = preset.substr(dash+1);
#ifdef DAO_QA_CAMPAIGN
    if (area=="campaign") {
        const auto space=task.find(' ');
        if (space==std::string_view::npos) return false;
        const auto kind=task.substr(0,space), rest=task.substr(space+1);
        if (rest.size()<idSize || !hexId(rest.data())) return false;
        result.release=std::string(rest.substr(0,idSize));
        if (kind=="check" && rest.size()==idSize) {
            result.command=Command::campaignCheck;
            return true;
        }
        if ((kind!="photo" && kind!="tour") || rest.size()<=idSize+1 || rest[idSize]!=' ') return false;
        result.command=kind=="photo" ? Command::photo : Command::tour;
        result.trial=Trial::parse(rest.substr(idSize+1));
        return result.trial.has_value();
    }
#endif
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

Phase Preset::phase() const
{
    if (command == Command::shot || command == Command::walk || command == Command::photo)
        return Phase::capture;
    if (command == Command::render || command == Command::campaignCheck || paced()) return Phase::render;
    if (command == Command::physics) return Phase::physics;
    return Phase::clean;
}

static std::string prefix(const Preset &req)
{
    return "DAOV1 " + req.id + " " + platform + " ";
}

std::string Preset::failure() const
{
    return prefix(*this) + "failed " + std::to_string(unsigned(phase())) + "\n";
}

Reply execute(const Preset &req, const Benchmark &job, Renderer &renderer, Checkpoint previous)
{
    if (req.command == Command::status) {
#ifdef DAO_AREA_QA_SCRIPTS
        // Keep instruction and branch checks outside every timed workload.
        // The stock panel accepts an ordinary status only after both pass.
        if (!campaign::smokeTest()) throw std::runtime_error("CAMPAIGN VM CHECK FAILED");
        if (!campaign::interactionSmokeTest()) throw std::runtime_error("AREA SCRIPT CHECK FAILED");
#endif
        const auto m = sampleMemory();
        return {prefix(req) + "status " + std::to_string(unsigned(previous.phase)) + " " +
                areaName(previous.area) + " " + std::to_string(previous.progress) + " " +
                std::to_string(m.heapUsed) + " " + std::to_string(m.userFree) + " " +
                std::to_string(m.cdramFree) + " " + std::to_string(m.phycontFree) + "\n", {}};
    }
#ifdef DAO_QA_CAMPAIGN
    if (!req.release.empty()) return executeCampaign(req,job,renderer);
#endif
    if (req.phase() == Phase::capture) {
        const bool walk = req.command == Command::walk;
        auto image = screenshot(job,renderer,walk);
        const auto *suffix = req.command == Command::photo ? "-photo" : walk ? "-walk" : "-shot";
        return {prefix(req) + areaName(req.area) + suffix + " 960 544\n", std::move(image.rgba)};
    }
    if (req.paced()) return {pace::benchmark(job,renderer), {}};
    if (req.command == Command::render) return {graphicsBenchmark(job,renderer), {}};
    if (req.command == Command::physics) return {physicsBenchmark(job), {}};
    throw std::invalid_argument("INVALID PRESET");
}
} // namespace dao::vita
