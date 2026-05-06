#include "common/net.h"
#include "common/protocol.h"
#include "coordinator/http_api.h"
#include "coordinator/metadata.h"
#include "coordinator/routing.h"
#include "shardflow/planner.h"

#include <arpa/inet.h>
#include <errno.h>
#include <limits.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define CEDAR_LINE_MAX 4096
#define CEDAR_MIGRATION_BUFFER_MAX 1048576
#define CEDAR_DEFAULT_SHARDS 8
#define CEDAR_DEFAULT_NODE_CAPACITY_BYTES 1000000000ull

struct coordinator_config {
    int port;
    int http_port;
    const char *nodes_path;
    const char *shards_path;
    int shard_count;
    size_t node_capacity_bytes;
};

typedef struct ParsedNodeStatus {
    char node_id[MAX_NODE_ID_LEN];
    int shard_count;
    size_t keys;
    size_t size_bytes;
    unsigned long long read_ops;
    unsigned long long write_ops;
    unsigned long long delete_ops;
    int sstables;
} ParsedNodeStatus;

typedef struct ShardStatusContext {
    int client_fd;
    ClusterNode *node;
} ShardStatusContext;

typedef struct RebalanceCollectionContext {
    ClusterMetadata *meta;
    ClusterNode *node;
    ShardPlacementInput *shards;
} RebalanceCollectionContext;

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

static int parse_shard_count(const char *value, int *shard_count)
{
    char *end = 0;
    long parsed = 0;

    if (value == 0 || shard_count == 0) {
        return 0;
    }

    errno = 0;
    parsed = strtol(value, &end, 10);
    if (errno != 0 || end == value || *end != '\0' || parsed <= 0 || parsed > INT_MAX) {
        return 0;
    }

    *shard_count = (int)parsed;
    return 1;
}

static int parse_size_bytes(const char *value, size_t *out)
{
    char *end = 0;
    unsigned long long parsed = 0;

    if (value == 0 || out == 0) {
        return 0;
    }

    errno = 0;
    parsed = strtoull(value, &end, 10);
    if (errno != 0 || end == value || *end != '\0' || parsed == 0) {
        return 0;
    }

    *out = (size_t)parsed;
    return 1;
}

static int parse_args(int argc, char **argv, struct coordinator_config *config)
{
    int i = 1;

    if (config == 0) {
        return 0;
    }

    config->port = 0;
    config->http_port = 0;
    config->nodes_path = 0;
    config->shards_path = 0;
    config->shard_count = CEDAR_DEFAULT_SHARDS;
    config->node_capacity_bytes = (size_t)CEDAR_DEFAULT_NODE_CAPACITY_BYTES;

    while (i < argc) {
        if (strcmp(argv[i], "--port") == 0 && i + 1 < argc) {
            if (!parse_port(argv[i + 1], &config->port)) {
                return 0;
            }
            i += 2;
        } else if (strcmp(argv[i], "--http-port") == 0 && i + 1 < argc) {
            if (!parse_port(argv[i + 1], &config->http_port)) {
                return 0;
            }
            i += 2;
        } else if (strcmp(argv[i], "--nodes") == 0 && i + 1 < argc) {
            config->nodes_path = argv[i + 1];
            i += 2;
        } else if (strcmp(argv[i], "--shards") == 0 && i + 1 < argc) {
            config->shards_path = argv[i + 1];
            i += 2;
        } else if (strcmp(argv[i], "--shard-count") == 0 && i + 1 < argc) {
            if (!parse_shard_count(argv[i + 1], &config->shard_count)) {
                return 0;
            }
            i += 2;
        } else if (strcmp(argv[i], "--node-capacity-bytes") == 0 && i + 1 < argc) {
            if (!parse_size_bytes(argv[i + 1], &config->node_capacity_bytes)) {
                return 0;
            }
            i += 2;
        } else {
            return 0;
        }
    }

    return config->port > 0 && config->nodes_path != 0 && config->shards_path != 0;
}

