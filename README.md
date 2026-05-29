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
