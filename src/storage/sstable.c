#include "storage/sstable.h"

#include "common/fs.h"
#include "storage/bloom.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define SSTABLE_LINE_MAX 4096
#define SSTABLE_INDEX_INTERVAL 16
#define SSTABLE_BLOOM_MIN_BITS 1024u
#define SSTABLE_BLOOM_BITS_PER_RECORD 10u
#define SSTABLE_BLOOM_HASH_COUNT 3

typedef struct SSTableRecord {
    const char *key;
    const char *value;
    unsigned long long sequence;
    int tombstone;
} SSTableRecord;

typedef struct RecordArray {
    SSTableRecord *records;
    size_t count;
    size_t capacity;
    int live_only;
} RecordArray;

typedef struct IndexEntry {
    char *key;
    long offset;
} IndexEntry;

typedef struct IndexList {
    IndexEntry *entries;
    int count;
    int capacity;
} IndexList;

static char *sstable_strdup(const char *value)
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

static int build_path(char *out, size_t out_size, const char *dir, const char *file)
{
    int written = 0;

    if (out == 0 || out_size == 0 || dir == 0 || file == 0 || *dir == '\0' || *file == '\0') {
        return 0;
    }

    written = snprintf(out, out_size, "%s/%s", dir, file);
    return written > 0 && (size_t)written < out_size;
}

int sstable_sidecar_path(char *out, size_t out_size, const char *data_filepath, const char *extension)
{
    const char *suffix = 0;
    size_t prefix_len = 0;
    int written = 0;

    if (out == 0 || out_size == 0 || data_filepath == 0 || extension == 0 || extension[0] != '.') {
        return 0;
    }

    suffix = strstr(data_filepath, ".data");
    if (suffix == 0 || suffix[5] != '\0') {
        written = snprintf(out, out_size, "%s%s", data_filepath, extension);
        return written > 0 && (size_t)written < out_size;
    }

    prefix_len = (size_t)(suffix - data_filepath);
    if (prefix_len + strlen(extension) + 1 > out_size) {
        return 0;
    }

    memcpy(out, data_filepath, prefix_len);
    memcpy(out + prefix_len, extension, strlen(extension) + 1);
    return 1;
}

static void trim_line(char *line)
{
    size_t length = strlen(line);

    while (length > 0 && (line[length - 1] == '\n' || line[length - 1] == '\r')) {
        line[length - 1] = '\0';
        length--;
    }
}

static char *take_token(char **cursor)
{
    char *token = 0;
    char *current = 0;

    if (cursor == 0 || *cursor == 0) {
        return 0;
    }

    current = *cursor;
    while (*current == ' ' || *current == '\t') {
        current++;
    }
    if (*current == '\0') {
        *cursor = current;
        return 0;
    }

    token = current;
    while (*current != '\0' && *current != ' ' && *current != '\t') {
        current++;
    }
    if (*current != '\0') {
        *current = '\0';
        current++;
    }
    *cursor = current;
    return token;
}

static int parse_size_token(const char *token, size_t *out)
{
    char *end = 0;
    unsigned long long parsed = 0;

    if (token == 0 || out == 0) {
        return 0;
    }

    errno = 0;
    parsed = strtoull(token, &end, 10);
    if (errno != 0 || end == token || *end != '\0') {
        return 0;
    }

    *out = (size_t)parsed;
    return 1;
}

static int parse_ull_token(const char *token, unsigned long long *out)
{
    char *end = 0;
    unsigned long long parsed = 0;

    if (token == 0 || out == 0) {
        return 0;
    }

    errno = 0;
    parsed = strtoull(token, &end, 10);
    if (errno != 0 || end == token || *end != '\0') {
        return 0;
    }

    *out = parsed;
    return 1;
}

static int parse_int_token(const char *token, int *out)
{
    char *end = 0;
    long parsed = 0;

    if (token == 0 || out == 0) {
        return 0;
    }

    errno = 0;
    parsed = strtol(token, &end, 10);
    if (errno != 0 || end == token || *end != '\0') {
        return 0;
    }

    *out = (int)parsed;
    return 1;
}

