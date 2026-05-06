#include "coordinator/http_api.h"

#include "common/net.h"
#include "coordinator/json_helpers.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define HTTP_REQUEST_MAX 1048576
#define HTTP_RESPONSE_MAX 1048576
#define HTTP_LINE_MAX 4096

typedef struct HttpRequest {
    char method[16];
    char path[1024];
    char query[1024];
    char *body;
} HttpRequest;

static int appendf(char *buffer, size_t buffer_size, size_t *used, const char *fmt, ...)
{
    va_list args;
    int written = 0;

    if (buffer == 0 || used == 0 || *used >= buffer_size) {
        return 0;
    }

    va_start(args, fmt);
    written = vsnprintf(buffer + *used, buffer_size - *used, fmt, args);
    va_end(args);

    if (written < 0 || (size_t)written >= buffer_size - *used) {
        return 0;
    }

    *used += (size_t)written;
    return 1;
}

static int send_all(int fd, const char *message, size_t length)
{
    size_t sent_total = 0;

    while (sent_total < length) {
        ssize_t sent = send(fd, message + sent_total, length - sent_total, 0);
        if (sent < 0) {
            if (errno == EINTR) {
                continue;
            }
            return 0;
        }
        if (sent == 0) {
            return 0;
        }
        sent_total += (size_t)sent;
    }

    return 1;
}

static int send_json_response(int fd, int status_code, const char *status_text, const char *body)
{
    char header[1024];
    size_t body_length = body == 0 ? 0 : strlen(body);
    int written = snprintf(header,
                           sizeof(header),
                           "HTTP/1.1 %d %s\r\n"
                           "Content-Type: application/json\r\n"
                           "Access-Control-Allow-Origin: *\r\n"
                           "Access-Control-Allow-Methods: GET, POST, OPTIONS\r\n"
                           "Access-Control-Allow-Headers: Content-Type\r\n"
                           "Connection: close\r\n"
                           "Content-Length: %zu\r\n"
                           "\r\n",
                           status_code,
                           status_text,
                           body_length);

    if (written <= 0 || (size_t)written >= sizeof(header)) {
        return 0;
    }

    return send_all(fd, header, (size_t)written) &&
           (body_length == 0 || send_all(fd, body, body_length));
}

static int send_options_response(int fd)
{
    const char *response =
        "HTTP/1.1 204 No Content\r\n"
        "Access-Control-Allow-Origin: *\r\n"
        "Access-Control-Allow-Methods: GET, POST, OPTIONS\r\n"
        "Access-Control-Allow-Headers: Content-Type\r\n"
        "Connection: close\r\n"
        "Content-Length: 0\r\n"
        "\r\n";

    return send_all(fd, response, strlen(response));
}

static char *find_header_end(char *request)
{
    char *end = strstr(request, "\r\n\r\n");
    if (end != 0) {
        return end + 4;
    }

    end = strstr(request, "\n\n");
    if (end != 0) {
        return end + 2;
    }

    return 0;
}

static int parse_content_length(const char *headers)
{
    const char *cursor = strstr(headers, "Content-Length:");
    long length = 0;
    char *end = 0;

    if (cursor == 0) {
        return 0;
    }

    cursor += strlen("Content-Length:");
    while (*cursor == ' ' || *cursor == '\t') {
        cursor++;
    }

    errno = 0;
    length = strtol(cursor, &end, 10);
    if (errno != 0 || end == cursor || length < 0 || length > HTTP_REQUEST_MAX) {
        return -1;
    }

    return (int)length;
}

