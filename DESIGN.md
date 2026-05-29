# miniblobstore Design

`miniblobstore` is a small C++17 key-value store built in layers:

```text
                   +----------------------+
                   |   distributed_cli    |
                   |  quorum coordinator  |
                   +----------+-----------+
                              |
              static config: host:port, N/W/R
                              |
        +---------------------+---------------------+
        |                     |                     |
+-------v--------+    +-------v--------+    +-------v--------+
| storage_node   |    | storage_node   |    | storage_node   |
| TCP protocol   |    | TCP protocol   |    | TCP protocol   |
+-------+--------+    +-------+--------+    +-------+--------+
        |                     |                     |
+-------v--------+    +-------v--------+    +-------v--------+
| KvStore engine |    | KvStore engine |    | KvStore engine |
| append-only log|    | append-only log|    | append-only log|
+----------------+    +----------------+    +----------------+
```

## On-Disk Format

Each write appends one binary record to the data file. Existing bytes are never
modified during normal writes.

```text
[crc32: 4 bytes]
[timestamp: 8 bytes]
[key_size: 4 bytes]
[value_size: 4 bytes]
[key bytes]
[value bytes]
```

All integer fields are little-endian.

The CRC32 covers every field after the CRC field:

```text
timestamp || key_size || value_size || key bytes || value bytes
```

A delete is represented as a tombstone record. The implementation uses
`value_size = 0xFFFFFFFF` as the tombstone marker, with no value bytes following
the key.

## In-Memory Keydir

At runtime, `KvStore` keeps an in-memory keydir:

```text
key -> { value_offset, value_size, timestamp }
```

The keydir only points at the latest live record for each key. Older overwritten
records and tombstones stay in the append-only log until compaction.

## Write Path

For `put(key, value)`:

1. Generate a monotonically increasing timestamp.
2. Encode the binary record.
3. Compute CRC32 over the record payload.
4. Append the record to the end of the data file.
5. If `fsync_on_write` is enabled, call `fsync()`.
6. Update the keydir to point at the new value.

For `remove(key)`:

1. Append a tombstone record with `value_size = 0xFFFFFFFF`.
2. If configured, `fsync()` the file.
3. Remove the key from the keydir.

The constructor defaults `fsync_on_write` to `true`; tests often disable it for
speed.

## Read Path

For `get(key)`:

1. Look up the key in the keydir.
2. If missing, return `std::nullopt`.
3. Seek to the record offset derived from the keydir entry.
4. Read the record metadata, key, and value.
5. Recompute CRC32 and compare it with the stored CRC.
6. Return the value, or throw if the checksum does not match.

`get_record(key)` is used by the distributed layer to return both value and
timestamp.

## Recovery

On startup, `KvStore` scans the data file front-to-back and rebuilds the keydir.

For each complete record:

1. Read the header.
2. Determine key/value byte lengths.
3. If the record would extend past EOF, stop scanning. This treats a torn final
   append as an incomplete trailing record.
4. Read key and value bytes.
5. Verify CRC32.
6. Apply the record to the keydir.

For duplicate keys, the newest timestamp wins. Tombstones remove keys from the
rebuilt keydir.

A partial trailing record is skipped by stopping recovery at the last complete
record. A complete record with a CRC mismatch is treated as corruption and
raises an error.

## Integrity Verification

`verify()` scans the whole data file and reports every complete record whose
stored CRC32 does not match its recomputed CRC32.

It returns a list of:

```text
{ record_offset, expected_crc32, actual_crc32 }
```

Incomplete trailing records are ignored the same way recovery ignores them.

## Compaction

`compact()` performs garbage collection:

1. Read all live records currently referenced by the keydir.
2. Write those records into a temporary compacted file.
3. `fsync()` the temporary file.
4. Close it.
5. Atomically `rename()` the temporary file over the active data file.
6. Reopen the active data file.
7. Rebuild the keydir from the compacted file.

This is interrupt-safe for the simple single-file design: the old data file is
left intact until the rename succeeds. If the process dies before rename, the
next startup opens the old file. If the rename succeeds, the new compacted file
is the active file.

## Storage Node TCP Protocol

`storage_node` wraps one `KvStore` and listens on a local TCP port.

The protocol is a simple ASCII line protocol. Keys and values are currently
whitespace-free tokens.

Requests:

```text
GET <key>
PUT <key> <value>
DEL <key>
```

Responses:

```text
VALUE <timestamp> <value>
NOT_FOUND
OK <timestamp>
ERR <message>
```

Each request and response is terminated with `\n`.

## Distributed Quorum Layer

Membership is static and loaded from a config file:

```text
replication_factor=3
write_quorum=2
read_quorum=2
node=127.0.0.1:29100
node=127.0.0.1:29101
node=127.0.0.1:29102
```

The coordinator is implemented by `DistributedClient` and used by
`distributed_cli`.

Writes:

1. Send `PUT` or `DEL` to the first `N` configured replicas.
2. Count successful `OK` responses.
3. Return success once at least `W` replicas acknowledged.

Reads:

1. Send `GET` to the first `N` configured replicas until `R` replicas respond.
2. Among `VALUE` responses, choose the value with the newest timestamp.
3. Return `NOT_FOUND` if quorum responds but none returns a value.

Failover is basic availability under static membership: if one node is down,
reads and writes can still succeed as long as the configured read or write
quorum is reachable.

## Deliberate simplifications and what production systems do instead

`miniblobstore` intentionally keeps the design small:

- Static membership only. Production systems use membership change protocols,
  failure detectors, placement metadata, and rolling reconfiguration.
- No Raft or Paxos. Production systems use consensus or carefully designed
  Dynamo-style protocols with hinted handoff, read repair, anti-entropy, and
  conflict resolution.
- Whitespace-free text protocol. Production systems use length-prefixed binary
  protocols or structured protocols with proper escaping and versioning.
- Single data file. Production Bitcask-style systems use segmented log files,
  manifest files, checksummed hint files, and coordinated segment replacement.
- In-memory keydir only. Production systems may spill indexes, cache hot ranges,
  or use memory budgeting.
- No concurrent request handling in `storage_node`. Production servers use
  threads, event loops, backpressure, and admission control.
- No read repair. A read can choose the newest timestamp but does not repair
  stale replicas.
- Local timestamps. Production distributed stores need stronger timestamp or
  version semantics, such as vector clocks, hybrid logical clocks, or consensus
  log indexes.
- Simple durability. Production systems fsync parent directories after rename,
  carefully handle disk-full cases, and preserve recovery metadata across
  crashes and filesystems.
