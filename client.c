#include "netutil.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

/* Server may send long Original | Transformed bundles on one line */
#define MAX_LINE (64 * 1024)

typedef struct {
    int sock;
} RecvArgs;

static void* recv_loop(void* arg) {
    RecvArgs* a = (RecvArgs*)arg;
    char line[MAX_LINE];

    for (;;) {
        ssize_t r = read_line(a->sock, line, sizeof(line));
        if (r == 0) {
            fprintf(stderr, "Server disconnected.\n");
            break;
        }
        if (r < 0) {
            fprintf(stderr, "Receive error.\n");
            break;
        }

        if (strcmp(line, "/quit") == 0) {
            printf("(Server closed the chat.)\n");
            fflush(stdout);
            shutdown(a->sock, SHUT_RDWR);
            break;
        }

        printf("%s\n", line);
        fflush(stdout);
    }

    return NULL;
}

static int parse_port_or_default(const char* s, int def) {
    if (!s) return def;
    char* end = NULL;
    long p = strtol(s, &end, 10);
    if (!end || *end != '\0' || p <= 0 || p > 65535) return def;
    return (int)p;
}

int chat_client_main(int argc, char** argv) {
    if (argc < 4) {
        fprintf(stderr, "Usage: chat_app client <server_ip> <port> <username>\n");
        return 1;
    }

    const char* server_ip = argv[1];
    int port = parse_port_or_default(argv[2], 5000);
    const char* username = argv[3];

    int sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) {
        perror("socket");
        return 1;
    }

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, server_ip, &addr.sin_addr) != 1) {
        fprintf(stderr, "Invalid server_ip: %s\n", server_ip);
        close(sock);
        return 1;
    }

    if (connect(sock, (struct sockaddr*)&addr, sizeof(addr)) < 0) {
        perror("connect");
        close(sock);
        return 1;
    }

    // Send username as the first line (server expects this).
    if (write_line(sock, username) < 0) {
        fprintf(stderr, "Failed to send username.\n");
        close(sock);
        return 1;
    }

    pthread_t recv_thread;
    RecvArgs args;
    args.sock = sock;
    if (pthread_create(&recv_thread, NULL, recv_loop, &args) != 0) {
        perror("pthread_create");
        close(sock);
        return 1;
    }

    // Sender loop (main thread).
    char line[MAX_LINE];
    printf("> ");
    fflush(stdout);

    while (fgets(line, sizeof(line), stdin)) {
        // Strip newline.
        size_t n = strlen(line);
        while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r')) {
            line[n - 1] = '\0';
            n--;
        }

        if (strcmp(line, "/quit") == 0) {
            (void)write_line(sock, "/quit");
            break;
        }

        if (write_line(sock, line) < 0) {
            fprintf(stderr, "Send error.\n");
            break;
        }

        printf("> ");
        fflush(stdout);
    }

    close(sock);
    pthread_join(recv_thread, NULL);
    return 0;
}

