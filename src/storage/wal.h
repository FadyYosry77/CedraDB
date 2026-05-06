#ifndef CEDARDB_STORAGE_WAL_H
#define CEDARDB_STORAGE_WAL_H

#include "storage/kv_store.h"

#include <stdio.h>

typedef struct WAL {
    FILE *file;
    char path[1024];
} WAL;

int wal_open(WAL *wal, const char *data_path);
int wal_append_put(WAL *wal, const char *key, const char *value);
int wal_append_put_record(WAL *wal, const char *key, const char *value, unsigned long long sequence);
int wal_append_del(WAL *wal, const char *key);
int wal_append_del_record(WAL *wal, const char *key, unsigned long long sequence);
int wal_replay(const char *data_path, KVStore *store);
int wal_replay_with_sequence(const char *data_path, KVStore *store, unsigned long long *out_max_sequence);
int wal_truncate(WAL *wal);
void wal_close(WAL *wal);

#endif
