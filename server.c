#include "py_ai.h"
#include "netutil.h"

#include <arpa/inet.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <sys/socket.h>
#include <unistd.h>

#define MAX_LINE 2048
#define MAX_USERNAME 32
#define BUNDLE_CAP (128 * 1024)
#define MAX_CLIENTS 32

void* stdin_loop(void* argp);

typedef struct {
    int sock;
    char name[MAX_USERNAME];
    pthread_t thread;
    int active;
} Client;

typedef struct {
    int py_ok;
    pthread_mutex_t ai_mu;   // serialize AI + broadcast
    pthread_mutex_t clients_mu;
    Client clients[MAX_CLIENTS];
    volatile int shutting_down;
    int listen_fd; // closed on /quit to unblock accept()
} ServerState;

static void squash_newlines(char* s) {
    for (; *s; s++) {
        if (*s == '\n' || *s == '\r') *s = ' ';
    }
}

static const char* skip_spaces(const char* p) {
    while (p && *p && isspace((unsigned char)*p)) p++;
    return p;
}

static const char* rstrip_spaces(const char* start, const char* end_exclusive) {
    const char* e = end_exclusive;
    while (e > start && isspace((unsigned char)e[-1])) e--;
    return e;
}

// Supports:
//   1) "/tone <tone>: <message>"
//   2) "/tone <tone> <message>"
//   3) "<message> /tone <tone>"
//
// If a tone command is detected, returns 1 and sets:
//   - out_tone: extracted tone
//   - out_text: pointer to message text (may point into msg)
//   - out_text_len: length of message text
// Otherwise returns 0.
static int parse_tone_command(const char* msg,
                              char* out_tone,
                              size_t out_cap,
                              const char** out_text,
                              size_t* out_text_len) {
    if (!msg || !out_tone || out_cap == 0 || !out_text) return 0;

    if (out_text_len) *out_text_len = 0;

    // Case 1/2: prefix "/tone ..."
    if (strncmp(msg, "/tone", 5) == 0 && isspace((unsigned char)msg[5])) {
        const char* p = skip_spaces(msg + 5);
        if (!*p) return 0;

        // Tone is first token up to ':' or whitespace.
        const char* tone_start = p;
        while (*p && *p != ':' && !isspace((unsigned char)*p)) p++;
        const char* tone_end = p;

        size_t tone_len = (size_t)(tone_end - tone_start);
        if (tone_len == 0) return 0;
        if (tone_len >= out_cap) tone_len = out_cap - 1;
        memcpy(out_tone, tone_start, tone_len);
        out_tone[tone_len] = '\0';

        if (*p == ':') p++;
        p = skip_spaces(p);
        *out_text = p;
        if (out_text_len) *out_text_len = strlen(p);
        return 1;
    }

    // Case 3: suffix " ... /tone <tone>"
    const char* marker = strstr(msg, " /tone");
    if (marker && isspace((unsigned char)marker[6])) {
        const char* msg_start = msg;
        const char* msg_end = rstrip_spaces(msg_start, marker);

        const char* p = skip_spaces(marker + 6); // after " /tone"
        const char* tone_start = p;
        while (*p && !isspace((unsigned char)*p)) p++;
        const char* tone_end = p;

        size_t tone_len = (size_t)(tone_end - tone_start);
        if (tone_len == 0) return 0;
        if (tone_len >= out_cap) tone_len = out_cap - 1;
        memcpy(out_tone, tone_start, tone_len);
        out_tone[tone_len] = '\0';

        *out_text = msg_start;
        if (out_text_len) *out_text_len = (size_t)(msg_end - msg_start);
        return 1;
    }

    return 0;
}

static void broadcast_line(ServerState* st, const char* line) {
    pthread_mutex_lock(&st->clients_mu);
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (st->clients[i].active) {
            (void)write_line(st->clients[i].sock, line);
        }
    }
    pthread_mutex_unlock(&st->clients_mu);
}

