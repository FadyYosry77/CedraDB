# Protocol

CedarDB currently uses a newline-terminated TCP text protocol. Clients usually connect to `cedar-coordinator`, which routes key commands to storage nodes. Direct node access is still supported for local testing.

The coordinator can also expose an HTTP JSON API for a future dashboard when started with `--http-port`.

## Current Commands

### PING

Checks that the node is reachable.

```text
PING
PONG coordinator
```

Direct node response:

```text
PONG
```

### PUT key value

Stores or replaces a value. The value is the rest of the line after the key, so spaces are allowed.

```text
PUT user:1 Linda
OK shard=3 node=node2
```

```text
PUT greeting Hello world
OK shard=6 node=node3
```

### GET key

Fetches a value.

```text
GET user:1
VALUE Linda shard=3 node=node2
```

If the key is missing:

```text
GET missing
NOT_FOUND shard=6 node=node3
```

### DEL key

Deletes a value. Deleting a missing key still succeeds.

```text
DEL user:1
OK shard=3 node=node2
```

### CLUSTER STATUS

Reports coordinator-visible state for every configured node. Multi-line responses end with `END`.

```text
CLUSTER STATUS
CLUSTER STATUS
node=node1 host=127.0.0.1 port=7001 healthy=true keys=10 size_bytes=540 read_ops=15 write_ops=20 delete_ops=2 sstables=2
node=node2 host=127.0.0.1 port=7002 healthy=true keys=5 size_bytes=220 read_ops=7 write_ops=9 delete_ops=1 sstables=1
node=node3 host=127.0.0.1 port=7003 healthy=false error=node_unreachable
END
```

### CLUSTER SHARDS

Collects shard-level metrics from every configured node. Multi-line responses end with `END`.

```text
CLUSTER SHARDS
CLUSTER SHARDS
node=node1 shard=0 keys=10 size_bytes=540 read_ops=15 write_ops=20 delete_ops=2 sstables=1 bloom_filters=1 indexes=1 memtable_entries=0 owner=true
node=node1 shard=1 keys=3 size_bytes=120 read_ops=2 write_ops=5 delete_ops=1 sstables=0 bloom_filters=0 indexes=0 memtable_entries=3 owner=true
node=node2 shard=3 keys=7 size_bytes=320 read_ops=9 write_ops=12 delete_ops=0 sstables=2 bloom_filters=2 indexes=2 memtable_entries=1 owner=true
node=node3 ERROR unreachable
END
```

### REBALANCE PLAN

Builds an advisory shard migration plan from current metadata and node shard metrics. Multi-line responses end with `END`.

```text
REBALANCE PLAN
REBALANCE PLAN
current_max_node_size_bytes=8192
target_max_node_size_bytes=4096
total_shards=8
total_nodes=3
migrations=2
move shard=1 from=node1 to=node2 size_bytes=2048 cost=2048
move shard=2 from=node1 to=node3 size_bytes=1024 cost=1024
total_moved_bytes=3072
estimated_balance_improvement_percent=50
END
```

If no movement is needed:

```text
REBALANCE PLAN
REBALANCE PLAN
migrations=0
message=cluster_already_balanced
END
```

If a plan cannot be created:

```text
REBALANCE PLAN
REBALANCE PLAN
ERROR insufficient_capacity
END
```

### REBALANCE APPLY

Generates a rebalance plan, migrates each planned shard, updates in-memory coordinator metadata, and saves the new shard ownership to `shards.conf`. Multi-line responses end with `END`.

```text
REBALANCE APPLY
REBALANCE APPLY
migrations=2
moving shard=2 from=node1 to=node2
export shard=2 from=node1 status=OK records=150
import shard=2 to=node2 status=OK
metadata shard=2 owner=node2 status=OK
clear source shard=2 node=node1 status=OK
moving shard=4 from=node1 to=node3
export shard=4 from=node1 status=OK records=92
import shard=4 to=node3 status=OK
metadata shard=4 owner=node3 status=OK
clear source shard=4 node=node1 status=OK
total_moved_bytes=4000
status=complete
END
```

If no movement is needed:

```text
REBALANCE APPLY
REBALANCE APPLY
migrations=0
message=cluster_already_balanced
END
```

If a migration fails, the coordinator stops at the first failed shard:

