#pragma once

#include "device.h"
#include "layout.h"
#include "presentation.h"

#include <array>
#include <atomic>
#include <psp2/display.h>

namespace dao::vita::gxm {
#ifdef DAO_GXM_TRIPLE_BUFFER
inline constexpr unsigned displayBuffers = 3;
#else
inline constexpr unsigned displayBuffers = 2;
#endif

// The session outlives every mapping and the display thread. Display
// callbacks are C ABI callbacks, so retain any error for the next submit.
class Session {
public:
    Session();
    ~Session();
    void track(bool enabled) { history.track(enabled); }
    bool poll(Presentation &p) { return history.poll(p); }
    PresentationQueue::Ticket stamp(std::uint64_t serial, bool paced) const
    {
        auto t = history.tracking() ? history.ticket(serial, now()) : PresentationQueue::Ticket{};
        t.paced = paced;
        return t;
    }
    void enqueue(SceGxmSyncObject *oldBuffer, SceGxmSyncObject *nextBuffer, void *framebuffer,
                 PresentationQueue::Ticket ticket);
    void drain();

private:
    struct Flip {
        Session *session;
        void *address;
        PresentationQueue::Ticket ticket;
    };
    static void display(const void *);
    PresentationQueue history;
    DisplayCadence cadence; // Only the display callback accesses this.
    std::atomic<int> status{0};
    bool queued = false;
};

class Context {
public:
    void init();
    ~Context();
    SceGxmContext *get() const { return context; }
    unsigned memory() const;

private:
    Block commands, vertex, fragment, usse;
    alignas(16) std::array<unsigned char, SCE_GXM_MINIMUM_CONTEXT_HOST_MEM_SIZE> host{};
    SceGxmContext *context = nullptr;
};

struct Buffer {
    Block memory;
    SceGxmColorSurface surface{};
    SceGxmTexture sample{};
    SceGxmSyncObject *sync = nullptr;
    ~Buffer();
};

class Target {
public:
    void init(unsigned w, unsigned h, bool screen);
    ~Target();
    std::uint64_t begin(SceGxmContext *context, unsigned slot) const;
    unsigned memory() const;
    unsigned w = 0, h = 0;
    Buffer buffers[displayBuffers];

private:
    SceGxmRenderTarget *target = nullptr;
    Block z;
    SceGxmDepthStencilSurface depth{};
};
} // namespace dao::vita::gxm
