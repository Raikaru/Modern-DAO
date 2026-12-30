#pragma once
#include "bench.h"
#include "trial.h"

namespace dao::vita {
enum class Phase : unsigned char {
    clean, startup, loading, upload, firstFrame, playing, linked, physics, render, capture, failure
};

struct Checkpoint {
    Phase phase = Phase::clean;
    AreaId area = AreaId::forest;
    unsigned progress = 0;
};

Checkpoint previousCheckpoint(const std::string &directory);
void checkpoint(const std::string &directory, Phase phase, AreaId area, unsigned percent = 0);
bool readExact(const std::string &path, void *dst, std::size_t size);
bool writeFile(const std::string &path, const void *data, std::size_t size);
constexpr std::size_t idSize = 32;
bool hexId(const char *data);

#ifdef DAO_VITA
inline constexpr const char *platform = "vita";
#else
inline constexpr const char *platform = "host";
#endif

enum class Command { ping, status, physics, render, shot, walk, pace, photo, tour, campaignCheck };
struct Preset {
    Command command{};
    AreaId area = AreaId::forest;
    std::string id, release;
    std::optional<Trial> trial;

    bool paced() const { return command == Command::pace || command == Command::tour; }
    Phase phase() const;
    std::string failure() const;
};

struct Reply {
    std::string text;
    std::vector<std::uint8_t> rgba;  // Empty except for a native-size screen readback.
};

// Both transports use the same workload allowlist, input parser and reply bytes.
// The link-only pairing handshake is handled separately.
bool parsePreset(std::string_view preset, Preset &result);
#ifdef DAO_QA_CAMPAIGN
Reply executeCampaign(const Preset &, const Benchmark &, Renderer &);
#endif
Reply execute(const Preset &req, const Benchmark &job, Renderer &renderer, Checkpoint previous);
} // namespace dao::vita
