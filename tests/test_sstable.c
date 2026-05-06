#include "common/fs.h"
#include "storage/kv_store.h"
#include "storage/sstable.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>

static int expect_true(int condition, const char *message)
{
    if (!condition) {
        fprintf(stderr, "test_sstable failed: %s\n", message);
        return 0;
    }

    return 1;
}

static int expect_string(const char *actual, const char *expected, const char *message)
{
    if (actual == 0 || strcmp(actual, expected) != 0) {
        fprintf(stderr, "test_sstable failed: %s\n", message);
        return 0;
    }

    return 1;
}

static int make_path(char *buffer, size_t size)
{
    int written = snprintf(buffer, size, "/tmp/cedardb_test_sstable_%ld", (long)getpid());
    return written > 0 && (size_t)written < size;
}

static void cleanup_dir(const char *path)
{
    char file_path[1024];
    int written = snprintf(file_path, sizeof(file_path), "%s/sstable_000001.data", path);
    if (written > 0 && (size_t)written < sizeof(file_path)) {
        unlink(file_path);
    }
    written = snprintf(file_path, sizeof(file_path), "%s/sstable_000001.bloom", path);
    if (written > 0 && (size_t)written < sizeof(file_path)) {
        unlink(file_path);
    }
    written = snprintf(file_path, sizeof(file_path), "%s/sstable_000001.index", path);
    if (written > 0 && (size_t)written < sizeof(file_path)) {
        unlink(file_path);
    }
    written = snprintf(file_path, sizeof(file_path), "%s/manifest.txt", path);
    if (written > 0 && (size_t)written < sizeof(file_path)) {
        unlink(file_path);
    }
    rmdir(path);
}

int main(void)
{
    char dir[1024];
    char filepath[1024];
    char value[256];
    KVStore store;
    unsigned long long sequence = 0;
    int tombstone = 0;
    int found = 0;

    if (!expect_true(make_path(dir, sizeof(dir)), "test path should fit")) {
        return 1;
    }
    cleanup_dir(dir);

    if (!expect_true(cedar_mkdir_p(dir), "test dir should be created") ||
        !expect_true(kv_store_init(&store, 16), "kv init should succeed") ||
        !expect_true(kv_store_put_record(&store, "user:1", "Linda", 101, 0), "put record should succeed") ||
        !expect_true(kv_store_put_record(&store, "greeting", "Hello world", 102, 0), "spaced value should store") ||
        !expect_true(kv_store_put_record(&store, "deleted", 0, 103, 1), "tombstone should store") ||
        !expect_true(sstable_write_from_kvstore(dir, "sstable_000001.data", &store, 0), "sstable write should succeed")) {
        kv_store_free(&store);
        cleanup_dir(dir);
        return 1;
    }

    if (!expect_true(snprintf(filepath, sizeof(filepath), "%s/sstable_000001.data", dir) > 0, "filepath should format") ||
        !expect_true(sstable_get(filepath, "greeting", value, sizeof(value), &sequence, &tombstone, &found), "sstable get should succeed") ||
        !expect_true(found && !tombstone && sequence == 102, "greeting should be found as live record") ||
        !expect_string(value, "Hello world", "spaced value should read back") ||
        !expect_true(sstable_get(filepath, "missing", value, sizeof(value), &sequence, &tombstone, &found), "missing lookup should succeed") ||
        !expect_true(!found, "missing key should not be found") ||
        !expect_true(sstable_get(filepath, "deleted", value, sizeof(value), &sequence, &tombstone, &found), "tombstone lookup should succeed") ||
        !expect_true(found && tombstone && sequence == 103, "deleted key should read as tombstone")) {
        kv_store_free(&store);
        cleanup_dir(dir);
        return 1;
    }

    kv_store_free(&store);
    cleanup_dir(dir);
    printf("test_sstable passed\n");
    return 0;
}
