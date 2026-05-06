#include "common/protocol.h"

#include <string.h>

int cedar_is_write_command(const char *cmd)
{
    if (cmd == 0) {
        return 0;
    }

    return strcmp(cmd, CEDAR_CMD_PUT) == 0 ||
           strcmp(cmd, CEDAR_CMD_DEL) == 0 ||
           strcmp(cmd, CEDAR_CMD_REBALANCE_APPLY) == 0;
}

int cedar_is_read_command(const char *cmd)
{
    if (cmd == 0) {
        return 0;
    }

    return strcmp(cmd, CEDAR_CMD_GET) == 0 ||
           strcmp(cmd, CEDAR_CMD_RANGE) == 0 ||
           strcmp(cmd, CEDAR_CMD_CLUSTER_STATUS) == 0 ||
           strcmp(cmd, CEDAR_CMD_REBALANCE_PLAN) == 0 ||
           strcmp(cmd, CEDAR_CMD_PING) == 0 ||
           strcmp(cmd, CEDAR_CMD_STATUS) == 0 ||
           strcmp(cmd, CEDAR_CMD_SHARD_STATUS) == 0 ||
           strcmp(cmd, CEDAR_CMD_DEBUG_GET_PATH) == 0;
}