static int read_http_request(int fd, char *buffer, size_t buffer_size, HttpRequest *request)
{
    size_t used = 0;
    char *body = 0;
    int content_length = 0;

    if (buffer == 0 || buffer_size == 0 || request == 0) {
        return 0;
    }

    buffer[0] = '\0';
    memset(request, 0, sizeof(*request));

    while (used + 1 < buffer_size) {
        ssize_t received = recv(fd, buffer + used, buffer_size - used - 1, 0);
        if (received < 0) {
            if (errno == EINTR) {
                continue;
            }
            return 0;
        }
        if (received == 0) {
            break;
        }

        used += (size_t)received;
        buffer[used] = '\0';
        body = find_header_end(buffer);
        if (body != 0) {
            content_length = parse_content_length(buffer);
            if (content_length < 0) {
                return 0;
            }
            if ((size_t)(body - buffer) + (size_t)content_length <= used) {
                break;
            }
        }
    }

    body = find_header_end(buffer);
    if (body == 0) {
        return 0;
    }
    content_length = parse_content_length(buffer);
    if (content_length < 0 || (size_t)(body - buffer) + (size_t)content_length > used) {
        return 0;
    }
    body[content_length] = '\0';
    request->body = body;

    {
        char target[1024];
        char *space = 0;
        char *query = 0;
        if (sscanf(buffer, "%15s %1023s", request->method, target) != 2) {
            return 0;
        }
        space = strchr(target, ' ');
        if (space != 0) {
            *space = '\0';
        }
        query = strchr(target, '?');
        if (query != 0) {
            *query = '\0';
            query++;
            snprintf(request->query, sizeof(request->query), "%s", query);
        }
        snprintf(request->path, sizeof(request->path), "%s", target);
    }

    return 1;
}

static int hex_value(char ch)
{
    if (ch >= '0' && ch <= '9') {
        return ch - '0';
    }
    if (ch >= 'a' && ch <= 'f') {
        return ch - 'a' + 10;
    }
    if (ch >= 'A' && ch <= 'F') {
        return ch - 'A' + 10;
    }
    return -1;
}

static int url_decode(const char *in, char *out, size_t out_size)
{
    size_t used = 0;

    if (in == 0 || out == 0 || out_size == 0) {
        return 0;
    }

    while (*in != '\0') {
        char ch = *in;
        if (used + 1 >= out_size) {
            return 0;
        }
        if (ch == '+') {
            out[used++] = ' ';
            in++;
        } else if (ch == '%' && in[1] != '\0' && in[2] != '\0') {
            int hi = hex_value(in[1]);
            int lo = hex_value(in[2]);
            if (hi < 0 || lo < 0) {
                return 0;
            }
            out[used++] = (char)((hi << 4) | lo);
            in += 3;
        } else {
            out[used++] = ch;
            in++;
        }
    }

    out[used] = '\0';
    return 1;
}

static char *next_part(char **cursor, char delimiter)
{
    char *start = 0;
    char *end = 0;

    if (cursor == 0 || *cursor == 0) {
        return 0;
    }

    start = *cursor;
    end = strchr(start, delimiter);
    if (end == 0) {
        *cursor = 0;
    } else {
        *end = '\0';
        *cursor = end + 1;
    }

    return start;
}

static int query_param(const char *query, const char *name, char *out, size_t out_size)
{
    char copy[1024];
    char *cursor = copy;
    char *part = 0;

    if (query == 0 || name == 0 || out == 0 || out_size == 0) {
        return 0;
    }

    snprintf(copy, sizeof(copy), "%s", query);
    while ((part = next_part(&cursor, '&')) != 0) {
        char *equals = strchr(part, '=');
        if (equals == 0) {
            continue;
        }
        *equals = '\0';
        if (strcmp(part, name) == 0) {
            return url_decode(equals + 1, out, out_size);
        }
    }

    return 0;
}

static int coordinator_single(int tcp_port, const char *command, char *response, size_t response_size)
{
    return cedar_tcp_request("127.0.0.1", tcp_port, command, response, response_size) == 0;
}

static int coordinator_multiline(int tcp_port, const char *command, char *response, size_t response_size)
{
    return cedar_tcp_request_multiline("127.0.0.1", tcp_port, command, "END", response, response_size) == 0;
}

