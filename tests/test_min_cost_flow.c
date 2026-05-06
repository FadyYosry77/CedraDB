#include "shardflow/flow_network.h"
#include "shardflow/min_cost_flow.h"

#include <stdio.h>

static int expect_true(int condition, const char *message)
{
    if (!condition) {
        fprintf(stderr, "test_min_cost_flow failed: %s\n", message);
        return 0;
    }

    return 1;
}

static int expect_flow_cost(
    const MinCostFlowResult *result,
    int expected_flow,
    int expected_cost,
    const char *message)
{
    if (result->flow != expected_flow || result->cost != expected_cost) {
        fprintf(stderr,
                "test_min_cost_flow failed: %s (flow=%d cost=%d)\n",
                message,
                result->flow,
                result->cost);
        return 0;
    }

    return 1;
}

static int test_single_path(void)
{
    FlowNetwork g;
    MinCostFlowResult result;

    if (!expect_true(flow_network_init(&g, 3) == 0, "single path init should succeed") ||
        !expect_true(flow_network_add_edge(&g, 0, 1, 1, 5) == 0, "source to A should add") ||
        !expect_true(flow_network_add_edge(&g, 1, 2, 1, 0) == 0, "A to sink should add") ||
        !expect_true(min_cost_max_flow(&g, 0, 2, 1, &result) == 0, "single path flow should run") ||
        !expect_flow_cost(&result, 1, 5, "single path should cost 5")) {
        flow_network_free(&g);
        return 0;
    }

    flow_network_free(&g);
    return 1;
}

static int test_choose_cheaper_path(void)
{
    FlowNetwork g;
    MinCostFlowResult result;

    if (!expect_true(flow_network_init(&g, 4) == 0, "cheaper path init should succeed") ||
        !expect_true(flow_network_add_edge(&g, 0, 1, 1, 10) == 0, "source to A should add") ||
        !expect_true(flow_network_add_edge(&g, 1, 3, 1, 0) == 0, "A to sink should add") ||
        !expect_true(flow_network_add_edge(&g, 0, 2, 1, 3) == 0, "source to B should add") ||
        !expect_true(flow_network_add_edge(&g, 2, 3, 1, 0) == 0, "B to sink should add") ||
        !expect_true(min_cost_max_flow(&g, 0, 3, 1, &result) == 0, "cheaper path flow should run") ||
        !expect_flow_cost(&result, 1, 3, "cheaper path should cost 3")) {
        flow_network_free(&g);
        return 0;
    }

    flow_network_free(&g);
    return 1;
}

static int test_two_paths(void)
{
    FlowNetwork g;
    MinCostFlowResult result;

    if (!expect_true(flow_network_init(&g, 4) == 0, "two path init should succeed") ||
        !expect_true(flow_network_add_edge(&g, 0, 1, 1, 2) == 0, "source to A should add") ||
        !expect_true(flow_network_add_edge(&g, 1, 3, 1, 0) == 0, "A to sink should add") ||
        !expect_true(flow_network_add_edge(&g, 0, 2, 1, 5) == 0, "source to B should add") ||
        !expect_true(flow_network_add_edge(&g, 2, 3, 1, 0) == 0, "B to sink should add") ||
        !expect_true(min_cost_max_flow(&g, 0, 3, 2, &result) == 0, "two path flow should run") ||
        !expect_flow_cost(&result, 2, 7, "two paths should cost 7")) {
        flow_network_free(&g);
        return 0;
    }

    flow_network_free(&g);
    return 1;
}

static int test_insufficient_capacity(void)
{
    FlowNetwork g;
    MinCostFlowResult result;

    if (!expect_true(flow_network_init(&g, 3) == 0, "insufficient init should succeed") ||
        !expect_true(flow_network_add_edge(&g, 0, 1, 1, 2) == 0, "source to A should add") ||
        !expect_true(flow_network_add_edge(&g, 1, 2, 1, 0) == 0, "A to sink should add") ||
        !expect_true(min_cost_max_flow(&g, 0, 2, 2, &result) == 0, "insufficient flow should run") ||
        !expect_flow_cost(&result, 1, 2, "insufficient capacity should send one unit")) {
        flow_network_free(&g);
        return 0;
    }

    flow_network_free(&g);
    return 1;
}

static int build_assignment_graph(FlowNetwork *g, int node_a_capacity, int node_b_capacity)
{
    return flow_network_init(g, 6) == 0 &&
           flow_network_add_edge(g, 0, 1, 1, 0) == 0 &&
           flow_network_add_edge(g, 0, 2, 1, 0) == 0 &&
           flow_network_add_edge(g, 1, 3, 1, 0) == 0 &&
           flow_network_add_edge(g, 1, 4, 1, 10) == 0 &&
           flow_network_add_edge(g, 2, 3, 1, 8) == 0 &&
           flow_network_add_edge(g, 2, 4, 1, 0) == 0 &&
           flow_network_add_edge(g, 3, 5, node_a_capacity, 0) == 0 &&
           flow_network_add_edge(g, 4, 5, node_b_capacity, 0) == 0;
}

static int test_assignment_like_graph(void)
{
    FlowNetwork g;
    MinCostFlowResult result;

    if (!expect_true(build_assignment_graph(&g, 1, 1), "assignment graph should build") ||
        !expect_true(min_cost_max_flow(&g, 0, 5, 2, &result) == 0, "assignment flow should run") ||
        !expect_flow_cost(&result, 2, 0, "assignment should keep both shards")) {
        flow_network_free(&g);
        return 0;
    }

    flow_network_free(&g);
    return 1;
}

static int test_forced_movement(void)
{
    FlowNetwork g;
    MinCostFlowResult result;

    if (!expect_true(build_assignment_graph(&g, 0, 2), "forced movement graph should build") ||
        !expect_true(min_cost_max_flow(&g, 0, 5, 2, &result) == 0, "forced movement flow should run") ||
        !expect_flow_cost(&result, 2, 10, "forced movement should cost 10")) {
        flow_network_free(&g);
        return 0;
    }

    flow_network_free(&g);
    return 1;
}

int main(void)
{
    if (!test_single_path() ||
        !test_choose_cheaper_path() ||
        !test_two_paths() ||
        !test_insufficient_capacity() ||
        !test_assignment_like_graph() ||
        !test_forced_movement()) {
        return 1;
    }

    printf("test_min_cost_flow passed\n");
    return 0;
}
