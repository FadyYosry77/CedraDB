# Storage Engine

CedarDB now uses a small LSM-style storage model inside each logical shard. The implementation is still intentionally simple and text-based, but it has the core pieces: WAL, memtable, SSTables, Bloom filters, sparse indexes, manifest, tombstones, flush, restart recovery, and manual compaction.

## Shards

Each node maintains local shard slots, and the coordinator decides which node currently owns each shard. A key maps to a shard with:

```text
shard_id = cedar_hash(key) % shard_count
```

The coordinator routes client `PUT`, `GET`, and `DEL` commands to the current shard owner from `shards.conf`. `REBALANCE APPLY` can export a shard from one node, import it into another node, update ownership metadata, and clear the old source shard.

## Directory Layout

Each shard stores its files under:

```text
<data_path>/shard_<id>/
```

Example:

```text
data/node1/shard_3/
  wal.log
  manifest.txt
  sstable_000001.data
  sstable_000001.bloom
  sstable_000001.index
  sstable_000002.data
  sstable_000002.bloom
  sstable_000002.index
```

`manifest.txt` lists SSTables from oldest to newest. The newest SSTable is the last line.

## WAL

Every successful `PUT` and `DEL` is appended to the target shard WAL before the memtable changes. WAL records include sequence numbers:

```text
PUT <key_length> <value_length> <sequence> <key> <value>
DEL <key_length> <sequence> <key>
```

Examples:

```text
PUT 6 5 101 user:1 Linda
PUT 8 11 102 greeting Hello world
DEL 6 103 user:1
```

Values may contain spaces because the parser uses `value_length`. Keys cannot contain spaces yet.

## Memtable

The memtable is the shard's in-memory `KVStore`. Entries include:

- key
- value
- sequence number
- tombstone flag

`PUT` stores a live value. `DEL` stores a tombstone instead of immediately forgetting the key, so deletes can be flushed to SSTables and survive restart.

## Flush

Each shard tracks write/delete operations since the last flush. When the count reaches `--flush-threshold`, CedarDB:

1. Writes the current memtable records to a new text SSTable.
2. Appends the SSTable filename to `manifest.txt`.
3. Truncates `wal.log`.
4. Clears the memtable.

The default threshold is `1000`. For testing:

```sh
./cedar-node --id node1 --port 7001 --data ./data/node1 --shards 8 --flush-threshold 3
```

## SSTable Format

SSTables are text files for now. Records are sorted by key and each record is:

```text
<key_length> <value_length> <sequence> <tombstone> <key> <value>
```

Examples:

```text
6 5 101 0 user:1 Linda
8 11 102 0 greeting Hello world
6 0 103 1 user:1
```

Tombstone records have `tombstone=1` and `value_length=0`.

## Bloom Filters

Each SSTable has a `.bloom` sidecar file. The Bloom filter contains every key written to the SSTable.

Bloom filters help reads skip files that definitely do not contain a key. They can return false positives, which means CedarDB may still search an SSTable unnecessarily. They should not return false negatives; if a Bloom filter says a key is absent, CedarDB skips that SSTable.

If a Bloom filter is missing or corrupted, CedarDB falls back to searching the SSTable so correctness is preserved.

## Sparse Indexes

Each SSTable also has a `.index` sidecar file. It stores every 16th key and the byte offset of that record in the `.data` file:

```text
apple 0
car 1024
user:50 4096
```

For lookup, CedarDB finds the greatest indexed key less than or equal to the target key, seeks to that file offset, and scans forward. Because SSTables are sorted by key, the scan can stop once the current key becomes greater than the target key.

If an index is missing or corrupted, CedarDB falls back to a full SSTable scan.

## Read Path

`GET` checks:

1. Memtable first.
2. SSTables from newest to oldest.
3. For each SSTable, check the Bloom filter.
4. If the Bloom filter says definitely absent, skip the SSTable.
5. Otherwise use the sparse index to seek near the key.
6. Scan forward until the key is found, the scan passes the key, or EOF.

If the newest record for a key is a tombstone, CedarDB returns `NOT_FOUND`. Otherwise it returns the value.

## Restart Recovery

On startup, each shard:

1. Loads `manifest.txt`.
2. Scans SSTables to restore the highest sequence number.
3. Replays `wal.log` into the memtable.
4. Continues future writes at the next sequence number.

Keys flushed to SSTables and keys still present in the WAL both survive restart.

## Compaction

`COMPACT_SHARD <shard_id>` merges all SSTables in one shard into a single new SSTable. It keeps the latest sequence for each key and drops tombstones because the compaction covers all existing SSTables for that shard. The compacted SSTable gets fresh `.bloom` and `.index` sidecars, and old sidecars are removed with the old `.data` files.

Example:

```text
COMPACT_SHARD 3
OK compacted shard=3 old_sstables=3 new_sstables=1
```

If the shard has zero or one SSTable, compaction is a no-op.

## Current Limitations

- SSTables are sorted text files, not binary files.
- Bloom filters are loaded per lookup instead of cached in memory.
- Sparse indexes are loaded per lookup instead of cached in memory.
- No binary format.
- No background flush or background compaction.
- No WAL checksums or partial-record repair.
- Sequence handling is per shard.
- Existing pre-sequence WAL files are parsed best-effort, but clearing `./data` is recommended when switching from older development builds.
