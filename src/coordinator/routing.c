#include "coordinator/routing.h"

#include "common/hash.h"

#include <stdint.h>

int coordinator_route_key(
    ClusterMetadata *meta,
    const char *key,
    int *out_shard_id,
    ClusterNode **out_node)
{
    int shard_id = 0;
    ClusterNode *node = 0;

    if (meta == 0 || key == 0 || out_shard_id == 0 || out_node == 0 || meta->shard_count <= 0) {
        return 0;
    }

    shard_id = (int)(cedar_hash(key) % (uint32_t)meta->shard_count);
    node = metadata_get_node_for_shard(meta, shard_id);
    if (node == 0) {
        return 0;
    }

    *out_shard_id = shard_id;
    *out_node = node;
    return 1;
}