static void print_usage(const char *program)
{
    fprintf(stderr,
            "Usage: %s --port 9000 [--http-port 9100] --nodes ./nodes.conf --shards ./shards.conf [--shard-count 8] [--node-capacity-bytes 1000000000]\n",
            program);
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

static int send_response(int fd, const char *response)
{
    return send_all(fd, response) && send_all(fd, "\n");
}

static int read_line(int fd, char *buffer, size_t size)
{
    size_t used = 0;
    int too_long = 0;

    if (buffer == 0 || size == 0) {
        return -1;
    }

    while (1) {
        char ch = '\0';
        ssize_t received = recv(fd, &ch, 1, 0);
        if (received < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -1;
        }
        if (received == 0) {
            if (used == 0) {
                return 0;
            }
            break;
        }
        if (ch == '\n') {
            break;
        }
        if (used + 1 < size) {
            buffer[used] = ch;
            used++;
        } else {
            too_long = 1;
        }
    }

    buffer[used] = '\0';
    return too_long ? -2 : 1;
}

static char *skip_spaces(char *value)
{
    while (*value == ' ' || *value == '\t') {
        value++;
    }

    return value;
}

static char *take_token(char **cursor)
{
    char *token = 0;
    char *current = 0;

    if (cursor == 0 || *cursor == 0) {
        return 0;
    }

    current = skip_spaces(*cursor);
    if (*current == '\0') {
        *cursor = current;
        return 0;
    }

    token = current;
    while (*current != '\0' && *current != ' ' && *current != '\t') {
        current++;
    }

    if (*current != '\0') {
        *current = '\0';
        current++;
    }

    *cursor = current;
    return token;
}

static int create_server_socket(int port)
{
    int server_fd = -1;
    int reuse = 1;
    struct sockaddr_in address;

    server_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (server_fd < 0) {
        perror("socket");
        return -1;
    }

    if (setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse)) < 0) {
        perror("setsockopt");
        close(server_fd);
        return -1;
    }

    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, "127.0.0.1", &address.sin_addr) != 1) {
        fprintf(stderr, "ERROR invalid bind address\n");
        close(server_fd);
        return -1;
    }

    if (bind(server_fd, (struct sockaddr *)&address, sizeof(address)) < 0) {
        perror("bind");
        close(server_fd);
        return -1;
    }

    if (listen(server_fd, 8) < 0) {
        perror("listen");
        close(server_fd);
        return -1;
    }

    return server_fd;
}

static int append_node_to_response(
    const char *node_response,
    const ClusterNode *node,
    char *response,
    size_t response_size)
{
    int written = snprintf(response, response_size, "%s node=%s", node_response, node->node_id);
    return written > 0 && (size_t)written < response_size;
}

static int route_write_or_read(
    ClusterMetadata *meta,
    const char *node_command,
    char *cursor,
    char *response,
    size_t response_size)
{
    char request[CEDAR_LINE_MAX + 64];
    char node_response[CEDAR_LINE_MAX + 64];
    char *key = take_token(&cursor);
    char *value = 0;
    int shard_id = 0;
    ClusterNode *node = 0;
    int written = 0;

    if (key == 0 || !coordinator_route_key(meta, key, &shard_id, &node)) {
        snprintf(response, response_size, "ERROR invalid_command");
        return 1;
    }

    if (strcmp(node_command, CEDAR_CMD_NODE_PUT) == 0) {
        value = skip_spaces(cursor);
        if (*value == '\0') {
            snprintf(response, response_size, "ERROR invalid_command");
            return 1;
        }
        written = snprintf(request, sizeof(request), "%s %d %s %s", node_command, shard_id, key, value);
    } else {
        if (*skip_spaces(cursor) != '\0') {
            snprintf(response, response_size, "ERROR invalid_command");
            return 1;
        }
        written = snprintf(request, sizeof(request), "%s %d %s", node_command, shard_id, key);
    }

    if (written <= 0 || (size_t)written >= sizeof(request)) {
        snprintf(response, response_size, "ERROR invalid_command");
        return 1;
    }

    if (cedar_tcp_request(node->host, node->port, request, node_response, sizeof(node_response)) != 0) {
        node->healthy = 0;
        snprintf(response, response_size, "ERROR node_unreachable node=%s", node->node_id);
        return 1;
    }

    node->healthy = 1;
    if (!append_node_to_response(node_response, node, response, response_size)) {
        snprintf(response, response_size, "ERROR response_too_large node=%s", node->node_id);
    }

    return 1;
}

static int parse_node_status(const char *response, ParsedNodeStatus *out)
{
    if (response == 0 || out == 0) {
        return 0;
    }

    memset(out, 0, sizeof(*out));
    if (sscanf(response,
               "STATUS node=%63s shards=%d keys=%zu size_bytes=%zu read_ops=%llu write_ops=%llu delete_ops=%llu sstables=%d",
               out->node_id,
               &out->shard_count,
               &out->keys,
               &out->size_bytes,
               &out->read_ops,
               &out->write_ops,
               &out->delete_ops,
               &out->sstables) == 8) {
        return 1;
    }

    return sscanf(response,
                  "STATUS node=%63s shards=%d keys=%zu size_bytes=%zu read_ops=%llu write_ops=%llu delete_ops=%llu",
                  out->node_id,
                  &out->shard_count,
                  &out->keys,
                  &out->size_bytes,
                  &out->read_ops,
                  &out->write_ops,
                  &out->delete_ops) == 7;
}