static void send_ai_envelope(ServerState* st,
                             const char* from_tag,
                             const char* tone,
                             const char* original,
                             size_t original_len) {
    // Serialize transform + broadcast.
    pthread_mutex_lock(&st->ai_mu);

    if (!original) {
        pthread_mutex_unlock(&st->ai_mu);
        return;
    }

    char orig_copy[MAX_LINE];
    if (original_len == 0) original_len = strlen(original);
    if (original_len >= sizeof(orig_copy)) original_len = sizeof(orig_copy) - 1;
    memcpy(orig_copy, original, original_len);
    orig_copy[original_len] = '\0';
    orig_copy[sizeof(orig_copy) - 1] = '\0';
    squash_newlines(orig_copy);

    // Don't send empty messages (can happen with malformed /tone commands)
    const char* trimmed = orig_copy;
    while (*trimmed && isspace((unsigned char)*trimmed)) trimmed++;
    if (*trimmed == '\0') {
        pthread_mutex_unlock(&st->ai_mu);
        return;
    }

    char prof[PY_AI_MAX_OUT];
    if (st->py_ok) {
        if (py_ai_synonym_rewrite(tone, trimmed, prof, sizeof(prof)) < 0) {
            snprintf(prof, sizeof(prof), "%s", orig_copy);
        }
    } else {
        snprintf(prof, sizeof(prof), "%s", orig_copy);
    }
    squash_newlines(prof);

    char bundle[BUNDLE_CAP];
    snprintf(bundle, sizeof(bundle), "%s | Original: %s | Synonyms: %s",
             from_tag, trimmed, prof);

    printf("%s\n", bundle);
    fflush(stdout);

    broadcast_line(st, bundle);
    pthread_mutex_unlock(&st->ai_mu);
}

typedef struct {
    ServerState* st;
    int client_idx;
} ClientThreadArgs;

static void remove_client(ServerState* st, int idx) {
    pthread_mutex_lock(&st->clients_mu);
    if (st->clients[idx].active) {
        shutdown(st->clients[idx].sock, SHUT_RDWR);
        close(st->clients[idx].sock);
        st->clients[idx].active = 0;
        st->clients[idx].name[0] = '\0';
    }
    pthread_mutex_unlock(&st->clients_mu);
}

static void* recv_from_client(void* arg) {
    ClientThreadArgs* a = (ClientThreadArgs*)arg;
    ServerState* st = a->st;
    int idx = a->client_idx;
    free(a);

    char line[MAX_LINE];

    for (;;) {
        int sock;
        char cname[MAX_USERNAME];
        pthread_mutex_lock(&st->clients_mu);
        sock = st->clients[idx].sock;
        strncpy(cname, st->clients[idx].name, sizeof(cname) - 1);
        cname[sizeof(cname) - 1] = '\0';
        pthread_mutex_unlock(&st->clients_mu);

        ssize_t r = read_line(sock, line, sizeof(line));
        if (r == 0) {
            printf("(%s disconnected.)\n", cname[0] ? cname : "Client");
            fflush(stdout);
            break;
        }
        if (r < 0) {
            perror("read_line");
            break;
        }
        if (strcmp(line, "/quit") == 0) {
            printf("(%s quit.)\n", cname[0] ? cname : "Client");
            fflush(stdout);
            break;
        }

        char from_tag[64];
        snprintf(from_tag, sizeof(from_tag), "From %s", cname[0] ? cname : "Client");
        char tone[32] = "synonyms";
        const char* msg_text = line;
        size_t msg_len = 0;
        if (!parse_tone_command(line, tone, sizeof(tone), &msg_text, &msg_len)) {
            msg_len = strlen(msg_text);
        }
        send_ai_envelope(st, from_tag, tone, msg_text, msg_len);
    }

    remove_client(st, idx);
    return NULL;
}

static int parse_port_or_default(const char* s, int def) {
    if (!s) return def;
    char* end = NULL;
    long p = strtol(s, &end, 10);
    if (!end || *end != '\0' || p <= 0 || p > 65535) return def;
    return (int)p;
}

