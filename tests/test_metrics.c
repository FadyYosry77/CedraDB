#include "node/shard.h"

#include <stdio.h>
#include <unistd.h>

static int expect_true(int condition, const char *message)
{
    if (!condition) {
        fprintf(stderr, "test_metrics failed: %s\n", message);
        return 0;
    }

    return 1;
}

static int make_test_path(char *buffer, size_t size)
{
    int written = snprintf(buffer, size, "/tmp/cedardb_test_metrics_%ld", (long)getpid());
    return written > 0 && (size_t)written < size;
}

static void cleanup_data_dir(const char *data_path, int shard_count)
{
    int i = 0;

    for (i = 0; i < shard_count; i++) {
        char wal_path[1024];
        char shard_path[1024];
        int written = snprintf(shard_path, sizeof(shard_path), "%s/shard_%d", data_path, i);
        if (written > 0 && (size_t)written < sizeof(shard_path)) {
            written = snprintf(wal_path, sizeof(wal_path), "%s/wal.log", shard_path);
            if (written > 0 && (size_t)written < sizeof(wal_path)) {
                unlink(wal_path);
            }
            rmdir(shard_path);
        }
    }

    rmdir(data_path);
}

static int put_for_key(ShardManager *manager, const char *key, const char *value)
{
    Shard *shard = shard_manager_get_for_key(manager, key);
    return shard != 0 && shard_put(shard, key, value);
}

static const char *get_for_key(ShardManager *manager, const char *key)
{
    Shard *shard = shard_manager_get_for_key(manager, key);
    if (shard == 0) {
        return 0;
    }

    return shard_get(shard, key);
}

static int del_for_key(ShardManager *manager, const char *key)
{
    Shard *shard = shard_manager_get_for_key(manager, key);
    return shard != 0 && shard_del(shard, key);
}

int main(void)
{
    char data_path[1024];
    ShardManager manager;
    ShardMetrics totals;
    int i = 0;

    if (!expect_true(make_test_path(data_path, sizeof(data_path)), "test path should fit")) {
        return 1;
    }
    cleanup_data_dir(data_path, 4);

    if (!expect_true(shard_manager_init(&manager, 4, data_path), "manager init should succeed")) {
        return 1;
    }

    if (!expect_true(put_for_key(&manager, "user:1", "Linda"), "first put should succeed") ||
        !expect_true(put_for_key(&manager, "user:2", "Ahmed"), "second put should succeed") ||
        !expect_true(put_for_key(&manager, "greeting", "Hello world"), "third put should succeed") ||
        !expect_true(get_for_key(&manager, "user:1") != 0, "first get should find value") ||
        !expect_true(get_for_key(&manager, "greeting") != 0, "second get should find value") ||
        !expect_true(del_for_key(&manager, "user:2"), "delete should succeed") ||
        !expect_true(shard_manager_get_total_metrics(&manager, &totals), "total metrics should succeed")) {
        shard_manager_free(&manager);
        cleanup_data_dir(data_path, 4);
        return 1;
    }

    if (!expect_true(totals.key_count == 2, "total keys should reflect delete") ||
        !expect_true(totals.estimated_size_bytes > 0, "total estimated size should be positive") ||
        !expect_true(totals.read_ops == 2, "read counter should be updated") ||
        !expect_true(totals.write_ops == 3, "write counter should be updated") ||
        !expect_true(totals.delete_ops == 1, "delete counter should be updated")) {
        shard_manager_free(&manager);
        cleanup_data_dir(data_path, 4);
        return 1;
    }

    for (i = 0; i < manager.shard_count; i++) {
        Shard *shard = shard_manager_get_by_id(&manager, i);
        ShardMetrics metrics;
        if (!expect_true(shard != 0, "shard lookup should succeed") ||
            !expect_true(shard_get_metrics(shard, &metrics), "shard metrics should succeed") ||
            !expect_true(metrics.shard_id == i, "shard id should be valid")) {
            shard_manager_free(&manager);
            cleanup_data_dir(data_path, 4);
            return 1;
        }
    }

    shard_manager_free(&manager);
    cleanup_data_dir(data_path, 4);

    printf("test_metrics passed\n");
    return 0;
}
