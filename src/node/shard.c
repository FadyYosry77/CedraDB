#include "node/shard.h"

#include "common/hash.h"

#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define SHARD_STORE_BUCKETS 1024
#define SHARD_DEFAULT_FLUSH_THRESHOLD 1000

static int build_shard_path(char *out, size_t out_size, const char *node_data_path, int shard_id)
{
    int written = 0;

    if (out == 0 || out_size == 0 || node_data_path == 0 || *node_data_path == '\0' || shard_id < 0) {
        return 0;
    }

    written = snprintf(out, out_size, "%s/shard_%d", node_data_path, shard_id);
    return written > 0 && (size_t)written < out_size;
}

static void shard_close(Shard *shard)
{
    if (shard == 0) {
        return;
    }

    wal_close(&shard->wal);
    sstable_list_free(&shard->sstables);
    kv_store_free(&shard->store);
    shard->data_path[0] = '\0';
    shard->shard_id = -1;
}

int shard_manager_init(ShardManager *manager, int shard_count, const char *node_data_path)
{
    return shard_manager_init_with_flush_threshold(manager, shard_count, node_data_path, SHARD_DEFAULT_FLUSH_THRESHOLD);
}

static int build_sstable_path(char *out, size_t out_size, Shard *shard, const char *filename)
{
    int written = 0;

    if (out == 0 || out_size == 0 || shard == 0 || filename == 0) {
        return 0;
    }

    written = snprintf(out, out_size, "%s/%s", shard->data_path, filename);
    return written > 0 && (size_t)written < out_size;
}

static int parse_sstable_id(const char *filename)
{
    int id = 0;

    if (filename == 0) {
        return 0;
    }

    if (sscanf(filename, "sstable_%6d.data", &id) != 1) {
        return 0;
    }

    return id;
}

static int restore_sstable_sequence_and_ids(Shard *shard)
{
    int i = 0;
    int max_id = 0;

    for (i = 0; i < shard->sstables.count; i++) {
        char path[1024];
        unsigned long long max_sequence = 0;
        int id = parse_sstable_id(shard->sstables.files[i]);

        if (id > max_id) {
            max_id = id;
        }

        if (!build_sstable_path(path, sizeof(path), shard, shard->sstables.files[i]) ||
            !sstable_scan_max_sequence(path, &max_sequence)) {
            return 0;
        }
        if (max_sequence > shard->sequence) {
            shard->sequence = max_sequence;
        }
    }

    shard->next_sstable_id = max_id + 1;
    if (shard->next_sstable_id <= 0) {
        shard->next_sstable_id = 1;
    }
    return 1;
}

int shard_manager_init_with_flush_threshold(
    ShardManager *manager,
    int shard_count,
    const char *node_data_path,
    size_t flush_threshold)
{
    int i = 0;

    if (manager == 0 || shard_count <= 0 || node_data_path == 0 || *node_data_path == '\0') {
        return 0;
    }

    manager->shards = calloc((size_t)shard_count, sizeof(Shard));
    if (manager->shards == 0) {
        manager->shard_count = 0;
        return 0;
    }
    manager->shard_count = shard_count;

    for (i = 0; i < shard_count; i++) {
        Shard *shard = &manager->shards[i];
        shard->shard_id = i;
        shard->wal.file = 0;
        shard->wal.path[0] = '\0';
        shard->store.buckets = 0;
        shard->store.bucket_count = 0;
        shard->sstables.files = 0;
        shard->sstables.count = 0;
        shard->sstables.capacity = 0;
        shard->read_ops = 0;
        shard->write_ops = 0;
        shard->delete_ops = 0;
        shard->sequence = 0;
        shard->memtable_write_count = 0;
        shard->flush_threshold = flush_threshold == 0 ? SHARD_DEFAULT_FLUSH_THRESHOLD : flush_threshold;
        shard->next_sstable_id = 1;
        shard->read_buffer[0] = '\0';

        if (!build_shard_path(shard->data_path, sizeof(shard->data_path), node_data_path, i) ||
            !kv_store_init(&shard->store, SHARD_STORE_BUCKETS) ||
            !sstable_list_load(&shard->sstables, shard->data_path) ||
            !restore_sstable_sequence_and_ids(shard)) {
            shard_manager_free(manager);
            return 0;
        }

        {
            unsigned long long wal_sequence = 0;
            if (!wal_replay_with_sequence(shard->data_path, &shard->store, &wal_sequence) ||
                !wal_open(&shard->wal, shard->data_path)) {
                shard_manager_free(manager);
                return 0;
            }
            if (wal_sequence > shard->sequence) {
                shard->sequence = wal_sequence;
            }
        }
    }

    return 1;
}