static int send_cluster_status(int client_fd, ClusterMetadata *meta)
{
    int i = 0;

    if (!send_response(client_fd, "CLUSTER STATUS")) {
        return 0;
    }

    for (i = 0; i < meta->node_count; i++) {
        char node_response[CEDAR_LINE_MAX + 64];
        char line[CEDAR_LINE_MAX * 2];
        ClusterNode *node = &meta->nodes[i];

        if (cedar_tcp_request(node->host, node->port, CEDAR_CMD_STATUS, node_response, sizeof(node_response)) != 0) {
            node->healthy = 0;
            snprintf(line,
                     sizeof(line),
                     "node=%s host=%s port=%d healthy=false error=node_unreachable",
                     node->node_id,
                     node->host,
                     node->port);
        } else {
            ParsedNodeStatus status;
            node->healthy = 1;
            if (parse_node_status(node_response, &status)) {
                snprintf(line,
                         sizeof(line),
                         "node=%s host=%s port=%d healthy=true keys=%zu size_bytes=%zu read_ops=%llu write_ops=%llu delete_ops=%llu sstables=%d",
                         node->node_id,
                         node->host,
                         node->port,
                         status.keys,
                         status.size_bytes,
                         status.read_ops,
                         status.write_ops,
                         status.delete_ops,
                         status.sstables);
            } else {
                snprintf(line,
                         sizeof(line),
                         "node=%s host=%s port=%d healthy=true response=\"%s\"",
                         node->node_id,
                         node->host,
                         node->port,
                         node_response);
            }
        }

        if (!send_response(client_fd, line)) {
            return 0;
        }
    }

    return send_response(client_fd, "END");
}

static int send_cluster_shard_line(const char *node_line, void *ctx)
{
    ShardStatusContext *status_ctx = ctx;
    char line[CEDAR_LINE_MAX * 2];
    int written = 0;

    if (strcmp(node_line, "END") == 0 || strncmp(node_line, "SHARD STATUS", strlen("SHARD STATUS")) == 0) {
        return 1;
    }

    written = snprintf(line, sizeof(line), "node=%s %s owner=true", status_ctx->node->node_id, node_line);
    if (written <= 0 || (size_t)written >= sizeof(line)) {
        return 0;
    }

    return send_response(status_ctx->client_fd, line);
}

static int send_cluster_shards(int client_fd, ClusterMetadata *meta)
{
    int i = 0;

    if (!send_response(client_fd, "CLUSTER SHARDS")) {
        return 0;
    }

    for (i = 0; i < meta->node_count; i++) {
        ClusterNode *node = &meta->nodes[i];
        ShardStatusContext ctx;

        ctx.client_fd = client_fd;
        ctx.node = node;

        if (cedar_tcp_request_each_line(
                node->host,
                node->port,
                CEDAR_CMD_SHARD_STATUS,
                send_cluster_shard_line,
                &ctx) != 0) {
            char line[CEDAR_LINE_MAX];
            node->healthy = 0;
            snprintf(line, sizeof(line), "node=%s ERROR unreachable", node->node_id);
            if (!send_response(client_fd, line)) {
                return 0;
            }
        } else {
            node->healthy = 1;
        }
    }

    return send_response(client_fd, "END");
}

static int initialize_rebalance_inputs(
    ClusterMetadata *meta,
    ShardPlacementInput *shards,
    NodeCapacityInput *nodes,
    size_t node_capacity_bytes)
{
    int i = 0;

    for (i = 0; i < meta->shard_count; i++) {
        ClusterNode *owner = metadata_get_node_for_shard(meta, i);
        if (owner == 0) {
            return 0;
        }

        memset(&shards[i], 0, sizeof(shards[i]));
        shards[i].shard_id = i;
        snprintf(shards[i].current_node_id, sizeof(shards[i].current_node_id), "%s", owner->node_id);
    }

    for (i = 0; i < meta->node_count; i++) {
        memset(&nodes[i], 0, sizeof(nodes[i]));
        snprintf(nodes[i].node_id, sizeof(nodes[i].node_id), "%s", meta->nodes[i].node_id);
        nodes[i].capacity_bytes = node_capacity_bytes;
        nodes[i].healthy = 0;
    }

    return 1;
}