static int parse_long_token(const char *token, long *out)
{
    char *end = 0;
    long parsed = 0;

    if (token == 0 || out == 0) {
        return 0;
    }

    errno = 0;
    parsed = strtol(token, &end, 10);
    if (errno != 0 || end == token || *end != '\0' || parsed < 0) {
        return 0;
    }

    *out = parsed;
    return 1;
}

static int parse_record_line(
    char *line,
    char **out_key,
    char **out_value,
    unsigned long long *out_sequence,
    int *out_tombstone)
{
    char *cursor = line;
    char *key_len_token = take_token(&cursor);
    char *value_len_token = take_token(&cursor);
    char *sequence_token = take_token(&cursor);
    char *tombstone_token = take_token(&cursor);
    char *key = 0;
    char *value = 0;
    size_t key_length = 0;
    size_t value_length = 0;
    unsigned long long sequence = 0;
    int tombstone = 0;

    if (!parse_size_token(key_len_token, &key_length) ||
        !parse_size_token(value_len_token, &value_length) ||
        !parse_ull_token(sequence_token, &sequence) ||
        !parse_int_token(tombstone_token, &tombstone) ||
        key_length == 0 ||
        (tombstone != 0 && tombstone != 1)) {
        return 0;
    }

    while (*cursor == ' ' || *cursor == '\t') {
        cursor++;
    }
    key = cursor;

    if (tombstone) {
        if (value_length != 0 || strlen(key) != key_length) {
            return 0;
        }
        key[key_length] = '\0';
        value = 0;
    } else {
        if (strlen(key) != key_length + 1 + value_length || key[key_length] != ' ') {
            return 0;
        }
        key[key_length] = '\0';
        value = key + key_length + 1;
    }

    *out_key = key;
    *out_value = value;
    *out_sequence = sequence;
    *out_tombstone = tombstone;
    return 1;
}

static int ensure_list_capacity(SSTableList *list, int needed)
{
    int new_capacity = 0;
    char **new_files = 0;

    if (list->capacity >= needed) {
        return 1;
    }

    new_capacity = list->capacity == 0 ? 4 : list->capacity * 2;
    while (new_capacity < needed) {
        new_capacity *= 2;
    }

    new_files = realloc(list->files, (size_t)new_capacity * sizeof(char *));
    if (new_files == 0) {
        return 0;
    }

    list->files = new_files;
    list->capacity = new_capacity;
    return 1;
}

int sstable_list_load(SSTableList *list, const char *shard_path)
{
    char manifest_path[1024];
    char line[1024];
    FILE *file = 0;

    if (list == 0 || !build_path(manifest_path, sizeof(manifest_path), shard_path, "manifest.txt")) {
        return 0;
    }

    list->files = 0;
    list->count = 0;
    list->capacity = 0;

    file = fopen(manifest_path, "r");
    if (file == 0) {
        return errno == ENOENT;
    }

    while (fgets(line, sizeof(line), file) != 0) {
        trim_line(line);
        if (line[0] == '\0') {
            continue;
        }
        if (!sstable_list_add(list, line)) {
            fclose(file);
            sstable_list_free(list);
            return 0;
        }
    }

    if (ferror(file)) {
        fclose(file);
        sstable_list_free(list);
        return 0;
    }

    fclose(file);
    return 1;
}

int sstable_list_add(SSTableList *list, const char *filename)
{
    char *copy = 0;

    if (list == 0 || filename == 0 || *filename == '\0') {
        return 0;
    }

    if (!ensure_list_capacity(list, list->count + 1)) {
        return 0;
    }

    copy = sstable_strdup(filename);
    if (copy == 0) {
        return 0;
    }

    list->files[list->count] = copy;
    list->count++;
    return 1;
}

int sstable_list_save(const SSTableList *list, const char *shard_path)
{
    char manifest_path[1024];
    FILE *file = 0;
    int i = 0;

    if (list == 0 || !cedar_mkdir_p(shard_path) || !build_path(manifest_path, sizeof(manifest_path), shard_path, "manifest.txt")) {
        return 0;
    }

    file = fopen(manifest_path, "w");
    if (file == 0) {
        return 0;
    }

    for (i = 0; i < list->count; i++) {
        if (fprintf(file, "%s\n", list->files[i]) < 0) {
            fclose(file);
            return 0;
        }
    }

    return fclose(file) == 0;
}

