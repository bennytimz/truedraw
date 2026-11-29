# Phase B evidence — QNX 8.0 boots in QEMU and runs a native program

Recorded: 2026-11-29T11:40Z. Everything below was run in this session; outputs are verbatim.

## Toolchain / target

| Item | Value |
|---|---|
| Host | Ubuntu 24.04.3 LTS, WSL2 kernel 6.6.87.2-microsoft-standard-WSL2, 6 CPUs, 5.8Gi RAM |
| QNX Software Center | 2.0.4 (`~/qnx/qnxsoftwarecenter`) |
| Licence | QNX SDP 8.0 Education (Development Seat with IDE) — activated, kept in `~/.qnx/license` (never in the repo) |
| SDP | `com.qnx.qnx800/8.0.0.00141T202311271501L` at `~/qnx800` (3.6 GB) |
| Compiler | `qcc -Vgcc_ntox86_64` (GCC 12.2.0) |
| Image tool | `mkqnximage` from SDP 8.0 |
| Emulator | QEMU 8.2.2, **TCG (no KVM)**, CPU model `Haswell-noTSX,-avx2`, 2 vCPU, 1 GB |
| Target OS | `QNX truedraw 8.0.0 2026/10/30-09:10:05EDT x86pc x86_64` |

## Reproduce

```bash
# Ubuntu terminal
source ~/qnx800/qnxsdp-env.sh
cd ~/truedraw/qnx/image/vm
mkqnximage --type=qemu --arch=x86_64 --cpu=2 --ram=1G --hostname=truedraw \
  --ssh-ident=$HOME/.ssh/truedraw_qnx.pub --sshd-pregen=yes --noprompt   # ~20 s
../run-qemu.sh                       # headless boot, ~1-2 min under TCG
cd ~/truedraw/qnx/hello && make      # builds QNX x86_64 ELF with qcc
../tools/qrun.sh hello               # scp to target + run over ssh (localhost:2222)
../image/run-qemu.sh --stop
```
Serial console commands without ssh: `python3 -I qnx/tools/qnxcon.py 'pidin -f an'`.

## Output (hello-world on the QNX target)

```
Hello from TrueDraw on QNX 8.0.0 (x86pc, truedraw)
pid=663573  cpus=2  CLOCK_MONOTONIC resolution=1000000 ns
ChannelCreate -> chid=1
exit=0
```
`ChannelCreate` is a real QNX kernel call (basis of MsgSend/MsgReceive), so this is QNX-native code, not just portable POSIX.

## Deviations from the stock workflow, and why

1. **Networking: QEMU user-mode (SLIRP) instead of `mkqnximage --run`.** The stock QEMU runner needs a host bridge
   (`virbr0`/`br0`) and a setuid `qemu-bridge-helper`, i.e. sudo and bridge setup that is fragile on WSL2.
   `qnx/image/run-qemu.sh` uses the same disk/kernel/devices but `-netdev user` with sshd forwarded to
   `127.0.0.1:2222`. The target gets 10.0.2.15 by DHCP. The target is therefore not reachable from the LAN — fine for development.
2. **CPU model `Haswell-noTSX,-avx2`.** Without KVM, the original `-cpu max` (and Haswell/Skylake models) made
   `sshd` on the target die with `Memory fault (core dumped)` at startup. Bisected on the target with
   `OPENSSL_ia32cap`: masking AVX2 (`:~0x20`) **or** BMI1/BMI2 (`:~0x108`) makes `sshd -t` pass; masking ADX, SHA,
   AVX-512F, VAES/VPCLMULQDQ does not. Conclusion: OpenSSL 3.0.22's AVX2+BMI code path hits a QEMU 8.2.2 TCG
   emulation problem. `Nehalem` does not boot QNX 8.0 at all. With `Haswell-noTSX,-avx2` the boot is clean and the
   stock sshd works.
   **Update 2026-11-29 (KVM enabled):** with `-enable-kvm -cpu host` the guest reports `avx=1 aesni=1 avx2=1 bmi1=1
   bmi2=1 adx=1 sha=1 avx512f=1` (`qnx/tools/cpuprobe.c`), the stock sshd starts with no memory fault, and Phase C
   passes 18/18 three times. The workaround is **not needed under KVM**; `run-qemu.sh` uses it only as the TCG fallback.

## Limitations / not yet verified

- ~~No KVM~~ — **KVM enabled 2026-11-29** (`modprobe kvm_intel`; `.wslconfig` already had `nestedVirtualization=true`).
  Boot to `Startup complete`: 5.6 s under KVM vs ~1–2 min under TCG. Persisting across WSL restarts: `scripts/host/setup-wsl-kvm.sh`.
  Note KVM here is *nested* (Windows Hyper-V → WSL2 → QEMU): timing is still a virtualised environment, not hardware.
- SDP is the 8.0.0 baseline; the 8.0.x patchsets (up to 8.0.6) are available to the account but not installed.
- Image built with `--secpol=no` default (no security policy yet) — needed later for the AI-gateway denial demo.
- `CLOCK_MONOTONIC` resolution is reported as 1 ms (default tick); the control loop design must account for this or change the clock period.
