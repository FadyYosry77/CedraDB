#include "coordinator/metadata.h"
#include "node/shard.h"
#include "storage/kv_store.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>

typedef struct CountContext {
    int count;
    int saw_a;
    int saw_b;
} CountContext;

static int expect_true(int condition, const char *message)
{
    if (!condition) {
        fprintf(stderr, "test_migration failed: %s\n", message);
        return 0;
    }

    return 1;
}

static int count_entry(const char *key, const char *value, void *ctx)
{
    CountContext *count_ctx = ctx;

    count_ctx->count++;
    if (strcmp(key, "a") == 0 && strcmp(value, "one") == 0) {
        count_ctx->saw_a = 1;
    }
    if (strcmp(key, "b") == 0 && strcmp(value, "two") == 0) {
        count_ctx->saw_b = 1;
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
    int written = snprintf(buffer, size, "/tmp/cedardb_migration_%s_%ld", name, (long)getpid());
    return written > 0 && (size_t)written < size;
}

static void cleanup_shards(const char *data_path, int shard_count)
{
    int i = 0;

    for (i = 0; i < shard_count; i++) {
        char shard_path[1024];
        char wal_path[1024];
        char manifest_path[1024];
        int written = snprintf(shard_path, sizeof(shard_path), "%s/shard_%d", data_path, i);
        if (written > 0 && (size_t)written < sizeof(shard_path)) {
            written = snprintf(wal_path, sizeof(wal_path), "%s/wal.log", shard_path);
            if (written > 0 && (size_t)written < sizeof(wal_path)) {
                unlink(wal_path);
            }
            written = snprintf(manifest_path, sizeof(manifest_path), "%s/manifest.txt", shard_path);
            if (written > 0 && (size_t)written < sizeof(manifest_path)) {
                unlink(manifest_path);
            }
            rmdir(shard_path);
        }
    }
    rmdir(data_path);
}

static int test_kv_iteration_and_clear(void)
{
    KVStore store;
    CountContext ctx;

    memset(&ctx, 0, sizeof(ctx));
    if (!expect_true(kv_store_init(&store, 8), "kv init should succeed") ||
        !expect_true(kv_store_put(&store, "a", "one"), "put a should succeed") ||
        !expect_true(kv_store_put(&store, "b", "two"), "put b should succeed") ||
        !expect_true(kv_store_foreach(&store, count_entry, &ctx), "foreach should succeed") ||
        !expect_true(ctx.count == 2 && ctx.saw_a && ctx.saw_b, "foreach should visit live entries") ||
        !expect_true(kv_store_clear(&store), "clear should succeed") ||
        !expect_true(kv_store_count(&store) == 0, "clear should remove all entries")) {
        kv_store_free(&store);
        return 0;
    }

    kv_store_free(&store);
    return 1;
}

static int test_shard_clear(void)
{
    char data_path[1024];
    ShardManager manager;
    Shard *shard = 0;

    if (!expect_true(make_path(data_path, sizeof(data_path), "shard"), "data path should fit")) {
        return 0;
    }
    cleanup_shards(data_path, 2);

    if (!expect_true(shard_manager_init(&manager, 2, data_path), "manager init should succeed")) {
        cleanup_shards(data_path, 2);
        return 0;
    }

    shard = shard_manager_get_by_id(&manager, 0);
    if (!expect_true(shard != 0, "shard lookup should succeed") ||
        !expect_true(shard_put(shard, "a", "one"), "shard put should succeed") ||
        !expect_true(shard_clear(shard), "shard clear should succeed") ||
        !expect_true(kv_store_count(&shard->store) == 0, "shard clear should remove entries")) {
        shard_manager_free(&manager);
        cleanup_shards(data_path, 2);
        return 0;
    }

    shard_manager_free(&manager);

    if (!expect_true(shard_manager_init(&manager, 2, data_path), "manager restart should succeed")) {
        cleanup_shards(data_path, 2);
        return 0;
    }

    shard = shard_manager_get_by_id(&manager, 0);
    if (!expect_true(shard != 0 && kv_store_count(&shard->store) == 0, "cleared WAL should recover empty")) {
        shard_manager_free(&manager);
        cleanup_shards(data_path, 2);
        return 0;
    }

    shard_manager_free(&manager);
    cleanup_shards(data_path, 2);
    return 1;
}

static int test_metadata_update_and_save(void)
{
    char nodes_path[256];
    char shards_path[256];
    ClusterMetadata meta;
    ClusterMetadata reloaded;
    ClusterNode *owner = 0;

    if (!expect_true(make_path(nodes_path, sizeof(nodes_path), "nodes.conf"), "nodes path should fit") ||
        !expect_true(make_path(shards_path, sizeof(shards_path), "shards.conf"), "shards path should fit") ||
        !expect_true(write_file(nodes_path, "node1 127.0.0.1 7001\nnode2 127.0.0.1 7002\n"), "nodes file should write") ||
        !expect_true(write_file(shards_path, "0 node1\n1 node1\n"), "shards file should write") ||
        !expect_true(metadata_load_nodes(&meta, nodes_path), "nodes should load") ||
        !expect_true(metadata_load_shards(&meta, shards_path, 2), "shards should load") ||
        !expect_true(metadata_set_shard_owner(&meta, 1, "node2"), "set owner should succeed") ||
        !expect_true(metadata_save_shards(&meta, shards_path), "save shards should succeed")) {
        unlink(nodes_path);
        unlink(shards_path);
        return 0;
    }

    metadata_free(&meta);

    if (!expect_true(metadata_load_nodes(&reloaded, nodes_path), "reload nodes should succeed") ||
        !expect_true(metadata_load_shards(&reloaded, shards_path, 2), "reload shards should succeed")) {
        unlink(nodes_path);
        unlink(shards_path);
        return 0;
    }

    owner = metadata_get_node_for_shard(&reloaded, 1);
    if (!expect_true(owner != 0 && strcmp(owner->node_id, "node2") == 0, "saved owner should reload")) {
        metadata_free(&reloaded);
        unlink(nodes_path);
        unlink(shards_path);
        return 0;
    }

    metadata_free(&reloaded);
    unlink(nodes_path);
    unlink(shards_path);
    return 1;
}

int main(void)
{
    if (!test_kv_iteration_and_clear() ||
        !test_shard_clear() ||
        !test_metadata_update_and_save()) {
        return 1;
    }

    printf("test_migration passed\n");
    return 0;
}
