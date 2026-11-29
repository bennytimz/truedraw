#!/bin/sh
# Start/stop the TrueDraw cell on the QNX target. Usage: td_start.sh start|stop|restart
# Order: plant -> /dev/scale -> interlock -> rules -> /dev/arm -> controller (controller last: it self-tests the rest).
# TD_TODAY=YYYY-MM sets the interlock's date for expiry checks (the QEMU target clock may not be set).
D=/data/home/root/truedraw
SVCS="controller arm_resmgr rules interlock scale_resmgr plant"
svc_stop() {
    for s in $SVCS; do slay -f $s 2>/dev/null; done
    sleep 1
}
wait_for() { i=0; while [ ! -e "$1" ] && [ $i -lt 50 ]; do sleep 0.1; i=$((i+1)); done; [ -e "$1" ] || { echo "td_start: $1 did not appear"; tail -n 5 $D/log/*.log; exit 1; }; }
svc_start() {
    mkdir -p $D/log
    $D/bin/plant > $D/log/plant.log 2>&1 &
    wait_for /dev/name/local/truedraw_plant
    $D/bin/scale_resmgr > $D/log/scale.log 2>&1 &
    wait_for /dev/scale
    if [ -n "$TD_TODAY" ]; then $D/bin/interlock -d "$TD_TODAY" > $D/log/interlock.log 2>&1 &
    else $D/bin/interlock > $D/log/interlock.log 2>&1 &
    fi
    wait_for /dev/name/local/truedraw_interlock
    $D/bin/rules -l $D/etc/druglib.txt > $D/log/rules.log 2>&1 &
    wait_for /dev/name/local/truedraw_rules
    $D/bin/arm_resmgr > $D/log/arm.log 2>&1 &
    wait_for /dev/arm
    $D/bin/controller > $D/log/controller.log 2>&1 &
    wait_for /dev/name/local/truedraw_controller
    echo "td_start: plant, /dev/scale, interlock, rules, /dev/arm, controller up"
}
case "$1" in
    start) svc_start ;;
    stop) svc_stop ;;
    restart) svc_stop; svc_start ;;
    *) echo "usage: $0 start|stop|restart"; exit 2 ;;
esac
