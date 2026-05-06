#include "common/hash.h"

#include <stdint.h>
#include <stdio.h>

static int expect_true(int condition, const char *message)
{
    if (!condition) {
        fprintf(stderr, "test_hash failed: %s\n", message);
        return 0;
    }

    return 1;
}

int main(void)
{
    uint32_t first = cedar_hash("alpha");
    uint32_t second = cedar_hash("alpha");
    uint32_t different = cedar_hash("beta");

    if (!expect_true(first == second, "same key should produce same hash")) {
        return 1;
    }

    if (!expect_true(first != different, "different sample keys should usually differ")) {
        return 1;
    }

    printf("test_hash passed\n");
    return 0;
}
