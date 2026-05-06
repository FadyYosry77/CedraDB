#include "coordinator/json_helpers.h"

#include <stdio.h>
#include <string.h>

static int expect_true(int condition, const char *message)
{
    if (!condition) {
        fprintf(stderr, "test_json_helpers failed: %s\n", message);
        return 0;
    }

    return 1;
}

static int expect_string(const char *actual, const char *expected, const char *message)
{
    if (actual == 0 || strcmp(actual, expected) != 0) {
        fprintf(stderr, "test_json_helpers failed: %s\n", message);
        return 0;
    }

    return 1;
}

int main(void)
{
    char out[128];
    char escaped[128];
    const char *json = "{ \"key\" : \"user:1\", \"value\": \"Linda with spaces\" }";

    if (!expect_true(json_extract_string(json, "key", out, sizeof(out)), "key should extract") ||
        !expect_string(out, "user:1", "key should match") ||
        !expect_true(json_extract_string(json, "value", out, sizeof(out)), "value should extract") ||
        !expect_string(out, "Linda with spaces", "value with spaces should match") ||
        !expect_true(!json_extract_string(json, "missing", out, sizeof(out)), "missing field should fail") ||
        !expect_true(!json_extract_string(json, "value", out, 5), "small output buffer should fail safely") ||
        !expect_true(json_escape_string("a\"b\\c", escaped, sizeof(escaped)), "escape should succeed") ||
        !expect_string(escaped, "a\\\"b\\\\c", "escaped string should match")) {
        return 1;
    }

    printf("test_json_helpers passed\n");
    return 0;
}
