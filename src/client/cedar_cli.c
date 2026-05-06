#include "common/protocol.h"

#include <arpa/inet.h>
#include <errno.h>
#include <limits.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define CEDAR_LINE_MAX 4096

struct cli_config {
    const char *host;
    int port;
};

static int parse_port(const char *value, int *port)
{
    char *end = 0;
    long parsed = 0;

    if (value == 0 || port == 0) {
        return 0;
    }

    errno = 0;
    parsed = strtol(value, &end, 10);
    if (errno != 0 || end == value || *end != '\0' || parsed <= 0 || parsed > 65535) {
        return 0;
    }

    *port = (int)parsed;
    return 1;
}

static int parse_args(int argc, char **argv, struct cli_config *config)
{
    int i = 1;

    if (config == 0) {
        return 0;
    }

    config->host = 0;
    config->port = 0;

    while (i < argc) {
        if (strcmp(argv[i], "--host") == 0 && i + 1 < argc) {
            config->host = argv[i + 1];
            i += 2;
        } else if (strcmp(argv[i], "--port") == 0 && i + 1 < argc) {
            if (!parse_port(argv[i + 1], &config->port)) {
                return 0;
            }
            i += 2;
        } else {
            return 0;
        }
    }

    return config->host != 0 && config->port > 0;
}

static void print_usage(const char *program)
{
    fprintf(stderr, "Usage: %s --host 127.0.0.1 --port 7001\n", program);
}

static void trim_line(char *line)
{
    size_t length = strlen(line);

    while (length > 0 && (line[length - 1] == '\n' || line[length - 1] == '\r')) {
        line[length - 1] = '\0';
        length--;
    }
}

static int send_all(int fd, const char *message)
{
    size_t total = 0;
    size_t length = strlen(message);

    while (total < length) {
        ssize_t sent = send(fd, message + total, length - total, 0);
        if (sent < 0) {
            if (errno == EINTR) {
                continue;
            }
            return 0;
        }
        if (sent == 0) {
            return 0;
        }
        total += (size_t)sent;
    }

    return 1;
}

static int send_line(int fd, const char *line)
{
    return send_all(fd, line) && send_all(fd, "\n");
}

static int read_line(int fd, char *buffer, size_t size)
{
    size_t used = 0;

    if (buffer == 0 || size == 0) {
        return 0;
    }

    while (1) {
        char ch = '\0';
        ssize_t received = recv(fd, &ch, 1, 0);
        if (received < 0) {
            if (errno == EINTR) {
                continue;
            }
            return 0;
        }
        if (received == 0) {
            return 0;
        }

        if (ch == '\n') {
            break;
        }

        if (used + 1 < size) {
            buffer[used] = ch;
            used++;
        }
    }

    buffer[used] = '\0';
    trim_line(buffer);
    return 1;
}

static int connect_to_server(const struct cli_config *config)
{
    int fd = -1;
    struct sockaddr_in address;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        perror("socket");
        return -1;
    }

    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_port = htons((uint16_t)config->port);
    if (inet_pton(AF_INET, config->host, &address.sin_addr) != 1) {
        fprintf(stderr, "ERROR invalid host: %s\n", config->host);
        close(fd);
        return -1;
    }

    if (connect(fd, (struct sockaddr *)&address, sizeof(address)) < 0) {
        fprintf(stderr, "ERROR could not connect to %s:%d: %s\n",
                config->host,
                config->port,
                strerror(errno));
        close(fd);
        return -1;
    }

    return fd;
}

static int is_exit_command(const char *line)
{
    const char *cursor = line;

    while (*cursor == ' ' || *cursor == '\t') {
        cursor++;
    }

    if (strncmp(cursor, CEDAR_CMD_EXIT, strlen(CEDAR_CMD_EXIT)) != 0) {
        return 0;
    }

    cursor += strlen(CEDAR_CMD_EXIT);
    while (*cursor == ' ' || *cursor == '\t') {
        cursor++;
    }

    return *cursor == '\0';
}

static int print_response(int fd)
{
    char response[CEDAR_LINE_MAX + 32];

    if (!read_line(fd, response, sizeof(response))) {
        fprintf(stderr, "ERROR connection closed by server\n");
        return 0;
    }

    printf("%s\n", response);
    if (strcmp(response, "CLUSTER STATUS") != 0 &&
        strcmp(response, "CLUSTER SHARDS") != 0 &&
        strncmp(response, "SHARD STATUS", strlen("SHARD STATUS")) != 0 &&
        strncmp(response, "DEBUG GET PATH", strlen("DEBUG GET PATH")) != 0 &&
        strncmp(response, "REBALANCE PLAN", strlen("REBALANCE PLAN")) != 0 &&
        strncmp(response, "REBALANCE APPLY", strlen("REBALANCE APPLY")) != 0) {
        return 1;
    }

    while (1) {
        if (!read_line(fd, response, sizeof(response))) {
            fprintf(stderr, "ERROR connection closed by server\n");
            return 0;
        }

        printf("%s\n", response);
        if (strcmp(response, "END") == 0) {
            break;
        }
    }

    return 1;
}

int main(int argc, char **argv)
{
    struct cli_config config;
    int fd = -1;
    char line[CEDAR_LINE_MAX];

    signal(SIGPIPE, SIG_IGN);

    if (!parse_args(argc, argv, &config)) {
        print_usage(argv[0]);
        return 1;
    }

    fd = connect_to_server(&config);
    if (fd < 0) {
        return 1;
    }

    printf("Connected to %s:%d\n", config.host, config.port);

    while (1) {
        printf("cedar> ");
        fflush(stdout);

        if (fgets(line, sizeof(line), stdin) == 0) {
            break;
        }

        trim_line(line);
        if (!send_line(fd, line)) {
            fprintf(stderr, "ERROR failed to send command\n");
            close(fd);
            return 1;
        }

        if (!print_response(fd)) {
            close(fd);
            return 1;
        }

        if (is_exit_command(line)) {
            break;
        }
    }

    close(fd);
    return 0;
}
