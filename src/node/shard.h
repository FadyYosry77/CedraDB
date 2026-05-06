#ifndef CEDARDB_NODE_SHARD_H
#define CEDARDB_NODE_SHARD_H

#include "storage/kv_store.h"
#include "storage/sstable.h"
#include "storage/wal.h"

#include <stddef.h>

typedef struct ShardMetrics {
    int shard_id;
    size_t key_count;
    size_t estimated_size_bytes;
    unsigned long long read_ops;
    unsigned long long write_ops;
    unsigned long long delete_ops;
} ShardMetrics;

typedef struct Shard {
    int shard_id;
    KVStore store;
    WAL wal;
    char data_path[1024];
    unsigned long long read_ops;
    unsigned long long write_ops;
    unsigned long long delete_ops;
    unsigned long long sequence;
    size_t memtable_write_count;
    size_t flush_threshold;
    int next_sstable_id;
    SSTableList sstables;
    char read_buffer[4096];
} Shard;

typedef struct ShardManager {
    Shard *shards;
    int shard_count;
} ShardManager;

typedef struct ShardDebugGetPath {
    int shard_id;
    int memtable_found;
    int memtable_tombstone;
    int sstables_checked;
    int sstables_skipped_by_bloom;
    int index_seeks;
    int result_found;
    int result_tombstone;
} ShardDebugGetPath;

int shard_manager_init(ShardManager *manager, int shard_count, const char *node_data_path);
int shard_manager_init_with_flush_threshold(
    ShardManager *manager,
    int shard_count,
    const char *node_data_path,
    size_t flush_threshold);
void shard_manager_free(ShardManager *manager);

Shard *shard_manager_get_for_key(ShardManager *manager, const char *key);
Shard *shard_manager_get_by_id(ShardManager *manager, int shard_id);
size_t shard_manager_total_keys(ShardManager *manager);
int shard_get_metrics(Shard *shard, ShardMetrics *out);
int shard_manager_get_total_metrics(ShardManager *manager, ShardMetrics *out_total);
size_t shard_sstable_count(Shard *shard);
size_t shard_memtable_entries(Shard *shard);
size_t shard_bloom_filter_count(Shard *shard);
size_t shard_index_count(Shard *shard);
int shard_manager_total_sstables(ShardManager *manager);

int shard_put(Shard *shard, const char *key, const char *value);
const char *shard_get(Shard *shard, const char *key);
int shard_del(Shard *shard, const char *key);
int shard_clear(Shard *shard);
int shard_flush(Shard *shard);
int shard_compact(Shard *shard, int *old_sstables, int *new_sstables);
int shard_snapshot_foreach(Shard *shard, KVIteratorFn fn, void *ctx);
int shard_debug_get_path(Shard *shard, const char *key, ShardDebugGetPath *out);

#endif
