#include "shardflow/planner.h"

#include <stdio.h>
#include <string.h>

static int expect_true(int condition, const char *message)
{
    if (!condition) {
        fprintf(stderr, "test_shardflow_planner failed: %s\n", message);
        return 0;
    }

    return 1;
}

static void set_shard(ShardPlacementInput *shard, int shard_id, const char *node_id, size_t size_bytes)
{
    shard->shard_id = shard_id;
    snprintf(shard->current_node_id, sizeof(shard->current_node_id), "%s", node_id);
    shard->size_bytes = size_bytes;
    shard->read_ops = 0;
    shard->write_ops = 0;
    shard->delete_ops = 0;
}

static void set_node(NodeCapacityInput *node, const char *node_id, size_t capacity_bytes, int healthy)
{
    snprintf(node->node_id, sizeof(node->node_id), "%s", node_id);
    node->capacity_bytes = capacity_bytes;
    node->healthy = healthy;
}

static int test_already_balanced(void)
{
    ShardPlacementInput shards[4];
    NodeCapacityInput nodes[2];
    ShardRebalancePlan plan;
    int rc = 0;

    set_shard(&shards[0], 0, "node1", 100);
    set_shard(&shards[1], 1, "node1", 100);
    set_shard(&shards[2], 2, "node2", 100);
    set_shard(&shards[3], 3, "node2", 100);
    set_node(&nodes[0], "node1", 10000, 1);
    set_node(&nodes[1], "node2", 10000, 1);

    rc = shardflow_plan_rebalance(shards, 4, nodes, 2, &plan);
    if (!expect_true(rc == 0, "balanced plan should succeed") ||
        !expect_true(plan.migration_count == 0, "balanced plan should not migrate")) {
        shardflow_plan_free(&plan);
        return 0;
    }

    shardflow_plan_free(&plan);
    return 1;
}

static int test_imbalanced(void)
{
    ShardPlacementInput shards[4];
    NodeCapacityInput nodes[2];
    ShardRebalancePlan plan;
    int rc = 0;

    set_shard(&shards[0], 0, "node1", 100);
    set_shard(&shards[1], 1, "node1", 100);
    set_shard(&shards[2], 2, "node1", 100);
    set_shard(&shards[3], 3, "node1", 100);
    set_node(&nodes[0], "node1", 10000, 1);
    set_node(&nodes[1], "node2", 10000, 1);

    rc = shardflow_plan_rebalance(shards, 4, nodes, 2, &plan);
    if (!expect_true(rc == 0, "imbalanced plan should succeed") ||
        !expect_true(plan.migration_count > 0, "imbalanced plan should migrate") ||
        !expect_true(plan.total_moved_bytes > 0, "imbalanced plan should move bytes")) {
        shardflow_plan_free(&plan);
        return 0;
    }

    shardflow_plan_free(&plan);
    return 1;
}

static int test_no_healthy_target(void)
{
    ShardPlacementInput shards[2];
    NodeCapacityInput nodes[2];
    ShardRebalancePlan plan;
    int rc = 0;

    set_shard(&shards[0], 0, "node1", 100);
    set_shard(&shards[1], 1, "node1", 100);
    set_node(&nodes[0], "node1", 10000, 1);
    set_node(&nodes[1], "node2", 10000, 0);

    rc = shardflow_plan_rebalance(shards, 2, nodes, 2, &plan);
    if (!expect_true(rc == 0, "single healthy node plan should not crash") ||
        !expect_true(plan.migration_count == 0, "single healthy node should not migrate")) {
        shardflow_plan_free(&plan);
        return 0;
    }

    shardflow_plan_free(&plan);
    return 1;
}

static int test_insufficient_capacity(void)
{
    ShardPlacementInput shards[2];
    NodeCapacityInput nodes[2];
    ShardRebalancePlan plan;
    int rc = 0;

    set_shard(&shards[0], 0, "node1", 1000);
    set_shard(&shards[1], 1, "node2", 1000);
    set_node(&nodes[0], "node1", 500, 1);
    set_node(&nodes[1], "node2", 500, 1);

    rc = shardflow_plan_rebalance(shards, 2, nodes, 2, &plan);
    return expect_true(rc != 0, "insufficient capacity should fail");
}

static int test_moves_smaller_shard(void)
{
    ShardPlacementInput shards[2];
    NodeCapacityInput nodes[2];
    ShardRebalancePlan plan;
    int rc = 0;
    int moved_small = 0;
    int i = 0;

    set_shard(&shards[0], 0, "node1", 10000);
    set_shard(&shards[1], 1, "node1", 100);
    set_node(&nodes[0], "node1", 20000, 1);
    set_node(&nodes[1], "node2", 20000, 1);

    rc = shardflow_plan_rebalance(shards, 2, nodes, 2, &plan);
    if (!expect_true(rc == 0, "small shard movement plan should succeed") ||
        !expect_true(plan.migration_count > 0, "small shard movement plan should migrate")) {
        shardflow_plan_free(&plan);
        return 0;
    }

    for (i = 0; i < plan.migration_count; i++) {
        if (plan.migrations[i].shard_id == 1 &&
            strcmp(plan.migrations[i].from_node_id, "node1") == 0 &&
            strcmp(plan.migrations[i].to_node_id, "node2") == 0) {
            moved_small = 1;
        }
    }

    if (!expect_true(moved_small, "planner should prefer moving the smaller shard")) {
        shardflow_plan_free(&plan);
        return 0;
    }

    shardflow_plan_free(&plan);
    return 1;
}

int main(void)
{
    if (!test_already_balanced() ||
        !test_imbalanced() ||
        !test_no_healthy_target() ||
        !test_insufficient_capacity() ||
        !test_moves_smaller_shard()) {
        return 1;
    }

    printf("test_shardflow_planner passed\n");
    return 0;
}