void sstable_list_free(SSTableList *list)
{
    int i = 0;

    if (list == 0) {
        return;
    }

    for (i = 0; i < list->count; i++) {
        free(list->files[i]);
    }
    free(list->files);
    list->files = 0;
    list->count = 0;
    list->capacity = 0;
}

static int record_array_add(
    RecordArray *array,
    const char *key,
    const char *value,
    unsigned long long sequence,
    int tombstone)
{
    SSTableRecord *new_records = 0;
    size_t new_capacity = 0;

    if (array->live_only && tombstone) {
        return 1;
    }

    if (array->count == array->capacity) {
        new_capacity = array->capacity == 0 ? 16 : array->capacity * 2u;
        new_records = realloc(array->records, new_capacity * sizeof(SSTableRecord));
        if (new_records == 0) {
            return 0;
        }
        array->records = new_records;
        array->capacity = new_capacity;
    }

    array->records[array->count].key = key;
    array->records[array->count].value = value;
    array->records[array->count].sequence = sequence;
    array->records[array->count].tombstone = tombstone;
    array->count++;
    return 1;
}

static int collect_record(
    const char *key,
    const char *value,
    unsigned long long sequence,
    int tombstone,
    void *ctx)
{
    return record_array_add(ctx, key, value, sequence, tombstone);
}

static int compare_records_by_key(const void *left, const void *right)
{
    const SSTableRecord *a = left;
    const SSTableRecord *b = right;

    return strcmp(a->key, b->key);
}

static int write_one_record(FILE *file, const SSTableRecord *record)
{
    if (record->tombstone) {
        return fprintf(file,
                       "%zu 0 %llu 1 %s\n",
                       strlen(record->key),
                       record->sequence,
                       record->key) >= 0;
    }

    return fprintf(file,
                   "%zu %zu %llu 0 %s %s\n",
                   strlen(record->key),
                   strlen(record->value),
                   record->sequence,
                   record->key,
                   record->value) >= 0;
}

static size_t bloom_bits_for_count(size_t record_count)
{
    size_t bits = record_count * SSTABLE_BLOOM_BITS_PER_RECORD;

    if (bits < SSTABLE_BLOOM_MIN_BITS) {
        return SSTABLE_BLOOM_MIN_BITS;
    }

    return bits;
}

static int write_from_kvstore_internal(
    const char *shard_path,
    const char *filename,
    KVStore *store,
    int live_only)
{
    char data_path[1024];
    char bloom_path[1024];
    char index_path[1024];
    FILE *data_file = 0;
    FILE *index_file = 0;
    BloomFilter bloom;
    RecordArray records;
    size_t i = 0;
    int ok = 0;

    memset(&records, 0, sizeof(records));
    memset(&bloom, 0, sizeof(bloom));
    records.live_only = live_only;

    if (store == 0 ||
        !cedar_mkdir_p(shard_path) ||
        !build_path(data_path, sizeof(data_path), shard_path, filename) ||
        !sstable_sidecar_path(bloom_path, sizeof(bloom_path), data_path, ".bloom") ||
        !sstable_sidecar_path(index_path, sizeof(index_path), data_path, ".index") ||
        !kv_store_foreach_record(store, collect_record, &records)) {
        free(records.records);
        return 0;
    }

    qsort(records.records, records.count, sizeof(SSTableRecord), compare_records_by_key);

    data_file = fopen(data_path, "w");
    index_file = fopen(index_path, "w");
    if (data_file == 0 || index_file == 0 ||
        !bloom_init(&bloom, bloom_bits_for_count(records.count), SSTABLE_BLOOM_HASH_COUNT)) {
        goto done;
    }

    for (i = 0; i < records.count; i++) {
        long offset = ftell(data_file);
        if (offset < 0) {
            goto done;
        }

        if (i % SSTABLE_INDEX_INTERVAL == 0) {
            if (fprintf(index_file, "%s %ld\n", records.records[i].key, offset) < 0) {
                goto done;
            }
        }

        if (!write_one_record(data_file, &records.records[i]) ||
            !bloom_add(&bloom, records.records[i].key)) {
            goto done;
        }
    }

    if (fclose(data_file) != 0) {
        data_file = 0;
        goto done;
    }
    data_file = 0;

    if (fclose(index_file) != 0) {
        index_file = 0;
        goto done;
    }
    index_file = 0;

    if (!bloom_save(&bloom, bloom_path)) {
        goto done;
    }

    ok = 1;

done:
    if (data_file != 0) {
        fclose(data_file);
    }
    if (index_file != 0) {
        fclose(index_file);
    }
    bloom_free(&bloom);
    free(records.records);
    return ok;
}

