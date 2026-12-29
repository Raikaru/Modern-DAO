// Test operations exposed by DAO Trail's VitaCompanion edition.
// Only the installed test title receives builds. The user module, the
// normal game, area packs, saves and shell configuration are never targets.
#include "trail.h"
#include <string.h>

extern const uint8_t trail_sfo_hash[64];

static bool answer(Channel *c, enum Code code)
{
    uint8_t result = (uint8_t)code;
    return reply(c, &result, 1);
}

static bool valid_id(const uint8_t id[ID_BYTES])
{
    unsigned bits = 0;
    for (unsigned i = 0; i < ID_BYTES; i++) {
        if (!(id[i] >= '0' && id[i] <= '9') && !(id[i] >= 'a' && id[i] <= 'f')) return false;
        bits |= id[i] ^ '0';
    }
    return bits != 0;
}

static bool all_bytes(int fd, uint8_t *data, unsigned size, bool writing)
{
    while (size) {
        int n = writing ? write_part(fd, data, size) : read_part(fd, data, size);
        if (n <= 0 || (unsigned)n > size) return false;
        data += n;
        size -= (unsigned)n;
    }
    return true;
}

bool read_exact(Item item, void *dst, unsigned size)
{
    if (size_of(item) != size) return false;
    int fd = open_item(item, false);
    if (fd < 0) return false;
    bool result = all_bytes(fd, dst, size, false);
    return close_item(fd, false) >= 0 && result;
}

static bool replace_text(Item destination, Item temporary, uint8_t *data, unsigned n)
{
    int fd = open_item(temporary, true);
    if (fd < 0) return false;
    bool ok_write = all_bytes(fd, data, n, true);
    if (close_item(fd, true) < 0 || !ok_write) return false;
    return discard(destination) && move_item(temporary, destination);
}

static bool digest_matches(Channel *c, Item item, unsigned bytes, const uint8_t expected[64])
{
    if (size_of(item) != bytes) return false;
    int fd = open_item(item, false);
    if (fd < 0) return false;
    crypto_sha512_ctx hash;
    crypto_sha512_init(&hash);
    while (bytes) {
        unsigned take = bytes < CHUNK_BYTES ? bytes : CHUNK_BYTES;
        if (!all_bytes(fd, c->data, take, false)) break;
        crypto_sha512_update(&hash, c->data, take);
        bytes -= take;
    }
    uint8_t sum[64];
    crypto_sha512_final(&hash, sum);
    return close_item(fd, false) >= 0 && !bytes && !crypto_verify64(sum, expected);
}

static bool valid_certificate(const uint8_t *cert)
{
    // Match qapack's detached Ed25519 signature over the build and SELF digest.
    static const uint8_t domain[] = "DAOQA1-SELF";
    uint8_t message[sizeof domain + ID_BYTES + 64];
    unsigned size = little32(cert + CERT_BYTES - 4);
    if (size < 4096 || size > SELF_MAX || !valid_id(cert)) return false;
    memcpy(message, domain, sizeof domain);
    memcpy(message + sizeof domain, cert, ID_BYTES + 64);
    return !crypto_ed25519_check(cert + ID_BYTES + 64, trail_publisher, message, sizeof message);
}

static bool test_title(Channel *c)
{
    int64_t bytes = size_of(metadata);
    return bytes > 0 && bytes < 8192 && digest_matches(c, metadata, (unsigned)bytes, trail_sfo_hash);
}

static bool packs_present(void)
{
    for (Item item = forest_mesh; item <= city_collision; ++item)
        if (size_of(item) < 16) return false;
    return true;
}

static uint8_t state(void)
{
    uint8_t flags = 0;
    if (size_of(metadata) > 0 && (size_of(installed) > 0 || size_of(old_binary) > 0))
        flags |= installed_flag;
    if (packs_present()) flags |= data_flag;
    if (connected_power()) flags |= power_flag;
#ifdef TRAIL_USB
    else if (usb_battery_ready()) flags |= battery_flag;
#endif
    if (any_app_running()) flags |= busy_flag;
    if (size_of(paused) >= 0) flags |= pause_flag;
    return flags;
}

static enum Code ready(void)
{
    uint8_t flags = state();
    if (flags & pause_flag) return owner_paused;
    if (!(flags & (power_flag | battery_flag))) return charging_required;
    if (!(flags & installed_flag)) return no_install;
    if (!(flags & data_flag)) return no_packs;
    if (flags & busy_flag) return occupied;
    return ok;
}

static bool receive_build(Channel *c, unsigned bytes)
{
    int fd = open_item(new_binary, true);
    if (fd < 0) return false;
    while (bytes) {
        unsigned n = receive_frame(c);
        if (!n || n > bytes || !all_bytes(fd, c->data, n, true)) break;
        bytes -= n;
    }
    return close_item(fd, true) >= 0 && !bytes;
}

static enum Code install_candidate(Channel *c, const uint8_t *cert)
{
    enum Code allowed = ready();
    if (allowed != ok) return allowed;
    if (!valid_certificate(cert) || !test_title(c)) return rejected;
    // An interruption between renames leaves the old copy available.
    if (size_of(installed) < 0 && !move_item(old_binary, installed)) return io_failure;
    unsigned bytes = little32(cert + CERT_BYTES - 4);
    if (digest_matches(c, installed, bytes, cert + ID_BYTES)) return ok;
    keep_awake();
    if (!answer(c, send_build)) return io_failure;
    if (!receive_build(c, bytes) || !digest_matches(c, new_binary, bytes, cert + ID_BYTES)) {
        discard(new_binary);
        return io_failure;
    }
    // Someone may have opened another application during transfer.
    allowed = ready();
    if (allowed != ok) return allowed;
    if (!discard(old_binary) || !move_item(installed, old_binary)) return io_failure;
    if (!move_item(new_binary, installed)) {
        move_item(old_binary, installed);
        return io_failure;
    }
    return ok;
}