static int collect_owner_shard_line(const char *node_line, void *ctx)
{
    RebalanceCollectionContext *collection = ctx;
    int shard_id = 0;
    size_t key_count = 0;
    size_t size_bytes = 0;
    unsigned long long read_ops = 0;
    unsigned long long write_ops = 0;
    unsigned long long delete_ops = 0;
    ClusterNode *owner = 0;

    (void)key_count;

    if (strcmp(node_line, "END") == 0 || strncmp(node_line, "SHARD STATUS", strlen("SHARD STATUS")) == 0) {
        return 1;
    }

    if (sscanf(node_line,
               "shard=%d keys=%zu size_bytes=%zu read_ops=%llu write_ops=%llu delete_ops=%llu",
               &shard_id,
               &key_count,
               &size_bytes,
               &read_ops,
               &write_ops,
               &delete_ops) != 6 ||
        shard_id < 0 ||
        shard_id >= collection->meta->shard_count) {
        return 1;
    }

    owner = metadata_get_node_for_shard(collection->meta, shard_id);
    if (owner != 0 && strcmp(owner->node_id, collection->node->node_id) == 0) {
        collection->shards[shard_id].size_bytes = size_bytes;
        collection->shards[shard_id].read_ops = read_ops;
        collection->shards[shard_id].write_ops = write_ops;
        collection->shards[shard_id].delete_ops = delete_ops;
    }

    return 1;
}

static void mark_node_input_health(NodeCapacityInput *nodes, int node_count, const char *node_id, int healthy)
{
    int i = 0;

    for (i = 0; i < node_count; i++) {
        if (strcmp(nodes[i].node_id, node_id) == 0) {
            nodes[i].healthy = healthy;
            return;
        }
    }
}

static int collect_rebalance_inputs(
    ClusterMetadata *meta,
    ShardPlacementInput *shards,
    NodeCapacityInput *nodes)
{
    int i = 0;

    for (i = 0; i < meta->node_count; i++) {
        RebalanceCollectionContext ctx;
        ClusterNode *node = &meta->nodes[i];

        ctx.meta = meta;
        ctx.node = node;
        ctx.shards = shards;

        if (cedar_tcp_request_each_line(
                node->host,
                node->port,
                CEDAR_CMD_SHARD_STATUS,
                collect_owner_shard_line,
                &ctx) != 0) {
            node->healthy = 0;
            mark_node_input_health(nodes, meta->node_count, node->node_id, 0);
        } else {
            node->healthy = 1;
            mark_node_input_health(nodes, meta->node_count, node->node_id, 1);
        }
    }

    return 1;
}

