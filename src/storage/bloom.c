#include "storage/bloom.h"

#include "common/hash.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static size_t bloom_byte_count(size_t bit_count)
{
    return (bit_count + 7u) / 8u;
}

static void set_bit(unsigned char *bits, size_t index)
{
    bits[index / 8u] = (unsigned char)(bits[index / 8u] | (unsigned char)(1u << (index % 8u)));
}

static int get_bit(const unsigned char *bits, size_t index)
{
    return (bits[index / 8u] & (unsigned char)(1u << (index % 8u))) != 0;
}

int bloom_init(BloomFilter *bf, size_t bit_count, int hash_count)
{
    size_t byte_count = 0;

    if (bf == 0 || bit_count == 0 || hash_count <= 0) {
        return 0;
    }

    byte_count = bloom_byte_count(bit_count);
    bf->bits = calloc(byte_count, sizeof(unsigned char));
    if (bf->bits == 0) {
        bf->bit_count = 0;
        bf->hash_count = 0;
        return 0;
    }

    bf->bit_count = bit_count;
    bf->hash_count = hash_count;
    return 1;
}

void bloom_free(BloomFilter *bf)
{
    if (bf == 0) {
        return;
    }

    free(bf->bits);
    bf->bits = 0;
    bf->bit_count = 0;
    bf->hash_count = 0;
}

static size_t bloom_index(BloomFilter *bf, const char *key, int hash_number)
{
    uint32_t h1 = cedar_hash_seeded(key, 2166136261u);
    uint32_t h2 = cedar_hash_seeded(key, 2166136261u ^ 0x9e3779b9u);
    uint32_t combined = h1 + (uint32_t)hash_number * (h2 | 1u);

    return (size_t)(combined % bf->bit_count);
}

int bloom_add(BloomFilter *bf, const char *key)
{
    int i = 0;

    if (bf == 0 || bf->bits == 0 || bf->bit_count == 0 || bf->hash_count <= 0 || key == 0) {
        return 0;
    }

    for (i = 0; i < bf->hash_count; i++) {
        set_bit(bf->bits, bloom_index(bf, key, i));
    }

    return 1;
}

int bloom_might_contain(BloomFilter *bf, const char *key)
{
    int i = 0;

    if (bf == 0 || bf->bits == 0 || bf->bit_count == 0 || bf->hash_count <= 0 || key == 0) {
        return 0;
    }

    for (i = 0; i < bf->hash_count; i++) {
        if (!get_bit(bf->bits, bloom_index(bf, key, i))) {
            return 0;
        }
    }

    return 1;
}

int bloom_save(BloomFilter *bf, const char *path)
{
    FILE *file = 0;
    size_t byte_count = 0;

    if (bf == 0 || bf->bits == 0 || path == 0) {
        return 0;
    }

    byte_count = bloom_byte_count(bf->bit_count);
    file = fopen(path, "wb");
    if (file == 0) {
        return 0;
    }

    if (fwrite(&bf->bit_count, sizeof(bf->bit_count), 1, file) != 1 ||
        fwrite(&bf->hash_count, sizeof(bf->hash_count), 1, file) != 1 ||
        fwrite(&byte_count, sizeof(byte_count), 1, file) != 1 ||
        fwrite(bf->bits, sizeof(unsigned char), byte_count, file) != byte_count) {
        fclose(file);
        return 0;
    }

    return fclose(file) == 0;
}

int bloom_load(BloomFilter *bf, const char *path)
{
    FILE *file = 0;
    size_t bit_count = 0;
    size_t byte_count = 0;
    int hash_count = 0;

    if (bf == 0 || path == 0) {
        return 0;
    }

    bf->bits = 0;
    bf->bit_count = 0;
    bf->hash_count = 0;

    file = fopen(path, "rb");
    if (file == 0) {
        return 0;
    }

    if (fread(&bit_count, sizeof(bit_count), 1, file) != 1 ||
        fread(&hash_count, sizeof(hash_count), 1, file) != 1 ||
        fread(&byte_count, sizeof(byte_count), 1, file) != 1 ||
        bit_count == 0 ||
        hash_count <= 0 ||
        byte_count != bloom_byte_count(bit_count)) {
        fclose(file);
        return 0;
    }

    bf->bits = malloc(byte_count);
    if (bf->bits == 0) {
        fclose(file);
        return 0;
    }

    if (fread(bf->bits, sizeof(unsigned char), byte_count, file) != byte_count) {
        bloom_free(bf);
        fclose(file);
        return 0;
    }

    if (fclose(file) != 0) {
        bloom_free(bf);
        return 0;
    }

    bf->bit_count = bit_count;
    bf->hash_count = hash_count;
    return 1;
}
