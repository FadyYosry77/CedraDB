#ifndef CEDARDB_COORDINATOR_JSON_HELPERS_H
#define CEDARDB_COORDINATOR_JSON_HELPERS_H

#include <stddef.h>

int json_extract_string(const char *json, const char *field, char *out, size_t out_size);
int json_escape_string(const char *value, char *out, size_t out_size);

#endif
