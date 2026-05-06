CC := gcc
CFLAGS := -std=c11 -Wall -Wextra -Werror -g
CPPFLAGS := -Isrc
PTHREAD_FLAGS := -pthread

COMMON_OBJS := build/common/hash.o build/common/protocol.o
FS_OBJS := build/common/fs.o
NET_OBJS := build/common/net.o
KV_STORE_OBJS := build/storage/kv_store.o build/common/hash.o
WAL_OBJS := build/storage/wal.o build/common/fs.o build/storage/kv_store.o build/common/hash.o
BLOOM_OBJS := build/storage/bloom.o build/common/hash.o
SSTABLE_OBJS := build/storage/sstable.o build/storage/bloom.o build/common/fs.o build/storage/kv_store.o build/common/hash.o
SHARD_OBJS := build/node/shard.o build/storage/wal.o build/storage/sstable.o build/storage/bloom.o build/common/fs.o build/storage/kv_store.o build/common/hash.o
METADATA_OBJS := build/coordinator/metadata.o
ROUTING_OBJS := build/coordinator/routing.o build/coordinator/metadata.o build/common/hash.o
JSON_HELPER_OBJS := build/coordinator/json_helpers.o
SHARDFLOW_OBJS := build/shardflow/flow_network.o build/shardflow/min_cost_flow.o build/shardflow/planner.o
PLACEHOLDER_OBJS := build/storage/engine.o

.PHONY: all clean test

all: cedar-node cedar-coordinator cedar-cli $(PLACEHOLDER_OBJS) $(SHARDFLOW_OBJS)

cedar-node: build/node/node_server.o build/node/shard.o build/storage/wal.o build/storage/sstable.o build/storage/bloom.o build/storage/kv_store.o $(FS_OBJS) $(COMMON_OBJS)
	$(CC) $(CFLAGS) -o $@ $^

cedar-coordinator: build/coordinator/coordinator.o build/coordinator/http_api.o build/coordinator/json_helpers.o build/coordinator/metadata.o build/coordinator/routing.o $(NET_OBJS) $(COMMON_OBJS) $(SHARDFLOW_OBJS)
	$(CC) $(CFLAGS) $(PTHREAD_FLAGS) -o $@ $^

cedar-cli: build/client/cedar_cli.o $(COMMON_OBJS)
	$(CC) $(CFLAGS) -o $@ $^

tests/test_hash: tests/test_hash.o build/common/hash.o
	$(CC) $(CFLAGS) -o $@ $^

tests/test_protocol: tests/test_protocol.o build/common/protocol.o
	$(CC) $(CFLAGS) -o $@ $^

tests/test_kv_store: tests/test_kv_store.o $(KV_STORE_OBJS)
	$(CC) $(CFLAGS) -o $@ $^

tests/test_wal: tests/test_wal.o $(WAL_OBJS)
	$(CC) $(CFLAGS) -o $@ $^

tests/test_shard: tests/test_shard.o $(SHARD_OBJS)
	$(CC) $(CFLAGS) -o $@ $^

tests/test_metadata: tests/test_metadata.o $(METADATA_OBJS)
	$(CC) $(CFLAGS) -o $@ $^

tests/test_routing: tests/test_routing.o $(ROUTING_OBJS)
	$(CC) $(CFLAGS) -o $@ $^

tests/test_metrics: tests/test_metrics.o $(SHARD_OBJS)
	$(CC) $(CFLAGS) -o $@ $^

tests/test_min_cost_flow: tests/test_min_cost_flow.o build/shardflow/flow_network.o build/shardflow/min_cost_flow.o
	$(CC) $(CFLAGS) -o $@ $^

tests/test_shardflow_planner: tests/test_shardflow_planner.o $(SHARDFLOW_OBJS)
	$(CC) $(CFLAGS) -o $@ $^

tests/test_migration: tests/test_migration.o $(SHARD_OBJS) $(METADATA_OBJS)
	$(CC) $(CFLAGS) -o $@ $^

tests/test_sstable: tests/test_sstable.o $(SSTABLE_OBJS)
	$(CC) $(CFLAGS) -o $@ $^

tests/test_bloom: tests/test_bloom.o $(BLOOM_OBJS)
	$(CC) $(CFLAGS) -o $@ $^

tests/test_sstable_index: tests/test_sstable_index.o $(SSTABLE_OBJS)
	$(CC) $(CFLAGS) -o $@ $^

tests/test_sstable_bloom: tests/test_sstable_bloom.o $(SSTABLE_OBJS)
	$(CC) $(CFLAGS) -o $@ $^

tests/test_json_helpers: tests/test_json_helpers.o $(JSON_HELPER_OBJS)
	$(CC) $(CFLAGS) -o $@ $^

tests/test_flush: tests/test_flush.o $(SHARD_OBJS)
	$(CC) $(CFLAGS) -o $@ $^

tests/test_compaction: tests/test_compaction.o $(SHARD_OBJS)
	$(CC) $(CFLAGS) -o $@ $^

build/%.o: src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

tests/%.o: tests/%.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

test: tests/test_hash tests/test_protocol tests/test_kv_store tests/test_wal tests/test_shard tests/test_metadata tests/test_routing tests/test_metrics tests/test_min_cost_flow tests/test_shardflow_planner tests/test_migration tests/test_sstable tests/test_bloom tests/test_sstable_index tests/test_sstable_bloom tests/test_json_helpers tests/test_flush tests/test_compaction
	./tests/test_hash
	./tests/test_protocol
	./tests/test_kv_store
	./tests/test_wal
	./tests/test_shard
	./tests/test_metadata
	./tests/test_routing
	./tests/test_metrics
	./tests/test_min_cost_flow
	./tests/test_shardflow_planner
	./tests/test_migration
	./tests/test_sstable
	./tests/test_bloom
	./tests/test_sstable_index
	./tests/test_sstable_bloom
	./tests/test_json_helpers
	./tests/test_flush
	./tests/test_compaction

clean:
	rm -rf build tests/*.o tests/test_hash tests/test_protocol tests/test_kv_store tests/test_wal tests/test_shard tests/test_metadata tests/test_routing tests/test_metrics tests/test_min_cost_flow tests/test_shardflow_planner tests/test_migration tests/test_sstable tests/test_bloom tests/test_sstable_index tests/test_sstable_bloom tests/test_json_helpers tests/test_flush tests/test_compaction cedar-node cedar-coordinator cedar-cli
