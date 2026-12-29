// USB-only user module. The owner separately installs the stock
// VitaCompanion 1.13 USB provider. Use its five public CDC operations.
// Never mount the card or run a network server from this worker.
#include "trail.h"
#include "usb_provider.h"
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <string.h>

enum {
    header_size = 16, input_size = 512, output_size = 4096,
    begin = 1, push, pull, acknowledge, data_reply, closed
};
static Channel channel;
static _Alignas(64) uint8_t block[input_size], output[output_size];
static unsigned pos, left;
static uint32_t token, sequence;
static uint64_t expires;
static bool pending_open;

static unsigned length(void) { return (unsigned)block[14] | (unsigned)block[15] << 8; }

static bool enabled(void)
{
    static const char consent[] = "DAO Trail USB 1\n";
    char file[sizeof consent - 1];
    return read_exact(usb_enabled, file, sizeof file) && !memcmp(consent, file, sizeof file);
}

// All packets from Windows are exactly one high-speed USB block. Some
// drivers split a packet across reads. Discard an incomplete block on a
// timeout and let the next session start with a new token.
static bool read_block(unsigned timeout)
{
    unsigned count = 0;
    while (count < sizeof block && usb_running()) {
        int n = vitaCompanionKernelUsbRead(block+count, sizeof block-count,
                                          count ? 1000000 : timeout);
        if (n <= 0 || (unsigned)n > sizeof block-count) {
            if (n != USB_IDLE) {
                link_state("READ", n);
                sceKernelDelayThread(100000);
            }
            return false;
        }
        count += (unsigned)n;
    }
    if (count != sizeof block || memcmp(block, "DTU1", 4) || block[13]) return false;
    const unsigned size = length();
    unsigned used = header_size;
    switch (block[12]) {
    case begin:
        if (size || !little32(block+4) || little32(block+8)) return false;
        break;
    case push:
        if (!size || size > input_size-header_size) return false;
        used += size;
        break;
    case pull:
        if (!size || size > output_size-header_size) return false;
        break;
    default:
        return false;
    }
    for (; used < sizeof block; ++used)
        if (block[used]) return false;
    return true;
}

static bool send_packet(unsigned type, const uint8_t *data, unsigned n)
{
    if (n > sizeof output-header_size || (n+header_size)%input_size == 0) return false;
    memcpy(output, "DTR1", 4);
    put32(output+4, token);
    put32(output+8, sequence);
    put32(output+12, type | n << 16);
    if (n) memcpy(output+header_size, data, n);
    int rc = vitaCompanionKernelUsbWrite(output, n+header_size, 5000000);
    if (rc < 0) {
        link_state("WRITE", rc);
        return false;
    }
    ++sequence;
    return true;
}

static bool next_packet(unsigned kind)
{
    if (!read_block(5000000)) return false;
    if (block[12] == begin) {
        // Windows restarted during a record. Give the new open request
        // to the outer worker only after the old channel has been wiped.
        pending_open = true;
        return false;
    }
    return block[12] == kind && little32(block+4) == token && little32(block+8) == sequence;
}

bool transfer(int fd, uint8_t *data, unsigned size, bool writing)
{
    (void)fd;
    while (size && !pending_open && usb_running() && sceKernelGetProcessTimeWide() < expires) {
        unsigned n;
        if (writing) {
            if (left || !next_packet(pull)) return false;
            n = size < length() ? size : length();
            // A short final packet allows a CDC reader to deliver data
            // without waiting for a second, unrelated transfer.
            if ((n+header_size)%input_size == 0) --n;
            if (!n || !send_packet(data_reply, data, n)) return false;
        } else {
            if (!left) {
                if (!next_packet(push)) return false;
                pos = header_size;
                left = length();
                if (!send_packet(acknowledge, NULL, 0)) return false;
            }
            n = size < left ? size : left;
            memcpy(data, block+pos, n);
            pos += n;
            left -= n;
        }
        data += n;
        size -= n;
    }
    return !size;
}

static void serve(void)
{
    do {
        pending_open = false;
        pos = left = 0;
        token = little32(block+4);
        sequence = 0;
        expires = sceKernelGetProcessTimeWide() + 120000000;
        if (!send_packet(acknowledge, NULL, 0)) break;
        accept_session(&channel, -1);
    } while (pending_open && usb_running() && enabled());
    crypto_wipe(block, sizeof block);
    crypto_wipe(output, sizeof output);
    pending_open = false;
}

int usb_worker(unsigned argc, void *argv)
{
    (void)argc;
    (void)argv;
    // A blocked first provider call used to leave no evidence that the
    // worker had even started. Keep these notes in our own directory.
    link_state("THREAD", 0);
    // As in VitaCompanion, let the shell finish establishing normal USB
    // ownership. Do not stop a provider that another application started.
    for (int i=0; usb_running() && i<60; ++i) sceKernelDelayThread(250000);
    bool active = false, ready = false;
    bool first_query = true, first_start = true;
    while (usb_running()) {
        bool armed = enabled();
        bool paired = size_of(pairing) == 32;
        if (!armed || !paired) {
            if (active) {
                int rc = vitaCompanionKernelUsbStop();
                if (rc < 0) {
                    link_state("STOP", rc);
                    sceKernelDelayThread(1000000);
                    continue;
                }
            }
            active = ready = false;
            first_query = first_start = true;
            link_state(armed ? "PAIR-FILE" : "DISABLED", 0);
            sceKernelDelayThread(1000000);
            continue;
        }
        // Record only the first attempt per enable cycle. Repeated errors
        // must not alternate with these notes and exhaust the write limit.
        if (first_query) {
            link_state("QUERY", 0);
            first_query = false;
        }
        int state = vitaCompanionKernelUsbState();
        if (state < 0 || (!active && (state & usb_active))) {
            link_state("PROVIDER", state);
            sceKernelDelayThread(1000000);
            continue;
        }
        if (!(state & usb_active)) {
            if (first_start) {
                link_state("STARTING", 0);
                first_start = false;
            }
            int rc = vitaCompanionKernelUsbStart();
            active = rc >= 0;
            ready = false;
            link_state(active ? "STARTED" : "START", rc);
            sceKernelDelayThread(active ? 250000 : 2000000);
            continue;
        }
        if (!(state & usb_connected)) {
            ready = false;
            link_state("CABLE", 0);
            sceKernelDelayThread(500000);
            continue;
        }
        if (!ready) {
            link_state("READY", 0);
            ready = true;
        }
        if (read_block(500000)) {
            if (block[12] == begin) {
                serve();
            } else {
                // End an abandoned exchange without disclosing why the
                // session closed or waiting for a host-side timeout.
                token = little32(block+4);
                sequence = little32(block+8);
                send_packet(closed, NULL, 0);
            }
        }
    }
    if (active) vitaCompanionKernelUsbStop();
    return 0;
}
