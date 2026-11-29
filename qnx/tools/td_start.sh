#!/bin/sh
# Start/stop TrueDraw Phase C services on the QNX target. Usage: td_start.sh start|stop|restart
D=/data/home/root/truedraw
svc_stop() {
    slay -f scale_resmgr 2>/dev/null
    slay -f plant 2>/dev/null
    sleep 1
}
svc_start() {
    mkdir -p $D/log
    $D/bin/plant > $D/log/plant.log 2>&1 &
    i=0; while [ ! -e /dev/name/local/truedraw_plant ] && [ $i -lt 50 ]; do sleep 0.1; i=$((i+1)); done
    $D/bin/scale_resmgr > $D/log/scale.log 2>&1 &
    i=0; while [ ! -e /dev/scale ] && [ $i -lt 50 ]; do sleep 0.1; i=$((i+1)); done
    [ -e /dev/name/local/truedraw_plant ] && [ -e /dev/scale ] || { echo "td_start: services failed to start"; cat $D/log/*.log; exit 1; }
    echo "td_start: plant + /dev/scale up"
}
case "$1" in
    start) svc_start ;;
    stop) svc_stop ;;
    restart) svc_stop; svc_start ;;
    *) echo "usage: $0 start|stop|restart"; exit 2 ;;
esac
