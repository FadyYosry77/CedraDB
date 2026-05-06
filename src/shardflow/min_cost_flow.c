#include "shardflow/min_cost_flow.h"

#include <limits.h>
#include <stdlib.h>

static int spfa(
    FlowNetwork *g,
    int source,
    int sink,
    int *dist,
    int *parent_node,
    int *parent_edge,
    int *in_queue,
    int *queue)
{
    int i = 0;
    int head = 0;
    int tail = 0;
    int queue_size = 0;

    for (i = 0; i < g->node_count; i++) {
        dist[i] = INT_MAX;
        parent_node[i] = -1;
        parent_edge[i] = -1;
        in_queue[i] = 0;
    }

    dist[source] = 0;
    queue[tail] = source;
    tail = (tail + 1) % g->node_count;
    queue_size++;
    in_queue[source] = 1;

    while (queue_size > 0) {
        int current = queue[head];
        FlowAdjList *list = &g->adj[current];

        head = (head + 1) % g->node_count;
        queue_size--;
        in_queue[current] = 0;

        for (i = 0; i < list->count; i++) {
            FlowEdge *edge = &list->edges[i];
            int next_dist = 0;

            if (edge->capacity <= 0 || dist[current] == INT_MAX) {
                continue;
            }

            if ((edge->cost > 0 && dist[current] > INT_MAX - edge->cost) ||
                (edge->cost < 0 && dist[current] < INT_MIN - edge->cost)) {
                continue;
            }

            next_dist = dist[current] + edge->cost;
            if (next_dist < dist[edge->to]) {
                dist[edge->to] = next_dist;
                parent_node[edge->to] = current;
                parent_edge[edge->to] = i;

                if (!in_queue[edge->to]) {
                    queue[tail] = edge->to;
                    tail = (tail + 1) % g->node_count;
                    queue_size++;
                    in_queue[edge->to] = 1;
                }
            }
        }
    }

    return dist[sink] != INT_MAX;
}

static int allocate_work_arrays(
    int node_count,
    int **dist,
    int **parent_node,
    int **parent_edge,
    int **in_queue,
    int **queue)
{
    *dist = malloc(sizeof(int) * (size_t)node_count);
    *parent_node = malloc(sizeof(int) * (size_t)node_count);
    *parent_edge = malloc(sizeof(int) * (size_t)node_count);
    *in_queue = malloc(sizeof(int) * (size_t)node_count);
    *queue = malloc(sizeof(int) * (size_t)node_count);

    if (*dist == 0 || *parent_node == 0 || *parent_edge == 0 || *in_queue == 0 || *queue == 0) {
        free(*dist);
        free(*parent_node);
        free(*parent_edge);
        free(*in_queue);
        free(*queue);
        *dist = 0;
        *parent_node = 0;
        *parent_edge = 0;
        *in_queue = 0;
        *queue = 0;
        return 1;
    }

    return 0;
}

int min_cost_max_flow(
    FlowNetwork *g,
    int source,
    int sink,
    int required_flow,
    MinCostFlowResult *result)
{
    int *dist = 0;
    int *parent_node = 0;
    int *parent_edge = 0;
    int *in_queue = 0;
    int *queue = 0;

    if (g == 0 ||
        g->adj == 0 ||
        result == 0 ||
        source < 0 ||
        sink < 0 ||
        source >= g->node_count ||
        sink >= g->node_count ||
        source == sink ||
        required_flow < 0) {
        return 1;
    }

    result->flow = 0;
    result->cost = 0;

    if (required_flow == 0) {
        return 0;
    }

    if (allocate_work_arrays(g->node_count, &dist, &parent_node, &parent_edge, &in_queue, &queue) != 0) {
        return 1;
    }

    while (result->flow < required_flow &&
           spfa(g, source, sink, dist, parent_node, parent_edge, in_queue, queue)) {
        int bottleneck = required_flow - result->flow;
        int current = sink;

        while (current != source) {
            int prev = parent_node[current];
            int edge_index = parent_edge[current];
            FlowEdge *edge = 0;

            if (prev < 0 || edge_index < 0) {
                free(dist);
                free(parent_node);
                free(parent_edge);
                free(in_queue);
                free(queue);
                return 1;
            }

            edge = &g->adj[prev].edges[edge_index];
            if (edge->capacity < bottleneck) {
                bottleneck = edge->capacity;
            }
            current = prev;
        }

        current = sink;
        while (current != source) {
            int prev = parent_node[current];
            int edge_index = parent_edge[current];
            FlowEdge *edge = &g->adj[prev].edges[edge_index];
            FlowEdge *reverse = &g->adj[edge->to].edges[edge->rev];

            edge->capacity -= bottleneck;
            reverse->capacity += bottleneck;
            current = prev;
        }

        result->flow += bottleneck;
        result->cost += bottleneck * dist[sink];
    }

    free(dist);
    free(parent_node);
    free(parent_edge);
    free(in_queue);
    free(queue);
    return 0;
}
