// DAO-only edition of VitaCompanion. The local installer supplies the
// device pairing. The build verification key is public and pinned at build time.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "monocypher.h"
#include "monocypher-ed25519.h"

#define TRAIL_TITLE "DAOQA0001"
#define TRAIL_PORT 32192
#define CHUNK_BYTES 16384u
#define REQUEST_MAX 1535u
#define REPLY_MAX (3u << 20)
#define SELF_MAX (8u << 20)
#define ID_BYTES 32u
#define CERT_BYTES (ID_BYTES + 64 + 64 + 4)
#define JOB_DIR "ux0:data/dao-trail-qa/"
#define TITLE_DIR "ux0:app/" TRAIL_TITLE "/"
#define DATA_DIR "ux0:data/dao-area/"

// The paths below are constants. There is no path or general command
// field in this protocol. Use one private scratch directory in host tests.
typedef enum {
    pairing, installed, metadata, new_binary, old_binary,
    incoming, request, active, active_write, done, report, stage, paused,
    forest_mesh, forest_collision, ruins_mesh, ruins_collision, city_mesh, city_collision,
    link_status, usb_enabled
} Item;

enum Operation { check = 1, ensure, play, collect, cancel_run, unpause };
enum Code {
    ok = 0, rejected, charging_required, owner_paused, occupied, no_install, no_packs,
    io_failure, send_build, not_staged, waiting, unknown_run, launch_failed, interrupted
};
enum Flags {
    installed_flag = 1, data_flag = 2, power_flag = 4, busy_flag = 8, pause_flag = 16,
    battery_flag = 32
};

typedef struct {
    int fd;
    uint8_t key[32];
    uint8_t header[65]; // magic, two independent challenges, direction, index, length
    uint8_t data[CHUNK_BYTES];
    uint32_t rx;
    uint32_t tx;
} Channel;

// Application services implemented separately for PS Vita and host tests.
int open_item(Item item, bool writing);
int close_item(int fd, bool writing);
int read_part(int fd, uint8_t *bytes, unsigned count);
int write_part(int fd, const uint8_t *bytes, unsigned count);
int64_t size_of(Item item);
bool discard(Item item);
bool move_item(Item old_name, Item new_name);
bool connected_power(void);
#ifdef TRAIL_USB
bool usb_battery_ready(void);
bool usb_running(void);
int usb_worker(unsigned argc, void *argv);
#endif
bool any_app_running(void);
bool launch_qa(void);
void quit_qa(void);
void keep_awake(void);
bool random_data(uint8_t *out, unsigned count);
void link_state(const char *stage, int result);
bool transfer(int fd, uint8_t *data, unsigned size, bool writing);

extern const uint8_t trail_publisher[32];
void accept_session(Channel *channel, int fd);
unsigned receive_frame(Channel *channel);
bool reply(Channel *channel, const void *data, unsigned count);
void process_request(Channel *channel, unsigned size);
bool read_exact(Item item, void *dst, unsigned count);

static inline unsigned little32(const uint8_t *data)
{
    return (unsigned)data[0] | (unsigned)data[1] << 8 |
        (unsigned)data[2] << 16 | (unsigned)data[3] << 24;
}

static inline void put32(uint8_t *data, unsigned n)
{
    for (int i = 0; i < 4; ++i) data[i] = (uint8_t)(n >> (8*i));
}
