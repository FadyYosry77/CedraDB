#include "shardflow/flow_network.h"

#include <stdlib.h>

static int ensure_edge_capacity(FlowAdjList *list)
{
    FlowEdge *edges = 0;
    int new_capacity = 0;

    if (list == 0) {
        return 1;
    }

    if (list->count < list->capacity) {
        return 0;
    }

    new_capacity = list->capacity == 0 ? 4 : list->capacity * 2;
    edges = realloc(list->edges, sizeof(*edges) * (size_t)new_capacity);
    if (edges == 0) {
        return 1;
    }

    list->edges = edges;
    list->capacity = new_capacity;
    return 0;
}

static int append_edge(FlowAdjList *list, FlowEdge edge)
{
    if (ensure_edge_capacity(list) != 0) {
        return 1;
    }

    list->edges[list->count] = edge;
    list->count++;
    return 0;
}

int flow_network_init(FlowNetwork *g, int node_count)
{
    if (g == 0 || node_count <= 0) {
        return 1;
    }

    g->adj = calloc((size_t)node_count, sizeof(FlowAdjList));
    if (g->adj == 0) {
        g->node_count = 0;
        return 1;
    }

    g->node_count = node_count;
    return 0;
}

void flow_network_free(FlowNetwork *g)
{
    int i = 0;

    if (g == 0 || g->adj == 0) {
        return;
    }

    for (i = 0; i < g->node_count; i++) {
        free(g->adj[i].edges);
        g->adj[i].edges = 0;
        g->adj[i].count = 0;
        g->adj[i].capacity = 0;
    }

    free(g->adj);
    g->adj = 0;
    g->node_count = 0;
}

int flow_network_add_edge(
    FlowNetwork *g,
    int from,
    int to,
    int capacity,
    int cost)
{
    FlowEdge forward;
    FlowEdge reverse;

    if (g == 0 ||
        g->adj == 0 ||
        from < 0 ||
        to < 0 ||
        from >= g->node_count ||
        to >= g->node_count ||
        capacity < 0) {
        return 1;
    }

    forward.to = to;
    forward.rev = g->adj[to].count;
    forward.capacity = capacity;
    forward.cost = cost;

    reverse.to = from;
    reverse.rev = g->adj[from].count;
    reverse.capacity = 0;
    reverse.cost = -cost;

    if (append_edge(&g->adj[from], forward) != 0) {
        return 1;
    }

    if (append_edge(&g->adj[to], reverse) != 0) {
        g->adj[from].count--;
        return 1;
    }

    return 0;
}

FlowEdge *flow_network_get_edge(FlowNetwork *g, int from, int edge_index)
{
    if (g == 0 ||
        g->adj == 0 ||
        from < 0 ||
        from >= g->node_count ||
        edge_index < 0 ||
        edge_index >= g->adj[from].count) {
        return 0;
    }

    return &g->adj[from].edges[edge_index];
}
