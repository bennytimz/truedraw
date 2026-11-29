#!/bin/bash
# Power-cut test (host side). For each cut point: boot the image, start a real preparation, wait until the
# controller is in <STATE>, then kill QEMU with SIGKILL (no shutdown, no sync: the guest gets no warning).
# Boot again and check, on the target:
#   PC-a  the journal chain verifies, or its damage is detected (torn tail) — never silently accepted
#   PC-b  the controller boots into QUARANTINE for the interrupted order (never resumes, never IDLE)
#   PC-c  no motion command reached the driver after the reboot
#   PC-d  operator ack closes the order; the chain verifies afterwards
# Limits: QEMU disk = host file; SIGKILL loses what the guest had not flushed to QEMU, which is the case
# fsync must cover. It does not model a real disk's volatile cache or partial sector writes.
# Usage: tests/host/power_cut.sh [IMAGE=secure] [STATES="RECONSTITUTE DRAW WEIGH"]
set -u
cd "$(dirname "$0")/../.."
IMAGE=${IMAGE:-secure}
STATES=${STATES:-"RECONSTITUTE DRAW WEIGH"}
VM=qnx/image/vm-$IMAGE; [ "$IMAGE" = open ] && VM=qnx/image/vm-secpol
SSH="ssh -i $HOME/.ssh/truedraw_qnx -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR -o ConnectTimeout=5 -p 2222 root@127.0.0.1"
T="on -T tdctl_t /system/truedraw/bin/tdctl"
pass=0; fail=0
chk() { if [ "$1" = 1 ]; then pass=$((pass+1)); echo "PASS $2 $3"; else fail=$((fail+1)); echo "FAIL $2 $3"; fi; }
for S in $STATES; do
    make -s boot IMAGE=$IMAGE >/dev/null 2>&1 || { echo "FAIL PC-$S boot"; fail=$((fail+1)); continue; }
    # start from a clean, closed journal
    $SSH "$T ack OP-PC >/dev/null 2>&1; $T reset OP-PC >/dev/null 2>&1; $T plant-reset; $T kit 'CEFTRIAXONE-1G|LOT=SIM001|EXP=2099-12' 'NACL-0.9|LOT=SIM002|EXP=2099-12'; $T wait IDLE 5000" >/dev/null
    oid="ORD-PC-$S-$(date +%s)"
    $SSH "sed 's/^order_id = .*/order_id = $oid/' /system/truedraw/orders/normal_ceftriaxone_iv.txt > /data/var/truedraw/pc_order.txt; $T submit /data/var/truedraw/pc_order.txt >/dev/null; $T wait $S 40000" | grep -q reached
    reached=$?
    pid=$(cat $VM/output/qemu.pid 2>/dev/null)
    kill -9 "$pid" 2>/dev/null; sleep 1; rm -f $VM/output/qemu.pid
    chk $([ $reached = 0 ] && echo 1 || echo 0) "PC-$S-0" "order $oid reached $S; QEMU SIGKILLed (pid $pid)"
    make -s boot IMAGE=$IMAGE >/dev/null 2>&1 || { echo "FAIL PC-$S reboot"; fail=$((fail+1)); continue; }
    sleep 3
    out=$($SSH "grep journal_open /data/var/truedraw/log/controller.log | tail -n 1; $T status | head -n 3; $T journal")
    echo "$out" | sed 's/^/    /'
    jo=$(echo "$out" | grep journal_open)
    chk $(echo "$jo" | grep -q "chain_ok=1" && echo 1 || (echo "$jo" | grep -q "chain_ok=0 bad_at=[1-9]" && echo 1 || echo 0)) "PC-$S-a" "journal chain verified (or damage detected) after the cut"
    chk $(echo "$out" | grep -q "state=QUARANTINE" && echo "$out" | grep -q "$oid\|UNKNOWN" && echo 1 || echo 0) "PC-$S-b" "controller boots into QUARANTINE for $oid (no resume)"
    chk $(echo "$out" | grep -q "motion_cmds=0 " && echo 1 || echo 0) "PC-$S-c" "no motion command after the reboot"
    after=$($SSH "$T ack OP-PC; sleep 1; $T journal; $T status | head -n 1")
    chk $(echo "$after" | grep -q "chain_ok=1 bad_at=0 open_order=0" && echo 1 || echo 0) "PC-$S-d" "operator ack closes the order; chain verifies ($(echo "$after" | grep journal))"
done
echo "RESULT power_cut pass=$pass fail=$fail"
[ $fail = 0 ]
