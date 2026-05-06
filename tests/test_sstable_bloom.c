#include "common/fs.h"
#include "storage/kv_store.h"
#include "storage/sstable.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>

static int expect_true(int condition, const char *message)
{
    if (!condition) {
        fprintf(stderr, "test_sstable_bloom failed: %s\n", message);
        return 0;
    }

    return 1;
}

static int expect_string(const char *actual, const char *expected, const char *message)
{
    if (actual == 0 || strcmp(actual, expected) != 0) {
        fprintf(stderr, "test_sstable_bloom failed: %s\n", message);
        return 0;
    }

    return 1;
}

static int make_path(char *buffer, size_t size)
{
    int written = snprintf(buffer, size, "/tmp/cedardb_test_sstable_bloom_%ld", (long)getpid());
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

static int corrupt_file(const char *path)
{
    FILE *file = fopen(path, "wb");

    if (file == 0) {
        return 0;
    }
    if (fputs("bad bloom", file) == EOF) {
        fclose(file);
        return 0;
    }

    return fclose(file) == 0;
}

int main(void)
{
    char dir[1024];
    char data_path[1024];
    char bloom_path[1024];
    char value[256];
    KVStore store;
    SSTableLookupStats stats;
    unsigned long long sequence = 0;
    int tombstone = 0;
    int found = 0;
    int skipped = 0;
    int i = 0;

    if (!expect_true(make_path(dir, sizeof(dir)), "path should fit")) {
        return 1;
    }
    cleanup_dir(dir);

    if (!expect_true(cedar_mkdir_p(dir), "dir should be created") ||
        !expect_true(kv_store_init(&store, 16), "store init should succeed") ||
        !expect_true(kv_store_put_record(&store, "alpha", "one", 1, 0), "put alpha should succeed") ||
        !expect_true(kv_store_put_record(&store, "beta", "two", 2, 0), "put beta should succeed") ||
        !expect_true(kv_store_put_record(&store, "gamma", "three", 3, 0), "put gamma should succeed") ||
        !expect_true(sstable_write_from_kvstore(dir, "sstable_000001.data", &store, 0), "sstable write should succeed") ||
        !expect_true(snprintf(data_path, sizeof(data_path), "%s/sstable_000001.data", dir) > 0, "data path should format") ||
        !expect_true(sstable_sidecar_path(bloom_path, sizeof(bloom_path), data_path, ".bloom"), "bloom path should derive") ||
        !expect_true(access(bloom_path, F_OK) == 0, "bloom file should exist") ||
        !expect_true(sstable_get_with_stats(data_path,
                                            "beta",
                                            value,
                                            sizeof(value),
                                            &sequence,
                                            &tombstone,
                                            &found,
                                            &stats),
                     "existing get should succeed") ||
        !expect_true(found && stats.bloom_checked && !stats.bloom_skipped, "existing key should pass bloom") ||
        !expect_string(value, "two", "existing key should return value")) {
        kv_store_free(&store);
        cleanup_dir(dir);
        return 1;
    }

    for (i = 0; i < 100 && !skipped; i++) {
        char missing[64];
        if (snprintf(missing, sizeof(missing), "missing-key-%d", i) <= 0 ||
            !sstable_get_with_stats(data_path,
                                    missing,
                                    value,
                                    sizeof(value),
                                    &sequence,
                                    &tombstone,
                                    &found,
                                    &stats)) {
            kv_store_free(&store);
            cleanup_dir(dir);
            return 1;
        }
        if (!found && stats.bloom_skipped) {
            skipped = 1;
        }
    }

    if (!expect_true(skipped, "at least one missing key should be skipped by bloom") ||
        !expect_true(corrupt_file(bloom_path), "bloom file should corrupt") ||
        !expect_true(sstable_get_with_stats(data_path,
                                            "gamma",
                                            value,
                                            sizeof(value),
                                            &sequence,
                                            &tombstone,
                                            &found,
                                            &stats),
                     "lookup should fall back with corrupt bloom") ||
        !expect_true(found && stats.bloom_fallback, "corrupt bloom should fall back to scan") ||
        !expect_string(value, "three", "fallback should return value")) {
        kv_store_free(&store);
        cleanup_dir(dir);
        return 1;
    }

    kv_store_free(&store);
    cleanup_dir(dir);
    printf("test_sstable_bloom passed\n");
    return 0;
}