static int json_node_unreachable(char *out, size_t out_size, const char *tcp_response)
{
    const char *node = strstr(tcp_response, "node=");
    char escaped[256];

    if (node != 0) {
        node += strlen("node=");
    } else {
        node = "";
    }
    if (!json_escape_string(node, escaped, sizeof(escaped))) {
        return 0;
    }

    return snprintf(out,
                    out_size,
                    "{\"status\":\"error\",\"error\":\"node_unreachable\",\"node\":\"%s\"}",
                    escaped) > 0;
}

static int parse_shard_node(const char *text, int *shard, char *node, size_t node_size)
{
    const char *shard_pos = strstr(text, "shard=");
    const char *node_pos = strstr(text, "node=");

    if (shard == 0 || node == 0 || node_size == 0 || shard_pos == 0 || node_pos == 0) {
        return 0;
    }

    if (sscanf(shard_pos, "shard=%d", shard) != 1) {
        return 0;
    }
    if (sscanf(node_pos, "node=%127s", node) != 1) {
        return 0;
    }
    node[node_size - 1] = '\0';
    return 1;
}

static int build_kv_put_json(int tcp_port, const char *body, char *out, size_t out_size)
{
    char key[1024];
    char value[4096];
    char request[8192];
    char tcp_response[HTTP_LINE_MAX];
    char node[128];
    int shard = 0;
    int written = 0;

    if (!json_extract_string(body, "key", key, sizeof(key)) ||
        !json_extract_string(body, "value", value, sizeof(value))) {
        snprintf(out, out_size, "{\"error\":\"invalid_json\"}");
        return 400;
    }

    written = snprintf(request, sizeof(request), "PUT %s %s", key, value);
    if (written <= 0 || (size_t)written >= sizeof(request)) {
        snprintf(out, out_size, "{\"error\":\"invalid_json\"}");
        return 400;
    }

    if (!coordinator_single(tcp_port, request, tcp_response, sizeof(tcp_response))) {
        snprintf(out, out_size, "{\"status\":\"error\",\"error\":\"coordinator_unreachable\"}");
        return 200;
    }
    if (strncmp(tcp_response, "ERROR node_unreachable", strlen("ERROR node_unreachable")) == 0) {
        json_node_unreachable(out, out_size, tcp_response);
        return 200;
    }
    if (strncmp(tcp_response, "OK ", 3) != 0 || !parse_shard_node(tcp_response, &shard, node, sizeof(node))) {
        snprintf(out, out_size, "{\"status\":\"error\",\"error\":\"request_failed\"}");
        return 200;
    }

    snprintf(out, out_size, "{\"status\":\"ok\",\"shard\":%d,\"node\":\"%s\"}", shard, node);
    return 200;
}

static int build_kv_delete_json(int tcp_port, const char *body, char *out, size_t out_size)
{
    char key[1024];
    char request[4096];
    char tcp_response[HTTP_LINE_MAX];
    char node[128];
    int shard = 0;
    int written = 0;

    if (!json_extract_string(body, "key", key, sizeof(key))) {
        snprintf(out, out_size, "{\"error\":\"invalid_json\"}");
        return 400;
    }

    written = snprintf(request, sizeof(request), "DEL %s", key);
    if (written <= 0 || (size_t)written >= sizeof(request)) {
        snprintf(out, out_size, "{\"error\":\"invalid_json\"}");
        return 400;
    }

    if (!coordinator_single(tcp_port, request, tcp_response, sizeof(tcp_response))) {
        snprintf(out, out_size, "{\"status\":\"error\",\"error\":\"coordinator_unreachable\"}");
        return 200;
    }
    if (strncmp(tcp_response, "ERROR node_unreachable", strlen("ERROR node_unreachable")) == 0) {
        json_node_unreachable(out, out_size, tcp_response);
        return 200;
    }
    if (strncmp(tcp_response, "OK ", 3) != 0 || !parse_shard_node(tcp_response, &shard, node, sizeof(node))) {
        snprintf(out, out_size, "{\"status\":\"error\",\"error\":\"request_failed\"}");
        return 200;
    }

    snprintf(out, out_size, "{\"status\":\"ok\",\"shard\":%d,\"node\":\"%s\"}", shard, node);
    return 200;
}