int sstable_write_from_kvstore(
    const char *shard_path,
    const char *filename,
    KVStore *store,
    unsigned long long sequence_hint)
{
    (void)sequence_hint;
    return write_from_kvstore_internal(shard_path, filename, store, 0);
}

int sstable_write_live_from_kvstore(
    const char *shard_path,
    const char *filename,
    KVStore *store,
    unsigned long long sequence_hint)
{
    (void)sequence_hint;
    return write_from_kvstore_internal(shard_path, filename, store, 1);
}

static void index_list_free(IndexList *list)
{
    int i = 0;

    if (list == 0) {
        return;
    }

    for (i = 0; i < list->count; i++) {
        free(list->entries[i].key);
    }
    free(list->entries);
    list->entries = 0;
    list->count = 0;
    list->capacity = 0;
}

static int index_list_add(IndexList *list, const char *key, long offset)
{
    IndexEntry *new_entries = 0;
    int new_capacity = 0;
    char *key_copy = 0;

    if (list == 0 || key == 0 || offset < 0) {
        return 0;
    }

    if (list->count == list->capacity) {
        new_capacity = list->capacity == 0 ? 16 : list->capacity * 2;
        new_entries = realloc(list->entries, (size_t)new_capacity * sizeof(IndexEntry));
        if (new_entries == 0) {
            return 0;
        }
        list->entries = new_entries;
        list->capacity = new_capacity;
    }

    key_copy = sstable_strdup(key);
    if (key_copy == 0) {
        return 0;
    }

    list->entries[list->count].key = key_copy;
    list->entries[list->count].offset = offset;
    list->count++;
    return 1;
}

static int index_load(const char *index_path, IndexList *list)
{
    FILE *file = 0;
    char line[SSTABLE_LINE_MAX];

    memset(list, 0, sizeof(*list));
    file = fopen(index_path, "r");
    if (file == 0) {
        return 0;
    }

    while (fgets(line, sizeof(line), file) != 0) {
        char *cursor = line;
        char *key = 0;
        char *offset_token = 0;
        long offset = 0;

        if (strchr(line, '\n') == 0 && !feof(file)) {
            fclose(file);
            index_list_free(list);
            return 0;
        }
        trim_line(line);
        key = take_token(&cursor);
        offset_token = take_token(&cursor);
        if (key == 0 ||
            offset_token == 0 ||
            *cursor != '\0' ||
            !parse_long_token(offset_token, &offset) ||
            !index_list_add(list, key, offset)) {
            fclose(file);
            index_list_free(list);
            return 0;
        }
    }

    if (ferror(file)) {
        fclose(file);
        index_list_free(list);
        return 0;
    }

    fclose(file);
    return list->count > 0;
}

static long index_seek_offset(IndexList *list, const char *key)
{
    int i = 0;
    long offset = 0;

    for (i = 0; i < list->count; i++) {
        if (strcmp(list->entries[i].key, key) > 0) {
            break;
        }
        offset = list->entries[i].offset;
    }

    return offset;
}

