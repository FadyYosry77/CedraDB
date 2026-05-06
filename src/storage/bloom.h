#ifndef CEDARDB_STORAGE_BLOOM_H
#define CEDARDB_STORAGE_BLOOM_H

#include <stddef.h>

typedef struct BloomFilter {
    unsigned char *bits;
    size_t bit_count;
    int hash_count;
} BloomFilter;

int bloom_init(BloomFilter *bf, size_t bit_count, int hash_count);
void bloom_free(BloomFilter *bf);

int bloom_add(BloomFilter *bf, const char *key);
int bloom_might_contain(BloomFilter *bf, const char *key);

int bloom_save(BloomFilter *bf, const char *path);
int bloom_load(BloomFilter *bf, const char *path);

#endif
