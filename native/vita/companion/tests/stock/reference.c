// Use VitaCompanion 1.13's original USB loop with a mock OS and two
// anonymous pipes. The temporary directory contains only synthetic paths.
// No serial device, shell, network or received executable is opened.
#include <usb.c> // Upstream source, supplied separately and hash checked.
#include <cmd_definitions.h>
#include <command_limits.h>
#include <version.h>
#include <psp2/kernel/modulemgr.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
volatile int run = 1;
static bool active;
static const int missing = (int)0x80010002;
static bool marker(const char *name) { return access(name, F_OK) == 0; }
static int mark(const char *name)
{
    int f = open(name, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
    return f < 0 ? -1 : close(f);
}

#define BOX "ux0:data/dao-trail-qa/"
#define APP "ux0:app/DAOQA0001/"
#define WORLD "ux0:data/dao-area/"
#define CACHE WORLD "qa-cache"

// No access outside the temporary fixture. Match only a single digest
// directory containing a flat resource, or the final index at its root.
static bool data_dir(const char *name)
{
    if (!strcmp(name,CACHE)) return true;
    if (strncmp(name,CACHE "/",sizeof(CACHE))) return false;
    name += sizeof(CACHE);
    return strlen(name)==64 && strspn(name,"0123456789abcdef")==64;
}
static bool data_file(const char *name, bool part)
{
    if (strncmp(name,CACHE "/",sizeof(CACHE))) return false;
    name += sizeof(CACHE);
    size_t digits = strspn(name,"0123456789abcdef");
    if (digits == 32)
        return !strcmp(name+32,part ? ".idx.incoming.part" : ".idx.incoming") ||
               (!part && !strcmp(name+32,".idx"));
    if (digits != 64 || name[64] != '/') return false;
    const char *leaf = name+65;
    size_t n = strspn(leaf,"abcdefghijklmnopqrstuvwxyz0123456789_-");
    if (!n || n > 64 || leaf[n] != '.') return false;
    const char *extension = leaf+n+1;
    n = strspn(extension,"abcdefghijklmnopqrstuvwxyz");
    if (n != 3) return false;
    return !strcmp(extension+n,part ? ".incoming.part" : ".incoming") ||
           (!part && extension[n]==0);
}

static bool one(const char *name, const char *const *set)
{
    for (; *set; ++set) if (!strcmp(name, *set)) return true;
    return false;
}
static bool writable(const char *name)
{
    static const char *const files[] = {
        BOX "request.txt", BOX "current.bin", BOX "done.txt", BOX "stage.bin", BOX "paused.txt",
        APP "qa-incoming.bin", APP "qa-previous.bin", APP "eboot.bin", NULL
    };
    return one(name,files) || data_file(name,false);
}

static bool readable(const char *name)
{
    static const char *const files[] = {
        BOX "result.bin", BOX "vitacompanion_usb.txt", APP "sce_sys/param.sfo",
        WORLD "forest.bin", WORLD "forest.dav", WORLD "ruins.bin", WORLD "ruins.dav",
        WORLD "denerim.bin", WORLD "denerim.dav", NULL
    };
    return writable(name) || one(name,files) || data_dir(name);
}
static bool staging(const char *name)
{
    static const char *const files[] = {
        BOX "request.txt.part", BOX "current.bin.part", APP "qa-incoming.bin.part", NULL
    };
    return one(name,files) || data_file(name,true);
}
int sceIoGetstat(const char *name, SceIoStat *out)
{
    if (!strcmp(name,AUTO_FILE)) return 0;
    if (!readable(name)) abort();
    struct stat sb;
    if (lstat(name,&sb) < 0) return errno == ENOENT ? missing : -1;
    if (data_dir(name) && S_ISDIR(sb.st_mode)) {
        out->st_mode = SCE_S_IFDIR;
        out->st_size = 0;
        return 0;
    }
    if (!S_ISREG(sb.st_mode)) return -1;
    out->st_mode = SCE_S_IFREG;
    out->st_size = sb.st_size;
    return 0;
}
SceUID sceIoOpen(const char *name, int flags, SceMode mode)
{
    (void)mode;
    if (flags == SCE_O_RDONLY && readable(name)) return open(name,O_RDONLY | O_NOFOLLOW);
    if (flags == (SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC) && staging(name))
        return open(name,O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW,0600);
    abort();
}
SceSSize sceIoRead(SceUID f,void *b,SceSize n) { return read(f,b,n); }
SceSSize sceIoWrite(SceUID f,const void *b,SceSize n) { return write(f,b,n>3043 ? 3043 : n); }
int sceIoClose(SceUID f) { return close(f); }
SceOff sceIoLseek(SceUID f,SceOff n,int whence) { return lseek(f,n,whence); }
int sceIoRemove(const char *name)
{
    if ((!staging(name) && !writable(name)) || !strcmp(name,APP "eboot.bin")) abort();
    if (unlink(name) == 0) return 0;
    return errno == ENOENT ? missing : -1;
}
int sceIoRename(const char *from,const char *to)
{
    if ((!staging(from) && !writable(from)) || !writable(to) || marker(to)) return -1;
    if (!strcmp(from,APP "qa-incoming.bin") && marker("reject-swap")) return -1;
    return rename(from,to);
}
int sceIoMkdir(const char *name,SceMode m)
{
    if (!data_dir(name) || m!=0777) abort();
    return mkdir(name,0700);
}
int sceIoRmdir(const char *name) { (void)name; abort(); }
SceUID sceIoDopen(const char *name) { (void)name; abort(); }
int sceIoDread(SceUID id,SceIoDirent *e) { (void)id; (void)e; abort(); }
int sceIoDclose(SceUID id) { (void)id; abort(); }

static bool drop;
SceUID sceKernelGetModuleIdByAddr(void *addr)
{
    return addr == (void *)&version_format ? 1 : -1;
}
int sceKernelGetModuleInfo(SceUID uid, SceKernelModuleInfo *info)
{
    if (uid != 1 || info->size != sizeof *info) return -1;
    info->modver[1] = 1;
    info->modver[0] = marker("bad-version") ? 12 : 13;
    return 0;
}

// Use upstream's parser, argument counting, response framing and version
// formatting. The fixture has exactly four commands. The OS launch call
// is represented by a marker and cannot execute a received file.
static void simulate(char **args, size_t n, char *reply)
{
    if (n == 1 && !strcmp(args[0],"version")) {
        if (version_format(reply,CMD_RESPONSE_MAX) < 0) abort();
    } else if (n == 2 && !strcmp(args[0],"usb") && !strcmp(args[1],"status")) {
        cmd_usb(args,n,reply);
    } else if (n == 2 && !strcmp(args[0],"launch") && !strcmp(args[1],"DAOQA0001")) {
        if (marker("refuse-launch") || mark("launch") < 0) strcpy(reply,"Error: cannot launch the app.\n");
        else {
            if (mark("in-use") < 0) abort();
            strcpy(reply,"Launched.\n");
            if (unlink("drop-launch-reply") == 0) drop = true;
        }
    } else if (n == 2 && !strcmp(args[0],"quit") && !strcmp(args[1],"DAOQA0001")) {
        mark("cancelled");
        unlink("launch");
        if (unlink("in-use") < 0)
            strcpy(reply,"Error: cannot quit the app. Is the TITLEID correct?\n");
        else strcpy(reply,"Quit.\n");
    } else abort();
}

const cmd_definition *cmd_get_definition(char *name)
{
    static const cmd_definition commands[] = {
        {"version", "", 0, 0, NULL, simulate},
        {"usb", "", 1, 1, NULL, simulate},
        {"launch", "", 1, 1, NULL, simulate},
        {"quit", "", 1, 1, NULL, simulate}
    };
    for (size_t i = 0; i < sizeof commands / sizeof *commands; ++i)
        if (!strcmp(name,commands[i].name)) return &commands[i];
    return NULL;
}

int sceKernelDelayThread(SceUInt us) { (void)us; return usleep(1000); }
int vitaCompanionKernelUsbStart(void) { active = true; return 0; }
int vitaCompanionKernelUsbStop(void) { active = false; return 0; }
int vitaCompanionKernelUsbState(void) { return active ? 3 : 0; }
static uint64_t now_us(void)
{
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t)) abort();
    return (uint64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}

