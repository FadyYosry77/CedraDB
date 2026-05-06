#ifndef CEDARDB_STORAGE_SSTABLE_H
#define CEDARDB_STORAGE_SSTABLE_H

#include "storage/kv_store.h"

#include <stddef.h>

typedef struct SSTableList {
    char **files;
    int count;
    int capacity;
} SSTableList;

typedef struct SSTableLookupStats {
    int bloom_checked;
    int bloom_skipped;
    int bloom_fallback;
    int index_used;
    int index_fallback;
    long index_offset;
    int records_scanned;
} SSTableLookupStats;

int sstable_list_load(SSTableList *list, const char *shard_path);
int sstable_list_add(SSTableList *list, const char *filename);
int sstable_list_save(const SSTableList *list, const char *shard_path);
void sstable_list_free(SSTableList *list);

int sstable_write_from_kvstore(
    const char *shard_path,
    const char *filename,
    KVStore *store,
    unsigned long long sequence_hint);

int sstable_write_live_from_kvstore(
    const char *shard_path,
    const char *filename,
    KVStore *store,
    unsigned long long sequence_hint);

int sstable_get(
    const char *filepath,
    const char *key,
    char *out_value,
    size_t out_value_size,
    unsigned long long *out_sequence,
    int *out_tombstone,
    int *out_found);

int sstable_get_with_stats(
    const char *filepath,
    const char *key,
    char *out_value,
    size_t out_value_size,
    unsigned long long *out_sequence,
    int *out_tombstone,
    int *out_found,
    SSTableLookupStats *stats);

int sstable_apply_to_store(const char *filepath, KVStore *store);
int sstable_scan_max_sequence(const char *filepath, unsigned long long *out_max_sequence);
int sstable_sidecar_path(char *out, size_t out_size, const char *data_filepath, const char *extension);

int sstable_compact(
    const char *shard_path,
    SSTableList *list,
    const char *new_filename);

#endif
