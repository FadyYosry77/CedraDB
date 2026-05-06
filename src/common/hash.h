#ifndef CEDARDB_COMMON_HASH_H
#define CEDARDB_COMMON_HASH_H

#include <stdint.h>

uint32_t cedar_hash(const char *key);
uint32_t cedar_hash_seeded(const char *key, uint32_t seed);

#endif
