#!/bin/bash
# Demo-day host isolation for running the console on the SAME laptop as the QNX VM. No sudo needed.
#
#   tools/demo_isolate.sh            pin every QEMU thread (both vCPUs + I/O) to its own host CPUs
#   tools/demo_isolate.sh --prefix   print the command prefix to start the console stack on the OTHER CPUs at nice 10
#   tools/demo_isolate.sh --undo     QEMU back on all CPUs
#
# Example:   tools/demo_isolate.sh && $(tools/demo_isolate.sh --prefix) python3 tools/bridge.py
# QEMU CPUs: TD_QEMU_CPUS (default: the first half of the host's CPUs, at least 2). Console CPUs: the rest.
# This only changes scheduling on the Linux side (WSL2 here); a browser running on Windows is outside its reach.
set -u
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
NCPU=$(nproc)
HALF=$(( NCPU / 2 )); [ $HALF -lt 2 ] && HALF=2
QCPUS="${TD_QEMU_CPUS:-0-$((HALF - 1))}"
OCPUS="${TD_CONSOLE_CPUS:-$HALF-$((NCPU - 1))}"
[ $HALF -ge $NCPU ] && OCPUS="0-$((NCPU - 1))"     # tiny host: nothing to split, only nice applies
case "${1:-}" in
    --prefix) echo "taskset -c $OCPUS nice -n 10"; exit 0 ;;
esac
QPID=$(cat "$ROOT/qnx/image/vm-secure/output/qemu.pid" 2>/dev/null) || { echo "demo_isolate: QEMU not running" >&2; exit 1; }
if [ "${1:-}" = --undo ]; then
    taskset -a -cp "0-$((NCPU - 1))" "$QPID" > /dev/null && echo "demo_isolate: QEMU (pid $QPID) back on CPUs 0-$((NCPU - 1))"
    exit 0
fi
taskset -a -cp "$QCPUS" "$QPID" > /dev/null || exit 1
echo "demo_isolate: QEMU (pid $QPID, $(ls /proc/$QPID/task | wc -l) threads) pinned to CPUs $QCPUS; start the console stack with: taskset -c $OCPUS nice -n 10 ..."
