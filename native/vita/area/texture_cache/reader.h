#pragma once

#include "cache.h"

#include <array>

namespace dao::vita::texture_cache {
constexpr unsigned maxRequests = 8;
constexpr unsigned batchBytes = 512 * 1024;
constexpr unsigned transferBytes = 128 * 1024;
constexpr unsigned workerStackBytes = 64 * 1024;

struct Transfer {
    unsigned id;
    Texture source;
    std::uint8_t *destination;
    bool success = false;
};
struct Batch {
    std::array<Transfer, maxRequests> jobs{};
    unsigned count = 0;
};

void readTails(Prepared &, const std::vector<std::uint8_t> &attached);

class Reader {
public:
    explicit Reader(const Prepared &);
    ~Reader();
    bool ready() const;
    // Ownership of batch passes to the worker until ready() returns true.
    void start();
    Batch batch;

private:
    struct Worker;
    std::unique_ptr<Worker> worker;
};
} // namespace dao::vita::texture_cache
