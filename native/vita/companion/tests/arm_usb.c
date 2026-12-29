// Simulation only. Stand in for the five public CDC calls using two
// anonymous pipes. The test never touches a USB device or opens a socket.
#include "../usb_provider.h"
#include <psp2/power.h>
#include <stdbool.h>
#include <poll.h>
#include <sys/stat.h>
#include <unistd.h>
#include <fcntl.h>

static bool active;
static bool marker(const char *name) { return access(name, F_OK) == 0; }
static bool pipe_fd(int fd)
{
    struct stat s;
    return fstat(fd, &s) == 0 && S_ISFIFO(s.st_mode);
}

int scePowerGetBatteryLifePercent(void)
{
    if (marker("battery-error")) return -1;
    return marker("battery-low") ? 49 : 50;
}

int vitaCompanionKernelUsbState(void)
{
    while (marker("hold-query") && !marker("stop-worker")) usleep(5000);
    if (marker("usb-unavailable")) return -4;
    if (marker("usb-occupied")) return usb_active;
    if (!active) return 0;
    return usb_active | (marker("usb-disconnected") ? 0 : usb_connected);
}

int vitaCompanionKernelUsbStart(void)
{
    while (marker("hold-start") && !marker("stop-worker")) usleep(5000);
    if (!pipe_fd(STDIN_FILENO) || !pipe_fd(STDOUT_FILENO)) return -1;
    if (active || marker("usb-start-failure")) return -2;
    int fd = open("usb-started", O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (fd < 0) return -3;
    close(fd);
    active = true;
    return 0;
}

int vitaCompanionKernelUsbStop(void)
{
    if (!active || marker("usb-stop-failure")) return -5;
    active = false;
    return unlink("usb-started");
}

int vitaCompanionKernelUsbRead(void *out, unsigned n, unsigned timeout)
{
    if (vitaCompanionKernelUsbState() != (usb_active | usb_connected) || !n || n > 512) return -6;
    struct pollfd p = {STDIN_FILENO, POLLIN, 0};
    // Bound idle polls more tightly so shutdown and cable tests finish promptly.
    int ms = timeout == 500000 ? 20 : (int)(timeout/1000);
    if (poll(&p, 1, ms) <= 0) return USB_IDLE;
    // Deliberately split a full host request into several reads.
    return read(STDIN_FILENO, out, n > 199 ? 199 : n);
}

int vitaCompanionKernelUsbWrite(const void *data, unsigned n, unsigned timeout)
{
    if (vitaCompanionKernelUsbState() != (usb_active | usb_connected) ||
        n == 0 || n >= 4096 || n%512 == 0 || !timeout) return -7;
    if (marker("usb-write-failure")) return -8;
    const unsigned char *bytes = data;
    while (n) {
        int part = write(STDOUT_FILENO, bytes, n > 997 ? 997 : n);
        if (part <= 0) return -9;
        n -= (unsigned)part;
        bytes += part;
    }
    return 0;
}
