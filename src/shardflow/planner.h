#ifndef CEDARDB_SHARDFLOW_PLANNER_H
#define CEDARDB_SHARDFLOW_PLANNER_H

#include <stddef.h>

typedef struct ShardPlacementInput {
    int shard_id;
    char current_node_id[64];
    size_t size_bytes;
    unsigned long long read_ops;
    unsigned long long write_ops;
    unsigned long long delete_ops;
} ShardPlacementInput;

typedef struct NodeCapacityInput {
    char node_id[64];
    size_t capacity_bytes;
    int healthy;
} NodeCapacityInput;

typedef struct ShardMigration {
    int shard_id;
    char from_node_id[64];
    char to_node_id[64];
    size_t size_bytes;
    int cost;
} ShardMigration;

typedef struct ShardRebalancePlan {
    ShardMigration *migrations;
    int migration_count;
    size_t total_moved_bytes;
    size_t current_max_node_size_bytes;
    size_t target_max_node_size_bytes;
    int estimated_balance_improvement_percent;
} ShardRebalancePlan;

int shardflow_plan_rebalance(
    const ShardPlacementInput *shards,
    int shard_count,
    const NodeCapacityInput *nodes,
    int node_count,
    ShardRebalancePlan *out_plan);

void shardflow_plan_free(ShardRebalancePlan *plan);

#endif
