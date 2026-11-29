#!/bin/bash
# Copy a QNX binary to the QEMU target and run it.  Usage: qrun.sh <binary> [args...]
set -euo pipefail
BIN="$1"; shift
PORT="${SSH_PORT:-2222}"
O=(-i "$HOME/.ssh/truedraw_qnx" -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR)
scp "${O[@]}" -P "$PORT" "$BIN" "root@127.0.0.1:/data/home/root/$(basename "$BIN")"
ssh "${O[@]}" -p "$PORT" root@127.0.0.1 "cd /data/home/root && ./$(basename "$BIN") $*"
