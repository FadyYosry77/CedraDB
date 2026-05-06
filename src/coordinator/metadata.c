#include "coordinator/metadata.h"

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define METADATA_LINE_MAX 4096

static char *skip_spaces(char *value)
{
    while (*value == ' ' || *value == '\t') {
        value++;
    }

    return value;
}

static void trim_line(char *line)
{
    size_t length = strlen(line);

    while (length > 0 && (line[length - 1] == '\n' || line[length - 1] == '\r')) {
        line[length - 1] = '\0';
        length--;
    }
}

static int parse_int(const char *value, int *out)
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

static int append_node(ClusterMetadata *meta, const char *node_id, const char *host, int port)
{
    ClusterNode *nodes = 0;

    if (strlen(node_id) >= MAX_NODE_ID_LEN || strlen(host) >= MAX_HOST_LEN || port <= 0 || port > 65535) {
        return 0;
    }

    nodes = realloc(meta->nodes, sizeof(*nodes) * (size_t)(meta->node_count + 1));
    if (nodes == 0) {
        return 0;
    }

    meta->nodes = nodes;
    memset(&meta->nodes[meta->node_count], 0, sizeof(meta->nodes[meta->node_count]));
    strcpy(meta->nodes[meta->node_count].node_id, node_id);
    strcpy(meta->nodes[meta->node_count].host, host);
    meta->nodes[meta->node_count].port = port;
    meta->nodes[meta->node_count].healthy = 1;
    meta->node_count++;
    return 1;
}

int metadata_load_nodes(ClusterMetadata *meta, const char *nodes_path)
{
    FILE *file = 0;
    char line[METADATA_LINE_MAX];

    if (meta == 0 || nodes_path == 0) {
        return 0;
    }

    meta->nodes = 0;
    meta->node_count = 0;
    meta->shard_count = 0;
    meta->shard_to_node_index = 0;

    file = fopen(nodes_path, "r");
    if (file == 0) {
        return 0;
    }

    while (fgets(line, sizeof(line), file) != 0) {
        char node_id[MAX_NODE_ID_LEN];
        char host[MAX_HOST_LEN];
        int port = 0;
        char extra[2];
        char *content = 0;

        trim_line(line);
        content = skip_spaces(line);
        if (*content == '\0' || *content == '#') {
            continue;
        }

        if (sscanf(content, "%63s %127s %d %1s", node_id, host, &port, extra) != 3 ||
            !append_node(meta, node_id, host, port)) {
            fclose(file);
            metadata_free(meta);
            return 0;
        }
    }

    if (ferror(file) || meta->node_count == 0) {
        fclose(file);
        metadata_free(meta);
        return 0;
    }

    fclose(file);
    return 1;
}

int metadata_load_shards(ClusterMetadata *meta, const char *shards_path, int shard_count)
{
    FILE *file = 0;
    char line[METADATA_LINE_MAX];
    int assigned = 0;

    if (meta == 0 || shards_path == 0 || shard_count <= 0 || meta->nodes == 0 || meta->node_count <= 0) {
        return 0;
    }

    free(meta->shard_to_node_index);
    meta->shard_to_node_index = calloc((size_t)shard_count, sizeof(int));
    if (meta->shard_to_node_index == 0) {
        meta->shard_count = 0;
        return 0;
    }

    for (assigned = 0; assigned < shard_count; assigned++) {
        meta->shard_to_node_index[assigned] = -1;
    }
    assigned = 0;
    meta->shard_count = shard_count;

    file = fopen(shards_path, "r");
    if (file == 0) {
        return 0;
    }

    while (fgets(line, sizeof(line), file) != 0) {
        int shard_id = 0;
        ClusterNode *node = 0;
        int node_index = -1;
        char shard_text[64];
        char node_id[MAX_NODE_ID_LEN];
        char extra[2];
        char *content = 0;

        trim_line(line);
        content = skip_spaces(line);
        if (*content == '\0' || *content == '#') {
            continue;
        }

        if (sscanf(content, "%63s %63s %1s", shard_text, node_id, extra) != 2 ||
            !parse_int(shard_text, &shard_id) ||
            shard_id < 0 ||
            shard_id >= shard_count ||
            meta->shard_to_node_index[shard_id] != -1) {
            fclose(file);
            return 0;
        }

        node = metadata_get_node_by_id(meta, node_id);
        if (node == 0) {
            fclose(file);
            return 0;
        }

        node_index = (int)(node - meta->nodes);
        meta->shard_to_node_index[shard_id] = node_index;
        assigned++;
    }

    if (ferror(file) || assigned != shard_count) {
        fclose(file);
        return 0;
    }

    fclose(file);
    return 1;
}

ClusterNode *metadata_get_node_for_shard(ClusterMetadata *meta, int shard_id)
{
    int node_index = -1;

    if (meta == 0 ||
        meta->nodes == 0 ||
        meta->shard_to_node_index == 0 ||
        shard_id < 0 ||
        shard_id >= meta->shard_count) {
        return 0;
    }

    node_index = meta->shard_to_node_index[shard_id];
    if (node_index < 0 || node_index >= meta->node_count) {
        return 0;
    }

    return &meta->nodes[node_index];
}

ClusterNode *metadata_get_node_by_id(ClusterMetadata *meta, const char *node_id)
{
    int i = 0;

    if (meta == 0 || node_id == 0) {
        return 0;
    }

    for (i = 0; i < meta->node_count; i++) {
        if (strcmp(meta->nodes[i].node_id, node_id) == 0) {
            return &meta->nodes[i];
        }
    }

    return 0;
}

int metadata_set_shard_owner(ClusterMetadata *meta, int shard_id, const char *node_id)
{
    ClusterNode *node = 0;

    if (meta == 0 ||
        meta->shard_to_node_index == 0 ||
        shard_id < 0 ||
        shard_id >= meta->shard_count ||
        node_id == 0) {
        return 0;
    }

    node = metadata_get_node_by_id(meta, node_id);
    if (node == 0) {
        return 0;
    }

    meta->shard_to_node_index[shard_id] = (int)(node - meta->nodes);
    return 1;
}

int metadata_save_shards(ClusterMetadata *meta, const char *shards_path)
{
    FILE *file = 0;
    int i = 0;

    if (meta == 0 ||
        meta->nodes == 0 ||
        meta->shard_to_node_index == 0 ||
        shards_path == 0 ||
        meta->shard_count <= 0) {
        return 0;
    }

    file = fopen(shards_path, "w");
    if (file == 0) {
        return 0;
    }

    for (i = 0; i < meta->shard_count; i++) {
        ClusterNode *node = metadata_get_node_for_shard(meta, i);
        if (node == 0 || fprintf(file, "%d %s\n", i, node->node_id) < 0) {
            fclose(file);
            return 0;
        }
    }

    return fclose(file) == 0;
}

void metadata_free(ClusterMetadata *meta)
{
    if (meta == 0) {
        return;
    }

    free(meta->nodes);
    free(meta->shard_to_node_index);
    meta->nodes = 0;
    meta->node_count = 0;
    meta->shard_count = 0;
    meta->shard_to_node_index = 0;
}
