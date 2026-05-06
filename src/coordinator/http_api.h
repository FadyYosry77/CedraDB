#ifndef CEDARDB_COORDINATOR_HTTP_API_H
#define CEDARDB_COORDINATOR_HTTP_API_H

typedef struct HttpApiContext {
    int http_port;
    int tcp_port;
    int shard_count;
    int node_count;
} HttpApiContext;

void *http_api_thread_main(void *arg);

#endif
