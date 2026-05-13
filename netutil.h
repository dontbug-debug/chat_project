#pragma once

#include <stddef.h>
#include <sys/types.h>

// Sends the full buffer, or returns -1 on error.
int write_all(int fd, const void* buf, size_t len);

// Reads a '\n'-terminated line from a TCP socket into buf (NUL-terminated).
// Strips trailing '\r' and '\n'. Returns:
//  - >0: number of bytes copied into buf (not including NUL)
//  - 0 : peer closed connection
//  - -1: error
ssize_t read_line(int fd, char* buf, size_t maxlen);

// Convenience: sends a single line, followed by '\n'.
int write_line(int fd, const char* line);

