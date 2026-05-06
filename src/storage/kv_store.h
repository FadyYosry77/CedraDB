#ifndef CEDARDB_STORAGE_KV_STORE_H
#define CEDARDB_STORAGE_KV_STORE_H

#include <stddef.h>

typedef struct KVEntry {
    char *key;
    char *value;
    unsigned long long sequence;
    int tombstone;
    struct KVEntry *next;
} KVEntry;

typedef struct KVStore {
    KVEntry **buckets;
    size_t bucket_count;
} KVStore;

typedef int (*KVIteratorFn)(const char *key, const char *value, void *ctx);
typedef int (*KVRecordIteratorFn)(
    const char *key,
    const char *value,
    unsigned long long sequence,
    int tombstone,
    void *ctx);

int kv_store_init(KVStore *store, size_t bucket_count);
int kv_store_put(KVStore *store, const char *key, const char *value);
int kv_store_put_record(
    KVStore *store,
    const char *key,
    const char *value,
    unsigned long long sequence,
    int tombstone);
const char *kv_store_get(KVStore *store, const char *key);
int kv_store_get_record(
    KVStore *store,
    const char *key,
    const char **out_value,
    unsigned long long *out_sequence,
    int *out_tombstone,
    int *out_found);
int kv_store_del(KVStore *store, const char *key);
int kv_store_foreach(KVStore *store, KVIteratorFn fn, void *ctx);
int kv_store_foreach_record(KVStore *store, KVRecordIteratorFn fn, void *ctx);
int kv_store_clear(KVStore *store);
size_t kv_store_count(KVStore *store);
size_t kv_store_entry_count(KVStore *store);
size_t kv_store_estimated_size_bytes(KVStore *store);
void kv_store_free(KVStore *store);

#endif