```text
REBALANCE APPLY
REBALANCE APPLY
migrations=2
moving shard=2 from=node1 to=node2
ERROR export_failed shard=2 source=node1
status=failed
END
```

### STATUS

Reports node-local state.

```text
STATUS
STATUS node=node1 shards=8 keys=1 size_bytes=12 read_ops=1 write_ops=1 delete_ops=0 sstables=1
```

`STATUS` is intended for node-local checks and coordinator health queries.

### SHARD_STATUS

Reports metrics for every local shard. Multi-line responses end with `END`.

```text
SHARD_STATUS
SHARD STATUS node=node1
shard=0 keys=10 size_bytes=540 read_ops=15 write_ops=20 delete_ops=2 sstables=1 bloom_filters=1 indexes=1 memtable_entries=0
shard=1 keys=3 size_bytes=120 read_ops=2 write_ops=5 delete_ops=1 sstables=0 bloom_filters=0 indexes=0 memtable_entries=3
END
```

### DEBUG_GET_PATH

Reports a node-local summary of the storage path used for a key. Multi-line responses end with `END`.

```text
DEBUG_GET_PATH user:1
DEBUG GET PATH
shard=3
memtable=miss
sstables_checked=1
sstables_skipped_by_bloom=2
index_seeks=1
result=found
END
```

### Internal Node Commands

The coordinator forwards explicit shard commands to storage nodes:

```text
NODE_PUT 3 user:1 Linda
OK shard=3
```

```text
NODE_GET 3 user:1
VALUE Linda shard=3
```

```text
NODE_DEL 3 user:1
OK shard=3
```

Shard migration commands are also internal node commands.

`EXPORT_SHARD` returns the current live key-value records for one shard and ends with `END_EXPORT`:

```text
EXPORT_SHARD 3
EXPORT_SHARD shard=3
PUT 6 5 user:1 Linda
PUT 8 11 greeting Hello world
END_EXPORT
```

`IMPORT_SHARD` replaces one local shard with the records sent before `END_IMPORT`:

```text
IMPORT_SHARD 3
PUT 6 5 user:1 Linda
PUT 8 11 greeting Hello world
END_IMPORT
OK imported shard=3 keys=2
```

`CLEAR_SHARD` clears one local shard after a successful migration:

```text
CLEAR_SHARD 3
OK cleared shard=3
```

`COMPACT_SHARD` merges a shard's SSTables into one SSTable:

```text
COMPACT_SHARD 3
OK compacted shard=3 old_sstables=3 new_sstables=1
```

If the shard id is outside the node's range:

```text
ERROR invalid_shard
```

### EXIT

Closes the current client connection. The node server keeps running.

```text
EXIT
OK goodbye
```

## Errors

Invalid commands return:

```text
ERROR invalid_command
```

## Future Commands

`RANGE` remains planned for future storage and coordinator work.

## HTTP Dashboard API

The HTTP API is optional. Start it with:

```sh
./cedar-coordinator --port 9000 --http-port 9100 --nodes ./nodes.conf --shards ./shards.conf --shard-count 8
```

The HTTP server listens on `127.0.0.1:<http_port>`, serves one request per connection, returns JSON, and includes:

```text
Access-Control-Allow-Origin: *
```

The JSON parser is intentionally simple for now and supports basic string fields such as `"key": "user:1"`. Escaped quotes inside request strings are not supported yet.

### HTTP Endpoints

```sh
curl http://127.0.0.1:9100/api/health
curl http://127.0.0.1:9100/api/cluster/status
curl http://127.0.0.1:9100/api/cluster/shards
curl http://127.0.0.1:9100/api/rebalance/plan
curl -X POST http://127.0.0.1:9100/api/rebalance/apply
```

Key-value operations:

```sh
curl -X POST http://127.0.0.1:9100/api/kv/put \
  -H "Content-Type: application/json" \
  -d '{"key":"user:1","value":"Linda"}'

curl "http://127.0.0.1:9100/api/kv/get?key=user:1"

curl -X POST http://127.0.0.1:9100/api/kv/delete \
  -H "Content-Type: application/json" \
  -d '{"key":"user:1"}'
```

Example health response:

```json
{"status":"ok","service":"cedardb-coordinator"}
```

Invalid paths return:

```json
{"error":"not_found"}
```
