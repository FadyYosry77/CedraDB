#include "common/protocol.h"

#include <stdio.h>

static int expect_true(int condition, const char *message)
{
    if (!condition) {
        fprintf(stderr, "test_protocol failed: %s\n", message);
        return 0;
    }

    return 1;
}

int main(void)
{
    if (!expect_true(cedar_is_write_command(CEDAR_CMD_PUT), "PUT should be a write command")) {
        return 1;
    }

    if (!expect_true(cedar_is_write_command(CEDAR_CMD_DEL), "DEL should be a write command")) {
        return 1;
    }

    if (!expect_true(cedar_is_read_command(CEDAR_CMD_GET), "GET should be a read command")) {
        return 1;
    }

    if (!expect_true(cedar_is_read_command(CEDAR_CMD_RANGE), "RANGE should be a read command")) {
        return 1;
    }

    if (!expect_true(cedar_is_read_command(CEDAR_CMD_STATUS), "STATUS should be a read command")) {
        return 1;
    }

    if (!expect_true(cedar_is_read_command(CEDAR_CMD_SHARD_STATUS), "SHARD_STATUS should be a read command")) {
        return 1;
    }

    printf("test_protocol passed\n");
    return 0;
}
