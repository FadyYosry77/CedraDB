#include "node/shard.h"

#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int expect_true(int condition, const char *message)
{
    if (!condition) {
        fprintf(stderr, "test_flush failed: %s\n", message);
        return 0;
    }

    return 1;
}

static int expect_string(const char *actual, const char *expected, const char *message)
{
    if (actual == 0 || strcmp(actual, expected) != 0) {
        fprintf(stderr, "test_flush failed: %s\n", message);
        return 0;
    }

    return 1;
}

static int make_path(char *buffer, size_t size)
{
    int written = snprintf(buffer, size, "/tmp/cedardb_test_flush_%ld", (long)getpid());
    return written > 0 && (size_t)written < size;
}

static void cleanup_tree(const char *path)
{
    DIR *dir = opendir(path);
    struct dirent *entry = 0;

    if (dir != 0) {
        while ((entry = readdir(dir)) != 0) {
            char child[1024];
            struct stat st;
            int written = 0;

            if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
                continue;
            }

            written = snprintf(child, sizeof(child), "%s/%s", path, entry->d_name);
            if (written <= 0 || (size_t)written >= sizeof(child)) {
                continue;
            }
            if (stat(child, &st) == 0 && S_ISDIR(st.st_mode)) {
                cleanup_tree(child);
            } else {
                unlink(child);
            }
        }
        closedir(dir);
    }

    rmdir(path);
}

static long file_size(const char *path)
{
    struct stat st;

    if (stat(path, &st) != 0) {
        return -1;
    }

    return (long)st.st_size;
}

int main(void)
{
    char data_path[1024];
    char wal_path[1024];
    ShardManager manager;
    Shard *shard = 0;

    if (!expect_true(make_path(data_path, sizeof(data_path)), "data path should fit")) {
        return 1;
    }
    cleanup_tree(data_path);

    if (!expect_true(shard_manager_init_with_flush_threshold(&manager, 1, data_path, 3), "manager init should succeed")) {
        cleanup_tree(data_path);
        return 1;
    }
    shard = shard_manager_get_by_id(&manager, 0);
    if (!expect_true(shard != 0, "shard should exist") ||
        !expect_true(shard_put(shard, "a", "one"), "put a should succeed") ||
        !expect_true(shard_put(shard, "b", "two"), "put b should succeed") ||
        !expect_true(shard_put(shard, "c", "three"), "put c should trigger flush") ||
        !expect_true(shard_sstable_count(shard) == 1, "one SSTable should exist after threshold") ||
        !expect_true(shard_memtable_entries(shard) == 0, "memtable should clear after flush") ||
        !expect_string(shard_get(shard, "a"), "one", "a should read from SSTable")) {
        shard_manager_free(&manager);
        cleanup_tree(data_path);
        return 1;
    }

    if (!expect_true(snprintf(wal_path, sizeof(wal_path), "%s/shard_0/wal.log", data_path) > 0, "wal path should format") ||
        !expect_true(file_size(wal_path) == 0, "WAL should be truncated after flush")) {
        shard_manager_free(&manager);
        cleanup_tree(data_path);
        return 1;
    }

    if (!expect_true(shard_put(shard, "d", "four"), "put d should succeed") ||
        !expect_true(shard_del(shard, "b"), "delete b should succeed") ||
        !expect_true(shard_put(shard, "e", "five"), "put e should trigger second flush") ||
        !expect_true(shard_sstable_count(shard) == 2, "two SSTables should exist") ||
        !expect_true(shard_get(shard, "b") == 0, "b tombstone should hide old value")) {
        shard_manager_free(&manager);
        cleanup_tree(data_path);
        return 1;
    }

    shard_manager_free(&manager);

    if (!expect_true(shard_manager_init_with_flush_threshold(&manager, 1, data_path, 3), "manager restart should succeed")) {
        cleanup_tree(data_path);
        return 1;
    }
    shard = shard_manager_get_by_id(&manager, 0);
    if (!expect_true(shard != 0, "restarted shard should exist") ||
        !expect_string(shard_get(shard, "a"), "one", "a should recover from SSTable") ||
        !expect_string(shard_get(shard, "d"), "four", "d should recover from SSTable") ||
        !expect_true(shard_get(shard, "b") == 0, "deleted b should stay missing after restart")) {
        shard_manager_free(&manager);
        cleanup_tree(data_path);
        return 1;
    }

    shard_manager_free(&manager);
    cleanup_tree(data_path);
    printf("test_flush passed\n");
    return 0;
}
