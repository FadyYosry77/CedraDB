#include "storage/kv_store.h"

#include "common/hash.h"

#include <stdlib.h>
#include <string.h>

static char *kv_strdup(const char *value)
{
    size_t length = 0;
    char *copy = 0;

    if (value == 0) {
        return 0;
    }

    length = strlen(value) + 1;
    copy = malloc(length);
    if (copy == 0) {
        return 0;
    }

    memcpy(copy, value, length);
    return copy;
}

static size_t bucket_index(const KVStore *store, const char *key)
{
    return (size_t)(cedar_hash(key) % store->bucket_count);
}

int kv_store_init(KVStore *store, size_t bucket_count)
{
    if (store == 0 || bucket_count == 0) {
        return 0;
    }

    store->buckets = calloc(bucket_count, sizeof(KVEntry *));
    if (store->buckets == 0) {
        store->bucket_count = 0;
        return 0;
    }

    store->bucket_count = bucket_count;
    return 1;
}

int kv_store_put(KVStore *store, const char *key, const char *value)
{
    return kv_store_put_record(store, key, value, 0, 0);
}

int kv_store_put_record(
    KVStore *store,
    const char *key,
    const char *value,
    unsigned long long sequence,
    int tombstone)
{
    size_t index = 0;
    KVEntry *entry = 0;
    char *value_copy = 0;
    char *key_copy = 0;

    if (store == 0 || store->buckets == 0 || store->bucket_count == 0 || key == 0 || (value == 0 && !tombstone)) {
        return 0;
    }

    if (!tombstone) {
        value_copy = kv_strdup(value);
        if (value_copy == 0) {
            return 0;
        }
    }

    index = bucket_index(store, key);
    entry = store->buckets[index];
    while (entry != 0) {
        if (strcmp(entry->key, key) == 0) {
            free(entry->value);
            entry->value = value_copy;
            entry->sequence = sequence;
            entry->tombstone = tombstone ? 1 : 0;
            return 1;
        }
        entry = entry->next;
    }

    key_copy = kv_strdup(key);
    entry = malloc(sizeof(*entry));
    if (key_copy == 0 || entry == 0) {
        free(key_copy);
        free(value_copy);
        free(entry);
        return 0;
    }

    entry->key = key_copy;
    entry->value = value_copy;
    entry->sequence = sequence;
    entry->tombstone = tombstone ? 1 : 0;
    entry->next = store->buckets[index];
    store->buckets[index] = entry;
    return 1;
}

const char *kv_store_get(KVStore *store, const char *key)
{
    const char *value = 0;
    int found = 0;
    int tombstone = 0;

    if (!kv_store_get_record(store, key, &value, 0, &tombstone, &found) || !found || tombstone) {
        return 0;
    }

    return value;
}

int kv_store_get_record(
    KVStore *store,
    const char *key,
    const char **out_value,
    unsigned long long *out_sequence,
    int *out_tombstone,
    int *out_found)
{
    size_t index = 0;
    KVEntry *entry = 0;

    if (out_found != 0) {
        *out_found = 0;
    }
    if (out_value != 0) {
        *out_value = 0;
    }
    if (out_sequence != 0) {
        *out_sequence = 0;
    }
    if (out_tombstone != 0) {
        *out_tombstone = 0;
    }

    if (store == 0 || store->buckets == 0 || store->bucket_count == 0 || key == 0) {
        return 0;
    }

    index = bucket_index(store, key);
    entry = store->buckets[index];
    while (entry != 0) {
        if (strcmp(entry->key, key) == 0) {
            if (out_found != 0) {
                *out_found = 1;
            }
            if (out_value != 0) {
                *out_value = entry->value;
            }
            if (out_sequence != 0) {
                *out_sequence = entry->sequence;
            }
            if (out_tombstone != 0) {
                *out_tombstone = entry->tombstone;
            }
            return 1;
        }
        entry = entry->next;
    }

    return 1;
}

int kv_store_del(KVStore *store, const char *key)
{
    return kv_store_put_record(store, key, 0, 0, 1);
}

int kv_store_foreach(KVStore *store, KVIteratorFn fn, void *ctx)
{
    size_t i = 0;

    if (store == 0 || store->buckets == 0 || store->bucket_count == 0 || fn == 0) {
        return 0;
    }

    for (i = 0; i < store->bucket_count; i++) {
        KVEntry *entry = store->buckets[i];
        while (entry != 0) {
            if (!entry->tombstone && !fn(entry->key, entry->value, ctx)) {
                return 0;
            }
            entry = entry->next;
        }
    }

    return 1;
}

int kv_store_foreach_record(KVStore *store, KVRecordIteratorFn fn, void *ctx)
{
    size_t i = 0;

    if (store == 0 || store->buckets == 0 || store->bucket_count == 0 || fn == 0) {
        return 0;
    }

    for (i = 0; i < store->bucket_count; i++) {
        KVEntry *entry = store->buckets[i];
        while (entry != 0) {
            if (!fn(entry->key, entry->value, entry->sequence, entry->tombstone, ctx)) {
                return 0;
            }
            entry = entry->next;
        }
    }

    return 1;
}

int kv_store_clear(KVStore *store)
{
    size_t i = 0;

    if (store == 0 || store->buckets == 0 || store->bucket_count == 0) {
        return 0;
    }

    for (i = 0; i < store->bucket_count; i++) {
        KVEntry *entry = store->buckets[i];
        store->buckets[i] = 0;
        while (entry != 0) {
            KVEntry *next = entry->next;
            free(entry->key);
            free(entry->value);
            free(entry);
            entry = next;
        }
    }

    return 1;
}

size_t kv_store_count(KVStore *store)
{
    size_t i = 0;
    size_t count = 0;

    if (store == 0 || store->buckets == 0 || store->bucket_count == 0) {
        return 0;
    }

    for (i = 0; i < store->bucket_count; i++) {
        KVEntry *entry = store->buckets[i];
        while (entry != 0) {
            if (!entry->tombstone) {
                count++;
            }
            entry = entry->next;
        }
    }

    return count;
}

size_t kv_store_entry_count(KVStore *store)
{
    size_t i = 0;
    size_t count = 0;

    if (store == 0 || store->buckets == 0 || store->bucket_count == 0) {
        return 0;
    }

    for (i = 0; i < store->bucket_count; i++) {
        KVEntry *entry = store->buckets[i];
        while (entry != 0) {
            count++;
            entry = entry->next;
        }
    }

    return count;
}

size_t kv_store_estimated_size_bytes(KVStore *store)
{
    size_t i = 0;
    size_t total = 0;

    if (store == 0 || store->buckets == 0 || store->bucket_count == 0) {
        return 0;
    }

    for (i = 0; i < store->bucket_count; i++) {
        KVEntry *entry = store->buckets[i];
        while (entry != 0) {
            if (!entry->tombstone) {
                total += strlen(entry->key) + strlen(entry->value);
            }
            entry = entry->next;
        }
    }

    return total;
}

void kv_store_free(KVStore *store)
{
    if (store == 0 || store->buckets == 0) {
        return;
    }

    kv_store_clear(store);
    free(store->buckets);
    store->buckets = 0;
    store->bucket_count = 0;
}
