#include "shardflow/planner.h"

#include "shardflow/flow_network.h"
#include "shardflow/min_cost_flow.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int copy_id(char *dest, size_t dest_size, const char *src)
{
    int written = 0;

    if (dest == 0 || dest_size == 0 || src == 0 || *src == '\0') {
        return 0;
    }

    written = snprintf(dest, dest_size, "%s", src);
    return written > 0 && (size_t)written < dest_size;
}

static int find_node_index(const NodeCapacityInput *nodes, int node_count, const char *node_id)
{
    int i = 0;

    if (nodes == 0 || node_id == 0) {
        return -1;
    }

    for (i = 0; i < node_count; i++) {
        if (strcmp(nodes[i].node_id, node_id) == 0) {
            return i;
        }
    }

    return -1;
}

static int size_to_cost(size_t size)
{
    if (size > (size_t)INT_MAX) {
        return INT_MAX / 4;
    }

    return (int)size;
}

static int safe_cost_add(int a, int b)
{
    if (a > INT_MAX - b) {
        return INT_MAX / 2;
    }

    return a + b;
}

static int ceil_div_int(int a, int b)
{
    return (a + b - 1) / b;
}

static size_t calculate_target_max(size_t total_size, int healthy_nodes)
{
    size_t denominator = (size_t)healthy_nodes * 100u;

    if (healthy_nodes <= 0) {
        return 0;
    }

    return (total_size * 120u + denominator - 1u) / denominator;
}

static void initialize_plan(ShardRebalancePlan *plan)
{
    plan->migrations = 0;
    plan->migration_count = 0;
    plan->total_moved_bytes = 0;
    plan->current_max_node_size_bytes = 0;
    plan->target_max_node_size_bytes = 0;
    plan->estimated_balance_improvement_percent = 0;
}

static int build_current_sizes(
    const ShardPlacementInput *shards,
    int shard_count,
    const NodeCapacityInput *nodes,
    int node_count,
    size_t *current_sizes,
    size_t *total_size)
{
    int i = 0;

    *total_size = 0;
    for (i = 0; i < node_count; i++) {
        current_sizes[i] = 0;
    }

    for (i = 0; i < shard_count; i++) {
        int node_index = find_node_index(nodes, node_count, shards[i].current_node_id);
        if (node_index < 0) {
            return 0;
        }

        current_sizes[node_index] += shards[i].size_bytes;
        *total_size += shards[i].size_bytes;
    }

    return 1;
}

static size_t max_size(const size_t *sizes, int count)
{
    int i = 0;
    size_t max_value = 0;

    for (i = 0; i < count; i++) {
        if (sizes[i] > max_value) {
            max_value = sizes[i];
        }
    }

    return max_value;
}

static int healthy_capacity_is_sufficient(
    const NodeCapacityInput *nodes,
    int node_count,
    size_t total_size,
    int *healthy_nodes)
{
    int i = 0;
    size_t total_capacity = 0;

    *healthy_nodes = 0;
    for (i = 0; i < node_count; i++) {
        if (nodes[i].healthy) {
            (*healthy_nodes)++;
            total_capacity += nodes[i].capacity_bytes;
        }
    }

    return *healthy_nodes > 0 && total_capacity >= total_size;
}

static int add_assignment_edges(
    FlowNetwork *g,
    const ShardPlacementInput *shards,
    int shard_count,
    const NodeCapacityInput *nodes,
    int node_count,
    const size_t *current_sizes,
    int source,
    int sink,
    int max_shards_per_node)
{
    int shard_base = 1;
    int node_base = 1 + shard_count;
    int i = 0;
    int j = 0;

    (void)sink;

    for (i = 0; i < shard_count; i++) {
        int shard_node = shard_base + i;
        if (flow_network_add_edge(g, source, shard_node, 1, 0) != 0) {
            return 0;
        }

        for (j = 0; j < node_count; j++) {
            int movement_cost = 0;
            int penalty = 0;
            int total_cost = 0;

            if (!nodes[j].healthy) {
                continue;
            }

            movement_cost = strcmp(shards[i].current_node_id, nodes[j].node_id) == 0
                                ? 0
                                : size_to_cost(shards[i].size_bytes);
            penalty = size_to_cost(current_sizes[j]);
            total_cost = safe_cost_add(movement_cost, penalty);

            if (flow_network_add_edge(g, shard_node, node_base + j, 1, total_cost) != 0) {
                return 0;
            }
        }
    }

    for (j = 0; j < node_count; j++) {
        if (nodes[j].healthy &&
            flow_network_add_edge(g, node_base + j, sink, max_shards_per_node, 0) != 0) {
            return 0;
        }
    }

    return 1;
}

static int extract_assignments(
    FlowNetwork *g,
    int shard_count,
    int node_count,
    int *assignment)
{
    int i = 0;
    int shard_base = 1;
    int node_base = 1 + shard_count;

    for (i = 0; i < shard_count; i++) {
        FlowAdjList *list = &g->adj[shard_base + i];
        int edge_index = 0;
        assignment[i] = -1;

        for (edge_index = 0; edge_index < list->count; edge_index++) {
            FlowEdge *edge = &list->edges[edge_index];
            if (edge->to >= node_base &&
                edge->to < node_base + node_count &&
                edge->capacity == 0) {
                assignment[i] = edge->to - node_base;
                break;
            }
        }

        if (assignment[i] < 0) {
            return 0;
        }
    }

    return 1;
}