static int build_kv_get_json(int tcp_port, const char *query, char *out, size_t out_size)
{
    char key[1024];
    char escaped_key[2048];
    char escaped_value[4096];
    char request[4096];
    char tcp_response[HTTP_LINE_MAX];
    char node[128];
    int shard = 0;
    int written = 0;

    if (!query_param(query, "key", key, sizeof(key)) || !json_escape_string(key, escaped_key, sizeof(escaped_key))) {
        snprintf(out, out_size, "{\"error\":\"invalid_query\"}");
        return 400;
    }

    written = snprintf(request, sizeof(request), "GET %s", key);
    if (written <= 0 || (size_t)written >= sizeof(request)) {
        snprintf(out, out_size, "{\"error\":\"invalid_query\"}");
        return 400;
    }

    if (!coordinator_single(tcp_port, request, tcp_response, sizeof(tcp_response))) {
        snprintf(out, out_size, "{\"status\":\"error\",\"error\":\"coordinator_unreachable\"}");
        return 200;
    }
    if (strncmp(tcp_response, "ERROR node_unreachable", strlen("ERROR node_unreachable")) == 0) {
        json_node_unreachable(out, out_size, tcp_response);
        return 200;
    }

    if (strncmp(tcp_response, "NOT_FOUND ", strlen("NOT_FOUND ")) == 0) {
        if (!parse_shard_node(tcp_response, &shard, node, sizeof(node))) {
            snprintf(out, out_size, "{\"status\":\"error\",\"error\":\"request_failed\"}");
            return 200;
        }
        snprintf(out,
                 out_size,
                 "{\"status\":\"ok\",\"found\":false,\"key\":\"%s\",\"shard\":%d,\"node\":\"%s\"}",
                 escaped_key,
                 shard,
                 node);
        return 200;
    }

    if (strncmp(tcp_response, "VALUE ", strlen("VALUE ")) == 0) {
        char *metadata = strstr(tcp_response, " shard=");
        if (metadata == 0) {
            snprintf(out, out_size, "{\"status\":\"error\",\"error\":\"request_failed\"}");
            return 200;
        }
        *metadata = '\0';
        if (!parse_shard_node(metadata + 1, &shard, node, sizeof(node)) ||
            !json_escape_string(tcp_response + strlen("VALUE "), escaped_value, sizeof(escaped_value))) {
            snprintf(out, out_size, "{\"status\":\"error\",\"error\":\"request_failed\"}");
            return 200;
        }
        snprintf(out,
                 out_size,
                 "{\"status\":\"ok\",\"found\":true,\"key\":\"%s\",\"value\":\"%s\",\"shard\":%d,\"node\":\"%s\"}",
                 escaped_key,
                 escaped_value,
                 shard,
                 node);
        return 200;
    }

    snprintf(out, out_size, "{\"status\":\"error\",\"error\":\"request_failed\"}");
    return 200;
}

