#include "coordinator/json_helpers.h"

#include <stdio.h>
#include <string.h>

int json_extract_string(const char *json, const char *field, char *out, size_t out_size)
{
    char pattern[128];
    const char *cursor = 0;
    const char *start = 0;
    const char *end = 0;
    size_t length = 0;
    int written = 0;

    if (json == 0 || field == 0 || out == 0 || out_size == 0) {
        return 0;
    }

    out[0] = '\0';
    written = snprintf(pattern, sizeof(pattern), "\"%s\"", field);
    if (written <= 0 || (size_t)written >= sizeof(pattern)) {
        return 0;
    }

    cursor = strstr(json, pattern);
    if (cursor == 0) {
        return 0;
    }

    cursor += strlen(pattern);
    while (*cursor == ' ' || *cursor == '\t' || *cursor == '\r' || *cursor == '\n') {
        cursor++;
    }
    if (*cursor != ':') {
        return 0;
    }
    cursor++;
    while (*cursor == ' ' || *cursor == '\t' || *cursor == '\r' || *cursor == '\n') {
        cursor++;
    }
    if (*cursor != '"') {
        return 0;
    }

    start = cursor + 1;
    end = strchr(start, '"');
    if (end == 0) {
        return 0;
    }

    length = (size_t)(end - start);
    if (length + 1 > out_size) {
        return 0;
    }

    memcpy(out, start, length);
    out[length] = '\0';
    return 1;
}

int json_escape_string(const char *value, char *out, size_t out_size)
{
    size_t used = 0;

    if (value == 0 || out == 0 || out_size == 0) {
        return 0;
    }

    while (*value != '\0') {
        unsigned char ch = (unsigned char)*value;
        if (ch == '"' || ch == '\\') {
            if (used + 2 >= out_size) {
                return 0;
            }
            out[used++] = '\\';
            out[used++] = (char)ch;
        } else if (ch == '\n') {
            if (used + 2 >= out_size) {
                return 0;
            }
            out[used++] = '\\';
            out[used++] = 'n';
        } else if (ch == '\r') {
            if (used + 2 >= out_size) {
                return 0;
            }
            out[used++] = '\\';
            out[used++] = 'r';
        } else if (ch == '\t') {
            if (used + 2 >= out_size) {
                return 0;
            }
            out[used++] = '\\';
            out[used++] = 't';
        } else {
            if (used + 1 >= out_size) {
                return 0;
            }
            out[used++] = (char)ch;
        }
        value++;
    }

    out[used] = '\0';
    return 1;
}
