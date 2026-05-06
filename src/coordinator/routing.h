#ifndef CEDARDB_COORDINATOR_ROUTING_H
#define CEDARDB_COORDINATOR_ROUTING_H

#include "coordinator/metadata.h"

int coordinator_route_key(
    ClusterMetadata *meta,
    const char *key,
    int *out_shard_id,
    ClusterNode **out_node);

#endif