static int scan_from_offset(
    FILE *file,
    long offset,
    const char *key,
    char *out_value,
    size_t out_value_size,
    unsigned long long *out_sequence,
    int *out_tombstone,
    int *out_found,
    SSTableLookupStats *stats)
{
    char line[SSTABLE_LINE_MAX];

    if (fseek(file, offset, SEEK_SET) != 0) {
        return 0;
    }

    while (fgets(line, sizeof(line), file) != 0) {
        char *record_key = 0;
        char *record_value = 0;
        unsigned long long sequence = 0;
        int tombstone = 0;
        int comparison = 0;

        if (stats != 0) {
            stats->records_scanned++;
        }
        if (strchr(line, '\n') == 0 && !feof(file)) {
            return 0;
        }

        trim_line(line);
        if (!parse_record_line(line, &record_key, &record_value, &sequence, &tombstone)) {
            return 0;
        }

        comparison = strcmp(record_key, key);
        if (comparison > 0) {
            break;
        }
        if (comparison == 0) {
            *out_found = 1;
            if (out_sequence != 0) {
                *out_sequence = sequence;
            }
            if (out_tombstone != 0) {
                *out_tombstone = tombstone;
            }
            if (tombstone) {
                if (out_value != 0 && out_value_size > 0) {
                    out_value[0] = '\0';
                }
            } else if (out_value != 0 && out_value_size > 0) {
                size_t length = strlen(record_value);
                if (length >= out_value_size) {
                    return 0;
                }
                memcpy(out_value, record_value, length + 1);
            }
            return 1;
        }
    }

    if (ferror(file)) {
        return 0;
    }

    *out_found = 0;
    return 1;
}

int sstable_get_with_stats(
    const char *filepath,
    const char *key,
    char *out_value,
    size_t out_value_size,
    unsigned long long *out_sequence,
    int *out_tombstone,
    int *out_found,
    SSTableLookupStats *stats)
{
    char bloom_path[1024];
    char index_path[1024];
    FILE *file = 0;
    BloomFilter bloom;
    IndexList index;
    long offset = 0;
    int use_index = 0;
    int ok = 0;

    memset(&bloom, 0, sizeof(bloom));
    memset(&index, 0, sizeof(index));

    if (stats != 0) {
        memset(stats, 0, sizeof(*stats));
        stats->index_offset = 0;
    }
    if (out_found != 0) {
        *out_found = 0;
    }
    if (out_sequence != 0) {
        *out_sequence = 0;
    }
    if (out_tombstone != 0) {
        *out_tombstone = 0;
    }
    if (out_value != 0 && out_value_size > 0) {
        out_value[0] = '\0';
    }
    if (filepath == 0 || key == 0 || out_found == 0) {
        return 0;
    }

    if (sstable_sidecar_path(bloom_path, sizeof(bloom_path), filepath, ".bloom") &&
        bloom_load(&bloom, bloom_path)) {
        if (stats != 0) {
            stats->bloom_checked = 1;
        }
        if (!bloom_might_contain(&bloom, key)) {
            if (stats != 0) {
                stats->bloom_skipped = 1;
            }
            bloom_free(&bloom);
            return 1;
        }
        bloom_free(&bloom);
    } else if (stats != 0) {
        stats->bloom_fallback = 1;
    }

    file = fopen(filepath, "r");
    if (file == 0) {
        return 0;
    }

    if (sstable_sidecar_path(index_path, sizeof(index_path), filepath, ".index") &&
        index_load(index_path, &index)) {
        use_index = 1;
        offset = index_seek_offset(&index, key);
        if (stats != 0) {
            stats->index_used = 1;
            stats->index_offset = offset;
        }
    } else if (stats != 0) {
        stats->index_fallback = 1;
    }

    (void)use_index;
    ok = scan_from_offset(file,
                          offset,
                          key,
                          out_value,
                          out_value_size,
                          out_sequence,
                          out_tombstone,
                          out_found,
                          stats);

    index_list_free(&index);
    fclose(file);
    return ok;
}

int sstable_get(
    const char *filepath,
    const char *key,
    char *out_value,
    size_t out_value_size,
    unsigned long long *out_sequence,
    int *out_tombstone,
    int *out_found)
{
    return sstable_get_with_stats(filepath,
                                  key,
                                  out_value,
                                  out_value_size,
                                  out_sequence,
                                  out_tombstone,
                                  out_found,
                                  0);
}

