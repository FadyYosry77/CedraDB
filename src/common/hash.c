#include "common/hash.h"

#include <stdint.h>

uint32_t cedar_hash(const char *key)
{
    return cedar_hash_seeded(key, 2166136261u);
}

uint32_t cedar_hash_seeded(const char *key, uint32_t seed)
{
    const uint32_t fnv_prime = 16777619u;
    uint32_t hash = seed;

    if (key == 0) {
        return hash;
    }

    while (*key != '\0') {
        hash ^= (unsigned char)*key;
        hash *= fnv_prime;
        key++;
    }

    return hash;
}