void shard_manager_free(ShardManager *manager)
{
    int i = 0;

    if (manager == 0 || manager->shards == 0) {
        return;
    }

    for (i = 0; i < manager->shard_count; i++) {
        shard_close(&manager->shards[i]);
    }

    free(manager->shards);
    manager->shards = 0;
    manager->shard_count = 0;
}

Shard *shard_manager_get_for_key(ShardManager *manager, const char *key)
{
    int shard_id = 0;

    if (manager == 0 || manager->shards == 0 || manager->shard_count <= 0 || key == 0) {
        return 0;
    }

    shard_id = (int)(cedar_hash(key) % (uint32_t)manager->shard_count);
    return shard_manager_get_by_id(manager, shard_id);
}

Shard *shard_manager_get_by_id(ShardManager *manager, int shard_id)
{
    if (manager == 0 || manager->shards == 0 || shard_id < 0 || shard_id >= manager->shard_count) {
        return 0;
    }

    return &manager->shards[shard_id];
}

size_t shard_manager_total_keys(ShardManager *manager)
{
    int i = 0;
    size_t total = 0;

    if (manager == 0 || manager->shards == 0) {
        return 0;
    }

    for (i = 0; i < manager->shard_count; i++) {
        ShardMetrics metrics;
        if (!shard_get_metrics(&manager->shards[i], &metrics)) {
            return 0;
        }
        total += metrics.key_count;
    }

    return total;
}

static int copy_record_to_snapshot(
    const char *key,
    const char *value,
    unsigned long long sequence,
    int tombstone,
    void *ctx)
{
    return kv_store_put_record(ctx, key, value, sequence, tombstone);
}

static int shard_build_snapshot(Shard *shard, KVStore *snapshot)
{
    int i = 0;

    if (shard == 0 || snapshot == 0 || !kv_store_init(snapshot, SHARD_STORE_BUCKETS)) {
        return 0;
    }

    for (i = 0; i < shard->sstables.count; i++) {
        char path[1024];
        if (!build_sstable_path(path, sizeof(path), shard, shard->sstables.files[i]) ||
            !sstable_apply_to_store(path, snapshot)) {
            kv_store_free(snapshot);
            return 0;
        }
    }

    if (!kv_store_foreach_record(&shard->store, copy_record_to_snapshot, snapshot)) {
        kv_store_free(snapshot);
        return 0;
    }

    return 1;
}

int shard_get_metrics(Shard *shard, ShardMetrics *out)
{
    KVStore snapshot;

    if (shard == 0 || out == 0) {
        return 0;
    }
    if (!shard_build_snapshot(shard, &snapshot)) {
        return 0;
    }

    out->shard_id = shard->shard_id;
    out->key_count = kv_store_count(&snapshot);
    out->estimated_size_bytes = kv_store_estimated_size_bytes(&snapshot);
    out->read_ops = shard->read_ops;
    out->write_ops = shard->write_ops;
    out->delete_ops = shard->delete_ops;
    kv_store_free(&snapshot);
    return 1;
}

int shard_manager_get_total_metrics(ShardManager *manager, ShardMetrics *out_total)
{
    int i = 0;

    if (manager == 0 || manager->shards == 0 || out_total == 0) {
        return 0;
    }

    out_total->shard_id = -1;
    out_total->key_count = 0;
    out_total->estimated_size_bytes = 0;
    out_total->read_ops = 0;
    out_total->write_ops = 0;
    out_total->delete_ops = 0;

    for (i = 0; i < manager->shard_count; i++) {
        ShardMetrics metrics;
        if (!shard_get_metrics(&manager->shards[i], &metrics)) {
            return 0;
        }
        out_total->key_count += metrics.key_count;
        out_total->estimated_size_bytes += metrics.estimated_size_bytes;
        out_total->read_ops += metrics.read_ops;
        out_total->write_ops += metrics.write_ops;
        out_total->delete_ops += metrics.delete_ops;
    }

    return 1;
}

