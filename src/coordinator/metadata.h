#ifndef CEDARDB_COORDINATOR_METADATA_H
#define CEDARDB_COORDINATOR_METADATA_H

#define MAX_NODE_ID_LEN 64
#define MAX_HOST_LEN 128

typedef struct ClusterNode {
    char node_id[MAX_NODE_ID_LEN];
    char host[MAX_HOST_LEN];
    int port;
    int healthy;
} ClusterNode;

typedef struct ClusterMetadata {
    ClusterNode *nodes;
    int node_count;

    int shard_count;
    int *shard_to_node_index;
} ClusterMetadata;

int metadata_load_nodes(ClusterMetadata *meta, const char *nodes_path);
int metadata_load_shards(ClusterMetadata *meta, const char *shards_path, int shard_count);
ClusterNode *metadata_get_node_for_shard(ClusterMetadata *meta, int shard_id);
ClusterNode *metadata_get_node_by_id(ClusterMetadata *meta, const char *node_id);
int metadata_set_shard_owner(ClusterMetadata *meta, int shard_id, const char *node_id);
int metadata_save_shards(ClusterMetadata *meta, const char *shards_path);
void metadata_free(ClusterMetadata *meta);

#endif
