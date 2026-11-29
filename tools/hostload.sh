#!/bin/bash
# Measure what the operator console does to the QNX controller's 20 ms loop, for each way of viewing it.
# Measurement only (no pass/fail). Each "window" is one normal order run to RELEASED on the target (test_ai HOSTLOAD);
# the controller's own loop counters (ticks, overruns, lateness histogram) and interlock trips are differenced per window.
#
#   tools/hostload.sh baseline  [windows]   nothing else on the host
#   tools/hostload.sh console   [windows]   bridge + headless Chromium on the laptop, 2D Cell screen
#   tools/hostload.sh console3d [windows]   same, 3D view; Chromium renders WebGL in SOFTWARE (SwiftShader): worst case
#   tools/hostload.sh edge3d    [windows]   same, 3D view in a real Windows Edge window (GPU rendering); needs the Windows desktop
#   tools/hostload.sh isolated  [windows]   2D, with the demo fix (tools/demo_isolate.sh)
#   tools/hostload.sh phone2d   [windows]   the phone shows the 2D Cell screen (read-only bridge, tools/phone_view.sh start)
#   tools/hostload.sh phone3d   [windows]   the phone shows the 3D view
#
# The phone modes wait (TD_PHONE_WAIT seconds, default 900) until a REMOTE viewer is connected to the read-only bridge, and for
# phone3d until that viewer's 3D view reports that it is rendering (heartbeat from the render loop). No local browser is started:
# the laptop still runs QEMU and the bridge (which relays telemetry), only the page rendering moves to the phone.
# Needs: the secure image booted (make boot IMAGE=secure) and console/dist built (cd console && npm run build).
# The host is restored afterwards (QEMU affinity, browsers and bridge stopped).
set -u
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
MODE="${1:-}"; N="${2:-8}"
case "$MODE" in baseline|console|console3d|edge3d|isolated|phone2d|phone3d) ;; *) echo "usage: $0 baseline|console|console3d|edge3d|isolated|phone2d|phone3d [windows]" >&2; exit 2 ;; esac
SSH="ssh -i $HOME/.ssh/truedraw_qnx -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR -p 2222 root@127.0.0.1"
QPID=$(cat "$ROOT/qnx/image/vm-secure/output/qemu.pid" 2>/dev/null) || { echo "QEMU not running (make boot IMAGE=secure)" >&2; exit 1; }
CHROME="${TD_CHROME:-$(ls -d $HOME/.cache/ms-playwright/chromium_headless_shell-*/chrome-headless-shell-linux64/chrome-headless-shell 2>/dev/null | tail -1)}"
EDGE='C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe'
PROFILE=$(mktemp -d)
PIDS=(); EDGE_PID=""; WPROFILE=""
LOGF="$PROFILE/bridge.log"; BASE="http://127.0.0.1:8080"
PS=powershell.exe

mode_json() { curl -s -m 3 "$1/api/mode" 2>/dev/null; }
jget() { python3 -c "import json,sys; d=json.loads(sys.stdin.read() or '{}'); print(d.get('$1', -1))"; }
cleanup() {
    for p in "${PIDS[@]}"; do kill "$p" 2>/dev/null; done
    [ -n "$EDGE_PID" ] && $PS -NoProfile -Command "taskkill /PID $EDGE_PID /T /F | Out-Null; Start-Sleep 2; Remove-Item -Recurse -Force '$WPROFILE' -ErrorAction SilentlyContinue" >/dev/null 2>&1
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
need_console() { [ -f "$ROOT/console/dist/index.html" ] || { echo "console not built: cd console && npm run build" >&2; exit 1; }; }
start_bridge() {
    need_console
    $PREFIX python3 "$ROOT/tools/bridge.py" --port 8080 > "$LOGF" 2>&1 & PIDS+=($!)
    sleep 2
}

case "$MODE" in
console|isolated|console3d)
    [ -x "$CHROME" ] || { echo "no Chromium found: set TD_CHROME" >&2; exit 1; }
    start_bridge
    URL="$BASE/#cell"; GL=""
    [ "$MODE" = console3d ] && { URL="$BASE/#cell/3d"; GL="--use-angle=swiftshader --use-gl=angle --enable-unsafe-swiftshader --ignore-gpu-blocklist"; }
    $PREFIX "$CHROME" --headless --no-first-run --user-data-dir="$PROFILE/chrome" $GL --remote-debugging-port=0 \
        --window-size=1440,960 "$URL" > /dev/null 2>&1 & PIDS+=($!)
    sleep 6 ;;
