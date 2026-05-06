<p align="center">
  <img src="logo.svg" alt="CedraDB logo" width="720">
</p>
# CedarDB

CedarDB is a planned distributed key-value database written in C. The project will grow into a small database system with durable storage, coordinator-based sharding, node health metrics, and a ShardFlow Optimizer for shard rebalancing.

Current status: the TCP node server, interactive CLI, memtable-backed storage, logical shards, per-shard WAL persistence, text SSTables, Bloom filter and sparse-index sidecars, manual compaction, coordinator routing, metrics, ShardFlow min-cost max-flow core, REBALANCE PLAN, and MVP REBALANCE APPLY are implemented. Data survives node restart through WAL and SSTable recovery. Replication, binary SSTables, and transactional/background shard migration are future steps.

## Table of Contents

- [Features](#features)
- [Architecture](#architecture)
- [Build](#build)
- [Run a 3-Node Cluster](#run-a-3-node-cluster)
- [Dashboard HTTP API](#dashboard-http-api)
- [CedarDB Console](#cedardb-console)
- [Run a Single Node Directly](#run-a-single-node-directly)
- [SSTables and Compaction](#sstables-and-compaction)
- [Metrics and Monitoring](#metrics-and-monitoring)
- [Rebalance Planning and Apply](#rebalance-planning-and-apply)
- [Data Path Layout](#data-path-layout)
- [Verify WAL Persistence](#verify-wal-persistence)
- [Diagrams](#diagrams)
- [Contributing and License](#contributing-and-license)

---

## Features

- Distributed key-value storage written in C.
- TCP storage nodes using POSIX sockets.
- Coordinator-based shard routing.
- Logical shards with per-shard WAL files.
- WAL recovery after restart.
- LSM-style storage with memtables and text SSTables.
- Tombstones for deletes.
- Bloom filters and sparse indexes for SSTable reads.
- Manual compaction.
- Cluster and shard metrics.
- ShardFlow min-cost max-flow optimizer.
- `REBALANCE PLAN` and `REBALANCE APPLY`.
- Shard export/import migration flow.
- HTTP API for dashboard integration.
- Static dashboard for monitoring, key testing, shard visualization, and rebalance control.

---

## Architecture

CedarDB is composed of:

- `cedar-cli`: command-line client for sending database commands.
- `cedar-coordinator`: routes requests, tracks nodes, owns shard metadata, exposes HTTP API, and plans rebalancing.
- `cedar-node`: storage node that owns shards and persists key-value data.
- `ShardFlow`: optimizer that models shard movement as a min-cost max-flow problem.
- `CedarDB Console`: static dashboard for visualizing the cluster and controlling rebalancing.

### Main Modules

- `src/common`: protocol constants, parsing helpers, hashing, networking helpers, and shared utilities.
- `src/storage`: memtable KV store, WAL, text SSTables, Bloom filters, sparse indexes, and compaction.
- `src/node`: storage node process, shard manager, migration support, and TCP server.
- `src/coordinator`: coordinator process, cluster metadata, key routing, metrics collection, HTTP API, and shard ownership updates.
- `src/shardflow`: generic flow network, min-cost max-flow core, and rebalance planner.
- `src/client`: command-line client.
- `dashboard`: static HTML/CSS/JS console.

---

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

---

## Run a 3-Node Cluster

Create `nodes.conf`:

```sh
cat > nodes.conf << 'EOF'
node1 127.0.0.1 7001
node2 127.0.0.1 7002
node3 127.0.0.1 7003
EOF
```

Create an intentionally imbalanced `shards.conf`:

```sh
cat > shards.conf << 'EOF'
0 node1
1 node1
2 node1
3 node1
4 node1
5 node1
6 node2
7 node3
EOF
```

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

Expected style:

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

---

## Dashboard HTTP API

The coordinator still serves the TCP text protocol for `cedar-cli`. If started with `--http-port`, it also serves a JSON HTTP API for the dashboard:

```sh
./cedar-coordinator \
  --port 9000 \
  --http-port 9100 \
  --nodes ./nodes.conf \
  --shards ./shards.conf \
  --shard-count 8 \
  --node-capacity-bytes 1000000000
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

---

## CedarDB Console

The static dashboard lives in:

```text
dashboard/
  index.html
  style.css
  app.js
```

Serve it locally:

```sh
python3 -m http.server 8080 -d dashboard
```

Open:

```text
http://127.0.0.1:8080
```

The default dashboard API base URL is:

```text
http://127.0.0.1:9100
```

Optional demo data:

```sh
./scripts/load_demo_data.sh
```

Recommended demo flow:

1. Start three nodes.
2. Start the coordinator with `--http-port 9100`.
3. Serve the dashboard on port `8080`.
4. Load demo data.
5. Open the dashboard.
6. View node imbalance.
7. Generate a rebalance plan.
8. Apply rebalance.
9. Verify old keys still read correctly.
10. Restart nodes and verify persistence.

---

## Run a Single Node Directly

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

---

## SSTables and Compaction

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

---

## Metrics and Monitoring

CedarDB exposes simple text metrics for ShardFlow planning:

- `STATUS` shows node-level totals: keys, estimated size, reads, writes, deletes, and SSTable count.
- `SHARD_STATUS` shows per-shard metrics on a storage node.
- `CLUSTER STATUS` asks every node for node-level metrics.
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

---

## Rebalance Planning and Apply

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

To see migrations, create an intentionally imbalanced `shards.conf`, start the cluster, insert data, then run `REBALANCE PLAN` and `REBALANCE APPLY`.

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

---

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

---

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

---

# Diagrams

## 1. Full System Architecture

```mermaid
flowchart TD
    Dashboard["Dashboard<br/>HTTP API Consumer"] -->|HTTP :9100| Coordinator["Coordinator<br/>Routing + ShardFlow"]
    CLI["cedar-cli<br/>TCP Client"] -->|TCP :9000| Coordinator

    Coordinator -->|TCP| Node1["node1<br/>Storage Node"]
    Coordinator -->|TCP| Node2["node2<br/>Storage Node"]
    Coordinator -->|TCP| Node3["node3<br/>Storage Node"]

    Node1 --> S1["Shards + LSM<br/>WAL / SSTables"]
    Node2 --> S2["Shards + LSM<br/>WAL / SSTables"]
    Node3 --> S3["Shards + LSM<br/>WAL / SSTables"]
```

---

## 2. Request Routing Flow

```mermaid
flowchart TD
    A["Client command<br/>PUT user:1 Linda"] --> B["Coordinator"]
    B --> C["Compute shard_id<br/>hash(key) % shard_count"]
    C --> D["Lookup shard map"]
    D --> E["shard 3 owner = node2"]
    E --> F["Forward request to node2"]
    F --> G["node2 stores value"]
    G --> H["Return OK to client"]
```

---

## 3. Write Path Inside a Storage Node

```mermaid
flowchart TD
    A["PUT key value"] --> B["Find shard"]
    B --> C["Append to WAL"]
    C --> D["Update memtable"]
    D --> E{"Flush threshold reached?"}
    E -->|No| F["Return OK"]
    E -->|Yes| G["Flush memtable to SSTable"]
    G --> H["Clear WAL + memtable"]
    H --> F
```

---

## 4. Read Path Inside a Storage Node

```mermaid
flowchart TD
    A["GET key"] --> B["Search memtable"]

    B --> C{"Found in memtable?"}
    C -->|Live value| D["Return VALUE"]
    C -->|Tombstone| E["Return NOT_FOUND"]
    C -->|Not found| F["Search SSTables newest to oldest"]

    F --> G["Check Bloom filter"]
    G --> H{"Bloom says key may exist?"}
    H -->|No| I["Skip SSTable"]
    H -->|Yes| J["Use sparse index"]
    J --> K["Seek near key"]
    K --> L["Scan forward"]

    L --> M{"Found?"}
    M -->|Live value| D
    M -->|Tombstone| E
    M -->|Not found| N{"More SSTables?"}
    I --> N
    N -->|Yes| F
    N -->|No| E
```

---

## 5. LSM Storage Layout

```mermaid
flowchart TD
    A["data/node1/shard_3/"] --> B["wal.log<br/>Recent writes not flushed"]
    A --> C["manifest.txt<br/>List of SSTables"]
    A --> D["sstable_000001.data"]
    A --> E["sstable_000001.bloom"]
    A --> F["sstable_000001.index"]
    A --> G["sstable_000002.data"]
    A --> H["sstable_000002.bloom"]
    A --> I["sstable_000002.index"]
```

---

## 6. Memtable Flush to SSTable

```mermaid
flowchart TD
    A["Memtable<br/>user:1 = Linda<br/>user:2 = Ahmed<br/>user:3 = Mona"] --> B["Flush threshold reached"]
    B --> C["Sort records by key"]
    C --> D["Create SSTable data file"]
    D --> E["Create Bloom filter"]
    E --> F["Create sparse index"]
    F --> G["Update manifest.txt"]
    G --> H["Clear memtable"]
    H --> I["Truncate WAL"]
```

---

## 7. Compaction Flow

```mermaid
flowchart TD
    A["sstable_000001<br/>user:1 = Linda<br/>user:2 = Ahmed"] --> D["Compaction"]
    B["sstable_000002<br/>user:1 = Mona<br/>user:3 = Sara"] --> D
    C["sstable_000003<br/>user:2 = TOMBSTONE"] --> D

    D --> E["sstable_000004<br/>user:1 = Mona<br/>user:3 = Sara"]

    E --> F["Keep latest value per key<br/>Remove overwritten values<br/>Remove deleted keys when safe"]
```

---

## 8. Shard Rebalancing Before and After

```mermaid
flowchart LR
    subgraph Before["Before Rebalance"]
        A1["node1<br/>shard 0<br/>shard 1<br/>shard 2<br/>shard 3<br/>shard 4<br/>shard 5"]
        A2["node2<br/>shard 6"]
        A3["node3<br/>shard 7"]
    end

    Plan["ShardFlow Plan<br/>Move shard 2: node1 → node2<br/>Move shard 4: node1 → node3"]

    subgraph After["After Rebalance"]
        B1["node1<br/>shard 0<br/>shard 1<br/>shard 3<br/>shard 5"]
        B2["node2<br/>shard 2<br/>shard 6"]
        B3["node3<br/>shard 4<br/>shard 7"]
    end

    Before --> Plan --> After
```

---

## 9. REBALANCE APPLY Flow

```mermaid
sequenceDiagram
    participant Client
    participant Coordinator
    participant Source as Source Node
    participant Target as Target Node
    participant Metadata as Shard Metadata

    Client->>Coordinator: REBALANCE APPLY
    Coordinator->>Coordinator: Generate migration plan
    Coordinator->>Source: EXPORT_SHARD shard_id
    Source-->>Coordinator: Live key-value records
    Coordinator->>Target: IMPORT_SHARD shard_id + records
    Target-->>Coordinator: OK imported
    Coordinator->>Metadata: Update shard owner
    Coordinator->>Source: CLEAR_SHARD shard_id
    Source-->>Coordinator: OK cleared
    Coordinator-->>Client: Rebalance complete
```

---

## 10. Max-Flow Network for ShardFlow

```mermaid
flowchart TD
    Source["Source"]

    S0["Shard 0<br/>100 MB"]
    S1["Shard 1<br/>20 MB"]
    S2["Shard 2<br/>10 MB"]

    N1["Node A"]
    N2["Node B"]
    N3["Node C"]

    Sink["Sink"]

    Source -->|"cap=1 cost=0"| S0
    Source -->|"cap=1 cost=0"| S1
    Source -->|"cap=1 cost=0"| S2

    S0 -->|"stay cost=0"| N1
    S0 -->|"move cost=100"| N2
    S0 -->|"move cost=100"| N3

    S1 -->|"move cost=20"| N1
    S1 -->|"stay cost=0"| N2
    S1 -->|"move cost=20"| N3

    S2 -->|"move cost=10"| N1
    S2 -->|"move cost=10"| N2
    S2 -->|"stay cost=0"| N3

    N1 -->|"capacity limit"| Sink
    N2 -->|"capacity limit"| Sink
    N3 -->|"capacity limit"| Sink
```

---

## 11. Dashboard and HTTP API

```mermaid
flowchart TD
    Browser["Browser Dashboard"] -->|HTTP| API["Coordinator HTTP API :9100"]

    API --> Health["GET /api/health"]
    API --> Status["GET /api/cluster/status"]
    API --> Shards["GET /api/cluster/shards"]
    API --> Plan["GET /api/rebalance/plan"]
    API --> Apply["POST /api/rebalance/apply"]
    API --> Put["POST /api/kv/put"]
    API --> Get["GET /api/kv/get"]
    API --> Delete["POST /api/kv/delete"]

    API --> Coordinator["Coordinator Core"]
    Coordinator --> Nodes["Storage Nodes"]
```

---

## 12. Cluster Metrics Collection

```mermaid
flowchart TD
    Coordinator["Coordinator"] -->|STATUS| Node1["node1"]
    Coordinator -->|STATUS| Node2["node2"]
    Coordinator -->|STATUS| Node3["node3"]

    Node1 --> M1["keys, size, reads, writes, deletes"]
    Node2 --> M2["keys, size, reads, writes, deletes"]
    Node3 --> M3["keys, size, reads, writes, deletes"]

    M1 --> Analyzer["Metrics Analyzer"]
    M2 --> Analyzer
    M3 --> Analyzer

    Analyzer --> Detect["Detect imbalance"]
    Detect --> ShardFlow["Run ShardFlow Optimizer"]
```

---

## 13. Bloom Filter Read Optimization

```mermaid
flowchart TD
    A["GET user:1"] --> B["Check SSTable Bloom filter"]

    B --> C{"Definitely not present?"}
    C -->|Yes| D["Skip SSTable"]
    C -->|No, maybe| E["Use sparse index"]

    E --> F["Seek near key"]
    F --> G["Scan forward"]
    G --> H{"Found?"}

    H -->|Yes| I["Return VALUE or TOMBSTONE"]
    H -->|No| J["Check next SSTable"]
```

---

## 14. Sparse Index Search

```mermaid
flowchart TD
    A["Search key: user:20"] --> B["Sparse index"]
    B --> C["apple -> offset 0"]
    B --> D["car -> offset 240"]
    B --> E["user:10 -> offset 480"]
    B --> F["user:30 -> offset 720"]

    A --> G["Find greatest indexed key <= user:20"]
    G --> H["user:10 -> offset 480"]
    H --> I["Seek to offset 480"]
    I --> J["Scan forward"]
    J --> K["Find user:20"]
```

---

## 15. Portfolio Demo Flow

```mermaid
flowchart TD
    A["Start 3 storage nodes"] --> B["Start coordinator + HTTP API"]
    B --> C["Open dashboard"]
    C --> D["Insert demo data"]
    D --> E["View node imbalance"]
    E --> F["Generate rebalance plan"]
    F --> G["Apply rebalance"]
    G --> H["Show shards moved"]
    H --> I["GET old keys successfully"]
    I --> J["Restart nodes"]
    J --> K["GET keys again to prove persistence"]
```

---

## Contributing and License

Contributions are welcome. See [CONTRIBUTING.md](CONTRIBUTING.md) for the development workflow and [SECURITY.md](SECURITY.md) for vulnerability reporting.

CedarDB is available under the MIT License. See [LICENSE](LICENSE) for details.