static int parse_status_line(const char *line, char *out, size_t out_size, int *first)
{
    char node_id[128];
    char host[128];
    int port = 0;
    int sstables = 0;
    size_t keys = 0;
    size_t size_bytes = 0;
    unsigned long long read_ops = 0;
    unsigned long long write_ops = 0;
    unsigned long long delete_ops = 0;
    size_t used = strlen(out);

    if (sscanf(line,
               "node=%127s host=%127s port=%d healthy=true keys=%zu size_bytes=%zu read_ops=%llu write_ops=%llu delete_ops=%llu sstables=%d",
               node_id,
               host,
               &port,
               &keys,
               &size_bytes,
               &read_ops,
               &write_ops,
               &delete_ops,
               &sstables) == 9) {
        return appendf(out,
                       out_size,
                       &used,
                       "%s{\"node_id\":\"%s\",\"host\":\"%s\",\"port\":%d,\"healthy\":true,\"keys\":%zu,\"size_bytes\":%zu,\"read_ops\":%llu,\"write_ops\":%llu,\"delete_ops\":%llu,\"sstables\":%d}",
                       *first ? "" : ",",
                       node_id,
                       host,
                       port,
                       keys,
                       size_bytes,
                       read_ops,
                       write_ops,
                       delete_ops,
                       sstables) &&
               ((*first = 0), 1);
    }

    if (sscanf(line, "node=%127s host=%127s port=%d healthy=false", node_id, host, &port) == 3) {
        return appendf(out,
                       out_size,
                       &used,
                       "%s{\"node_id\":\"%s\",\"host\":\"%s\",\"port\":%d,\"healthy\":false,\"error\":\"node_unreachable\"}",
                       *first ? "" : ",",
                       node_id,
                       host,
                       port) &&
               ((*first = 0), 1);
    }

    return 1;
}

static int build_cluster_status_json(int tcp_port, char *out, size_t out_size)
{
    char text[HTTP_RESPONSE_MAX];
    char *line = 0;
    char *cursor = text;
    int first = 1;
    size_t used = 0;

    if (!coordinator_multiline(tcp_port, "CLUSTER STATUS", text, sizeof(text))) {
        snprintf(out, out_size, "{\"status\":\"error\",\"error\":\"coordinator_unreachable\"}");
        return 200;
    }

    out[0] = '\0';
    if (!appendf(out, out_size, &used, "{\"nodes\":[")) {
        return 500;
    }

    while ((line = next_part(&cursor, '\n')) != 0) {
        if (strcmp(line, "CLUSTER STATUS") == 0 || strcmp(line, "END") == 0 || *line == '\0') {
            continue;
        }
        if (!parse_status_line(line, out, out_size, &first)) {
            return 500;
        }
    }

    used = strlen(out);
    if (!appendf(out, out_size, &used, "]}")) {
        return 500;
    }
    return 200;
}

static int parse_shard_line(const char *line, char *out, size_t out_size, int *first)
{
    char node_id[128];
    int shard_id = 0;
    size_t keys = 0;
    size_t size_bytes = 0;
    unsigned long long read_ops = 0;
    unsigned long long write_ops = 0;
    unsigned long long delete_ops = 0;
    int sstables = 0;
    int bloom_filters = 0;
    int indexes = 0;
    size_t memtable_entries = 0;
    size_t used = strlen(out);

    if (sscanf(line,
               "node=%127s shard=%d keys=%zu size_bytes=%zu read_ops=%llu write_ops=%llu delete_ops=%llu sstables=%d bloom_filters=%d indexes=%d memtable_entries=%zu",
               node_id,
               &shard_id,
               &keys,
               &size_bytes,
               &read_ops,
               &write_ops,
               &delete_ops,
               &sstables,
               &bloom_filters,
               &indexes,
               &memtable_entries) == 11) {
        return appendf(out,
                       out_size,
                       &used,
                       "%s{\"node_id\":\"%s\",\"shard_id\":%d,\"owner\":true,\"keys\":%zu,\"size_bytes\":%zu,\"read_ops\":%llu,\"write_ops\":%llu,\"delete_ops\":%llu,\"sstables\":%d,\"bloom_filters\":%d,\"indexes\":%d,\"memtable_entries\":%zu}",
                       *first ? "" : ",",
                       node_id,
                       shard_id,
                       keys,
                       size_bytes,
                       read_ops,
                       write_ops,
                       delete_ops,
                       sstables,
                       bloom_filters,
                       indexes,
                       memtable_entries) &&
               ((*first = 0), 1);
    }

    return 1;
}

