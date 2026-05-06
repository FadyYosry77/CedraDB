#include "node/shard.h"

#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int expect_true(int condition, const char *message)
{
    if (!condition) {
        fprintf(stderr, "test_compaction failed: %s\n", message);
        return 0;
    }

    return 1;
}

static int expect_string(const char *actual, const char *expected, const char *message)
{
    if (actual == 0 || strcmp(actual, expected) != 0) {
        fprintf(stderr, "test_compaction failed: %s\n", message);
        return 0;
    }

    return 1;
}

static int make_path(char *buffer, size_t size)
{
    int written = snprintf(buffer, size, "/tmp/cedardb_test_compaction_%ld", (long)getpid());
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

int main(void)
{
    char data_path[1024];
    ShardManager manager;
    Shard *shard = 0;
    int old_sstables = 0;
    int new_sstables = 0;

    if (!expect_true(make_path(data_path, sizeof(data_path)), "data path should fit")) {
        return 1;
    }
    cleanup_tree(data_path);

    if (!expect_true(shard_manager_init_with_flush_threshold(&manager, 1, data_path, 2), "manager init should succeed")) {
        cleanup_tree(data_path);
        return 1;
    }

    shard = shard_manager_get_by_id(&manager, 0);
    if (!expect_true(shard != 0, "shard should exist") ||
        !expect_true(shard_put(shard, "k", "old"), "put old should succeed") ||
        !expect_true(shard_put(shard, "x", "keep"), "first flush should succeed") ||
        !expect_true(shard_put(shard, "k", "new"), "put new should succeed") ||
        !expect_true(shard_put(shard, "y", "live"), "second flush should succeed") ||
        !expect_true(shard_del(shard, "x"), "delete x should succeed") ||
        !expect_true(shard_put(shard, "z", "last"), "third flush should succeed") ||
        !expect_true(shard_sstable_count(shard) == 3, "three SSTables should exist before compaction") ||
        !expect_string(shard_get(shard, "k"), "new", "latest value should win before compaction") ||
        !expect_true(shard_get(shard, "x") == 0, "tombstone should hide x before compaction") ||
        !expect_true(shard_compact(shard, &old_sstables, &new_sstables), "compaction should succeed") ||
        !expect_true(old_sstables == 3 && new_sstables == 1, "compaction should replace three SSTables with one") ||
        !expect_string(shard_get(shard, "k"), "new", "latest value should remain after compaction") ||
        !expect_true(shard_get(shard, "x") == 0, "tombstoned value should remain missing after compaction")) {
        shard_manager_free(&manager);
        cleanup_tree(data_path);
        return 1;
    }

    shard_manager_free(&manager);

    if (!expect_true(shard_manager_init_with_flush_threshold(&manager, 1, data_path, 2), "restart after compaction should succeed")) {
        cleanup_tree(data_path);
        return 1;
    }
    shard = shard_manager_get_by_id(&manager, 0);
    if (!expect_true(shard != 0, "restarted shard should exist") ||
        !expect_true(shard_sstable_count(shard) == 1, "manifest should keep one compacted SSTable") ||
        !expect_string(shard_get(shard, "k"), "new", "compacted latest value should recover") ||
        !expect_true(shard_get(shard, "x") == 0, "compacted tombstone removal should recover missing")) {
        shard_manager_free(&manager);
        cleanup_tree(data_path);
        return 1;
    }

    shard_manager_free(&manager);
    cleanup_tree(data_path);
    printf("test_compaction passed\n");
    return 0;
}