int sstable_apply_to_store(const char *filepath, KVStore *store)
{
    FILE *file = 0;
    char line[SSTABLE_LINE_MAX];

    if (filepath == 0 || store == 0) {
        return 0;
    }

    file = fopen(filepath, "r");
    if (file == 0) {
        return 0;
    }

    while (fgets(line, sizeof(line), file) != 0) {
        char *key = 0;
        char *value = 0;
        const char *existing_value = 0;
        unsigned long long sequence = 0;
        unsigned long long existing_sequence = 0;
        int tombstone = 0;
        int existing_tombstone = 0;
        int found = 0;

        if (strchr(line, '\n') == 0 && !feof(file)) {
            fclose(file);
            return 0;
        }
        trim_line(line);
        if (!parse_record_line(line, &key, &value, &sequence, &tombstone) ||
            !kv_store_get_record(store, key, &existing_value, &existing_sequence, &existing_tombstone, &found)) {
            fclose(file);
            return 0;
        }
        (void)existing_value;
        (void)existing_tombstone;
        if (!found || sequence >= existing_sequence) {
            if (!kv_store_put_record(store, key, value, sequence, tombstone)) {
                fclose(file);
                return 0;
            }
        }
    }

    if (ferror(file)) {
        fclose(file);
        return 0;
    }

    fclose(file);
    return 1;
}

int sstable_scan_max_sequence(const char *filepath, unsigned long long *out_max_sequence)
{
    FILE *file = 0;
    char line[SSTABLE_LINE_MAX];
    unsigned long long max_sequence = 0;

    if (filepath == 0 || out_max_sequence == 0) {
        return 0;
    }

    file = fopen(filepath, "r");
    if (file == 0) {
        return 0;
    }

    while (fgets(line, sizeof(line), file) != 0) {
        char *key = 0;
        char *value = 0;
        unsigned long long sequence = 0;
        int tombstone = 0;

        if (strchr(line, '\n') == 0 && !feof(file)) {
            fclose(file);
            return 0;
        }
        trim_line(line);
        if (!parse_record_line(line, &key, &value, &sequence, &tombstone)) {
            fclose(file);
            return 0;
        }
        (void)key;
        (void)value;
        (void)tombstone;
        if (sequence > max_sequence) {
            max_sequence = sequence;
        }
    }

    if (ferror(file)) {
        fclose(file);
        return 0;
    }

    fclose(file);
    *out_max_sequence = max_sequence;
    return 1;
}

static void unlink_sstable_files(const char *data_path)
{
    char sidecar[1024];

    unlink(data_path);
    if (sstable_sidecar_path(sidecar, sizeof(sidecar), data_path, ".bloom")) {
        unlink(sidecar);
    }
    if (sstable_sidecar_path(sidecar, sizeof(sidecar), data_path, ".index")) {
        unlink(sidecar);
    }
}

int sstable_compact(
    const char *shard_path,
    SSTableList *list,
    const char *new_filename)
{
    KVStore snapshot;
    int i = 0;

    if (shard_path == 0 || list == 0 || new_filename == 0) {
        return 0;
    }
    if (list->count <= 1) {
        return 1;
    }

    if (!kv_store_init(&snapshot, 1024)) {
        return 0;
    }

    for (i = 0; i < list->count; i++) {
        char path[1024];
        if (!build_path(path, sizeof(path), shard_path, list->files[i]) ||
            !sstable_apply_to_store(path, &snapshot)) {
            kv_store_free(&snapshot);
            return 0;
        }
    }

    if (!sstable_write_live_from_kvstore(shard_path, new_filename, &snapshot, 0)) {
        kv_store_free(&snapshot);
        return 0;
    }

    for (i = 0; i < list->count; i++) {
        char path[1024];
        if (build_path(path, sizeof(path), shard_path, list->files[i])) {
            unlink_sstable_files(path);
        }
    }

    sstable_list_free(list);
    if (!sstable_list_add(list, new_filename) || !sstable_list_save(list, shard_path)) {
        kv_store_free(&snapshot);
        return 0;
    }

    kv_store_free(&snapshot);
    return 1;
}
