# miniblobstore

A tiny C++17 key-value store with a Bitcask-style append-only data file and a
simple command-line interface.

## Build

```sh
cmake -S . -B build
cmake --build build
```

## Run Tests

```sh
ctest --test-dir build --output-on-failure
```

## Run CLI

```sh
./build/miniblobstore
```

By default, the CLI persists data in `miniblobstore.data` in the current
directory. You can pass a different data file path:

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

## Distributed Mode

Build the storage node and distributed CLI:

```sh
cmake --build build
```

Create a static cluster config:

```text
replication_factor=3
write_quorum=2
read_quorum=2
node=127.0.0.1:29100
node=127.0.0.1:29101
node=127.0.0.1:29102
```

Start three storage nodes:

```sh
./build/storage_node 29100 node0.data
./build/storage_node 29101 node1.data
./build/storage_node 29102 node2.data
```

Use the distributed coordinator CLI:

```sh
./build/distributed_cli cluster.conf
```

The storage-node TCP protocol is a simple line protocol for whitespace-free keys
and values:

```text
GET <key>
PUT <key> <value>
DEL <key>
```

Responses are `VALUE <timestamp> <value>`, `NOT_FOUND`, `OK <timestamp>`, or
`ERR <message>`.

Run the failover demo:

```sh
./scripts/demo_failover.sh
```
