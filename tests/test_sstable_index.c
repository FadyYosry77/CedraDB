#include "common/fs.h"
#include "storage/kv_store.h"
#include "storage/sstable.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>

static int expect_true(int condition, const char *message)
{
    if (!condition) {
        fprintf(stderr, "test_sstable_index failed: %s\n", message);
        return 0;
    }

    return 1;
}

static int expect_string(const char *actual, const char *expected, const char *message)
{
    if (actual == 0 || strcmp(actual, expected) != 0) {
        fprintf(stderr, "test_sstable_index failed: %s\n", message);
        return 0;
    }

    return 1;
}

static int make_path(char *buffer, size_t size)
{
    int written = snprintf(buffer, size, "/tmp/cedardb_test_sstable_index_%ld", (long)getpid());
    return written > 0 && (size_t)written < size;
}

static void cleanup_dir(const char *path)
{
    char file_path[1024];
    const char *files[] = {
        "sstable_000001.data",
        "sstable_000001.bloom",
        "sstable_000001.index",
        "manifest.txt"
    };
    size_t i = 0;

    for (i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
        int written = snprintf(file_path, sizeof(file_path), "%s/%s", path, files[i]);
        if (written > 0 && (size_t)written < sizeof(file_path)) {
            unlink(file_path);
        }
    }
    rmdir(path);
}

int main(void)
{
    char dir[1024];
    char data_path[1024];
    char index_path[1024];
    char value[256];
    KVStore store;
    SSTableLookupStats stats;
    unsigned long long sequence = 0;
    int tombstone = 0;
    int found = 0;
    int i = 0;

    if (!expect_true(make_path(dir, sizeof(dir)), "path should fit")) {
        return 1;
    }
    cleanup_dir(dir);

    if (!expect_true(cedar_mkdir_p(dir), "dir should be created") ||
        !expect_true(kv_store_init(&store, 64), "store init should succeed")) {
        cleanup_dir(dir);
        return 1;
    }

    for (i = 0; i < 64; i++) {
        char key[32];
        char item_value[64];
        if (snprintf(key, sizeof(key), "key%03d", i) <= 0 ||
            snprintf(item_value, sizeof(item_value), "value %03d with spaces", i) <= 0 ||
            !kv_store_put_record(&store, key, item_value, (unsigned long long)i + 1u, 0)) {
            kv_store_free(&store);
            cleanup_dir(dir);
            return 1;
        }
    }

    if (!expect_true(sstable_write_from_kvstore(dir, "sstable_000001.data", &store, 0), "sstable write should succeed") ||
        !expect_true(snprintf(data_path, sizeof(data_path), "%s/sstable_000001.data", dir) > 0, "data path should format") ||
        !expect_true(sstable_sidecar_path(index_path, sizeof(index_path), data_path, ".index"), "index path should derive") ||
        !expect_true(access(index_path, F_OK) == 0, "index file should exist") ||
        !expect_true(sstable_get_with_stats(data_path,
                                            "key050",
                                            value,
                                            sizeof(value),
                                            &sequence,
                                            &tombstone,
                                            &found,
                                            &stats),
                     "indexed get should succeed") ||
        !expect_true(found && !tombstone && stats.index_used && stats.index_offset > 0, "existing key should use index") ||
        !expect_string(value, "value 050 with spaces", "existing key should return spaced value") ||
        !expect_true(sstable_get_with_stats(data_path,
                                            "key999",
                                            value,
                                            sizeof(value),
                                            &sequence,
                                            &tombstone,
                                            &found,
                                            &stats),
                     "missing get should succeed") ||
        !expect_true(!found, "missing key should not be found")) {
        kv_store_free(&store);
        cleanup_dir(dir);
        return 1;
    }

    kv_store_free(&store);
    cleanup_dir(dir);
    printf("test_sstable_index passed\n");
    return 0;
}
