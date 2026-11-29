#!/bin/sh
# Start/stop the TrueDraw cell on the QNX target. Usage: td_start.sh start|stop|restart
# Order: plant -> /dev/scale -> interlock -> rules -> /dev/arm -> controller (controller last: it self-tests the rest).
# The controller is launched and supervised by QNX SLM (System Launch and Monitor): if it terminates abnormally,
# SLM restarts it (1 s back-off) with the same security type. The restarted controller finds the open order in
# its journal and quarantines it; it never resumes motion.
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
T() { t=$1; shift; if [ $TD_POLICY = 1 ]; then exec on -T $t "$@"; else exec "$@"; fi; }
SVCS="controller arm_resmgr rules interlock scale_resmgr plant gateway"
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
    if [ -n "$TD_TODAY" ]; then T interlock_t $D/bin/interlock -d "$TD_TODAY" > $L/interlock.log 2>&1 </dev/null &
    else T interlock_t $D/bin/interlock > $L/interlock.log 2>&1 </dev/null &
    fi
    wait_for /dev/name/local/truedraw_interlock
    T rules_t $D/bin/rules -l $D/etc/druglib.txt > $L/rules.log 2>&1 </dev/null &
    wait_for /dev/name/local/truedraw_rules
    T arm_resmgr_t $D/bin/arm_resmgr > $L/arm.log 2>&1 </dev/null &
    wait_for /dev/arm
    # SLM configuration (generated: the security type element is only valid with a policy)
    TYPE_EL=""
    [ $TD_POLICY = 1 ] && TYPE_EL="<SLM:type>controller_t</SLM:type>"
    {
        echo "<SLM:system>"
        echo "  <SLM:component name=\"controller\">"
        echo "    <SLM:command>$D/bin/controller</SLM:command>"
        echo "    $TYPE_EL"
        echo "    <SLM:stdout iomode=\"a\">$L/controller.log</SLM:stdout>"
        echo "    <SLM:stderr iomode=\"a\">$L/controller.log</SLM:stderr>"
        echo "    <SLM:repair backoff=\"1\">restart</SLM:repair>"
        echo "  </SLM:component>"
        echo "</SLM:system>"
    } > $V/slm-controller.xml
    : > $L/controller.log
    T td_supervisor_t $D/bin/slm -n /dev/slm_truedraw -R 10/min -V $V/slm-controller.xml > $L/slm.log 2>&1 </dev/null &
    wait_for /dev/name/local/truedraw_controller
    echo "td_start: plant, /dev/scale, interlock, rules, /dev/arm, controller (supervised by slm) up (policy=$TD_POLICY)"
}
case "$1" in
    start) svc_start ;;
    stop) svc_stop ;;
    restart) svc_stop; svc_start ;;
    test) shift; (T td_test_t "$@") ;;
    *) echo "usage: $0 start|stop|restart|test <bin> [args]"; exit 2 ;;
esac