static int send_rebalance_plan(int client_fd, ClusterMetadata *meta, size_t node_capacity_bytes)
{
    ShardPlacementInput *shards = 0;
    NodeCapacityInput *nodes = 0;
    ShardRebalancePlan plan;
    int i = 0;
    int rc = 0;
    char line[CEDAR_LINE_MAX];

    if (!send_response(client_fd, "REBALANCE PLAN")) {
        return 0;
    }

    shards = calloc((size_t)meta->shard_count, sizeof(*shards));
    nodes = calloc((size_t)meta->node_count, sizeof(*nodes));
    if (shards == 0 || nodes == 0) {
        free(shards);
        free(nodes);
        return send_response(client_fd, "ERROR insufficient_capacity") && send_response(client_fd, "END");
    }

    if (!initialize_rebalance_inputs(meta, shards, nodes, node_capacity_bytes) ||
        !collect_rebalance_inputs(meta, shards, nodes)) {
        free(shards);
        free(nodes);
        return send_response(client_fd, "ERROR insufficient_capacity") && send_response(client_fd, "END");
    }

    rc = shardflow_plan_rebalance(shards, meta->shard_count, nodes, meta->node_count, &plan);
    if (rc != 0) {
        free(shards);
        free(nodes);
        return send_response(client_fd, "ERROR insufficient_capacity") && send_response(client_fd, "END");
    }

    if (plan.migration_count == 0) {
        shardflow_plan_free(&plan);
        free(shards);
        free(nodes);
        return send_response(client_fd, "migrations=0") &&
               send_response(client_fd, "message=cluster_already_balanced") &&
               send_response(client_fd, "END");
    }

    snprintf(line, sizeof(line), "current_max_node_size_bytes=%zu", plan.current_max_node_size_bytes);
    if (!send_response(client_fd, line)) {
        shardflow_plan_free(&plan);
        free(shards);
        free(nodes);
        return 0;
    }

    snprintf(line, sizeof(line), "target_max_node_size_bytes=%zu", plan.target_max_node_size_bytes);
    if (!send_response(client_fd, line)) {
        shardflow_plan_free(&plan);
        free(shards);
        free(nodes);
        return 0;
    }

    snprintf(line, sizeof(line), "total_shards=%d", meta->shard_count);
    if (!send_response(client_fd, line)) {
        shardflow_plan_free(&plan);
        free(shards);
        free(nodes);
        return 0;
    }

    snprintf(line, sizeof(line), "total_nodes=%d", meta->node_count);
    if (!send_response(client_fd, line)) {
        shardflow_plan_free(&plan);
        free(shards);
        free(nodes);
        return 0;
    }

    snprintf(line, sizeof(line), "migrations=%d", plan.migration_count);
    if (!send_response(client_fd, line)) {
        shardflow_plan_free(&plan);
        free(shards);
        free(nodes);
        return 0;
    }

    for (i = 0; i < plan.migration_count; i++) {
        ShardMigration *migration = &plan.migrations[i];
        snprintf(line,
                 sizeof(line),
                 "move shard=%d from=%s to=%s size_bytes=%zu cost=%d",
                 migration->shard_id,
                 migration->from_node_id,
                 migration->to_node_id,
                 migration->size_bytes,
                 migration->cost);
        if (!send_response(client_fd, line)) {
            shardflow_plan_free(&plan);
            free(shards);
            free(nodes);
            return 0;
        }
    }

    snprintf(line, sizeof(line), "total_moved_bytes=%zu", plan.total_moved_bytes);
    if (!send_response(client_fd, line)) {
        shardflow_plan_free(&plan);
        free(shards);
        free(nodes);
        return 0;
    }

    snprintf(line,
             sizeof(line),
             "estimated_balance_improvement_percent=%d",
             plan.estimated_balance_improvement_percent);
    if (!send_response(client_fd, line)) {
        shardflow_plan_free(&plan);
        free(shards);
        free(nodes);
        return 0;
    }

    shardflow_plan_free(&plan);
    free(shards);
    free(nodes);
    return send_response(client_fd, "END");
}

static int append_text(char *buffer, size_t buffer_size, size_t *used, const char *text)
{
    size_t length = 0;

    if (buffer == 0 || used == 0 || text == 0) {
        return 0;
    }

    length = strlen(text);
    if (*used + length >= buffer_size) {
        return 0;
    }

    memcpy(buffer + *used, text, length);
    *used += length;
    buffer[*used] = '\0';
    return 1;
}

static int build_import_request_from_export(
    int shard_id,
    const char *export_response,
    char *import_request,
    size_t import_request_size,
    int *record_count)
{
    const char *cursor = export_response;
    size_t used = 0;
    char expected_header[128];
    int saw_header = 0;
    int saw_end = 0;
    int written = 0;

    if (export_response == 0 || import_request == 0 || record_count == 0) {
        return 0;
    }

    import_request[0] = '\0';
    *record_count = 0;

    written = snprintf(expected_header, sizeof(expected_header), "EXPORT_SHARD shard=%d", shard_id);
    if (written <= 0 || (size_t)written >= sizeof(expected_header)) {
        return 0;
    }

    written = snprintf(import_request, import_request_size, "IMPORT_SHARD %d\n", shard_id);
    if (written <= 0 || (size_t)written >= import_request_size) {
        return 0;
    }
    used = (size_t)written;

    while (*cursor != '\0') {
        char line[CEDAR_LINE_MAX];
        size_t line_length = 0;
        const char *line_end = strchr(cursor, '\n');

        if (line_end == 0) {
            return 0;
        }

        line_length = (size_t)(line_end - cursor);
        if (line_length >= sizeof(line)) {
            return 0;
        }

        memcpy(line, cursor, line_length);
        line[line_length] = '\0';
        cursor = line_end + 1;

        if (!saw_header) {
            if (strcmp(line, expected_header) != 0) {
                return 0;
            }
            saw_header = 1;
            continue;
        }

        if (strcmp(line, "END_EXPORT") == 0) {
            saw_end = 1;
            break;
        }

        if (strncmp(line, "PUT ", 4) != 0) {
            return 0;
        }

        if (!append_text(import_request, import_request_size, &used, line) ||
            !append_text(import_request, import_request_size, &used, "\n")) {
            return 0;
        }
        (*record_count)++;
    }

    return saw_header &&
           saw_end &&
           append_text(import_request, import_request_size, &used, "END_IMPORT\n");
}