int vitaCompanionKernelUsbRead(void *data,unsigned size,unsigned timeout)
{
    const uint64_t deadline = now_us() + timeout;
    unsigned count = 0;
    while (count < size && run) {
        struct pollfd p = {STDIN_FILENO,POLLIN,0};
        // Poll frequently for fixture shutdown, but use the *caller's*
        // timeout for USB. A host deschedule can outlast one poll.
        uint64_t now = now_us();
        if (now >= deadline) return count ? (int)count : VITACOMPANION_USB_ERROR_TIMEOUT;
        int ms = (int)((deadline - now + 999) / 1000);
        int ready = poll(&p, 1, ms > 60 ? 60 : ms);
        if (ready < 0 && errno != EINTR) return -1;
        if (ready <= 0) {
            if (marker("stop-worker")) { run = 0; return -1; }
            continue;
        }
        unsigned need = size - count;
        int n = read(STDIN_FILENO,(unsigned char *)data+count,need>2017 ? 2017 : need);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) { run = 0; return -1; }
        count += n;
        if (size > BLOCK_SIZE) break;
    }
    return count;
}
int vitaCompanionKernelUsbWrite(const void *data,unsigned size,unsigned timeout)
{
    (void)timeout;
    if (drop) { drop = false; return -1; }
    unsigned count = 0;
    while (count < size) {
        unsigned left = size - count;
        int n = write(STDOUT_FILENO,(const unsigned char *)data+count,left>1991 ? 1991 : left);
        if (n <= 0) { run = 0; return -1; }
        count += n;
    }
    return 0;
}
int main(void)
{
    struct stat in, out;
    if (!marker("loopback-only") || fstat(0,&in) || fstat(1,&out) ||
        !S_ISFIFO(in.st_mode) || !S_ISFIFO(out.st_mode)) return 1;
    signal(SIGPIPE,SIG_IGN);
    usb_thread(0,NULL);
    free(chunk);
    return 0;
}
