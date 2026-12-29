#include "trail.h"

#ifdef TRAIL_LINUX_TEST
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <stdio.h>
#define SCE_O_RDONLY O_RDONLY
#define SCE_O_WRONLY O_WRONLY
#define SCE_O_CREAT O_CREAT
#define SCE_O_TRUNC O_TRUNC
#define sceIoClose close
#define sceIoOpen(name, mode, perm) open((name),(mode) | O_NOFOLLOW,(perm))
#define sceIoSyncByFd(fd, flag) fsync(fd)
#define sceIoRead read
#define sceIoWrite write
#define sceIoRename rename
#define sceIoRemove unlink
#else
#include <psp2/io/stat.h>
#include <psp2/io/fcntl.h>
#endif

// The user module does not read arbitrary files from the memory card. The
// data paths are stat-only and the application accesses its own content.
static const char *const names[] = {
    [pairing] = JOB_DIR "pair.bin",
    [installed] = TITLE_DIR "eboot.bin",
    [metadata] = TITLE_DIR "sce_sys/param.sfo",
    [new_binary] = TITLE_DIR "qa-incoming.bin",
    [old_binary] = TITLE_DIR "qa-previous.bin",
    [incoming] = JOB_DIR "pending.tmp",
    [request] = JOB_DIR "request.txt",
    [active] = JOB_DIR "current.bin",
    [active_write] = JOB_DIR "current.tmp",
    [done] = JOB_DIR "done.txt",
    [report] = JOB_DIR "result.bin",
    [stage] = JOB_DIR "stage.bin",
    [paused] = JOB_DIR "paused.txt",
    [forest_mesh] = DATA_DIR "forest.dav",
    [forest_collision] = DATA_DIR "forest.bin",
    [ruins_mesh] = DATA_DIR "ruins.dav",
    [ruins_collision] = DATA_DIR "ruins.bin",
    [city_mesh] = DATA_DIR "denerim.dav",
    [city_collision] = DATA_DIR "denerim.bin",
    [link_status] = JOB_DIR "link-state.txt",
#ifdef TRAIL_USB
    [usb_enabled] = JOB_DIR "usb-enabled.txt",
#endif
};

int64_t size_of(Item item)
{
    if ((unsigned)item >= sizeof names / sizeof names[0]) return -1;
#ifdef TRAIL_LINUX_TEST
    struct stat info;
    if (lstat(names[item], &info) < 0 || !S_ISREG(info.st_mode)) return -1;
#else
    SceIoStat info;
    if (sceIoGetstat(names[item], &info) < 0) return -1;
#endif
    return info.st_size;
}

int open_item(Item item, bool writing)
{
    if (writing) {
        if (item != new_binary && item != incoming && item != active_write && item != link_status) return -1;
        return sceIoOpen(names[item], SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0600);
    }
#ifdef TRAIL_USB
    if (item == usb_enabled) return sceIoOpen(names[item], SCE_O_RDONLY, 0);
#endif
    if (item != pairing && item != installed && item != metadata && item != new_binary &&
        item != active && item != done && item != report && item != stage) return -1;
    return sceIoOpen(names[item], SCE_O_RDONLY, 0);
}

int close_item(int fd, bool writing)
{
    int result = writing ? sceIoSyncByFd(fd, 0) : 0;
    int closed = sceIoClose(fd);
    return result < 0 ? result : closed;
}

int read_part(int fd, uint8_t *data, unsigned n) { return sceIoRead(fd, data, n); }
int write_part(int fd, const uint8_t *data, unsigned n) { return sceIoWrite(fd, data, n); }

bool discard(Item item)
{
    if (item != active && item != request && item != new_binary && item != old_binary &&
        item != done && item != stage && item != paused) return false;
    return size_of(item) < 0 || sceIoRemove(names[item]) >= 0;
}

bool move_item(Item old_name, Item new_name)
{
    if (!((old_name == installed && new_name == old_binary) ||
          (old_name == new_binary && new_name == installed) ||
          (old_name == old_binary && new_name == installed) ||
          (old_name == incoming && new_name == request) ||
          (old_name == active_write && new_name == active))) return false;
    return sceIoRename(names[old_name], names[new_name]) >= 0;
}

// One bounded local startup note. Literal stages and numeric SDK results only.
// No addresses, game data, packet bytes, paths, keys or identities. Never
// depend on a successful write to proceed with connecting. The main thread
// hands over to exactly one worker when sceKernelStartThread succeeds.
void link_state(const char *stage, int result)
{
    static const char *last;
    static int previous;
    static unsigned writes;
    if ((last == stage && previous == result) || writes >= 40) return;
#ifdef TRAIL_USB
    char line[64] = "DAO-USB-01 ";
    unsigned n = sizeof("DAO-USB-01 ") - 1;
#else
    char line[64] = "DAO-LINK-02 ";
    unsigned n = sizeof("DAO-LINK-02 ") - 1;
#endif
    for (const char *p = stage; *p && n < sizeof line - 10; ++p) line[n++] = *p;
    line[n++] = ' ';
    for (int shift = 28; shift >= 0; shift -= 4)
        line[n++] = "0123456789abcdef"[((uint32_t)result >> shift) & 15u];
    line[n++] = '\n';
    int fd = open_item(link_status, true);
    if (fd < 0) return;
    int saved = write_part(fd, (const uint8_t *)line, n);
    if (close_item(fd, false) >= 0 && saved == (int)n) {
        last = stage;
        previous = result;
        ++writes;
    }
}
