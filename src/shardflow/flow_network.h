#ifndef CEDARDB_SHARDFLOW_FLOW_NETWORK_H
#define CEDARDB_SHARDFLOW_FLOW_NETWORK_H

typedef struct FlowEdge {
    int to;
    int rev;
    int capacity;
    int cost;
} FlowEdge;

typedef struct FlowAdjList {
    FlowEdge *edges;
    int count;
    int capacity;
} FlowAdjList;

typedef struct FlowNetwork {
    FlowAdjList *adj;
    int node_count;
} FlowNetwork;

int flow_network_init(FlowNetwork *g, int node_count);
void flow_network_free(FlowNetwork *g);

int flow_network_add_edge(
    FlowNetwork *g,
    int from,
    int to,
    int capacity,
    int cost);

FlowEdge *flow_network_get_edge(FlowNetwork *g, int from, int edge_index);

#endif
