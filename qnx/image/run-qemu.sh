#!/bin/bash
# Boot the TrueDraw QNX 8.0 image (built by mkqnximage in qnx/image/vm) under QEMU.
#
# Differs from `mkqnximage --run` in one respect: it uses QEMU user-mode (SLIRP)
# networking instead of a host bridge, so it needs no sudo / setuid bridge helper
# and works on WSL2. The target's sshd is forwarded to localhost:${SSH_PORT}.
#
# Usage:  run-qemu.sh            # headless; serial console on vm/output/console.sock, logged to vm/output/qemu.out
#                                 # (drive it with ../tools/qnxcon.py)
#         run-qemu.sh -i         # interactive serial console in this terminal (Ctrl-A X quits)
#         run-qemu.sh --stop
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
VM="${TD_VM:-$HERE/vm}"   # TD_VM=$HERE/vm-secpol for the security-policy image
SSH_PORT="${SSH_PORT:-2222}"
RAM="${RAM:-1G}"
CPUS="${CPUS:-2}"
# TCG CPU model. With AVX2+BMI exposed (e.g. "-cpu max"), OpenSSL on the target (and so sshd)
# segfaults under QEMU 8.2 TCG. Nehalem does not boot QNX 8.0. See docs/evidence/phase-b-qnx-boot.md
TCG_CPU="${TCG_CPU:-Haswell-noTSX,-avx2}"

cd "$VM"
[ -f output/ifs.bin ] || { echo "No image: run mkqnximage in $VM first" >&2; exit 1; }

if [ "${1:-}" = "--stop" ]; then
    [ -f output/qemu.pid ] && kill "$(cat output/qemu.pid)" 2>/dev/null && echo "stopped" || echo "not running"
    rm -f output/qemu.pid
    exit 0
fi

if [ -w /dev/kvm ]; then ACCEL=(-enable-kvm -cpu host); else ACCEL=(-cpu "$TCG_CPU"); echo "NOTE: no /dev/kvm, using TCG software emulation, cpu=$TCG_CPU (slow; timing not representative)"; fi
MAC="$(grep '^OPT_MACADDR=' output/options | cut -d"'" -f2)"

ARGS=(qemu-system-x86_64 -smp "$CPUS" "${ACCEL[@]}" -m "$RAM"
      -drive file=output/disk-qemu.vmdk,if=ide,id=drv0
      -netdev "user,id=net0,hostfwd=tcp:127.0.0.1:${SSH_PORT}-:22"
      -device "virtio-net-pci,netdev=net0,mac=${MAC}"
      -object rng-random,filename=/dev/urandom,id=rng0 -device virtio-rng-pci,rng=rng0
      -pidfile output/qemu.pid -nographic -kernel output/ifs.bin)

if [ "${1:-}" = "-i" ]; then
    exec "${ARGS[@]}" -serial mon:stdio
else
    rm -f output/qemu.out
    rm -f output/console.sock
    "${ARGS[@]}" -chardev "socket,id=s0,path=output/console.sock,server=on,wait=off,logfile=output/qemu.out" \
        -serial chardev:s0 </dev/null >/dev/null 2>&1 &
    echo "QEMU started (pid $!); console log: $VM/output/qemu.out; ssh: -p $SSH_PORT root@127.0.0.1"
fi
