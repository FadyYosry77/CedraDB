#include "common/net.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <stdint.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static int send_all(int fd, const char *message, size_t length)
{
    size_t total = 0;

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
    while (used > 0 && (buffer[used - 1] == '\r' || buffer[used - 1] == '\n')) {
        buffer[used - 1] = '\0';
        used--;
    }

    return 1;
}

static int connect_to_host(const char *host, int port)
{
    int fd = -1;
    struct sockaddr_in address;

    if (host == 0 || port <= 0 || port > 65535) {
        return -1;
    }

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        return -1;
    }

    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, host, &address.sin_addr) != 1) {
        close(fd);
        return -1;
    }

    if (connect(fd, (struct sockaddr *)&address, sizeof(address)) < 0) {
        close(fd);
        return -1;
    }

    return fd;
}

static int send_request(int fd, const char *request)
{
    size_t request_length = 0;

    if (request == 0) {
        return 0;
    }

    request_length = strlen(request);
    if (!send_all(fd, request, request_length)) {
        return 0;
    }

    if (request_length == 0 || request[request_length - 1] != '\n') {
        if (!send_all(fd, "\n", 1)) {
            return 0;
        }
    }

    return 1;
}

int cedar_tcp_request(
    const char *host,
    int port,
    const char *request,
    char *response,
    size_t response_size)
{
    int fd = -1;

    if (host == 0 || request == 0 || response == 0 || response_size == 0 || port <= 0 || port > 65535) {
        return 1;
    }

    fd = connect_to_host(host, port);
    if (fd < 0) {
        return 1;
    }

    if (!send_request(fd, request) || !read_line(fd, response, response_size)) {
        close(fd);
        return 1;
    }

    close(fd);
    return 0;
}

int cedar_tcp_request_each_line(
    const char *host,
    int port,
    const char *request,
    CedarTcpLineCallback callback,
    void *ctx)
{
    int fd = -1;
    char line[4096];

    if (host == 0 || request == 0 || callback == 0 || port <= 0 || port > 65535) {
        return 1;
    }

    fd = connect_to_host(host, port);
    if (fd < 0) {
        return 1;
    }

    if (!send_request(fd, request)) {
        close(fd);
        return 1;
    }

    while (1) {
        if (!read_line(fd, line, sizeof(line))) {
            close(fd);
            return 1;
        }
        if (!callback(line, ctx)) {
            close(fd);
            return 1;
        }
        if (strcmp(line, "END") == 0) {
            break;
        }
    }

    close(fd);
    return 0;
}

int cedar_tcp_request_multiline(
    const char *host,
    int port,
    const char *request,
    const char *end_marker,
    char *response,
    size_t response_size)
{
    int fd = -1;
    size_t used = 0;
    char line[4096];

    if (host == 0 ||
        request == 0 ||
        end_marker == 0 ||
        response == 0 ||
        response_size == 0 ||
        port <= 0 ||
        port > 65535) {
        return 1;
    }

    response[0] = '\0';
    fd = connect_to_host(host, port);
    if (fd < 0) {
        return 1;
    }

    if (!send_request(fd, request)) {
        close(fd);
        return 1;
    }

    while (1) {
        size_t line_length = 0;

        if (!read_line(fd, line, sizeof(line))) {
            close(fd);
            return 1;
        }

        line_length = strlen(line);
        if (used + line_length + 2 > response_size) {
            close(fd);
            return 1;
        }

        memcpy(response + used, line, line_length);
        used += line_length;
        response[used] = '\n';
        used++;
        response[used] = '\0';

        if (strcmp(line, end_marker) == 0) {
            break;
        }
    }

    close(fd);
    return 0;
}
