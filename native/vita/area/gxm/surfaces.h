#pragma once

#include "device.h"
#include "layout.h"

#include <array>
#include <atomic>
#include <psp2/display.h>

namespace dao::vita::gxm {
// The session outlives every mapping and the display thread. Display
// callbacks are C ABI callbacks, so retain any error for the next submit.
class Session {
public:
    Session();
    ~Session();
    void enqueue(SceGxmSyncObject *oldBuffer, SceGxmSyncObject *nextBuffer, void *framebuffer);
    void drain();

private:
    struct Flip {
        Session *session;
        void *address;
    };
    static void display(const void *);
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
    Buffer buffers[2];

private:
    SceGxmRenderTarget *target = nullptr;
    Block z;
    SceGxmDepthStencilSurface depth{};
};
} // namespace dao::vita::gxm