static int build_cluster_shards_json(int tcp_port, char *out, size_t out_size)
{
    char text[HTTP_RESPONSE_MAX];
    char *line = 0;
    char *cursor = text;
    int first = 1;
    size_t used = 0;

    if (!coordinator_multiline(tcp_port, "CLUSTER SHARDS", text, sizeof(text))) {
        snprintf(out, out_size, "{\"status\":\"error\",\"error\":\"coordinator_unreachable\"}");
        return 200;
    }

    out[0] = '\0';
    if (!appendf(out, out_size, &used, "{\"shards\":[")) {
        return 500;
    }

    while ((line = next_part(&cursor, '\n')) != 0) {
        if (strcmp(line, "CLUSTER SHARDS") == 0 || strcmp(line, "END") == 0 || *line == '\0') {
            continue;
        }
        if (!parse_shard_line(line, out, out_size, &first)) {
            return 500;
        }
    }

    used = strlen(out);
    if (!appendf(out, out_size, &used, "]}")) {
        return 500;
    }
    return 200;
}

static int build_rebalance_plan_json(HttpApiContext *ctx, char *out, size_t out_size)
{
    char text[HTTP_RESPONSE_MAX];
    char text_scan[HTTP_RESPONSE_MAX];
    char *line = 0;
    char *cursor = text_scan;
    size_t used = 0;
    int first_migration = 1;
    size_t current_max = 0;
    size_t target_max = 0;
    int total_shards = 0;
    int total_nodes = 0;
    size_t moved = 0;
    int improvement = 0;

    total_shards = ctx->shard_count;
    total_nodes = ctx->node_count;

    if (!coordinator_multiline(ctx->tcp_port, "REBALANCE PLAN", text, sizeof(text))) {
        snprintf(out, out_size, "{\"status\":\"error\",\"error\":\"coordinator_unreachable\"}");
        return 200;
    }

    memcpy(text_scan, text, strlen(text) + 1);
    while ((line = next_part(&cursor, '\n')) != 0) {
        if (sscanf(line, "current_max_node_size_bytes=%zu", &current_max) == 1 ||
            sscanf(line, "target_max_node_size_bytes=%zu", &target_max) == 1 ||
            sscanf(line, "total_shards=%d", &total_shards) == 1 ||
            sscanf(line, "total_nodes=%d", &total_nodes) == 1 ||
            sscanf(line, "total_moved_bytes=%zu", &moved) == 1 ||
            sscanf(line, "estimated_balance_improvement_percent=%d", &improvement) == 1) {
            continue;
        }
    }

    cursor = text;
    out[0] = '\0';
    if (!appendf(out,
                 out_size,
                 &used,
                 "{\"current_max_node_size_bytes\":%zu,\"target_max_node_size_bytes\":%zu,\"total_shards\":%d,\"total_nodes\":%d,\"migrations\":[",
                 current_max,
                 target_max,
                 total_shards,
                 total_nodes)) {
        return 500;
    }

    while ((line = next_part(&cursor, '\n')) != 0) {
        int shard_id = 0;
        char from[128];
        char to[128];
        size_t size_bytes = 0;
        int cost = 0;
        if (sscanf(line,
                   "move shard=%d from=%127s to=%127s size_bytes=%zu cost=%d",
                   &shard_id,
                   from,
                   to,
                   &size_bytes,
                   &cost) == 5) {
            if (!appendf(out,
                         out_size,
                         &used,
                         "%s{\"shard_id\":%d,\"from\":\"%s\",\"to\":\"%s\",\"size_bytes\":%zu,\"cost\":%d}",
                         first_migration ? "" : ",",
                         shard_id,
                         from,
                         to,
                         size_bytes,
                         cost)) {
                return 500;
            }
            first_migration = 0;
        }
    }

    if (!appendf(out,
                 out_size,
                 &used,
                 "],\"total_moved_bytes\":%zu,\"estimated_balance_improvement_percent\":%d}",
                 moved,
                 improvement)) {
        return 500;
    }

    return 200;
}

