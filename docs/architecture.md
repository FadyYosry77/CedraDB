# Architecture

CedarDB is planned as a distributed key-value database with a client, a coordinator, storage nodes, and a shard rebalancing optimizer.

## Components

- Client: sends text protocol commands such as `PUT`, `GET`, `DEL`, `RANGE`, and cluster administration commands.
- Coordinator: accepts client requests, maps keys to shards, routes operations to storage nodes, tracks cluster metadata, and initiates rebalancing.
- Storage nodes: own shards, serve reads and writes, persist data, and report health metrics.
- ShardFlow: builds a flow network from cluster load, capacity, and movement cost, then plans shard placement changes.

## Request Flow

Clients can connect to the coordinator over the TCP text protocol. A future dashboard can connect to the coordinator's HTTP API.

```text
cedar-cli      -> TCP  -> cedar-coordinator
dashboard      -> HTTP -> cedar-coordinator
cedar-coordinator      -> TCP  -> cedar-node
```

The coordinator hashes keys, identifies the owning shard, and forwards requests to the responsible storage node. For cluster operations, the coordinator inspects metadata and node health directly.

## Storage Flow

Each storage node will accept shard-local operations. Writes will be appended to a WAL before updating an in-memory memtable. Memtables will later flush to SSTable files, and compaction will merge SSTables.

## Rebalancing Flow

The coordinator will gather node metrics and shard placement data, ask ShardFlow for a movement plan, then apply approved shard moves across nodes.