static int send_apply_failure(
    int client_fd,
    const char *message,
    int shard_id,
    const char *node_label,
    const char *node_id)
{
    char line[CEDAR_LINE_MAX];

    snprintf(line, sizeof(line), "ERROR %s shard=%d %s=%s", message, shard_id, node_label, node_id);
    return send_response(client_fd, line) &&
           send_response(client_fd, "status=failed") &&
           send_response(client_fd, "END");
}

static int send_rebalance_apply(
    int client_fd,
    ClusterMetadata *meta,
    const char *shards_path,
    size_t node_capacity_bytes)
{
    ShardPlacementInput *shards = 0;
    NodeCapacityInput *nodes = 0;
    ShardRebalancePlan plan;
    char line[CEDAR_LINE_MAX];
    int i = 0;
    int rc = 0;

    if (!send_response(client_fd, "REBALANCE APPLY")) {
        return 0;
    }

    shards = calloc((size_t)meta->shard_count, sizeof(*shards));
    nodes = calloc((size_t)meta->node_count, sizeof(*nodes));
    if (shards == 0 || nodes == 0) {
        free(shards);
        free(nodes);
        return send_response(client_fd, "ERROR insufficient_capacity") &&
               send_response(client_fd, "status=failed") &&
               send_response(client_fd, "END");
    }

    if (!initialize_rebalance_inputs(meta, shards, nodes, node_capacity_bytes) ||
        !collect_rebalance_inputs(meta, shards, nodes)) {
        free(shards);
        free(nodes);
        return send_response(client_fd, "ERROR insufficient_capacity") &&
               send_response(client_fd, "status=failed") &&
               send_response(client_fd, "END");
    }

    rc = shardflow_plan_rebalance(shards, meta->shard_count, nodes, meta->node_count, &plan);
    free(shards);
    free(nodes);
    if (rc != 0) {
        return send_response(client_fd, "ERROR insufficient_capacity") &&
               send_response(client_fd, "status=failed") &&
               send_response(client_fd, "END");
    }

    if (plan.migration_count == 0) {
        shardflow_plan_free(&plan);
        return send_response(client_fd, "migrations=0") &&
               send_response(client_fd, "message=cluster_already_balanced") &&
               send_response(client_fd, "END");
    }

    snprintf(line, sizeof(line), "migrations=%d", plan.migration_count);
    if (!send_response(client_fd, line)) {
        shardflow_plan_free(&plan);
        return 0;
    }

    for (i = 0; i < plan.migration_count; i++) {
        ShardMigration *migration = &plan.migrations[i];
        ClusterNode *source = metadata_get_node_by_id(meta, migration->from_node_id);
        ClusterNode *target = metadata_get_node_by_id(meta, migration->to_node_id);
        char *export_response = 0;
        char *import_request = 0;
        char request[128];
        char import_response[CEDAR_LINE_MAX];
        char clear_response[CEDAR_LINE_MAX];
        int record_count = 0;

        snprintf(line,
                 sizeof(line),
                 "moving shard=%d from=%s to=%s",
                 migration->shard_id,
                 migration->from_node_id,
                 migration->to_node_id);
        if (!send_response(client_fd, line)) {
            shardflow_plan_free(&plan);
            return 0;
        }

        if (source == 0 || target == 0) {
            shardflow_plan_free(&plan);
            return send_apply_failure(client_fd, "metadata_error", migration->shard_id, "source", migration->from_node_id);
        }

        export_response = malloc(CEDAR_MIGRATION_BUFFER_MAX);
        import_request = malloc(CEDAR_MIGRATION_BUFFER_MAX);
        if (export_response == 0 || import_request == 0) {
            free(export_response);
            free(import_request);
            shardflow_plan_free(&plan);
            return send_apply_failure(client_fd, "allocation_failed", migration->shard_id, "source", source->node_id);
        }

        snprintf(request, sizeof(request), "EXPORT_SHARD %d", migration->shard_id);
        if (cedar_tcp_request_multiline(
                source->host,
                source->port,
                request,
                "END_EXPORT",
                export_response,
                CEDAR_MIGRATION_BUFFER_MAX) != 0 ||
            !build_import_request_from_export(
                migration->shard_id,
                export_response,
                import_request,
                CEDAR_MIGRATION_BUFFER_MAX,
                &record_count)) {
            free(export_response);
            free(import_request);
            shardflow_plan_free(&plan);
            return send_apply_failure(client_fd, "export_failed", migration->shard_id, "source", source->node_id);
        }

        snprintf(line,
                 sizeof(line),
                 "export shard=%d from=%s status=OK records=%d",
                 migration->shard_id,
                 source->node_id,
                 record_count);
        if (!send_response(client_fd, line)) {
            free(export_response);
            free(import_request);
            shardflow_plan_free(&plan);
            return 0;
        }

        if (cedar_tcp_request(
                target->host,
                target->port,
                import_request,
                import_response,
                sizeof(import_response)) != 0 ||
            strncmp(import_response, "OK imported", strlen("OK imported")) != 0) {
            free(export_response);
            free(import_request);
            shardflow_plan_free(&plan);
            return send_apply_failure(client_fd, "import_failed", migration->shard_id, "target", target->node_id);
        }

        snprintf(line,
                 sizeof(line),
                 "import shard=%d to=%s status=OK",
                 migration->shard_id,
                 target->node_id);
        if (!send_response(client_fd, line)) {
            free(export_response);
            free(import_request);
            shardflow_plan_free(&plan);
            return 0;
        }

        if (!metadata_set_shard_owner(meta, migration->shard_id, target->node_id) ||
            !metadata_save_shards(meta, shards_path)) {
            free(export_response);
            free(import_request);
            shardflow_plan_free(&plan);
            return send_apply_failure(client_fd, "metadata_failed", migration->shard_id, "target", target->node_id);
        }

        snprintf(line,
                 sizeof(line),
                 "metadata shard=%d owner=%s status=OK",
                 migration->shard_id,
                 target->node_id);
        if (!send_response(client_fd, line)) {
            free(export_response);
            free(import_request);
            shardflow_plan_free(&plan);
            return 0;
        }

        snprintf(request, sizeof(request), "CLEAR_SHARD %d", migration->shard_id);
        if (cedar_tcp_request(source->host, source->port, request, clear_response, sizeof(clear_response)) != 0 ||
            strncmp(clear_response, "OK cleared", strlen("OK cleared")) != 0) {
            snprintf(line,
                     sizeof(line),
                     "clear source shard=%d node=%s status=WARNING",
                     migration->shard_id,
                     source->node_id);
        } else {
            snprintf(line,
                     sizeof(line),
                     "clear source shard=%d node=%s status=OK",
                     migration->shard_id,
                     source->node_id);
        }

        free(export_response);
        free(import_request);

        if (!send_response(client_fd, line)) {
            shardflow_plan_free(&plan);
            return 0;
        }
    }

    snprintf(line, sizeof(line), "total_moved_bytes=%zu", plan.total_moved_bytes);
    if (!send_response(client_fd, line)) {
        shardflow_plan_free(&plan);
        return 0;
    }

    shardflow_plan_free(&plan);
    return send_response(client_fd, "status=complete") &&
           send_response(client_fd, "END");
}

