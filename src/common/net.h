#ifndef CEDARDB_COMMON_NET_H
#define CEDARDB_COMMON_NET_H

#include <stddef.h>

typedef int (*CedarTcpLineCallback)(const char *line, void *ctx);

int cedar_tcp_request(
    const char *host,
    int port,
    const char *request,
    char *response,
    size_t response_size);

int cedar_tcp_request_each_line(
    const char *host,
    int port,
    const char *request,
    CedarTcpLineCallback callback,
    void *ctx);

int cedar_tcp_request_multiline(
    const char *host,
    int port,
    const char *request,
    const char *end_marker,
    char *response,
    size_t response_size);

#endif