static int build_migrations(
    const ShardPlacementInput *shards,
    int shard_count,
    const NodeCapacityInput *nodes,
    int node_count,
    const int *assignment,
    ShardRebalancePlan *out_plan,
    size_t *final_sizes)
{
    int i = 0;
    ShardMigration *migrations = 0;

    for (i = 0; i < node_count; i++) {
        final_sizes[i] = 0;
    }

    for (i = 0; i < shard_count; i++) {
        int node_index = assignment[i];
        if (node_index < 0 || node_index >= node_count) {
            return 0;
        }
        final_sizes[node_index] += shards[i].size_bytes;
    }

    migrations = calloc((size_t)shard_count, sizeof(*migrations));
    if (migrations == 0 && shard_count > 0) {
        return 0;
    }

    for (i = 0; i < shard_count; i++) {
        int node_index = assignment[i];
        if (strcmp(shards[i].current_node_id, nodes[node_index].node_id) != 0) {
            ShardMigration *migration = &migrations[out_plan->migration_count];
            migration->shard_id = shards[i].shard_id;
            if (!copy_id(migration->from_node_id, sizeof(migration->from_node_id), shards[i].current_node_id) ||
                !copy_id(migration->to_node_id, sizeof(migration->to_node_id), nodes[node_index].node_id)) {
                free(migrations);
                return 0;
            }
            migration->size_bytes = shards[i].size_bytes;
            migration->cost = size_to_cost(shards[i].size_bytes);
            out_plan->total_moved_bytes += migration->size_bytes;
            out_plan->migration_count++;
        }
    }

    out_plan->migrations = migrations;
    return 1;
}

int shardflow_plan_rebalance(
    const ShardPlacementInput *shards,
    int shard_count,
    const NodeCapacityInput *nodes,
    int node_count,
    ShardRebalancePlan *out_plan)
{
    FlowNetwork graph;
    MinCostFlowResult flow_result;
    size_t *current_sizes = 0;
    size_t *final_sizes = 0;
    int *assignment = 0;
    int healthy_nodes = 0;
    int max_shards_per_node = 0;
    int source = 0;
    int sink = 0;
    int graph_nodes = 0;
    size_t total_size = 0;
    size_t final_max = 0;
    int i = 0;

    if (shards == 0 || shard_count <= 0 || nodes == 0 || node_count <= 0 || out_plan == 0) {
        return 1;
    }

    initialize_plan(out_plan);
    graph.adj = 0;
    graph.node_count = 0;

    current_sizes = calloc((size_t)node_count, sizeof(*current_sizes));
    final_sizes = calloc((size_t)node_count, sizeof(*final_sizes));
    assignment = malloc(sizeof(*assignment) * (size_t)shard_count);
    if (current_sizes == 0 || final_sizes == 0 || assignment == 0) {
        free(current_sizes);
        free(final_sizes);
        free(assignment);
        return 1;
    }

    if (!build_current_sizes(shards, shard_count, nodes, node_count, current_sizes, &total_size) ||
        !healthy_capacity_is_sufficient(nodes, node_count, total_size, &healthy_nodes)) {
        free(current_sizes);
        free(final_sizes);
        free(assignment);
        return 1;
    }

    out_plan->current_max_node_size_bytes = max_size(current_sizes, node_count);
    out_plan->target_max_node_size_bytes = calculate_target_max(total_size, healthy_nodes);

    graph_nodes = 1 + shard_count + node_count + 1;
    source = 0;
    sink = graph_nodes - 1;
    max_shards_per_node = ceil_div_int(shard_count, healthy_nodes);
    if (max_shards_per_node <= 0) {
        max_shards_per_node = 1;
    }

    if (flow_network_init(&graph, graph_nodes) != 0 ||
        !add_assignment_edges(&graph,
                              shards,
                              shard_count,
                              nodes,
                              node_count,
                              current_sizes,
                              source,
                              sink,
                              max_shards_per_node) ||
        min_cost_max_flow(&graph, source, sink, shard_count, &flow_result) != 0 ||
        flow_result.flow < shard_count ||
        !extract_assignments(&graph, shard_count, node_count, assignment) ||
        !build_migrations(shards, shard_count, nodes, node_count, assignment, out_plan, final_sizes)) {
        flow_network_free(&graph);
        shardflow_plan_free(out_plan);
        free(current_sizes);
        free(final_sizes);
        free(assignment);
        return 1;
    }

    for (i = 0; i < node_count; i++) {
        if (final_sizes[i] > nodes[i].capacity_bytes) {
            flow_network_free(&graph);
            shardflow_plan_free(out_plan);
            free(current_sizes);
            free(final_sizes);
            free(assignment);
            return 1;
        }
    }

    final_max = max_size(final_sizes, node_count);
    if (out_plan->current_max_node_size_bytes > 0 && final_max < out_plan->current_max_node_size_bytes) {
        out_plan->estimated_balance_improvement_percent =
            (int)(((out_plan->current_max_node_size_bytes - final_max) * 100u) /
                  out_plan->current_max_node_size_bytes);
    }

    if (out_plan->migration_count > 0 &&
        final_max >= out_plan->current_max_node_size_bytes &&
        out_plan->total_moved_bytes > 0) {
        shardflow_plan_free(out_plan);
        initialize_plan(out_plan);
        out_plan->current_max_node_size_bytes = max_size(current_sizes, node_count);
        out_plan->target_max_node_size_bytes = calculate_target_max(total_size, healthy_nodes);
    }

    flow_network_free(&graph);
    free(current_sizes);
    free(final_sizes);
    free(assignment);
    return 0;
}

void shardflow_plan_free(ShardRebalancePlan *plan)
{
    if (plan == 0) {
        return;
    }

    free(plan->migrations);
    initialize_plan(plan);
}
