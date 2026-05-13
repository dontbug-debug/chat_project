#include "netutil.h"

#include <errno.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

int write_all(int fd, const void* buf, size_t len) {
    const char* p = (const char*)buf;
    size_t sent = 0;
    while (sent < len) {
        ssize_t n = send(fd, p + sent, len - sent, 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (n == 0) return -1;
        sent += (size_t)n;
    }
    return 0;
}

ssize_t read_line(int fd, char* buf, size_t maxlen) {
    if (!buf || maxlen == 0) return -1;

    size_t i = 0;
    while (i + 1 < maxlen) {
        char c;
        ssize_t n = recv(fd, &c, 1, 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (n == 0) return 0; // peer closed

        if (c == '\n') break;
        if (c == '\r') continue;

        buf[i++] = c;
    }

    buf[i] = '\0';
    return (ssize_t)i;
}

int write_line(int fd, const char* line) {
    if (!line) line = "";

    size_t len = strlen(line);
    // Send payload + '\n'. (Small messages only; ok for this assignment.)
    if (write_all(fd, line, len) < 0) return -1;
    if (write_all(fd, "\n", 1) < 0) return -1;
    return 0;
}