static int build_rebalance_apply_json(int tcp_port, char *out, size_t out_size)
{
    char text[HTTP_RESPONSE_MAX];
    char text_scan[HTTP_RESPONSE_MAX];
    char *line = 0;
    char *cursor = text_scan;
    size_t used = 0;
    int first = 1;
    int applied = 0;
    char status[32] = "failed";

    if (!coordinator_multiline(tcp_port, "REBALANCE APPLY", text, sizeof(text))) {
        snprintf(out, out_size, "{\"status\":\"error\",\"error\":\"coordinator_unreachable\"}");
        return 200;
    }

    memcpy(text_scan, text, strlen(text) + 1);
    if (strstr(text, "status=complete") != 0 || strstr(text, "message=cluster_already_balanced") != 0) {
        snprintf(status, sizeof(status), "complete");
    }

    cursor = text_scan;
    out[0] = '\0';
    if (!appendf(out, out_size, &used, "{\"status\":\"%s\",\"migrations_applied\":", status)) {
        return 500;
    }

    while ((line = next_part(&cursor, '\n')) != 0) {
        if (strncmp(line, "import shard=", strlen("import shard=")) == 0 && strstr(line, "status=OK") != 0) {
            applied++;
        }
    }

    if (!appendf(out, out_size, &used, "%d,\"steps\":[", applied)) {
        return 500;
    }

    cursor = text;
    while ((line = next_part(&cursor, '\n')) != 0) {
        char escaped[HTTP_LINE_MAX * 2];
        if (*line == '\0' ||
            strcmp(line, "REBALANCE APPLY") == 0 ||
            strcmp(line, "END") == 0 ||
            strncmp(line, "migrations=", strlen("migrations=")) == 0) {
            continue;
        }
        if (!json_escape_string(line, escaped, sizeof(escaped)) ||
            !appendf(out, out_size, &used, "%s\"%s\"", first ? "" : ",", escaped)) {
            return 500;
        }
        first = 0;
    }

    if (!appendf(out, out_size, &used, "]}")) {
        return 500;
    }
    return 200;
}

static int handle_api_request(HttpApiContext *ctx, HttpRequest *request, char *body, size_t body_size)
{
    int known_path = strcmp(request->path, "/api/health") == 0 ||
                     strcmp(request->path, "/api/cluster/status") == 0 ||
                     strcmp(request->path, "/api/cluster/shards") == 0 ||
                     strcmp(request->path, "/api/rebalance/plan") == 0 ||
                     strcmp(request->path, "/api/rebalance/apply") == 0 ||
                     strcmp(request->path, "/api/kv/put") == 0 ||
                     strcmp(request->path, "/api/kv/get") == 0 ||
                     strcmp(request->path, "/api/kv/delete") == 0;

    if (strcmp(request->method, "GET") == 0 && strcmp(request->path, "/api/health") == 0) {
        snprintf(body, body_size, "{\"status\":\"ok\",\"service\":\"cedardb-coordinator\"}");
        return 200;
    }

    if (strcmp(request->method, "GET") == 0 && strcmp(request->path, "/api/cluster/status") == 0) {
        return build_cluster_status_json(ctx->tcp_port, body, body_size);
    }

    if (strcmp(request->method, "GET") == 0 && strcmp(request->path, "/api/cluster/shards") == 0) {
        return build_cluster_shards_json(ctx->tcp_port, body, body_size);
    }

    if (strcmp(request->method, "GET") == 0 && strcmp(request->path, "/api/rebalance/plan") == 0) {
        return build_rebalance_plan_json(ctx, body, body_size);
    }

    if (strcmp(request->method, "POST") == 0 && strcmp(request->path, "/api/rebalance/apply") == 0) {
        return build_rebalance_apply_json(ctx->tcp_port, body, body_size);
    }

    if (strcmp(request->method, "POST") == 0 && strcmp(request->path, "/api/kv/put") == 0) {
        return build_kv_put_json(ctx->tcp_port, request->body, body, body_size);
    }

    if (strcmp(request->method, "GET") == 0 && strcmp(request->path, "/api/kv/get") == 0) {
        return build_kv_get_json(ctx->tcp_port, request->query, body, body_size);
    }

    if (strcmp(request->method, "POST") == 0 && strcmp(request->path, "/api/kv/delete") == 0) {
        return build_kv_delete_json(ctx->tcp_port, request->body, body, body_size);
    }

    if (known_path) {
        snprintf(body, body_size, "{\"error\":\"method_not_allowed\"}");
        return 405;
    }

    snprintf(body, body_size, "{\"error\":\"not_found\"}");
    return 404;
}

