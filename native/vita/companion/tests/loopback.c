// Linux test adapter for the same channel, deployment and mailbox code.
// It only creates a marker. No incoming program is ever executed on the host.
#include "../trail.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <signal.h>
#include <string.h>
#include <sys/random.h>
#include <sys/time.h>
#include <unistd.h>

static bool touch(const char *path)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
    if (fd < 0) return false;
    return close(fd) == 0;
}

bool any_app_running(void) { return !access("in-use", F_OK); }
bool connected_power(void) { return access("on-battery", F_OK) < 0; }
bool launch_qa(void)
{
    return access("refuse-launch", F_OK) < 0 && touch("in-use") && touch("launch");
}
void quit_qa(void)
{
    touch("cancelled");
    unlink("launch");
    unlink("in-use");
}
void keep_awake(void) {}
bool random_data(uint8_t *out, unsigned size) { return getrandom(out, size, 0) == (int)size; }

bool transfer(int fd, uint8_t *data, unsigned length, bool writing)
{
    while (length) {
        ssize_t n = writing ? write(fd, data, length) : read(fd, data, length);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        data += n;
        length -= (unsigned)n;
    }
    return true;
}

int main(void)
{
    if (access("loopback-only", F_OK) || size_of(pairing) != 32) return 1;
    signal(SIGPIPE, SIG_IGN);
    int server = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in ip = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    socklen_t len = sizeof ip;
    if (server < 0 || bind(server, (struct sockaddr *)&ip, sizeof ip) ||
        getsockname(server, (struct sockaddr *)&ip, &len) || listen(server, 1)) return 2;
    printf("%u\n", ntohs(ip.sin_port));
    fflush(stdout);
    Channel channel;
    for (;;) {
        int fd = accept(server, NULL, NULL);
        if (fd < 0) return 3;
        struct timeval timeout = {.tv_sec = 8};
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof timeout);
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof timeout);
        accept_session(&channel, fd);
        close(fd);
    }
}