static int handle_command(
    int client_fd,
    ClusterMetadata *meta,
    const char *shards_path,
    size_t node_capacity_bytes,
    char *line,
    char *response,
    size_t response_size)
{
    char *cursor = line;
    char *command = take_token(&cursor);

    if (command == 0) {
        snprintf(response, response_size, "ERROR invalid_command");
        return 1;
    }

    if (strcmp(command, CEDAR_CMD_PING) == 0) {
        if (*skip_spaces(cursor) != '\0') {
            snprintf(response, response_size, "ERROR invalid_command");
        } else {
            snprintf(response, response_size, "PONG coordinator");
        }
        return 1;
    }

    if (strcmp(command, CEDAR_CMD_PUT) == 0) {
        return route_write_or_read(meta, CEDAR_CMD_NODE_PUT, cursor, response, response_size);
    }

    if (strcmp(command, CEDAR_CMD_GET) == 0) {
        return route_write_or_read(meta, CEDAR_CMD_NODE_GET, cursor, response, response_size);
    }

    if (strcmp(command, CEDAR_CMD_DEL) == 0) {
        return route_write_or_read(meta, CEDAR_CMD_NODE_DEL, cursor, response, response_size);
    }

    if (strcmp(command, "CLUSTER") == 0) {
        char *subcommand = take_token(&cursor);
        if (subcommand == 0 || *skip_spaces(cursor) != '\0') {
            snprintf(response, response_size, "ERROR invalid_command");
            return 1;
        }

        if (strcmp(subcommand, "STATUS") == 0) {
            if (!send_cluster_status(client_fd, meta)) {
                return 0;
            }
            response[0] = '\0';
            return 1;
        }

        if (strcmp(subcommand, "SHARDS") == 0) {
            if (!send_cluster_shards(client_fd, meta)) {
                return 0;
            }
            response[0] = '\0';
            return 1;
        }

        snprintf(response, response_size, "ERROR invalid_command");
        return 1;
    }

    if (strcmp(command, "REBALANCE") == 0) {
        char *subcommand = take_token(&cursor);
        if (subcommand == 0 || *skip_spaces(cursor) != '\0') {
            snprintf(response, response_size, "ERROR invalid_command");
            return 1;
        }

        if (strcmp(subcommand, "PLAN") == 0) {
            if (!send_rebalance_plan(client_fd, meta, node_capacity_bytes)) {
                return 0;
            }
            response[0] = '\0';
            return 1;
        }

        if (strcmp(subcommand, "APPLY") == 0) {
            if (!send_rebalance_apply(client_fd, meta, shards_path, node_capacity_bytes)) {
                return 0;
            }
            response[0] = '\0';
            return 1;
        }

        snprintf(response, response_size, "ERROR invalid_command");
        return 1;
    }

    if (strcmp(command, CEDAR_CMD_EXIT) == 0) {
        if (*skip_spaces(cursor) != '\0') {
            snprintf(response, response_size, "ERROR invalid_command");
            return 1;
        }
        snprintf(response, response_size, "OK goodbye");
        return 0;
    }

    snprintf(response, response_size, "ERROR invalid_command");
    return 1;
}