static const char *status_text(int status_code)
{
    if (status_code == 200) {
        return "OK";
    }
    if (status_code == 400) {
        return "Bad Request";
    }
    if (status_code == 404) {
        return "Not Found";
    }
    if (status_code == 405) {
        return "Method Not Allowed";
    }
    return "Internal Server Error";
}

static void serve_http_client(int client_fd, HttpApiContext *ctx)
{
    char *request_buffer = malloc(HTTP_REQUEST_MAX);
    char *response_body = malloc(HTTP_RESPONSE_MAX);
    HttpRequest request;
    int status_code = 500;

    if (request_buffer == 0 || response_body == 0) {
        free(request_buffer);
        free(response_body);
        return;
    }

    if (!read_http_request(client_fd, request_buffer, HTTP_REQUEST_MAX, &request)) {
        send_json_response(client_fd, 400, "Bad Request", "{\"error\":\"bad_request\"}");
        free(request_buffer);
        free(response_body);
        return;
    }

    if (strcmp(request.method, "OPTIONS") == 0) {
        send_options_response(client_fd);
        free(request_buffer);
        free(response_body);
        return;
    }

    status_code = handle_api_request(ctx, &request, response_body, HTTP_RESPONSE_MAX);
    send_json_response(client_fd, status_code, status_text(status_code), response_body);

    free(request_buffer);
    free(response_body);
}

static int create_http_socket(int port)
{
    int server_fd = -1;
    int reuse = 1;
    struct sockaddr_in address;

    server_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (server_fd < 0) {
        perror("http socket");
        return -1;
    }

    if (setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse)) < 0) {
        perror("http setsockopt");
        close(server_fd);
        return -1;
    }

    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, "127.0.0.1", &address.sin_addr) != 1) {
        close(server_fd);
        return -1;
    }

    if (bind(server_fd, (struct sockaddr *)&address, sizeof(address)) < 0) {
        perror("http bind");
        close(server_fd);
        return -1;
    }

    if (listen(server_fd, 8) < 0) {
        perror("http listen");
        close(server_fd);
        return -1;
    }

    return server_fd;
}

void *http_api_thread_main(void *arg)
{
    HttpApiContext *ctx = arg;
    int server_fd = -1;

    if (ctx == 0 || ctx->http_port <= 0 || ctx->tcp_port <= 0) {
        return 0;
    }

    server_fd = create_http_socket(ctx->http_port);
    if (server_fd < 0) {
        return 0;
    }

    printf("http_listening: 127.0.0.1:%d\n", ctx->http_port);
    fflush(stdout);

    while (1) {
        int client_fd = accept(server_fd, 0, 0);
        if (client_fd < 0) {
            if (errno == EINTR) {
                continue;
            }
            perror("http accept");
            break;
        }
        serve_http_client(client_fd, ctx);
        close(client_fd);
    }

    close(server_fd);
    return 0;
}