size_t shard_sstable_count(Shard *shard)
{
    if (shard == 0) {
        return 0;
    }

    return (size_t)shard->sstables.count;
}

size_t shard_memtable_entries(Shard *shard)
{
    if (shard == 0) {
        return 0;
    }

    return kv_store_entry_count(&shard->store);
}

static size_t shard_sidecar_count(Shard *shard, const char *extension)
{
    int i = 0;
    size_t count = 0;

    if (shard == 0 || extension == 0) {
        return 0;
    }

    for (i = 0; i < shard->sstables.count; i++) {
        char data_path[1024];
        char sidecar_path[1024];
        if (build_sstable_path(data_path, sizeof(data_path), shard, shard->sstables.files[i]) &&
            sstable_sidecar_path(sidecar_path, sizeof(sidecar_path), data_path, extension) &&
            access(sidecar_path, F_OK) == 0) {
            count++;
        }
    }

    return count;
}

size_t shard_bloom_filter_count(Shard *shard)
{
    return shard_sidecar_count(shard, ".bloom");
}

size_t shard_index_count(Shard *shard)
{
    return shard_sidecar_count(shard, ".index");
}

int shard_manager_total_sstables(ShardManager *manager)
{
    int i = 0;
    int total = 0;

    if (manager == 0 || manager->shards == 0) {
        return 0;
    }

    for (i = 0; i < manager->shard_count; i++) {
        total += manager->shards[i].sstables.count;
    }

    return total;
}

int shard_flush(Shard *shard)
{
    char filename[64];
    int written = 0;

    if (shard == 0) {
        return 0;
    }
    if (kv_store_entry_count(&shard->store) == 0) {
        return 1;
    }

    written = snprintf(filename, sizeof(filename), "sstable_%06d.data", shard->next_sstable_id);
    if (written <= 0 || (size_t)written >= sizeof(filename)) {
        return 0;
    }

    if (!sstable_write_from_kvstore(shard->data_path, filename, &shard->store, shard->sequence) ||
        !sstable_list_add(&shard->sstables, filename) ||
        !sstable_list_save(&shard->sstables, shard->data_path) ||
        !wal_truncate(&shard->wal) ||
        !kv_store_clear(&shard->store)) {
        return 0;
    }

    shard->next_sstable_id++;
    shard->memtable_write_count = 0;
    return 1;
}

static int maybe_flush(Shard *shard)
{
    if (shard->flush_threshold == 0 || shard->memtable_write_count < shard->flush_threshold) {
        return 1;
    }

    return shard_flush(shard);
}

int shard_put(Shard *shard, const char *key, const char *value)
{
    if (shard == 0) {
        return 0;
    }

    shard->sequence++;
    if (!wal_append_put_record(&shard->wal, key, value, shard->sequence) ||
        !kv_store_put_record(&shard->store, key, value, shard->sequence, 0)) {
        return 0;
    }

    shard->write_ops++;
    shard->memtable_write_count++;
    return maybe_flush(shard);
}

const char *shard_get(Shard *shard, const char *key)
{
    const char *value = 0;
    int found = 0;
    int tombstone = 0;
    int i = 0;

    if (shard == 0) {
        return 0;
    }

    shard->read_ops++;
    if (!kv_store_get_record(&shard->store, key, &value, 0, &tombstone, &found)) {
        return 0;
    }
    if (found) {
        return tombstone ? 0 : value;
    }

    for (i = shard->sstables.count - 1; i >= 0; i--) {
        char path[1024];
        unsigned long long sequence = 0;

        if (!build_sstable_path(path, sizeof(path), shard, shard->sstables.files[i]) ||
            !sstable_get(path,
                         key,
                         shard->read_buffer,
                         sizeof(shard->read_buffer),
                         &sequence,
                         &tombstone,
                         &found)) {
            return 0;
        }
        (void)sequence;
        if (found) {
            return tombstone ? 0 : shard->read_buffer;
        }
    }

    return 0;
}

