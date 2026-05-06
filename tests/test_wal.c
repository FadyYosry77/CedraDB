#include "storage/kv_store.h"
#include "storage/wal.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>

static int expect_true(int condition, const char *message)
{
    if (!condition) {
        fprintf(stderr, "test_wal failed: %s\n", message);
        return 0;
    }

    return 1;
}

static int expect_string(const char *actual, const char *expected, const char *message)
{
    if (actual == 0 || strcmp(actual, expected) != 0) {
        fprintf(stderr, "test_wal failed: %s\n", message);
        return 0;
    }

    return 1;
}

static void cleanup_data_dir(const char *data_path)
{
    char wal_path[1024];
    int written = snprintf(wal_path, sizeof(wal_path), "%s/wal.log", data_path);

    if (written > 0 && (size_t)written < sizeof(wal_path)) {
        unlink(wal_path);
    }
    rmdir(data_path);
}

static int make_test_path(char *buffer, size_t size, const char *name)
{
    int written = snprintf(buffer, size, "/tmp/cedardb_test_wal_%ld_%s", (long)getpid(), name);
    return written > 0 && (size_t)written < size;
}

static int test_replay_puts_and_delete(void)
{
    char data_path[1024];
    WAL wal;
    KVStore store;

    if (!expect_true(make_test_path(data_path, sizeof(data_path), "records"), "test path should fit")) {
        return 0;
    }
    cleanup_data_dir(data_path);

    if (!expect_true(wal_open(&wal, data_path), "wal_open should create and open WAL")) {
        return 0;
    }
    if (!expect_true(wal_append_put(&wal, "user:1", "Linda"), "append first PUT should succeed") ||
        !expect_true(wal_append_put(&wal, "greeting", "Hello world"), "append spaced value should succeed") ||
        !expect_true(wal_append_del(&wal, "user:1"), "append DEL should succeed")) {
        wal_close(&wal);
        cleanup_data_dir(data_path);
        return 0;
    }
    wal_close(&wal);

    if (!expect_true(kv_store_init(&store, 16), "store init should succeed")) {
        cleanup_data_dir(data_path);
        return 0;
    }
    if (!expect_true(wal_replay(data_path, &store), "wal_replay should succeed")) {
        kv_store_free(&store);
        cleanup_data_dir(data_path);
        return 0;
    }
    if (!expect_true(kv_store_get(&store, "user:1") == 0, "deleted key should not be recovered") ||
        !expect_string(kv_store_get(&store, "greeting"), "Hello world", "spaced value should recover")) {
        kv_store_free(&store);
        cleanup_data_dir(data_path);
        return 0;
    }

    kv_store_free(&store);
    cleanup_data_dir(data_path);
    return 1;
}

static int test_missing_wal(void)
{
    char data_path[1024];
    KVStore store;

    if (!expect_true(make_test_path(data_path, sizeof(data_path), "missing"), "test path should fit")) {
        return 0;
    }
    cleanup_data_dir(data_path);

    if (!expect_true(kv_store_init(&store, 16), "store init should succeed")) {
        return 0;
    }
    if (!expect_true(wal_replay(data_path, &store), "missing WAL replay should succeed")) {
        kv_store_free(&store);
        return 0;
    }
    if (!expect_true(kv_store_get(&store, "anything") == 0, "missing WAL should leave store empty")) {
        kv_store_free(&store);
        return 0;
    }

    kv_store_free(&store);
    return 1;
}

static int test_update_replay(void)
{
    char data_path[1024];
    WAL wal;
    KVStore store;

    if (!expect_true(make_test_path(data_path, sizeof(data_path), "update"), "test path should fit")) {
        return 0;
    }
    cleanup_data_dir(data_path);

    if (!expect_true(wal_open(&wal, data_path), "wal_open should succeed")) {
        return 0;
    }
    if (!expect_true(wal_append_put(&wal, "user:1", "Linda"), "append first value should succeed") ||
        !expect_true(wal_append_put(&wal, "user:1", "Mona"), "append updated value should succeed")) {
        wal_close(&wal);
        cleanup_data_dir(data_path);
        return 0;
    }
    wal_close(&wal);

    if (!expect_true(kv_store_init(&store, 16), "store init should succeed")) {
        cleanup_data_dir(data_path);
        return 0;
    }
    if (!expect_true(wal_replay(data_path, &store), "wal_replay should succeed") ||
        !expect_string(kv_store_get(&store, "user:1"), "Mona", "last PUT should win")) {
        kv_store_free(&store);
        cleanup_data_dir(data_path);
        return 0;
    }

    kv_store_free(&store);
    cleanup_data_dir(data_path);
    return 1;
}

int main(void)
{
    if (!test_replay_puts_and_delete()) {
        return 1;
    }
    if (!test_missing_wal()) {
        return 1;
    }
    if (!test_update_replay()) {
        return 1;
    }

    printf("test_wal passed\n");
    return 0;
}
