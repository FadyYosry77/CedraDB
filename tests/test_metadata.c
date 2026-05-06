#include "coordinator/metadata.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>

static int expect_true(int condition, const char *message)
{
    if (!condition) {
        fprintf(stderr, "test_metadata failed: %s\n", message);
        return 0;
    }

    return 1;
}

static int write_file(const char *path, const char *content)
{
    FILE *file = fopen(path, "w");

    if (file == 0) {
        return 0;
    }

    if (fputs(content, file) == EOF) {
        fclose(file);
        return 0;
    }

    return fclose(file) == 0;
}

static int make_path(char *buffer, size_t size, const char *name)
{
    int written = snprintf(buffer, size, "/tmp/cedardb_%s_%ld.conf", name, (long)getpid());
    return written > 0 && (size_t)written < size;
}

static int test_valid_mapping(void)
{
    char nodes_path[256];
    char shards_path[256];
    ClusterMetadata meta;
    ClusterNode *node = 0;

    if (!expect_true(make_path(nodes_path, sizeof(nodes_path), "nodes"), "nodes path should fit") ||
        !expect_true(make_path(shards_path, sizeof(shards_path), "shards"), "shards path should fit") ||
        !expect_true(write_file(nodes_path,
                                "# nodes\n"
                                "node1 127.0.0.1 7001\n"
                                "node2 127.0.0.1 7002\n"),
                     "nodes file should be written") ||
        !expect_true(write_file(shards_path,
                                "0 node1\n"
                                "1 node1\n"
                                "2 node2\n"
                                "3 node2\n"),
                     "shards file should be written")) {
        return 0;
    }

    if (!expect_true(metadata_load_nodes(&meta, nodes_path), "nodes should load") ||
        !expect_true(metadata_load_shards(&meta, shards_path, 4), "shards should load")) {
        unlink(nodes_path);
        unlink(shards_path);
        return 0;
    }

    node = metadata_get_node_for_shard(&meta, 2);
    if (!expect_true(node != 0 && strcmp(node->node_id, "node2") == 0, "shard 2 should map to node2") ||
        !expect_true(metadata_get_node_by_id(&meta, "node1") != 0, "node1 should be found") ||
        !expect_true(metadata_get_node_for_shard(&meta, 4) == 0, "out-of-range shard should fail")) {
        metadata_free(&meta);
        unlink(nodes_path);
        unlink(shards_path);
        return 0;
    }

    metadata_free(&meta);
    unlink(nodes_path);
    unlink(shards_path);
    return 1;
}

static int test_unknown_node_fails(void)
{
    char nodes_path[256];
    char shards_path[256];
    ClusterMetadata meta;
    int result = 0;

    if (!expect_true(make_path(nodes_path, sizeof(nodes_path), "nodes_unknown"), "nodes path should fit") ||
        !expect_true(make_path(shards_path, sizeof(shards_path), "shards_unknown"), "shards path should fit") ||
        !expect_true(write_file(nodes_path, "node1 127.0.0.1 7001\n"), "nodes file should be written") ||
        !expect_true(write_file(shards_path, "0 node1\n1 node2\n"), "shards file should be written")) {
        return 0;
    }

    result = metadata_load_nodes(&meta, nodes_path) && !metadata_load_shards(&meta, shards_path, 2);
    metadata_free(&meta);
    unlink(nodes_path);
    unlink(shards_path);
    return expect_true(result, "unknown node in shards.conf should fail");
}

static int test_missing_shard_fails(void)
{
    char nodes_path[256];
    char shards_path[256];
    ClusterMetadata meta;
    int result = 0;

    if (!expect_true(make_path(nodes_path, sizeof(nodes_path), "nodes_missing"), "nodes path should fit") ||
        !expect_true(make_path(shards_path, sizeof(shards_path), "shards_missing"), "shards path should fit") ||
        !expect_true(write_file(nodes_path, "node1 127.0.0.1 7001\n"), "nodes file should be written") ||
        !expect_true(write_file(shards_path, "0 node1\n"), "shards file should be written")) {
        return 0;
    }

    result = metadata_load_nodes(&meta, nodes_path) && !metadata_load_shards(&meta, shards_path, 2);
    metadata_free(&meta);
    unlink(nodes_path);
    unlink(shards_path);
    return expect_true(result, "missing shard should fail");
}

int main(void)
{
    if (!test_valid_mapping() || !test_unknown_node_fails() || !test_missing_shard_fails()) {
        return 1;
    }

    printf("test_metadata passed\n");
    return 0;
}
