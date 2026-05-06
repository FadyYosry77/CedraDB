#include "coordinator/metadata.h"
#include "coordinator/routing.h"

#include <stdio.h>
#include <unistd.h>

static int expect_true(int condition, const char *message)
{
    if (!condition) {
        fprintf(stderr, "test_routing failed: %s\n", message);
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

int main(void)
{
    char nodes_path[256];
    char shards_path[256];
    const char *keys[] = {"user:1", "user:2", "greeting", "account:9", "z"};
    size_t i = 0;
    ClusterMetadata meta;

    if (!expect_true(make_path(nodes_path, sizeof(nodes_path), "routing_nodes"), "nodes path should fit") ||
        !expect_true(make_path(shards_path, sizeof(shards_path), "routing_shards"), "shards path should fit") ||
        !expect_true(write_file(nodes_path,
                                "node1 127.0.0.1 7001\n"
                                "node2 127.0.0.1 7002\n"
                                "node3 127.0.0.1 7003\n"),
                     "nodes file should be written") ||
        !expect_true(write_file(shards_path,
                                "0 node1\n"
                                "1 node1\n"
                                "2 node1\n"
                                "3 node2\n"
                                "4 node2\n"
                                "5 node2\n"
                                "6 node3\n"
                                "7 node3\n"),
                     "shards file should be written") ||
        !expect_true(metadata_load_nodes(&meta, nodes_path), "nodes should load") ||
        !expect_true(metadata_load_shards(&meta, shards_path, 8), "shards should load")) {
        unlink(nodes_path);
        unlink(shards_path);
        return 1;
    }

    for (i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
        int shard_id = -1;
        ClusterNode *node = 0;
        if (!expect_true(coordinator_route_key(&meta, keys[i], &shard_id, &node), "route should succeed") ||
            !expect_true(shard_id >= 0 && shard_id < 8, "shard should be in range") ||
            !expect_true(node != 0, "node should not be null") ||
            !expect_true(metadata_get_node_for_shard(&meta, shard_id) == node, "node should own routed shard")) {
            metadata_free(&meta);
            unlink(nodes_path);
            unlink(shards_path);
            return 1;
        }
    }

    metadata_free(&meta);
    unlink(nodes_path);
    unlink(shards_path);

    printf("test_routing passed\n");
    return 0;
}
