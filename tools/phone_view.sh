#!/bin/bash
# Open the TrueDraw console on a phone (same Wi-Fi), READ-ONLY.
#
#   tools/phone_view.sh start    start the read-only bridge in WSL2 + the Windows port forward; print the URL
#   tools/phone_view.sh status   what is running and exposed right now
#   tools/phone_view.sh stop     stop the bridge and remove the forward + firewall rule
#
# The Windows part needs administrator rights: you will get ONE Windows UAC prompt ("Do you want to allow this app to make
# changes?"). Say yes only if you started this command. See docs/evidence/phone-access.md for what is exposed.
set -u
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
PORT="${TD_PHONE_PORT:-8081}"
RUN="$ROOT/build/phone"; mkdir -p "$RUN"
PS=powershell.exe
LOG_WIN='C:\Users\Public\truedraw-phone-access.log'
LOG_LIN=/mnt/c/Users/Public/truedraw-phone-access.log

wsl_ip()  { ip -4 -o addr show eth0 | awk '{print $4}' | cut -d/ -f1; }
lan_ip()  {
    [ -n "${TD_LAN_IP:-}" ] && { echo "$TD_LAN_IP"; return; }
    $PS -NoProfile -Command "(Get-NetIPAddress -AddressFamily IPv4 | Where-Object { \$_.InterfaceAlias -match '^(Wi-?Fi|Wireless)' -and \$_.IPAddress -notmatch '^169\.254' } | Select-Object -First 1).IPAddress" | tr -d '\r'
}
fwd_now() { $PS -NoProfile -Command "netsh interface portproxy show v4tov4" | tr -d '\r' | awk -v p="$PORT" '$2==p {print $1" -> "$3":"$4}'; }

elevate() {   # elevate <args for phone-access.ps1>   (one UAC prompt; result is read back from the log)
    local ps1; ps1="$(cat "$ROOT/tools/phone-access.ps1")"
    local enc; enc="$(printf '%s' "& { $ps1 } $*" | iconv -t UTF-16LE | base64 -w0)"
    rm -f "$LOG_LIN"
    $PS -NoProfile -Command "Start-Process powershell -Verb RunAs -WindowStyle Hidden -ArgumentList '-NoProfile','-EncodedCommand','$enc'" 2>&1 | tr -d '\r' | head -3
    for _ in $(seq 1 90); do [ -s "$LOG_LIN" ] && break; sleep 1; done
    [ -s "$LOG_LIN" ] && tail -1 "$LOG_LIN" | tr -d '\r' || echo "no answer from the elevated step within 90 s (UAC prompt declined or still open?)"
}

case "${1:-status}" in
start)
    W="$(wsl_ip)"; L="$(lan_ip)"
    [ -n "$L" ] || { echo "could not find the Windows Wi-Fi address; set TD_LAN_IP=<address>" >&2; exit 1; }
    [ -f "$ROOT/console/dist/index.html" ] || { echo "console not built: cd console && npm run build" >&2; exit 1; }
    if [ -f "$RUN/bridge.pid" ] && kill -0 "$(cat "$RUN/bridge.pid")" 2>/dev/null; then kill "$(cat "$RUN/bridge.pid")"; sleep 1; fi
    # certificate QR codes served by THIS bridge open the audit page on the phone (same Wi-Fi), not on the laptop
    AB="${TD_AUDIT_BASE:-http://$L:$PORT}"
    python3 "$ROOT/tools/bridge.py" --readonly --bind "$W" --port "$PORT" --audit-base "$AB" > "$RUN/bridge.log" 2>&1 &
    echo $! > "$RUN/bridge.pid"; echo "$AB" > "$RUN/audit_base"; sleep 2
    kill -0 "$(cat "$RUN/bridge.pid")" 2>/dev/null || { echo "bridge failed:"; cat "$RUN/bridge.log"; exit 1; }
    if [ "$(fwd_now)" = "$L -> $W:$PORT" ]; then echo "Windows forward already in place"
    else echo "Windows step (UAC prompt on your screen)..."; elevate -ListenAddress "$L" -ConnectAddress "$W" -Port "$PORT"; fi
    echo
    echo "Phone URL (same Wi-Fi):  http://$L:$PORT/"
    echo "Read-only: telemetry and replay only. Stop with: tools/phone_view.sh stop"
    echo "Certificate QR codes on this view open: http://$L:$PORT/audit/..."
    echo "The operator console on the laptop (tools/bridge.py, no --audit-base) now also prints phone-openable QR codes"
    echo "($AB) for as long as phone viewing is on."
    ;;
stop)
    L="$(lan_ip)"
    [ -f "$RUN/bridge.pid" ] && kill "$(cat "$RUN/bridge.pid")" 2>/dev/null; rm -f "$RUN/bridge.pid" "$RUN/audit_base"
    [ -n "$L" ] && elevate -ListenAddress "$L" -Port "$PORT" -Remove
    ;;
status)
    echo "bridge:  $([ -f "$RUN/bridge.pid" ] && kill -0 "$(cat "$RUN/bridge.pid")" 2>/dev/null && echo "running (pid $(cat "$RUN/bridge.pid")) on $(wsl_ip):$PORT" || echo "not running")"
    echo "forward: $(fwd_now || true)"
    echo "phone URL: http://$(lan_ip):$PORT/"
    ;;
*) echo "usage: $0 start|stop|status" >&2; exit 2 ;;
esac
