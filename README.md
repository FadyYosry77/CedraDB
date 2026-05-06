<p align="center">
  <img src="assets/logo.svg" alt="CedraDB logo" width="720">
</p>

# CedarDB

CedarDB is a planned distributed key-value database written in C. The project will grow into a small database system with durable storage, coordinator-based sharding, node health metrics, and a ShardFlow Optimizer for shard rebalancing.

Current status: the TCP node server, interactive CLI, memtable-backed storage, logical shards, per-shard WAL persistence, text SSTables, Bloom filter and sparse-index sidecars, manual compaction, coordinator routing, metrics, ShardFlow min-cost max-flow core, `REBALANCE PLAN`, and MVP `REBALANCE APPLY` are implemented. Data survives node restart through WAL and SSTable recovery. Replication, binary SSTables, and transactional/background shard migration are future steps.

## Planned Architecture

CedarDB will be composed of:

- `cedar-cli`: a command-line client for sending database commands.
- `cedar-coordinator`: a coordinator that routes requests, tracks nodes, owns shard metadata, and plans rebalancing.
- `cedar-node`: a storage node that owns shards and persists key-value data.
- `ShardFlow`: an optimizer that will model shard movement as a min-cost max-flow problem.

## Planned Modules

- `src/common`: protocol constants, parsing helpers, hashing, and shared utilities.
- `src/storage`: memtable KV store, WAL, text SSTables, Bloom filters, sparse indexes, and future binary-format/compaction improvements.
- `src/node`: storage node process and TCP server.
- `src/coordinator`: coordinator process, cluster metadata, and key routing.
- `src/shardflow`: generic flow network and min-cost max-flow core for the future rebalancing planner.
- `src/client`: command-line client.

## Build

```sh
make
make test
```

Specific targets are also available:

```sh
make cedar-node
make cedar-coordinator
make cedar-cli
make clean
```

## Contributing And License

Contributions are welcome. See [CONTRIBUTING.md](CONTRIBUTING.md) for the
development workflow and [SECURITY.md](SECURITY.md) for vulnerability reporting.

CedarDB is available under the MIT License. See [LICENSE](LICENSE) for details.

## Run A 3-Node Cluster

Sample configs are included:

```text
nodes.conf
shards.conf
```

Terminal 1:

```sh
./cedar-node --id node1 --port 7001 --data ./data/node1 --shards 8
```

Terminal 2:

```sh
./cedar-node --id node2 --port 7002 --data ./data/node2 --shards 8
```

Terminal 3:

```sh
./cedar-node --id node3 --port 7003 --data ./data/node3 --shards 8
```

Terminal 4:

```sh
./cedar-coordinator --port 9000 --http-port 9100 --nodes ./nodes.conf --shards ./shards.conf --shard-count 8
```

Terminal 5:

```sh
./cedar-cli --host 127.0.0.1 --port 9000
```

Try:

```text
PING
PUT user:1 Linda
PUT user:2 Ahmed
GET user:1
GET user:2
CLUSTER STATUS
CLUSTER SHARDS
REBALANCE PLAN
REBALANCE APPLY
EXIT
```

Expected:

```text
PONG coordinator
OK shard=<id> node=<node_id>
OK shard=<id> node=<node_id>
VALUE Linda shard=<id> node=<node_id>
VALUE Ahmed shard=<id> node=<node_id>
CLUSTER STATUS
node=node1 host=127.0.0.1 port=7001 healthy=true keys=<n> size_bytes=<n> read_ops=<n> write_ops=<n> delete_ops=<n> sstables=<n>
node=node2 host=127.0.0.1 port=7002 healthy=true keys=<n> size_bytes=<n> read_ops=<n> write_ops=<n> delete_ops=<n> sstables=<n>
node=node3 host=127.0.0.1 port=7003 healthy=true keys=<n> size_bytes=<n> read_ops=<n> write_ops=<n> delete_ops=<n> sstables=<n>
END
CLUSTER SHARDS
node=node1 shard=<id> keys=<n> size_bytes=<n> read_ops=<n> write_ops=<n> delete_ops=<n> sstables=<n> bloom_filters=<n> indexes=<n> memtable_entries=<n> owner=true
node=node2 shard=<id> keys=<n> size_bytes=<n> read_ops=<n> write_ops=<n> delete_ops=<n> sstables=<n> bloom_filters=<n> indexes=<n> memtable_entries=<n> owner=true
node=node3 shard=<id> keys=<n> size_bytes=<n> read_ops=<n> write_ops=<n> delete_ops=<n> sstables=<n> bloom_filters=<n> indexes=<n> memtable_entries=<n> owner=true
END
REBALANCE PLAN
migrations=<n>
...
END
REBALANCE APPLY
migrations=<n>
...
status=complete
END
OK goodbye
```

