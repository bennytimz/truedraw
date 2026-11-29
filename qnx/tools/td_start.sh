#!/bin/sh
# Start/stop the TrueDraw cell on the QNX target. Usage: td_start.sh start|stop|restart
# Order: plant -> /dev/scale -> rules -> /dev/arm -> interlock -> controller (controller last: it self-tests the rest;
# rules and /dev/arm connect to the interlock lazily, on first use). The interlock and the controller are launched and
# supervised by QNX SLM (System Launch and Monitor); see "Process supervisor" below.
# TD_TODAY=YYYY-MM sets the interlock's date for expiry checks (the QEMU target clock may not be set).
#        td_start.sh test <binary> [args]   run an on-target test as the test-harness type
# On an image with a security policy (secpolpush in the IFS), every TrueDraw process is started with
# its own security type via `on -T` (see qnx/image/secpol/truedraw.pol); without one, they start untyped.
# Programs/data are baked into the image (read-only): /system/truedraw. Logs: /data/var/truedraw/log.
D=/system/truedraw
L=/data/var/truedraw/log
V=/data/var/truedraw
if [ -e /proc/boot/secpolpush ]; then TD_POLICY=1; else TD_POLICY=0; fi
export TD_POLICY
# T <type> <cmd...>: run cmd with security type <type> when a policy image is in use
# exec: a backgrounded call forks a subshell; exec replaces it so no parent sh lingers holding the
# caller's (ssh) descriptors open. Services also get stdin from /dev/null.
# Zone A services start at base priority 15: above anything Zone B (the AI gateway, <= 10) can hold, so untrusted
# CPU load cannot starve them. The controller's loop runs at SCHED_FIFO 20, the interlock's periodic check at 24.
TD_ZONE_A_PRIO=${TD_ZONE_A_PRIO:-15}
T() { t=$1; shift; if [ $TD_POLICY = 1 ]; then exec on -T $t -p $TD_ZONE_A_PRIO "$@"; else exec on -p $TD_ZONE_A_PRIO "$@"; fi; }
SVCS="controller arm_resmgr rules interlock scale_resmgr plant gateway"
# --- Process supervisor (swappable) -------------------------------------------------------------------------
# The two processes whose death matters most are started in this ONE place: the interlock (safety authority) and the
# controller. TD_SUPERVISOR selects who starts and supervises them:
#   slm   (default) ONE QNX System Launch and Monitor instance supervises both, each with its own security type,
#         restart on abnormal exit (1 s back-off, at most 10 restarts/min). The controller depends on the interlock
#         "stateless": SLM starts it after the interlock's name appears, and restarting the interlock does NOT kill
#         the controller (the controller detects the loss itself and stops the plant: SR-003, test ILK-02..05).
#   none  both started directly, NOT supervised (a crash leaves the cell inhibited until an operator restarts it).
# What a restart means for safety is decided by the restarted process, not by the supervisor:
#   - controller: finds the open order in its journal -> QUARANTINE, never resumes (F6).
#   - interlock:  finds the run marker $V/interlock.run left by the dead instance -> starts TRIPPED (ILK_RESTARTED),
#                 grants nothing until a logged operator reset (ILK-06..09). svc_start deletes the marker, so a
#                 deliberate start of the cell (boot, td_start.sh restart) comes up INHIBITED as usual.
# HAM is not installed in this QNX SDP 8.0 (no ham binary, libham or <ha/ham.h>). If it is added later (QNX
# Software Center), add a "ham" branch here; nothing else in TrueDraw depends on which supervisor is used.
TD_SUPERVISOR=${TD_SUPERVISOR:-slm}
ILK_ARGS=""
[ -n "$TD_TODAY" ] && ILK_ARGS="-d $TD_TODAY"
slm_component() {   # name type command args log [depend]
    echo "  <SLM:component name=\"$1\">"
    echo "    <SLM:command>$3</SLM:command>"
    [ -n "$4" ] && echo "    <SLM:args>$4</SLM:args>"
    [ $TD_POLICY = 1 ] && echo "    <SLM:type>$2</SLM:type>"
    echo "    <SLM:stdout iomode=\"a\">$5</SLM:stdout>"
    echo "    <SLM:stderr iomode=\"a\">$5</SLM:stderr>"
    [ -n "$6" ] && echo "    <SLM:depend state=\"stateless\">$6</SLM:depend>"
    echo "    <SLM:repair backoff=\"1\">restart</SLM:repair>"
}
start_supervised() {
    : > $L/interlock.log
    : > $L/controller.log
    rm -f $V/interlock.run
    case "$TD_SUPERVISOR" in
    slm)
        {
            echo "<SLM:system>"
            slm_component interlock interlock_t $D/bin/interlock "$ILK_ARGS" $L/interlock.log
            echo "    <SLM:waitfor wait=\"pathname\" polltime=\"100:10000\">/dev/name/local/truedraw_interlock</SLM:waitfor>"
            echo "  </SLM:component>"
            slm_component controller controller_t $D/bin/controller "" $L/controller.log interlock
            echo "  </SLM:component>"
            echo "</SLM:system>"
        } > $V/slm-truedraw.xml
        T td_supervisor_t $D/bin/slm -n /dev/slm_truedraw -R 10/min -V $V/slm-truedraw.xml > $L/slm.log 2>&1 </dev/null &
        ;;
    none)
        (T interlock_t $D/bin/interlock $ILK_ARGS >> $L/interlock.log 2>&1 </dev/null) &
        wait_for /dev/name/local/truedraw_interlock
        T controller_t $D/bin/controller >> $L/controller.log 2>&1 </dev/null &
        ;;
    *)  echo "td_start: unknown TD_SUPERVISOR=$TD_SUPERVISOR (slm|none)"; exit 2 ;;
    esac
}