static bool task_line(const uint8_t *line, unsigned n, const uint8_t *cert)
{
    // The application does all numerical range and preset checks. This
    // outer bound admits one DAOV1-style test line, never a path or script.
    if (n < 80 || n > REQUEST_MAX || memcmp(line, "DAOQA1 ", 7) ||
        !valid_id(line + 7) || line[39] != ' ' || memcmp(line + 40, cert, ID_BYTES) ||
        line[72] != ' ' || line[n-1] != '\n') return false;
    const uint8_t *cmd = line + 73;
    const unsigned len = n-74;
    if (len == 6 && !memcmp(cmd, "status", 6)) return true;
    if (!((len > 7 && !memcmp(cmd, "forest-", 7)) ||
          (len > 6 && !memcmp(cmd, "ruins-", 6)) ||
          (len > 8 && !memcmp(cmd, "denerim-", 8)))) return false;
    for (unsigned i = 0; i < len; ++i) {
        int ch = cmd[i];
        if ((ch < '0' || ch > '9') && (ch < 'a' || ch > 'z') &&
            ch != ' ' && ch != '-' && ch != ',') return false;
    }
    return true;
}

static bool current(const uint8_t *id)
{
    uint8_t saved[ID_BYTES];
    return read_exact(active, saved, sizeof saved) && !crypto_verify32(saved, id);
}

static enum Code start_test(Channel *c, unsigned n)
{
    if (n <= CERT_BYTES || n > CERT_BYTES + REQUEST_MAX) return rejected;
    uint8_t cert[CERT_BYTES], line[REQUEST_MAX];
    memcpy(cert, c->data+1, sizeof cert);
    n -= CERT_BYTES;
    memcpy(line, c->data+1+CERT_BYTES, n);
    if (!task_line(line, n, cert) || !valid_certificate(cert)) return rejected;
    // Returning the same accepted ID makes a lost ACK safe to retry.
    if (current(line+7)) return ok;
    enum Code allowed = ready();
    if (allowed != ok) return allowed;
    keep_awake();
    if (!test_title(c) || !digest_matches(c, installed, little32(cert+CERT_BYTES-4), cert+ID_BYTES))
        return not_staged;
    allowed = ready();
    if (allowed != ok) return allowed;
    // A status request must be able to report the last interruption.
    bool status = n == 80 && !memcmp(line+73, "status\n", 7);
    if (!discard(done) || (!status && !discard(stage)) ||
        !replace_text(request, incoming, line, n) ||
        !replace_text(active, active_write, line+7, ID_BYTES)) {
        discard(request);
        return io_failure;
    }
    if (!launch_qa()) {
        discard(request);
        discard(active);
        return launch_failed;
    }
    return ok;
}

static void read_result(Channel *c, const uint8_t *id)
{
    if (size_of(paused) >= 0) { answer(c, owner_paused); return; }
    if (!current(id)) { answer(c, unknown_run); return; }
    int64_t n = size_of(done);
    if (n < 0) {
        uint8_t info[7] = {waiting, any_app_running() ? 1 : 0};
        if (!read_exact(stage, info+2, 5) || info[2] != 'T' || info[3] != 1)
            memset(info+2, 0, 5);
        if (connected_power()) keep_awake();
        reply(c, info, sizeof info);
        return;
    }
    uint8_t header[129] = {ok};
    int64_t size = size_of(report);
    if (n < 80 || n > 128 || size < 1 || size > REPLY_MAX ||
        !read_exact(done, header+1, (unsigned)n) || memcmp(header+1, "DAOQA1 ", 7) ||
        memcmp(header+8, id, ID_BYTES)) {
        answer(c, io_failure);
        return;
    }
    int fd = open_item(report, false);
    if (fd < 0) { answer(c, io_failure); return; }
    if (reply(c, header, (unsigned)n+1)) {
        unsigned left = (unsigned)size;
        while (left) {
            unsigned part = left < CHUNK_BYTES ? left : CHUNK_BYTES;
            if (!all_bytes(fd, c->data, part, false) || !reply(c, c->data, part)) break;
            left -= part;
        }
    }
    close_item(fd, false);
}

void process_request(Channel *c, unsigned n)
{
    if (!n) return;
    uint8_t *arg = c->data+1;
    --n;
    switch (c->data[0]) {
    case check:
        if (n == 0) {
            uint8_t flags = state();
            if ((flags & (power_flag | pause_flag | busy_flag)) == power_flag) keep_awake();
            reply(c, (const uint8_t[]){ok, flags}, 2);
            return;
        }
        break;
    case ensure:
        if (n == CERT_BYTES) {
            uint8_t cert[CERT_BYTES];
            memcpy(cert, arg, sizeof cert);
            enum Code result = install_candidate(c, cert);
            answer(c, result);
            return;
        }
        break;
    case play: {
        enum Code result = start_test(c, n);
        answer(c, result);
        return;
    }
    case collect:
        if (n == ID_BYTES && valid_id(arg)) { read_result(c, arg); return; }
        break;
    case cancel_run:
        if (n == ID_BYTES && valid_id(arg) && current(arg)) {
            if (size_of(done) < 0 && size_of(paused) < 0) quit_qa();
            discard(request);
            discard(active);
            answer(c, ok);
            return;
        }
        break;
    case unpause:
        // Only a local owner action in the paired Windows UI issues this.
        if (!n) {
            answer(c, discard(paused) ? ok : io_failure);
            return;
        }
        break;
    }
    answer(c, rejected);
}