int shard_del(Shard *shard, const char *key)
{
    if (shard == 0) {
        return 0;
    }

    shard->sequence++;
    if (!wal_append_del_record(&shard->wal, key, shard->sequence) ||
        !kv_store_put_record(&shard->store, key, 0, shard->sequence, 1)) {
        return 0;
    }

    shard->delete_ops++;
    shard->memtable_write_count++;
    return maybe_flush(shard);
}

int shard_clear(Shard *shard)
{
    int i = 0;

    if (shard == 0) {
        return 0;
    }

    if (!kv_store_clear(&shard->store) || !wal_truncate(&shard->wal)) {
        return 0;
    }

    for (i = 0; i < shard->sstables.count; i++) {
        char path[1024];
        if (build_sstable_path(path, sizeof(path), shard, shard->sstables.files[i])) {
            char sidecar_path[1024];
            unlink(path);
            if (sstable_sidecar_path(sidecar_path, sizeof(sidecar_path), path, ".bloom")) {
                unlink(sidecar_path);
            }
            if (sstable_sidecar_path(sidecar_path, sizeof(sidecar_path), path, ".index")) {
                unlink(sidecar_path);
            }
        }
    }
    sstable_list_free(&shard->sstables);
    if (!sstable_list_save(&shard->sstables, shard->data_path)) {
        return 0;
    }
    shard->memtable_write_count = 0;
    return 1;
}

int shard_compact(Shard *shard, int *old_sstables, int *new_sstables)
{
    char filename[64];
    int written = 0;
    int old_count = 0;

    if (shard == 0) {
        return 0;
    }

    old_count = shard->sstables.count;
    if (old_sstables != 0) {
        *old_sstables = old_count;
    }
    if (old_count <= 1) {
        if (new_sstables != 0) {
            *new_sstables = old_count;
        }
        return 1;
    }

    written = snprintf(filename, sizeof(filename), "sstable_%06d.data", shard->next_sstable_id);
    if (written <= 0 || (size_t)written >= sizeof(filename)) {
        return 0;
    }

    if (!sstable_compact(shard->data_path, &shard->sstables, filename)) {
        return 0;
    }

    shard->next_sstable_id++;
    if (new_sstables != 0) {
        *new_sstables = shard->sstables.count;
    }
    return 1;
}

int shard_snapshot_foreach(Shard *shard, KVIteratorFn fn, void *ctx)
{
    KVStore snapshot;
    int ok = 0;

    if (shard == 0 || fn == 0) {
        return 0;
    }

    if (!shard_build_snapshot(shard, &snapshot)) {
        return 0;
    }

    ok = kv_store_foreach(&snapshot, fn, ctx);
    kv_store_free(&snapshot);
    return ok;
}

int shard_debug_get_path(Shard *shard, const char *key, ShardDebugGetPath *out)
{
    const char *value = 0;
    int found = 0;
    int tombstone = 0;
    int i = 0;

    if (shard == 0 || key == 0 || out == 0) {
        return 0;
    }

    memset(out, 0, sizeof(*out));
    out->shard_id = shard->shard_id;

    if (!kv_store_get_record(&shard->store, key, &value, 0, &tombstone, &found)) {
        return 0;
    }
    (void)value;
    if (found) {
        out->memtable_found = 1;
        out->memtable_tombstone = tombstone;
        out->result_found = tombstone ? 0 : 1;
        out->result_tombstone = tombstone;
        return 1;
    }

    for (i = shard->sstables.count - 1; i >= 0; i--) {
        char path[1024];
        SSTableLookupStats stats;
        unsigned long long sequence = 0;

        if (!build_sstable_path(path, sizeof(path), shard, shard->sstables.files[i]) ||
            !sstable_get_with_stats(path,
                                    key,
                                    shard->read_buffer,
                                    sizeof(shard->read_buffer),
                                    &sequence,
                                    &tombstone,
                                    &found,
                                    &stats)) {
            return 0;
        }
        (void)sequence;
        if (stats.bloom_skipped) {
            out->sstables_skipped_by_bloom++;
        } else {
            out->sstables_checked++;
        }
        if (stats.index_used) {
            out->index_seeks++;
        }
        if (found) {
            out->result_found = tombstone ? 0 : 1;
            out->result_tombstone = tombstone;
            return 1;
        }
    }

    return 1;
}