svc_stop() {
    slay -f slm 2>/dev/null      # supervisor first, so it does not restart what we stop
    for s in $SVCS; do slay -f $s 2>/dev/null; done
    sleep 1
}
# present <path>: test by listing the parent directory. `[ -e /dev/arm ]` would stat the path, which
# CONNECTS to the resource manager; under the policy this shell (user_root_t) has no right to connect
# to /dev/arm, deliberately: even a root login has no route to the actuator.
present() { ls "${1%/*}" 2>/dev/null | grep -qx "${1##*/}"; }
wait_for() { i=0; while ! present "$1" && [ $i -lt 50 ]; do sleep 0.1; i=$((i+1)); done; present "$1" || { echo "td_start: $1 did not appear"; tail -n 5 $L/*.log; exit 1; }; }
svc_start() {
    mkdir -p $L
    T plant_t $D/bin/plant > $L/plant.log 2>&1 </dev/null &
    wait_for /dev/name/local/truedraw_plant
    T scale_resmgr_t $D/bin/scale_resmgr > $L/scale.log 2>&1 </dev/null &
    wait_for /dev/scale
    T rules_t $D/bin/rules -l $D/etc/druglib.txt > $L/rules.log 2>&1 </dev/null &
    wait_for /dev/name/local/truedraw_rules
    T arm_resmgr_t $D/bin/arm_resmgr > $L/arm.log 2>&1 </dev/null &
    wait_for /dev/arm
    start_supervised
    wait_for /dev/name/local/truedraw_interlock
    wait_for /dev/name/local/truedraw_controller
    echo "td_start: plant, /dev/scale, rules, /dev/arm, interlock, controller (supervisor=$TD_SUPERVISOR) up (policy=$TD_POLICY)"
}
case "$1" in
    start) svc_start ;;
    stop) svc_stop ;;
    restart) svc_stop; svc_start ;;
    test) shift; (T td_test_t "$@") ;;
    *) echo "usage: $0 start|stop|restart|test <bin> [args]"; exit 2 ;;
esac
