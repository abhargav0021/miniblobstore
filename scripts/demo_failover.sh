#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="${ROOT_DIR}/build"
TMP_DIR="$(mktemp -d /tmp/miniblobstore-demo.XXXXXX)"
BASE_PORT="${MINIBLOBSTORE_DEMO_BASE_PORT:-29100}"
PIDS=()

cleanup() {
  for pid in "${PIDS[@]:-}"; do
    kill "${pid}" >/dev/null 2>&1 || true
    wait "${pid}" >/dev/null 2>&1 || true
  done
  rm -rf "${TMP_DIR}"
}
trap cleanup EXIT

cmake --build "${BUILD_DIR}" >/dev/null

CONFIG="${TMP_DIR}/cluster.conf"
{
  echo "replication_factor=3"
  echo "write_quorum=2"
  echo "read_quorum=2"
  echo "node=127.0.0.1:${BASE_PORT}"
  echo "node=127.0.0.1:$((BASE_PORT + 1))"
  echo "node=127.0.0.1:$((BASE_PORT + 2))"
} > "${CONFIG}"

for index in 0 1 2; do
  "${BUILD_DIR}/storage_node" "$((BASE_PORT + index))" "${TMP_DIR}/node${index}.data" &
  PIDS+=("$!")
done

sleep 1

echo "Writing alpha=one with all 3 nodes up"
printf 'put alpha one\nget alpha\nexit\n' | "${BUILD_DIR}/distributed_cli" "${CONFIG}"

echo
echo "Killing one storage node: ${PIDS[0]}"
kill "${PIDS[0]}"
wait "${PIDS[0]}" >/dev/null 2>&1 || true
PIDS=("${PIDS[@]:1}")

echo
echo "Writing beta=two and reading alpha/beta with one node down"
printf 'put beta two\nget alpha\nget beta\nexit\n' | "${BUILD_DIR}/distributed_cli" "${CONFIG}"