You can also use:

```sh
./scripts/start_cluster.sh
./scripts/stop_cluster.sh
```

## Dashboard HTTP API

The coordinator still serves the TCP text protocol for `cedar-cli`. If started with `--http-port`, it also serves a simple JSON HTTP API for a future dashboard:

```sh
./cedar-coordinator \
  --port 9000 \
  --http-port 9100 \
  --nodes ./nodes.conf \
  --shards ./shards.conf \
  --shard-count 8
```

Try:

```sh
curl http://127.0.0.1:9100/api/health
curl http://127.0.0.1:9100/api/cluster/status
curl http://127.0.0.1:9100/api/cluster/shards
curl http://127.0.0.1:9100/api/rebalance/plan
```

PUT:

```sh
curl -X POST http://127.0.0.1:9100/api/kv/put \
  -H "Content-Type: application/json" \
  -d '{"key":"user:1","value":"Linda"}'
```

GET:

```sh
curl "http://127.0.0.1:9100/api/kv/get?key=user:1"
```

DELETE:

```sh
curl -X POST http://127.0.0.1:9100/api/kv/delete \
  -H "Content-Type: application/json" \
  -d '{"key":"user:1"}'
```

Apply a rebalance plan:

```sh
curl -X POST http://127.0.0.1:9100/api/rebalance/apply
```

The HTTP parser is intentionally small: one request per connection, no TLS, no authentication, and simple JSON request bodies without escaped quotes.

## CedarDB Console

The static dashboard lives in:

```text
dashboard/
  index.html
  style.css
  app.js
```

You can open `dashboard/index.html` directly, but serving it locally is more reliable across browsers:

```sh
python3 -m http.server 8080 -d dashboard
```

Open:

```text
http://127.0.0.1:8080
```

Full dashboard demo:

Terminal 1:

```sh
./cedar-node --id node1 --port 7001 --data ./data/node1 --shards 8 --flush-threshold 3
```

Terminal 2:

```sh
./cedar-node --id node2 --port 7002 --data ./data/node2 --shards 8 --flush-threshold 3
```

Terminal 3:

```sh
./cedar-node --id node3 --port 7003 --data ./data/node3 --shards 8 --flush-threshold 3
```

Terminal 4:

```sh
./cedar-coordinator \
  --port 9000 \
  --http-port 9100 \
  --nodes ./nodes.conf \
  --shards ./shards.conf \
  --shard-count 8 \
  --node-capacity-bytes 1000000000
```

Terminal 5:

```sh
python3 -m http.server 8080 -d dashboard
```

Then open `http://127.0.0.1:8080`. The default dashboard API base URL is `http://127.0.0.1:9100`.

Optional demo data:

```sh
./scripts/load_demo_data.sh
```

## Run A Single Node Directly

Terminal 1:

```sh
./cedar-node --id node1 --port 7001 --data ./data/node1 --shards 8
```

Terminal 2:

```sh
./cedar-cli --host 127.0.0.1 --port 7001
```

Try:

```text
PING
PUT user:1 Linda
GET user:1
STATUS
SHARD_STATUS
DEBUG_GET_PATH user:1
COMPACT_SHARD 0
DEL user:1
GET user:1
EXIT
```

Expected responses:

```text
PONG
OK shard=<id>
VALUE Linda shard=<id>
STATUS node=node1 shards=8 keys=1 size_bytes=<n> read_ops=<n> write_ops=<n> delete_ops=<n> sstables=<n>
SHARD STATUS node=node1
shard=0 keys=<n> size_bytes=<n> read_ops=<n> write_ops=<n> delete_ops=<n> sstables=<n> bloom_filters=<n> indexes=<n> memtable_entries=<n>
...
END
DEBUG GET PATH
shard=<id>
memtable=<hit|miss|tombstone>
sstables_checked=<n>
sstables_skipped_by_bloom=<n>
index_seeks=<n>
result=<found|not_found>
END
OK compacted shard=0 old_sstables=<n> new_sstables=<n>
OK shard=<id>
NOT_FOUND shard=<id>
OK goodbye
```

