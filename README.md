# miniblobstore

A tiny C++17 key-value store with a Bitcask-style append-only data file, data
integrity checks, compaction, and an optional static-membership quorum layer.

## Project Layout

```text
include/    public headers
src/        storage engine, CLIs, TCP storage node, coordinator client
tests/      unit and integration tests
scripts/    local demos
```

See [DESIGN.md](DESIGN.md) for the storage format and architecture.

## Prerequisites

- CMake 3.14+
- A C++17 compiler
- macOS or another POSIX-like environment for the TCP/fork-based tests

## Build

```sh
cmake -S . -B build
cmake --build build
```

Build products:

```text
build/miniblobstore      single-node CLI
build/storage_node       TCP server wrapping one local KvStore
build/distributed_cli    quorum coordinator CLI
build/kvstore_tests      single-node tests
build/distributed_tests  local 3-node integration test
```

## Test

Run everything:

```sh
ctest --test-dir build --output-on-failure
```

Run individual test binaries:

```sh
./build/kvstore_tests
./build/distributed_tests
```

The distributed test starts local TCP listeners. If you are running in a
sandboxed environment, you may need to allow local port binding.

## Phase 1: In-Memory API

The public engine API is in `include/miniblobstore/KvStore.h`:

```cpp
void put(const std::string& key, const std::string& value);
std::optional<std::string> get(const std::string& key) const;
bool remove(const std::string& key);
std::size_t size() const;
```

The current implementation persists to disk, but the same API still covers the
basic in-memory-style operations.

## Phase 2: Persistent Single-Node CLI

Start the CLI with the default data file:

```sh
./build/miniblobstore
```

Or choose a specific data file:

```sh
./build/miniblobstore /tmp/example.data
```

Commands:

```text
put <key> <value>
get <key>
del <key>
verify
compact
exit
```

Example:

```text
> put hello world
OK
> get hello
world
> del hello
OK
> verify
OK
> compact
OK
> exit
```

To confirm persistence:

```sh
./build/miniblobstore /tmp/example.data
```

Inside the prompt:

```text
put city chicago
exit
```

Then reopen:

```sh
./build/miniblobstore /tmp/example.data
```

Inside the prompt:

```text
get city
exit
```

Expected value:

```text
chicago
```

## Phase 3: Integrity And Compaction

Verify checks every complete record's CRC32:

```text
verify
```

Expected clean output:

```text
OK
```

Compact rewrites only live keys into a new append-only file and atomically swaps
it into place:

```text
compact
```

Expected output:

```text
OK
```

The unit test suite covers:

- persistence across reopen
- overwrite recovery
- delete recovery
- truncated final record recovery
- CRC corruption detection
- compaction preserving live data and shrinking the file
- fork-and-`SIGKILL` crash recovery

## Phase 4: Distributed Static Quorum Layer

This layer does not implement Raft or Paxos. Membership is static, and quorum
behavior is configured by a local text file.

Create `cluster.conf`:

```text
replication_factor=3
write_quorum=2
read_quorum=2
node=127.0.0.1:29100
node=127.0.0.1:29101
node=127.0.0.1:29102
```

Start three storage nodes in separate terminals:

```sh
./build/storage_node 29100 node0.data
```

```sh
./build/storage_node 29101 node1.data
```

```sh
./build/storage_node 29102 node2.data
```

Start the distributed coordinator CLI:

```sh
./build/distributed_cli cluster.conf
```

Commands:

```text
put <key> <value>
get <key>
del <key>
exit
```

Example:

```text
cluster> put alpha one
OK
cluster> get alpha
one
cluster> del alpha
OK
cluster> exit
```

Keys and values are currently whitespace-free tokens.

## Storage Node TCP Protocol

The storage node uses a simple line protocol:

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

Each request and response ends with `\n`.

## Failover Demo

Run the scripted 3-node demo:

```sh
./scripts/demo_failover.sh
```

The script:

1. Builds the project.
2. Starts three local storage nodes.
3. Writes and reads a key through `distributed_cli`.
4. Kills one node.
5. Writes and reads again with the remaining quorum.

Expected shape of the output:

```text
Writing alpha=one with all 3 nodes up
cluster> OK
cluster> one

Killing one storage node: ...

Writing beta=two and reading alpha/beta with one node down
cluster> OK
cluster> one
cluster> two
```

## Clean Up

Generated build files and data files are ignored by Git:

```sh
rm -rf build
rm -f *.data *.tmp *.log
```
