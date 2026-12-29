#include "presentation.h"

#include <cstdio>
#include <stdexcept>
#include <thread>

namespace {
using namespace dao::vita;
using namespace dao::vita::gxm;

void require(bool ok, const char *reason)
{
    if (!ok) throw std::runtime_error(reason);
}

template<unsigned Count>
void rotation()
{
    FrameSlots<Count> slots;
    unsigned front = 0;
    for (unsigned i = 1; i <= 1800; ++i) {
        require(slots.previous() == front && slots.next() == i % Count, "Broken display rotation");
        require(slots.staging() == (i & 1), "Fenced stream rotation changed");
        if (i > 1 && Count == 3)
            require(slots.next() != (i - 2) % Count, "Rendering into the buffer still on display");
        front = slots.next();
        slots.advance();
    }
}

void cadence()
{
    DisplayCadence queue;
    require(!queue.hold(true,0), "First flip delayed");
    queue.record(true,0xffffffffu);
    require(!queue.hold(false,0xffffffffu), "Uncapped work delayed");
    require(queue.hold(true,0xffffffffu) && !queue.hold(true,0), "Vblank wrap");
    queue.record(false,0);
    require(!queue.hold(true,0), "Carry-over from an unpaced menu");
    // A transition across a vblank threshold produces 3/1 pairs under
    // immediate flipping. A subsequent fast frame can use the extra time.
    std::uint32_t last = 0;
    unsigned shortFrames = 0, late = 0;
    for (unsigned i = 0; i < 1800; ++i) {
        std::uint32_t ready = i*2 + 1 + ((i/18)%2);
        if (queue.hold(true,ready)) ++ready;
        const auto flip = ready+1;
        if (i && flip-last < 2) ++shortFrames;
        if (i && flip-last > 2) ++late;
        queue.record(true,flip);
        last = flip;
    }
    require(shortFrames == 0 && late == 1,"Alternating display cadence");
    require(!queue.hold(true,last+8),"Late callback held again");
}

void periods()
{
    PresentationQueue queue;
    Presentation sample;
    queue.complete(queue.ticket(1, 50), 55, 60, 3);
    require(!queue.poll(sample), "Tracking should default to off");

    queue.track(true);
    queue.complete(queue.ticket(2, 100), 120, 150, 0xfffffffeu);
    require(queue.poll(sample) && sample.serial == 2 && sample.readyUs == 20 &&
            sample.presentedUs == 50 && !sample.vblanks && !sample.intervalUs, "First display sample");
    const auto late = queue.ticket(3, 155);
    queue.track(false);
    queue.complete(late, 165, 200, 1);
    require(queue.poll(sample) && sample.serial == 3 && sample.intervalUs == 50 &&
            sample.vblanks == 3, "Late display or counter wrap");

    queue.track(true);
    const auto old = queue.ticket(4, 300);
    queue.track(false);
    queue.track(true);
    queue.complete(old, 310, 350, 4);
    require(!queue.poll(sample), "Callback leaked into the next series");
    queue.complete(queue.ticket(5, 500), 510, 550, 12);
    require(queue.poll(sample) && sample.serial == 5 && !sample.intervalUs &&
            !sample.vblanks, "Initial interval after restart");

    // A physical one-minute test crossed the 16-bit boundary. In the
    // final block its 360 refreshes were previously recorded as 4294902120.
    queue.track(true);
    unsigned pulses = 0;
    for (unsigned i = 0; i <= 180; ++i) {
        queue.complete(queue.ticket(i, i),i,i,static_cast<std::uint16_t>(65356+2*i));
        require(queue.poll(sample), "16-bit rollover callback");
        pulses += sample.vblanks;
    }
    require(pulses == 360 && refreshDelta(0,65535) == 1, "16-bit refresh count");
}

void overflow()
{
    PresentationQueue queue;
    queue.track(true);
    for (unsigned i = 1; i <= 300; ++i)
        queue.complete(queue.ticket(i, i), i, i, i);
    Presentation sample;
    unsigned drained = 0;
    while (queue.poll(sample)) require(sample.serial == ++drained, "Display sample overwritten");
    require(drained > 0 && drained < 300, "Expected bounded history");
    queue.complete(queue.ticket(301, 301), 301, 301, 301);
    require(queue.poll(sample) && sample.dropped + drained == 300 &&
            sample.intervalUs == 1 && sample.vblanks == 1, "Overflow accounting");
}

void concurrent()
{
    PresentationQueue queue;
    queue.track(true);
    auto ticket = queue.ticket(0, 0);
    constexpr unsigned count = 50000;
    std::atomic<bool> done{false};
    std::thread callback([&] {
        for (unsigned i = 1; i <= count; ++i) {
            ticket.serial = i;
            ticket.submitted = 100 * i;
            queue.complete(ticket, ticket.submitted + 1, ticket.submitted + 2, i);
        }
        done.store(true, std::memory_order_release);
    });
    Presentation sample;
    unsigned serial = 0;
    bool valid = true;
    auto drain = [&] {
        while (queue.poll(sample)) {
            valid &= sample.serial == serial + sample.dropped + 1 &&
                     sample.readyUs == 1 && sample.presentedUs == 2 &&
                     sample.intervalUs == (serial ? 100u : 0u) &&
                     sample.vblanks == (serial ? 1u : 0u);
            serial = unsigned(sample.serial);
        }
    };
    while (!done.load(std::memory_order_acquire)) drain();
    callback.join();
    drain();
    require(valid && serial, "Concurrent display history");
}
} // namespace

int main()
{
    try {
        rotation<2>();
        rotation<3>();
        cadence();
        periods();
        overflow();
        concurrent();
        std::puts("Presentation queue checks passed");
    } catch (const std::exception &error) {
        std::fprintf(stderr, "Presentation queue check failed. %s\n", error.what());
        return 1;
    }
}
