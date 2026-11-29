#!/bin/bash
# Measure what the operator console does to the QNX controller's 20 ms loop when it runs on the SAME laptop as QEMU,
# and whether host-side isolation removes the effect. Measurement only (no pass/fail).
#
#   tools/hostload.sh baseline  [windows]   nothing else on the host
#   tools/hostload.sh console   [windows]   bridge + a browser showing the live Cell screen, default host scheduling
#   tools/hostload.sh isolated  [windows]   same load, with the demo fix (tools/demo_isolate.sh):
#                                           QEMU pinned to its own host CPUs, console stack on the others at nice 10
#
# Each window is one normal order run to RELEASED on the target (test_ai HOSTLOAD); the controller's own loop
# counters (ticks, overruns, lateness histogram) are differenced per window. Needs: the secure image booted
# (make boot IMAGE=secure), console/dist built (cd console && npm run build), and a Chromium (TD_CHROME).
# The host is restored afterwards (QEMU affinity back to all CPUs, console stack stopped).
set -u
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
MODE="${1:-}"; N="${2:-8}"
case "$MODE" in baseline|console|isolated) ;; *) echo "usage: $0 baseline|console|isolated [windows]" >&2; exit 2 ;; esac
SSH="ssh -i $HOME/.ssh/truedraw_qnx -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR -p 2222 root@127.0.0.1"
QPID=$(cat "$ROOT/qnx/image/vm-secure/output/qemu.pid" 2>/dev/null) || { echo "QEMU not running (make boot IMAGE=secure)" >&2; exit 1; }
CHROME="${TD_CHROME:-$(ls -d $HOME/.cache/ms-playwright/chromium_headless_shell-*/chrome-headless-shell-linux64/chrome-headless-shell 2>/dev/null | tail -1)}"
PROFILE=$(mktemp -d)
PIDS=()
cleanup() {
    for p in "${PIDS[@]}"; do kill "$p" 2>/dev/null; done
    wait 2>/dev/null
    rm -rf "$PROFILE"
    [ "$MODE" = isolated ] && "$ROOT/tools/demo_isolate.sh" --undo >/dev/null
}
trap cleanup EXIT

PREFIX=""
if [ "$MODE" = isolated ]; then
    "$ROOT/tools/demo_isolate.sh" || exit 1
    PREFIX="$("$ROOT/tools/demo_isolate.sh" --prefix)"
fi
if [ "$MODE" != baseline ]; then
    [ -x "$CHROME" ] || { echo "no Chromium found: set TD_CHROME" >&2; exit 1; }
    [ -f "$ROOT/console/dist/index.html" ] || { echo "console not built: cd console && npm run build" >&2; exit 1; }
    $PREFIX python3 "$ROOT/tools/bridge.py" --port 8080 > "$PROFILE/bridge.log" 2>&1 & PIDS+=($!)
    sleep 2
    $PREFIX "$CHROME" --headless --disable-gpu --no-first-run --user-data-dir="$PROFILE" --remote-debugging-port=0 \
        --window-size=1440,960 "http://127.0.0.1:8080/#cell" > /dev/null 2>&1 & PIDS+=($!)
    sleep 4
fi
echo "== hostload mode=$MODE windows=$N host=$(nproc) CPUs $(uname -r) qemu_pid=$QPID qemu_affinity=$(taskset -cp $QPID | sed 's/.*: //') date=$(date -Iseconds)"
[ ${#PIDS[@]} -gt 0 ] && echo "== console stack: $(for p in "${PIDS[@]}"; do printf '%s[nice=%s cpus=%s] ' "$(ps -o comm= -p $p)" "$(ps -o ni= -p $p | tr -d ' ')" "$(taskset -cp $p 2>/dev/null | sed 's/.*: //')"; done)"
$SSH "sh /system/truedraw/bin/td_start.sh test /system/truedraw/bin/test_ai HOSTLOAD $N" 2>&1 | grep -E "^F9 window|^HOSTLOAD"
[ "$MODE" != baseline ] && echo "== bridge served: $(grep -c 'GET /api/stream' "$PROFILE/bridge.log") telemetry stream(s), $(grep -c 'GET /' "$PROFILE/bridge.log") requests"