int chat_server_main(int argc, char** argv) {
    int port = parse_port_or_default(argc >= 2 ? argv[1] : NULL, 5000);

    ServerState st;
    memset(&st, 0, sizeof(st));
    st.py_ok = (py_ai_init() == 0);
    if (!st.py_ok) {
        fprintf(stderr,
                "Warning: embedded Python AI failed to initialize. "
                "Install deps: pip install -r requirements.txt\n"
                "Synonyms will echo Original until AI works.\n");
    }
    st.shutting_down = 0;
    st.listen_fd = -1;
    pthread_mutex_init(&st.ai_mu, NULL);
    pthread_mutex_init(&st.clients_mu, NULL);

    st.listen_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (st.listen_fd < 0) {
        perror("socket");
        py_ai_shutdown();
        return 1;
    }

    int opt = 1;
    (void)setsockopt(st.listen_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons((uint16_t)port);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);

    if (bind(st.listen_fd, (struct sockaddr*)&addr, sizeof(addr)) < 0) {
        perror("bind");
        close(st.listen_fd);
        st.listen_fd = -1;
        py_ai_shutdown();
        return 1;
    }
    if (listen(st.listen_fd, MAX_CLIENTS) < 0) {
        perror("listen");
        close(st.listen_fd);
        st.listen_fd = -1;
        py_ai_shutdown();
        return 1;
    }

    printf("Server listening on port %d. Multiuser mode (up to %d clients).\n", port, MAX_CLIENTS);
    printf("Type messages to broadcast. Type /quit to stop the server.\n");
    printf("Server> ");
    fflush(stdout);

    // Thread: accept clients continuously
    // We'll accept in this main thread, and run server-stdin in another thread.

    // Server stdin thread
    pthread_t stdin_thread;

    // Create stdin thread
    if (pthread_create(&stdin_thread, NULL, stdin_loop, &st) != 0) {
        perror("pthread_create");
        close(st.listen_fd);
        st.listen_fd = -1;
        py_ai_shutdown();
        return 1;
    }

    // Accept loop
    while (!st.shutting_down) {
        struct sockaddr_in peer;
        socklen_t peer_len = sizeof(peer);
        int cs = accept(st.listen_fd, (struct sockaddr*)&peer, &peer_len);
        if (cs < 0) {
            if (st.shutting_down) break;
            if (errno == EBADF || errno == EINVAL) break;
            perror("accept");
            continue;
        }

        // Read username as first line (best-effort)
        char username[MAX_USERNAME];
        ssize_t r = read_line(cs, username, sizeof(username));
        if (r <= 0 || username[0] == '\0') snprintf(username, sizeof(username), "Client");

        // Find free slot
        int slot = -1;
        pthread_mutex_lock(&st.clients_mu);
        for (int i = 0; i < MAX_CLIENTS; i++) {
            if (!st.clients[i].active) {
                slot = i;
                st.clients[i].sock = cs;
                st.clients[i].active = 1;
                strncpy(st.clients[i].name, username, sizeof(st.clients[i].name) - 1);
                st.clients[i].name[sizeof(st.clients[i].name) - 1] = '\0';
                break;
            }
        }
        pthread_mutex_unlock(&st.clients_mu);

        if (slot < 0) {
            (void)write_line(cs, "Server full. Try again later.");
            close(cs);
            continue;
        }

        char greet[256];
        snprintf(greet, sizeof(greet),
                 "Connected as %s. Multiuser chat. Messages are rewritten using synonyms.",
                 username);
        (void)write_line(cs, greet);

        printf("\n(+ %s joined)\nServer> ", username);
        fflush(stdout);

        ClientThreadArgs* a = (ClientThreadArgs*)malloc(sizeof(ClientThreadArgs));
        a->st = &st;
        a->client_idx = slot;
        if (pthread_create(&st.clients[slot].thread, NULL, recv_from_client, a) != 0) {
            perror("pthread_create");
            remove_client(&st, slot);
            continue;
        }
    }

    // Shutdown
    if (st.listen_fd >= 0) {
        close(st.listen_fd);
        st.listen_fd = -1;
    }
    pthread_join(stdin_thread, NULL);

    pthread_mutex_lock(&st.clients_mu);
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (st.clients[i].active) {
            shutdown(st.clients[i].sock, SHUT_RDWR);
        }
    }
    pthread_mutex_unlock(&st.clients_mu);

    for (int i = 0; i < MAX_CLIENTS; i++) {
        pthread_mutex_lock(&st.clients_mu);
        int active = st.clients[i].active;
        pthread_mutex_unlock(&st.clients_mu);
        if (active) pthread_join(st.clients[i].thread, NULL);
        remove_client(&st, i);
    }

    py_ai_shutdown();
    pthread_mutex_destroy(&st.clients_mu);
    pthread_mutex_destroy(&st.ai_mu);
    printf("Server shutting down.\n");
    return 0;
}

// Server stdin loop: broadcast server operator messages.
void* stdin_loop(void* argp) {
    ServerState* st = (ServerState*)argp;
    char line[MAX_LINE];
    while (!st->shutting_down && fgets(line, sizeof(line), stdin)) {
        size_t n = strlen(line);
        while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r')) {
            line[n - 1] = '\0';
            n--;
        }

        if (strcmp(line, "/quit") == 0) {
            st->shutting_down = 1;
            broadcast_line(st, "/quit");
            // Unblock accept() in the main thread.
            if (st->listen_fd >= 0) {
                int fd = st->listen_fd;
                st->listen_fd = -1;
                close(fd);
            }
            break;
        }
        if (line[0] == '\0') {
            printf("Server> ");
            fflush(stdout);
            continue;
        }

        char tone[32] = "synonyms";
        const char* msg_text = line;
        size_t msg_len = 0;
        if (!parse_tone_command(line, tone, sizeof(tone), &msg_text, &msg_len)) {
            msg_len = strlen(msg_text);
        }
        send_ai_envelope(st, "Server", tone, msg_text, msg_len);

        printf("Server> ");
        fflush(stdout);
    }
    st->shutting_down = 1;
    return NULL;
}
