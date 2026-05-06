# ShardFlow

ShardFlow will be CedarDB's shard rebalancing optimizer. It will model rebalancing as a min-cost max-flow problem.

## Goal

The optimizer should move shards away from overloaded nodes while minimizing movement cost and respecting target capacity, health, and placement constraints.

## Planned Model

- Supply: shards currently assigned to nodes.
- Demand: desired shard capacity on target nodes.
- Cost: estimated cost to move a shard, including data size, network distance, and operational risk.
- Constraints: node health, storage capacity, shard ownership rules, and movement limits.

## Min-Cost Max-Flow Engine

The generic min-cost max-flow engine is implemented in:

- `src/shardflow/flow_network.c`
- `src/shardflow/min_cost_flow.c`

It uses Successive Shortest Path with SPFA over the residual graph. The implementation is intended for small ShardFlow planning graphs where the number of shards is usually 8, 16, 32, or 64 and the node count is usually 3 to 10.

The future rebalancing model will use this shape:

```text
source -> shards -> nodes -> sink
```

A unit of flow represents assigning one shard to one node. Edge costs represent migration cost: keeping a shard on its current node can cost 0, while moving it to another node can cost more based on shard size, network cost, or operational risk. Node-to-sink capacities limit how many shards or how much load a node can accept.

The generic flow engine is tested independently and is now used by the coordinator's advisory `REBALANCE PLAN` command.

## REBALANCE PLAN

`REBALANCE PLAN` is a coordinator command that builds an advisory migration plan. It does not move data, modify `shards.conf`, export shards, or import shards.

The coordinator:

1. Reads current shard ownership from `shards.conf`.
2. Queries each node with `SHARD_STATUS`.
3. Uses metadata ownership as the source of truth.
4. Builds a ShardFlow assignment graph.
5. Runs min-cost max-flow.
6. Prints proposed shard moves.

Current graph shape:

```text
source -> shards -> nodes -> sink
```

Each shard sends one unit of flow to exactly one healthy node. Staying on the current node has movement cost `0`. Moving to another node costs approximately the shard's `size_bytes`. Target nodes also receive a size-based penalty so already-heavy nodes are less attractive.

The planner computes:

- current maximum node size
- target maximum node size, based on 120% of average size across healthy nodes
- proposed migrations
- total moved bytes
- estimated balance improvement percentage

## REBALANCE APPLY

`REBALANCE APPLY` uses the same planner, then performs each proposed migration one at a time. The coordinator is the source of truth for shard ownership during this MVP.

`REBALANCE PLAN` answers "what would we move?" while `REBALANCE APPLY` answers "move it now and update routing metadata."

For each migration, the coordinator:

1. Sends `EXPORT_SHARD <shard_id>` to the source node.
2. Sends `IMPORT_SHARD <shard_id>` plus exported live records to the target node.
3. Updates in-memory metadata so future requests route to the target.
4. Saves the new ownership map to `shards.conf`.
5. Sends `CLEAR_SHARD <shard_id>` to the old source node.

The node import path rewrites the target shard's live data into its WAL, so imported data survives restart. Source clearing happens only after the target import and metadata update succeed.

## Limitations

This first planner balances by assigning whole shards and then validating final node sizes. It is not exact weighted bin packing. Flow edges use one unit per shard, while shard byte sizes are represented through costs and post-validation. This is good enough for early planning, but future versions should use a more precise capacity model.

Apply-time migration is intentionally simple:

- writes are not coordinated with a distributed transaction during migration
- migrations run one at a time and block in the coordinator request path
- there is no replication or automatic rollback
- the coordinator metadata and saved `shards.conf` are the source of truth
- export responses are text protocol payloads with a fixed maximum buffer size

## Current Status

The generic flow engine, advisory rebalance planner, and blocking `REBALANCE APPLY` path are implemented and tested at the unit level. Background migration, replication, exact weighted capacity planning, and transactional apply semantics are future work.
