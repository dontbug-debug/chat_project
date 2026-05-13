#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int chat_server_main(int argc, char** argv);
int chat_client_main(int argc, char** argv);

static void usage(const char* prog) {
    fprintf(stderr,
            "Usage:\n"
            "  %s server [port]\n"
            "  %s client <server_ip> <port> <username>\n",
            prog,
            prog);
}

int main(int argc, char** argv) {
    if (argc < 2) {
        usage(argv[0]);
        return 1;
    }

    if (strcmp(argv[1], "server") == 0) {
        const char* port = (argc >= 3) ? argv[2] : "5000";
        char* av[3];
        av[0] = argv[0];
        av[1] = (char*)port;
        av[2] = NULL;
        return chat_server_main(2, av);
    }

    if (strcmp(argv[1], "client") == 0) {
        if (argc < 6) {
            usage(argv[0]);
            return 1;
        }
        char* av[5];
        av[0] = "chat_client";
        av[1] = argv[2];
        av[2] = argv[3];
        av[3] = argv[4];
        av[4] = NULL;
        return chat_client_main(4, av);
    }

    usage(argv[0]);
    return 1;
}