If `--shards` is omitted, `cedar-node` defaults to 8 logical shards.

## SSTables And Compaction

Each shard keeps recent writes in a memtable and persists them to `wal.log`. Once a shard reaches its flush threshold, it writes the memtable to a sorted text SSTable, creates `.bloom` and `.index` sidecars, records the `.data` file in `manifest.txt`, truncates the WAL, and clears the memtable.

Use a small threshold to see this quickly:

```sh
./cedar-node --id node1 --port 7001 --data ./data/node1 --shards 8 --flush-threshold 3
```

Then:

```text
PUT a 1
PUT b 2
PUT c 3
PUT d 4
GET a
DEBUG_GET_PATH a
DEBUG_GET_PATH missing:key
STATUS
COMPACT_SHARD 0
```

`DEBUG_GET_PATH <key>` shows whether the memtable was checked, how many SSTables were skipped by Bloom filters, and whether sparse indexes were used. `COMPACT_SHARD <id>` merges a shard's SSTables into one file when there are multiple SSTables.

## Metrics And Monitoring

CedarDB exposes simple text metrics for future ShardFlow planning:

- `STATUS` shows node-level totals: keys, estimated size, reads, writes, and deletes.
- `SHARD_STATUS` shows per-shard metrics on a storage node.
- `CLUSTER STATUS` asks every node for its node-level metrics.
- `CLUSTER SHARDS` asks every node for per-shard metrics.

Through a node directly:

```text
STATUS
SHARD_STATUS
```

Through the coordinator:

```text
CLUSTER STATUS
CLUSTER SHARDS
```

## Rebalance Planning And Apply

`REBALANCE PLAN` asks the coordinator to collect shard metrics, compare them with current ownership from `shards.conf`, run ShardFlow's min-cost max-flow planner, and print proposed moves.

`REBALANCE APPLY` runs the same planner, exports each moved shard from its source node, imports it into the target node, updates coordinator metadata, saves the new shard ownership to `shards.conf`, then clears the source shard.

Demo flow:

```text
CLUSTER SHARDS
REBALANCE PLAN
REBALANCE APPLY
CLUSTER SHARDS
GET user:1
```

To see migrations, create an intentionally imbalanced `shards.conf`, for example assigning most or all shards to `node1`, start the cluster, insert data, then run `REBALANCE PLAN` and `REBALANCE APPLY`.

After apply, future `GET`, `PUT`, and `DEL` requests route to the new shard owner. The `shards.conf` file is rewritten with the new ownership map.

Example before and after a migration:

```text
GET user:1
VALUE Linda shard=3 node=node1

REBALANCE APPLY
...
metadata shard=3 owner=node2 status=OK
...
END

GET user:1
VALUE Linda shard=3 node=node2
```

This apply path is intentionally simple: migrations run one at a time, there is no replication, and there is no distributed transaction yet.

## Data Path Layout

Each logical shard has its own WAL, manifest, and SSTables:

```text
data/node1/
  shard_0/
    wal.log
    manifest.txt
    sstable_000001.data
    sstable_000001.bloom
    sstable_000001.index
  shard_1/
    wal.log
    manifest.txt
  shard_2/
    wal.log
```

## Verify WAL Persistence

Terminal 1:

```sh
./cedar-node --id node1 --port 7001 --data ./data/node1 --shards 8
```

Terminal 2:

```sh
./cedar-cli --host 127.0.0.1 --port 7001
```

Write data:

```text
PUT user:1 Linda
PUT greeting Hello world
GET user:1
EXIT
```

Stop the node with `Ctrl+C`, then restart it:

```sh
./cedar-node --id node1 --port 7001 --data ./data/node1 --shards 8
```

Reconnect:

```sh
./cedar-cli --host 127.0.0.1 --port 7001
```

Read recovered data:

```text
GET user:1
GET greeting
```

Expected:

```text
VALUE Linda shard=<id>
VALUE Hello world shard=<id>
```
