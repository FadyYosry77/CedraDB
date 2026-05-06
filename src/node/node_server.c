#include "common/protocol.h"
#include "node/shard.h"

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
#define CEDAR_DEFAULT_SHARDS 8
#define CEDAR_DEFAULT_FLUSH_THRESHOLD 1000

struct node_config {
    const char *id;
    int port;
    const char *data_path;
    int shard_count;
    size_t flush_threshold;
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

static int parse_size_value(const char *value, size_t *out)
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

static int parse_args(int argc, char **argv, struct node_config *config)
{
    int i = 1;

    if (config == 0) {
        return 0;
    }

    config->id = 0;
    config->port = 0;
    config->data_path = 0;
    config->shard_count = CEDAR_DEFAULT_SHARDS;
    config->flush_threshold = CEDAR_DEFAULT_FLUSH_THRESHOLD;

    while (i < argc) {
        if (strcmp(argv[i], "--id") == 0 && i + 1 < argc) {
            config->id = argv[i + 1];
            i += 2;
        } else if (strcmp(argv[i], "--port") == 0 && i + 1 < argc) {
            if (!parse_port(argv[i + 1], &config->port)) {
                return 0;
            }
            i += 2;
        } else if (strcmp(argv[i], "--data") == 0 && i + 1 < argc) {
            config->data_path = argv[i + 1];
            i += 2;
        } else if (strcmp(argv[i], "--shards") == 0 && i + 1 < argc) {
            if (!parse_shard_count(argv[i + 1], &config->shard_count)) {
                return 0;
            }
            i += 2;
        } else if (strcmp(argv[i], "--flush-threshold") == 0 && i + 1 < argc) {
            if (!parse_size_value(argv[i + 1], &config->flush_threshold)) {
                return 0;
            }
            i += 2;
        } else {
            return 0;
        }
    }

    return config->id != 0 && config->port > 0 && config->data_path != 0;
}

static void print_usage(const char *program)
{
    fprintf(stderr,
            "Usage: %s --id node1 --port 7001 --data ./data/node1 [--shards 8] [--flush-threshold 1000]\n",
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

static int send_shard_status(int fd, ShardManager *manager, const char *node_id)
{
    int i = 0;
    char line[CEDAR_LINE_MAX];

    if (snprintf(line, sizeof(line), "SHARD STATUS node=%s", node_id) <= 0 || !send_response(fd, line)) {
        return 0;
    }

    for (i = 0; i < manager->shard_count; i++) {
        ShardMetrics metrics;
        Shard *shard = shard_manager_get_by_id(manager, i);
        int written = 0;

        if (shard == 0 || !shard_get_metrics(shard, &metrics)) {
            return 0;
        }

        written = snprintf(line,
                           sizeof(line),
                           "shard=%d keys=%zu size_bytes=%zu read_ops=%llu write_ops=%llu delete_ops=%llu sstables=%zu bloom_filters=%zu indexes=%zu memtable_entries=%zu",
                           metrics.shard_id,
                           metrics.key_count,
                           metrics.estimated_size_bytes,
                           metrics.read_ops,
                           metrics.write_ops,
                           metrics.delete_ops,
                           shard_sstable_count(shard),
                           shard_bloom_filter_count(shard),
                           shard_index_count(shard),
                           shard_memtable_entries(shard));
        if (written <= 0 || (size_t)written >= sizeof(line) || !send_response(fd, line)) {
            return 0;
        }
    }

    return send_response(fd, "END");
}

typedef struct ExportContext {
    int fd;
    int ok;
} ExportContext;

static int send_export_record(const char *key, const char *value, void *ctx)
{
    ExportContext *export_ctx = ctx;
    char line[CEDAR_LINE_MAX];
    int written = 0;

    written = snprintf(line,
                       sizeof(line),
                       "PUT %zu %zu %s %s",
                       strlen(key),
                       strlen(value),
                       key,
                       value);
    if (written <= 0 || (size_t)written >= sizeof(line) || !send_response(export_ctx->fd, line)) {
        export_ctx->ok = 0;
        return 0;
    }

    return 1;
}

static int send_export_shard(int fd, Shard *shard)
{
    char line[CEDAR_LINE_MAX];
    ExportContext ctx;
    int written = 0;

    written = snprintf(line, sizeof(line), "EXPORT_SHARD shard=%d", shard->shard_id);
    if (written <= 0 || (size_t)written >= sizeof(line) || !send_response(fd, line)) {
        return 0;
    }

    ctx.fd = fd;
    ctx.ok = 1;
    if (!shard_snapshot_foreach(shard, send_export_record, &ctx) || !ctx.ok) {
        return 0;
    }

    return send_response(fd, "END_EXPORT");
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
    if (too_long) {
        return -2;
    }

    return 1;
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

static int parse_nonnegative_int(const char *value, int *out)
{
    char *end = 0;
    long parsed = 0;

    if (value == 0 || out == 0) {
        return 0;
    }

    errno = 0;
    parsed = strtol(value, &end, 10);
    if (errno != 0 || end == value || *end != '\0' || parsed < 0 || parsed > INT_MAX) {
        return 0;
    }

    *out = (int)parsed;
    return 1;
}

static int parse_import_put_record(char *line, char **out_key, char **out_value)
{
    char *cursor = line;
    char *command = take_token(&cursor);
    char *key_len_token = take_token(&cursor);
    char *value_len_token = take_token(&cursor);
    char *key = 0;
    char *value = 0;
    size_t key_length = 0;
    size_t value_length = 0;
    char *end = 0;

    if (command == 0 ||
        strcmp(command, CEDAR_CMD_PUT) != 0 ||
        key_len_token == 0 ||
        value_len_token == 0) {
        return 0;
    }

    errno = 0;
    key_length = (size_t)strtoull(key_len_token, &end, 10);
    if (errno != 0 || end == key_len_token || *end != '\0' || key_length == 0) {
        return 0;
    }

    errno = 0;
    value_length = (size_t)strtoull(value_len_token, &end, 10);
    if (errno != 0 || end == value_len_token || *end != '\0') {
        return 0;
    }

    key = skip_spaces(cursor);
    if (strlen(key) != key_length + 1 + value_length || key[key_length] != ' ') {
        return 0;
    }

    key[key_length] = '\0';
    value = key + key_length + 1;

    *out_key = key;
    *out_value = value;
    return 1;
}

static int receive_import_shard(int client_fd, Shard *shard, char *response, size_t response_size)
{
    char line[CEDAR_LINE_MAX];
    size_t imported = 0;

    if (!shard_clear(shard)) {
        snprintf(response, response_size, "ERROR import_failed shard=%d", shard->shard_id);
        return 1;
    }

    while (1) {
        int status = read_line(client_fd, line, sizeof(line));
        char *key = 0;
        char *value = 0;

        if (status <= 0) {
            snprintf(response, response_size, "ERROR import_failed shard=%d", shard->shard_id);
            return 1;
        }
        if (status == -2) {
            snprintf(response, response_size, "ERROR import_failed shard=%d", shard->shard_id);
            return 1;
        }

        trim_line(line);
        if (strcmp(line, "END_IMPORT") == 0) {
            break;
        }

        if (!parse_import_put_record(line, &key, &value) || !shard_put(shard, key, value)) {
            snprintf(response, response_size, "ERROR import_failed shard=%d", shard->shard_id);
            return 1;
        }
        imported++;
    }

    snprintf(response, response_size, "OK imported shard=%d keys=%zu", shard->shard_id, imported);
    return 1;
}

static int handle_command(
    int client_fd,
    ShardManager *manager,
    const char *node_id,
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
            return 1;
        }
        snprintf(response, response_size, "%s", CEDAR_RESP_PONG);
        return 1;
    }

    if (strcmp(command, CEDAR_CMD_STATUS) == 0) {
        ShardMetrics totals;
        if (*skip_spaces(cursor) != '\0') {
            snprintf(response, response_size, "ERROR invalid_command");
            return 1;
        }
        if (!shard_manager_get_total_metrics(manager, &totals)) {
            snprintf(response, response_size, "ERROR storage_error");
            return 1;
        }
        snprintf(response,
                 response_size,
                 "STATUS node=%s shards=%d keys=%zu size_bytes=%zu read_ops=%llu write_ops=%llu delete_ops=%llu sstables=%d",
                 node_id,
                 manager->shard_count,
                 totals.key_count,
                 totals.estimated_size_bytes,
                 totals.read_ops,
                 totals.write_ops,
                 totals.delete_ops,
                 shard_manager_total_sstables(manager));
        return 1;
    }

    if (strcmp(command, CEDAR_CMD_DEBUG_GET_PATH) == 0) {
        char *key = take_token(&cursor);
        Shard *shard = 0;
        ShardDebugGetPath debug;
        char line_out[CEDAR_LINE_MAX];
        int written = 0;

        if (key == 0 || *skip_spaces(cursor) != '\0') {
            snprintf(response, response_size, "ERROR invalid_command");
            return 1;
        }

        shard = shard_manager_get_for_key(manager, key);
        if (shard == 0 || !shard_debug_get_path(shard, key, &debug)) {
            snprintf(response, response_size, "ERROR storage_error");
            return 1;
        }

        if (!send_response(client_fd, "DEBUG GET PATH")) {
            return 0;
        }
        written = snprintf(line_out, sizeof(line_out), "shard=%d", debug.shard_id);
        if (written <= 0 || (size_t)written >= sizeof(line_out) || !send_response(client_fd, line_out)) {
            return 0;
        }
        written = snprintf(line_out,
                           sizeof(line_out),
                           "memtable=%s",
                           debug.memtable_found ? (debug.memtable_tombstone ? "tombstone" : "hit") : "miss");
        if (written <= 0 || (size_t)written >= sizeof(line_out) || !send_response(client_fd, line_out)) {
            return 0;
        }
        written = snprintf(line_out,
                           sizeof(line_out),
                           "sstables_checked=%d",
                           debug.sstables_checked);
        if (written <= 0 || (size_t)written >= sizeof(line_out) || !send_response(client_fd, line_out)) {
            return 0;
        }
        written = snprintf(line_out,
                           sizeof(line_out),
                           "sstables_skipped_by_bloom=%d",
                           debug.sstables_skipped_by_bloom);
        if (written <= 0 || (size_t)written >= sizeof(line_out) || !send_response(client_fd, line_out)) {
            return 0;
        }
        written = snprintf(line_out, sizeof(line_out), "index_seeks=%d", debug.index_seeks);
        if (written <= 0 || (size_t)written >= sizeof(line_out) || !send_response(client_fd, line_out)) {
            return 0;
        }
        written = snprintf(line_out,
                           sizeof(line_out),
                           "result=%s",
                           debug.result_found ? "found" : "not_found");
        if (written <= 0 || (size_t)written >= sizeof(line_out) || !send_response(client_fd, line_out)) {
            return 0;
        }
        if (!send_response(client_fd, "END")) {
            return 0;
        }
        response[0] = '\0';
        return 1;
    }

    if (strcmp(command, CEDAR_CMD_SHARD_STATUS) == 0) {
        if (*skip_spaces(cursor) != '\0') {
            snprintf(response, response_size, "ERROR invalid_command");
            return 1;
        }
        if (!send_shard_status(client_fd, manager, node_id)) {
            return 0;
        }
        response[0] = '\0';
        return 1;
    }

    if (strcmp(command, CEDAR_CMD_EXPORT_SHARD) == 0) {
        int shard_id = 0;
        char *shard_token = take_token(&cursor);
        Shard *shard = 0;

        if (!parse_nonnegative_int(shard_token, &shard_id) || *skip_spaces(cursor) != '\0') {
            snprintf(response, response_size, "ERROR invalid_shard");
            return 1;
        }

        shard = shard_manager_get_by_id(manager, shard_id);
        if (shard == 0) {
            snprintf(response, response_size, "ERROR invalid_shard");
            return 1;
        }

        if (!send_export_shard(client_fd, shard)) {
            return 0;
        }
        response[0] = '\0';
        return 1;
    }

    if (strcmp(command, CEDAR_CMD_IMPORT_SHARD) == 0) {
        int shard_id = 0;
        char *shard_token = take_token(&cursor);
        Shard *shard = 0;

        if (!parse_nonnegative_int(shard_token, &shard_id) || *skip_spaces(cursor) != '\0') {
            snprintf(response, response_size, "ERROR invalid_shard");
            return 1;
        }

        shard = shard_manager_get_by_id(manager, shard_id);
        if (shard == 0) {
            snprintf(response, response_size, "ERROR invalid_shard");
            return 1;
        }

        return receive_import_shard(client_fd, shard, response, response_size);
    }

    if (strcmp(command, CEDAR_CMD_CLEAR_SHARD) == 0) {
        int shard_id = 0;
        char *shard_token = take_token(&cursor);
        Shard *shard = 0;

        if (!parse_nonnegative_int(shard_token, &shard_id) || *skip_spaces(cursor) != '\0') {
            snprintf(response, response_size, "ERROR invalid_shard");
            return 1;
        }

        shard = shard_manager_get_by_id(manager, shard_id);
        if (shard == 0) {
            snprintf(response, response_size, "ERROR invalid_shard");
            return 1;
        }

        if (!shard_clear(shard)) {
            snprintf(response, response_size, "ERROR clear_failed shard=%d", shard_id);
            return 1;
        }

        snprintf(response, response_size, "OK cleared shard=%d", shard_id);
        return 1;
    }

    if (strcmp(command, CEDAR_CMD_COMPACT_SHARD) == 0) {
        int shard_id = 0;
        int old_sstables = 0;
        int new_sstables = 0;
        char *shard_token = take_token(&cursor);
        Shard *shard = 0;

        if (!parse_nonnegative_int(shard_token, &shard_id) || *skip_spaces(cursor) != '\0') {
            snprintf(response, response_size, "ERROR invalid_shard");
            return 1;
        }

        shard = shard_manager_get_by_id(manager, shard_id);
        if (shard == 0) {
            snprintf(response, response_size, "ERROR invalid_shard");
            return 1;
        }

        if (!shard_compact(shard, &old_sstables, &new_sstables)) {
            snprintf(response, response_size, "ERROR compact_failed shard=%d", shard_id);
            return 1;
        }

        snprintf(response,
                 response_size,
                 "OK compacted shard=%d old_sstables=%d new_sstables=%d",
                 shard_id,
                 old_sstables,
                 new_sstables);
        return 1;
    }

    if (strcmp(command, CEDAR_CMD_NODE_PUT) == 0) {
        int shard_id = 0;
        char *shard_token = take_token(&cursor);
        char *key = take_token(&cursor);
        char *value = skip_spaces(cursor);
        Shard *shard = 0;

        if (!parse_nonnegative_int(shard_token, &shard_id)) {
            snprintf(response, response_size, "ERROR invalid_shard");
            return 1;
        }

        shard = shard_manager_get_by_id(manager, shard_id);
        if (shard == 0) {
            snprintf(response, response_size, "ERROR invalid_shard");
            return 1;
        }
        if (key == 0 || *value == '\0') {
            snprintf(response, response_size, "ERROR invalid_command");
            return 1;
        }
        if (!shard_put(shard, key, value)) {
            snprintf(response, response_size, "ERROR wal_append_failed");
            return 1;
        }

        snprintf(response, response_size, "%s shard=%d", CEDAR_RESP_OK, shard->shard_id);
        return 1;
    }

    if (strcmp(command, CEDAR_CMD_NODE_GET) == 0) {
        int shard_id = 0;
        const char *value = 0;
        char *shard_token = take_token(&cursor);
        char *key = take_token(&cursor);
        Shard *shard = 0;

        if (!parse_nonnegative_int(shard_token, &shard_id)) {
            snprintf(response, response_size, "ERROR invalid_shard");
            return 1;
        }

        shard = shard_manager_get_by_id(manager, shard_id);
        if (shard == 0) {
            snprintf(response, response_size, "ERROR invalid_shard");
            return 1;
        }
        if (key == 0 || *skip_spaces(cursor) != '\0') {
            snprintf(response, response_size, "ERROR invalid_command");
            return 1;
        }

        value = shard_get(shard, key);
        if (value == 0) {
            snprintf(response, response_size, "%s shard=%d", CEDAR_RESP_NOT_FOUND, shard->shard_id);
        } else {
            snprintf(response, response_size, "%s %s shard=%d", CEDAR_RESP_VALUE, value, shard->shard_id);
        }
        return 1;
    }

    if (strcmp(command, CEDAR_CMD_NODE_DEL) == 0) {
        int shard_id = 0;
        char *shard_token = take_token(&cursor);
        char *key = take_token(&cursor);
        Shard *shard = 0;

        if (!parse_nonnegative_int(shard_token, &shard_id)) {
            snprintf(response, response_size, "ERROR invalid_shard");
            return 1;
        }

        shard = shard_manager_get_by_id(manager, shard_id);
        if (shard == 0) {
            snprintf(response, response_size, "ERROR invalid_shard");
            return 1;
        }
        if (key == 0 || *skip_spaces(cursor) != '\0') {
            snprintf(response, response_size, "ERROR invalid_command");
            return 1;
        }
        if (!shard_del(shard, key)) {
            snprintf(response, response_size, "ERROR wal_append_failed");
            return 1;
        }

        snprintf(response, response_size, "%s shard=%d", CEDAR_RESP_OK, shard->shard_id);
        return 1;
    }

    if (strcmp(command, CEDAR_CMD_PUT) == 0) {
        char *key = take_token(&cursor);
        char *value = skip_spaces(cursor);
        Shard *shard = 0;
        if (key == 0 || *value == '\0') {
            snprintf(response, response_size, "ERROR invalid_command");
            return 1;
        }
        shard = shard_manager_get_for_key(manager, key);
        if (shard == 0 || !shard_put(shard, key, value)) {
            snprintf(response, response_size, "ERROR wal_append_failed");
            return 1;
        }
        snprintf(response, response_size, "%s shard=%d", CEDAR_RESP_OK, shard->shard_id);
        return 1;
    }

    if (strcmp(command, CEDAR_CMD_GET) == 0) {
        const char *value = 0;
        char *key = take_token(&cursor);
        Shard *shard = 0;
        if (key == 0 || *skip_spaces(cursor) != '\0') {
            snprintf(response, response_size, "ERROR invalid_command");
            return 1;
        }

        shard = shard_manager_get_for_key(manager, key);
        if (shard == 0) {
            snprintf(response, response_size, "ERROR storage_error");
            return 1;
        }

        value = shard_get(shard, key);
        if (value == 0) {
            snprintf(response, response_size, "%s shard=%d", CEDAR_RESP_NOT_FOUND, shard->shard_id);
        } else {
            snprintf(response, response_size, "%s %s shard=%d", CEDAR_RESP_VALUE, value, shard->shard_id);
        }
        return 1;
    }

    if (strcmp(command, CEDAR_CMD_DEL) == 0) {
        char *key = take_token(&cursor);
        Shard *shard = 0;
        if (key == 0 || *skip_spaces(cursor) != '\0') {
            snprintf(response, response_size, "ERROR invalid_command");
            return 1;
        }
        shard = shard_manager_get_for_key(manager, key);
        if (shard == 0 || !shard_del(shard, key)) {
            snprintf(response, response_size, "ERROR wal_append_failed");
            return 1;
        }
        snprintf(response, response_size, "%s shard=%d", CEDAR_RESP_OK, shard->shard_id);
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

static void serve_client(int client_fd, ShardManager *manager, const char *node_id)
{
    char line[CEDAR_LINE_MAX];
    char response[CEDAR_LINE_MAX + 32];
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
        keep_client_open = handle_command(client_fd, manager, node_id, line, response, sizeof(response));
        if (response[0] != '\0' && !send_response(client_fd, response)) {
            break;
        }
    }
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

int main(int argc, char **argv)
{
    struct node_config config;
    ShardManager manager;
    int server_fd = -1;

    signal(SIGPIPE, SIG_IGN);

    if (!parse_args(argc, argv, &config)) {
        print_usage(argv[0]);
        return 1;
    }

    if (!shard_manager_init_with_flush_threshold(&manager, config.shard_count, config.data_path, config.flush_threshold)) {
        fprintf(stderr, "ERROR could not initialize shards in %s\n", config.data_path);
        return 1;
    }

    server_fd = create_server_socket(config.port);
    if (server_fd < 0) {
        shard_manager_free(&manager);
        return 1;
    }

    printf("CedarDB node\n");
    printf("node_id: %s\n", config.id);
    printf("port: %d\n", config.port);
    printf("data_path: %s\n", config.data_path);
    printf("shard_count: %d\n", config.shard_count);
    printf("flush_threshold: %zu\n", config.flush_threshold);
    printf("listening: 127.0.0.1:%d\n", config.port);
    fflush(stdout);

    while (1) {
        int client_fd = accept(server_fd, 0, 0);
        if (client_fd < 0) {
            if (errno == EINTR) {
                continue;
            }
            perror("accept");
            break;
        }

        serve_client(client_fd, &manager, config.id);
        close(client_fd);
    }

    close(server_fd);
    shard_manager_free(&manager);
    return 1;
}
