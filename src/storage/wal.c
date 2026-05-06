#include "storage/wal.h"

#include "common/fs.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#define WAL_LINE_MAX 4096

static int build_wal_path(char *out, size_t out_size, const char *data_path)
{
    int written = 0;

    if (out == 0 || out_size == 0 || data_path == 0 || *data_path == '\0') {
        return 0;
    }

    written = snprintf(out, out_size, "%s/wal.log", data_path);
    return written > 0 && (size_t)written < out_size;
}

static int key_is_valid(const char *key)
{
    if (key == 0 || *key == '\0') {
        return 0;
    }

    while (*key != '\0') {
        if (*key == ' ' || *key == '\t' || *key == '\r' || *key == '\n') {
            return 0;
        }
        key++;
    }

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

static int parse_size_field(char **cursor, size_t *value)
{
    char *end = 0;
    unsigned long parsed = 0;

    if (cursor == 0 || *cursor == 0 || value == 0 || **cursor == '\0') {
        return 0;
    }

    errno = 0;
    parsed = strtoul(*cursor, &end, 10);
    if (errno != 0 || end == *cursor || *end != ' ') {
        return 0;
    }

    *value = (size_t)parsed;
    *cursor = end + 1;
    return 1;
}

static int parse_sequence_token(const char *token, unsigned long long *value)
{
    char *end = 0;
    unsigned long long parsed = 0;

    if (token == 0 || value == 0 || *token == '\0') {
        return 0;
    }

    errno = 0;
    parsed = strtoull(token, &end, 10);
    if (errno != 0 || end == token || *end != '\0') {
        return 0;
    }

    *value = parsed;
    return 1;
}

static int replay_put_record(char *cursor, KVStore *store, unsigned long long *max_sequence)
{
    size_t key_length = 0;
    size_t value_length = 0;
    size_t rest_length = 0;
    char *key = 0;
    char *value = 0;
    unsigned long long sequence = 0;
    char *maybe_sequence = 0;
    char *after_sequence = 0;

    if (!parse_size_field(&cursor, &key_length) ||
        !parse_size_field(&cursor, &value_length) ||
        key_length == 0) {
        return 0;
    }

    maybe_sequence = cursor;
    after_sequence = strchr(cursor, ' ');
    if (after_sequence != 0) {
        *after_sequence = '\0';
        if (parse_sequence_token(maybe_sequence, &sequence) &&
            strlen(after_sequence + 1) == key_length + 1 + value_length &&
            (after_sequence + 1)[key_length] == ' ') {
            cursor = after_sequence + 1;
        } else {
            *after_sequence = ' ';
            sequence = 0;
        }
    }

    rest_length = strlen(cursor);
    if (rest_length != key_length + 1 + value_length || cursor[key_length] != ' ') {
        return 0;
    }

    cursor[key_length] = '\0';
    key = cursor;
    value = cursor + key_length + 1;

    if (!key_is_valid(key)) {
        return 0;
    }

    if (max_sequence != 0 && sequence > *max_sequence) {
        *max_sequence = sequence;
    }

    return kv_store_put_record(store, key, value, sequence, 0);
}

static int replay_del_record(char *cursor, KVStore *store, unsigned long long *max_sequence)
{
    size_t key_length = 0;
    unsigned long long sequence = 0;
    char *maybe_sequence = 0;
    char *after_sequence = 0;

    if (!parse_size_field(&cursor, &key_length) || key_length == 0) {
        return 0;
    }

    maybe_sequence = cursor;
    after_sequence = strchr(cursor, ' ');
    if (after_sequence != 0) {
        *after_sequence = '\0';
        if (parse_sequence_token(maybe_sequence, &sequence) &&
            strlen(after_sequence + 1) == key_length &&
            key_is_valid(after_sequence + 1)) {
            cursor = after_sequence + 1;
        } else {
            *after_sequence = ' ';
            sequence = 0;
        }
    }

    if (strlen(cursor) != key_length || !key_is_valid(cursor)) {
        return 0;
    }

    if (max_sequence != 0 && sequence > *max_sequence) {
        *max_sequence = sequence;
    }

    return kv_store_put_record(store, cursor, 0, sequence, 1);
}

static int replay_line(char *line, KVStore *store, unsigned long long *max_sequence)
{
    trim_line(line);

    if (strncmp(line, "PUT ", 4) == 0) {
        return replay_put_record(line + 4, store, max_sequence);
    }

    if (strncmp(line, "DEL ", 4) == 0) {
        return replay_del_record(line + 4, store, max_sequence);
    }

    return 0;
}

int wal_open(WAL *wal, const char *data_path)
{
    if (wal == 0) {
        return 0;
    }

    wal->file = 0;
    wal->path[0] = '\0';

    if (!cedar_mkdir_p(data_path) || !build_wal_path(wal->path, sizeof(wal->path), data_path)) {
        return 0;
    }

    wal->file = fopen(wal->path, "a");
    return wal->file != 0;
}

int wal_append_put(WAL *wal, const char *key, const char *value)
{
    return wal_append_put_record(wal, key, value, 0);
}

int wal_append_put_record(WAL *wal, const char *key, const char *value, unsigned long long sequence)
{
    if (wal == 0 || wal->file == 0 || !key_is_valid(key) || value == 0) {
        return 0;
    }

    if (fprintf(wal->file,
                "PUT %zu %zu %llu %s %s\n",
                strlen(key),
                strlen(value),
                sequence,
                key,
                value) < 0) {
        return 0;
    }

    return fflush(wal->file) == 0;
}

int wal_append_del(WAL *wal, const char *key)
{
    return wal_append_del_record(wal, key, 0);
}

int wal_append_del_record(WAL *wal, const char *key, unsigned long long sequence)
{
    if (wal == 0 || wal->file == 0 || !key_is_valid(key)) {
        return 0;
    }

    if (fprintf(wal->file, "DEL %zu %llu %s\n", strlen(key), sequence, key) < 0) {
        return 0;
    }

    return fflush(wal->file) == 0;
}

int wal_replay(const char *data_path, KVStore *store)
{
    return wal_replay_with_sequence(data_path, store, 0);
}

int wal_replay_with_sequence(const char *data_path, KVStore *store, unsigned long long *out_max_sequence)
{
    char path[1024];
    char line[WAL_LINE_MAX];
    FILE *file = 0;
    unsigned long long max_sequence = 0;

    if (store == 0 || !build_wal_path(path, sizeof(path), data_path)) {
        return 0;
    }

    file = fopen(path, "r");
    if (file == 0) {
        if (out_max_sequence != 0) {
            *out_max_sequence = 0;
        }
        return errno == ENOENT;
    }

    while (fgets(line, sizeof(line), file) != 0) {
        if (strchr(line, '\n') == 0 && !feof(file)) {
            fclose(file);
            return 0;
        }
        if (!replay_line(line, store, &max_sequence)) {
            fclose(file);
            return 0;
        }
    }

    if (ferror(file)) {
        fclose(file);
        return 0;
    }

    fclose(file);
    if (out_max_sequence != 0) {
        *out_max_sequence = max_sequence;
    }
    return 1;
}

int wal_truncate(WAL *wal)
{
    FILE *file = 0;

    if (wal == 0 || wal->path[0] == '\0') {
        return 0;
    }

    if (wal->file != 0 && fclose(wal->file) != 0) {
        wal->file = 0;
        return 0;
    }
    wal->file = 0;

    file = fopen(wal->path, "w");
    if (file == 0) {
        return 0;
    }

    if (fclose(file) != 0) {
        return 0;
    }

    wal->file = fopen(wal->path, "a");
    return wal->file != 0;
}

void wal_close(WAL *wal)
{
    if (wal == 0 || wal->file == 0) {
        return;
    }

    fclose(wal->file);
    wal->file = 0;
}