edge3d)
    start_bridge
    WPROFILE="$($PS -NoProfile -Command '$env:TEMP' | tr -d '\r')\\td-edge-$$"
    EDGE_PID=$($PS -NoProfile -Command "(Start-Process -PassThru -FilePath '$EDGE' -ArgumentList '--user-data-dir=$WPROFILE','--no-first-run','--no-default-browser-check','--new-window','$BASE/#cell/3d').Id" | tr -d '\r')
    sleep 6
    # bring the window to the foreground: a window behind others is not rendered by the browser (occlusion), which would make the measurement meaningless
    $PS -NoProfile -Command "(New-Object -ComObject WScript.Shell).AppActivate($EDGE_PID) | Out-Null" >/dev/null 2>&1
    sleep 6 ;;
phone2d|phone3d)
    RO="http://$(ip -4 -o addr show eth0 | awk '{print $4}' | cut -d/ -f1):${TD_PHONE_PORT:-8081}"; LOGF="$ROOT/build/phone/bridge.log"; BASE="$RO"
    [ "$(mode_json "$RO" | jget readonly)" = "True" ] || { echo "read-only bridge not running: tools/phone_view.sh start" >&2; exit 1; }
    L="$($PS -NoProfile -Command "(Get-NetIPAddress -AddressFamily IPv4 | Where-Object { \$_.InterfaceAlias -match '^(Wi-?Fi|Wireless)' -and \$_.IPAddress -notmatch '^169\.254' } | Select-Object -First 1).IPAddress" | tr -d '\r')"
    URL="http://$L:${TD_PHONE_PORT:-8081}/#cell"; [ "$MODE" = phone3d ] && URL="$URL/3d"
    echo ">>> On the phone (same Wi-Fi) open:  $URL   and leave the screen on and the page in the foreground."
    echo ">>> waiting up to ${TD_PHONE_WAIT:-900} s for the phone ($MODE) ..."
    key=viewers_remote; [ "$MODE" = phone3d ] && key=viewers_3d_remote
    for _ in $(seq 1 "${TD_PHONE_WAIT:-900}"); do
        m="$(mode_json "$RO")"
        [ "$(echo "$m" | jget $key)" -ge 1 ] 2>/dev/null && break
        sleep 1
    done
    [ "$(mode_json "$RO" | jget $key)" -ge 1 ] 2>/dev/null || { echo "no phone connected ($key) in time" >&2; exit 3; } ;;
esac

viewers() { m="$(mode_json "$BASE")"; echo "viewers=$(echo "$m" | jget viewers) remote=$(echo "$m" | jget viewers_remote) rendering3d=$(echo "$m" | jget viewers_3d) rendering3d_remote=$(echo "$m" | jget viewers_3d_remote)"; }
echo "== hostload mode=$MODE windows=$N host=$(nproc) CPUs $(uname -r) qemu_pid=$QPID qemu_affinity=$(taskset -cp $QPID | sed 's/.*: //') date=$(date -Iseconds)"
[ "$MODE" != baseline ] && echo "== at start: $(viewers)"
$SSH "sh /system/truedraw/bin/td_start.sh test /system/truedraw/bin/test_ai HOSTLOAD $N" 2>&1 | grep -E "^F9 window|^HOSTLOAD"
[ "$MODE" != baseline ] && echo "== at end:   $(viewers)"
