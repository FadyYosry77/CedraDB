# Testing

CedarDB currently has a small foundation test suite.

## Current Tests

- Hash tests verify that hashing is deterministic and that different sample keys usually produce different hashes.
- Protocol tests verify basic read/write command classification.
- KV store tests cover put, update, tombstone delete behavior, iteration, and clear.
- WAL tests cover append and replay for PUT, DEL, updates, and missing logs.
- Shard tests cover shard mapping, per-shard WAL recovery, metrics, migration helpers, and clear.
- Coordinator metadata and routing tests cover config loading and key-to-node routing.
- ShardFlow tests cover min-cost max-flow and rebalance planning.
- SSTable tests cover text SSTable writes, reads, missing keys, tombstones, and values with spaces.
- Bloom tests cover insertion, mostly-negative lookups, save, and load.
- SSTable index tests cover sorted SSTable writes, sparse-index sidecar creation, indexed lookup, and values with spaces.
- SSTable Bloom tests cover Bloom sidecar creation, skipped missing-key lookups, and corrupt-Bloom fallback.
- JSON helper tests cover simple HTTP request-body string extraction and JSON response escaping.
- Flush tests cover memtable flush, WAL truncation, SSTable reads, restart recovery, and tombstones after restart.
- Compaction tests cover merging multiple SSTables, latest-value wins, tombstone cleanup, and recovery after compaction.

Run tests with:

```sh
make test
```

## Future Tests

Planned coverage includes:

- protocol parsing and serialization tests
- node and coordinator integration tests
- fault-injection tests for partial writes and node failures
- crash-safety tests around partial WAL/SSTable writes
- migration tests with live coordinator and storage nodes
