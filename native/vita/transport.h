#pragma once
#include <cstddef>
#include <cstdint>

namespace smoke {
// One listener and at most one active client. Only compiled for the
// explicitly linked build. All I/O is nonblocking and single threaded.
class Session {
public:
    static constexpr unsigned port = 32187;
    Session() = default;
    Session(const Session &) = delete;
    Session &operator=(const Session &) = delete;
    ~Session();

    bool open();
    const char *address() const { return ip; }
    bool stopped();
    bool nextClient();
    void closeClient();
    bool readLine(char *data, size_t capacity, size_t &length);
    bool reply(const char *data, size_t length);

    // Fixed messages only. No client or file contents reach the display.
    const char *reason = nullptr;

private:
    static std::uint64_t now();
    int listener = -1, client = -1;
    char ip[16]{};
    std::uint64_t started = 0;
    bool exiting = false;
#ifdef DAO_VITA
    bool module = false, net = false, ctl = false;
    std::uint64_t startTick = 0, tickLimit = 0, nextCheck = 0;
#endif
};
} // namespace smoke
