#ifndef CEDARDB_SHARDFLOW_MIN_COST_FLOW_H
#define CEDARDB_SHARDFLOW_MIN_COST_FLOW_H

#include "shardflow/flow_network.h"

typedef struct MinCostFlowResult {
    int flow;
    int cost;
} MinCostFlowResult;

int min_cost_max_flow(
    FlowNetwork *g,
    int source,
    int sink,
    int required_flow,
    MinCostFlowResult *result);

#endif