static void serve_client(
    int client_fd,
    ClusterMetadata *meta,
    const char *shards_path,
    size_t node_capacity_bytes)
{
    char line[CEDAR_LINE_MAX];
    char response[CEDAR_LINE_MAX + 128];
    int keep_client_open = 1;

    while (keep_client_open) {
        int status = read_line(client_fd, line, sizeof(line));
        if (status == 0 || status == -1) {
            break;
        }
        if (status == -2) {
            if (!send_response(client_fd, "ERROR invalid_command")) {
                break;
            }
            continue;
        }

        trim_line(line);
        response[0] = '\0';
        keep_client_open = handle_command(
            client_fd,
            meta,
            shards_path,
            node_capacity_bytes,
            line,
            response,
            sizeof(response));
        if (response[0] != '\0' && !send_response(client_fd, response)) {
            break;
        }
    }
}

int main(int argc, char **argv)
{
    struct coordinator_config config;
    ClusterMetadata meta;
    HttpApiContext http_ctx;
    pthread_t http_thread;
    int http_thread_started = 0;
    int server_fd = -1;

    signal(SIGPIPE, SIG_IGN);

    if (!parse_args(argc, argv, &config)) {
        print_usage(argv[0]);
        return 1;
    }

    if (!metadata_load_nodes(&meta, config.nodes_path) ||
        !metadata_load_shards(&meta, config.shards_path, config.shard_count)) {
        fprintf(stderr, "ERROR could not load cluster metadata\n");
        metadata_free(&meta);
        return 1;
    }

    server_fd = create_server_socket(config.port);
    if (server_fd < 0) {
        metadata_free(&meta);
        return 1;
    }

    printf("CedarDB coordinator\n");
    printf("port: %d\n", config.port);
    if (config.http_port > 0) {
        printf("http_port: %d\n", config.http_port);
    }
    printf("nodes: %s\n", config.nodes_path);
    printf("shards: %s\n", config.shards_path);
    printf("shard_count: %d\n", config.shard_count);
    printf("listening: 127.0.0.1:%d\n", config.port);
    fflush(stdout);

    if (config.http_port > 0) {
        http_ctx.http_port = config.http_port;
        http_ctx.tcp_port = config.port;
        http_ctx.shard_count = meta.shard_count;
        http_ctx.node_count = meta.node_count;
        if (pthread_create(&http_thread, 0, http_api_thread_main, &http_ctx) != 0) {
            fprintf(stderr, "ERROR could not start HTTP API server\n");
            close(server_fd);
            metadata_free(&meta);
            return 1;
        }
        pthread_detach(http_thread);
        http_thread_started = 1;
    }
    (void)http_thread_started;

    while (1) {
        int client_fd = accept(server_fd, 0, 0);
        if (client_fd < 0) {
            if (errno == EINTR) {
                continue;
            }
            perror("accept");
            break;
        }

        serve_client(client_fd, &meta, config.shards_path, config.node_capacity_bytes);
        close(client_fd);
    }

    close(server_fd);
    metadata_free(&meta);
    return 1;
}
