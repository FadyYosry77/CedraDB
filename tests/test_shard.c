#include "node/shard.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>

static int expect_true(int condition, const char *message)
{
    if (!condition) {
        fprintf(stderr, "test_shard failed: %s\n", message);
        return 0;
    }

    return 1;
}

static int expect_string(const char *actual, const char *expected, const char *message)
{
    if (actual == 0 || strcmp(actual, expected) != 0) {
        fprintf(stderr, "test_shard failed: %s\n", message);
        return 0;
    }

    return 1;
}

static int make_test_path(char *buffer, size_t size)
{
    int written = snprintf(buffer, size, "/tmp/cedardb_test_shard_%ld", (long)getpid());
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
    Shard *first_shard = 0;
    int first_shard_id = -1;

    if (!expect_true(make_test_path(data_path, sizeof(data_path)), "test path should fit")) {
        return 1;
    }
    cleanup_data_dir(data_path, 4);

    if (!expect_true(shard_manager_init(&manager, 4, data_path), "manager init should succeed")) {
        return 1;
    }

    first_shard = shard_manager_get_for_key(&manager, "user:1");
    if (!expect_true(first_shard != 0, "key should map to a shard")) {
        shard_manager_free(&manager);
        cleanup_data_dir(data_path, 4);
        return 1;
    }
    first_shard_id = first_shard->shard_id;

    if (!expect_true(shard_manager_get_by_id(&manager, first_shard_id) == first_shard, "lookup by id should return shard") ||
        !expect_true(put_for_key(&manager, "user:1", "Linda"), "put user:1 should succeed") ||
        !expect_true(put_for_key(&manager, "greeting", "Hello world"), "put greeting should succeed") ||
        !expect_true(put_for_key(&manager, "temp", "delete me"), "put temp should succeed") ||
        !expect_string(get_for_key(&manager, "user:1"), "Linda", "user:1 should be readable") ||
        !expect_string(get_for_key(&manager, "greeting"), "Hello world", "greeting should be readable") ||
        !expect_true(shard_manager_total_keys(&manager) == 3, "total key count should be 3") ||
        !expect_true(del_for_key(&manager, "temp"), "delete should succeed") ||
        !expect_true(get_for_key(&manager, "temp") == 0, "deleted key should be missing") ||
        !expect_true(shard_manager_total_keys(&manager) == 2, "total key count should be 2 after delete")) {
        shard_manager_free(&manager);
        cleanup_data_dir(data_path, 4);
        return 1;
    }

    shard_manager_free(&manager);

    if (!expect_true(shard_manager_init(&manager, 4, data_path), "manager recovery init should succeed") ||
        !expect_string(get_for_key(&manager, "user:1"), "Linda", "user:1 should recover") ||
        !expect_string(get_for_key(&manager, "greeting"), "Hello world", "greeting should recover") ||
        !expect_true(get_for_key(&manager, "temp") == 0, "deleted key should stay missing after recovery") ||
        !expect_true(shard_manager_total_keys(&manager) == 2, "recovered total key count should be 2")) {
        shard_manager_free(&manager);
        cleanup_data_dir(data_path, 4);
        return 1;
    }

    shard_manager_free(&manager);
    cleanup_data_dir(data_path, 4);

    printf("test_shard passed\n");
    return 0;
}
