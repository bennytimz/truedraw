# Host environment (recorded 2026-11-29T10:43Z)

- OS: Ubuntu 24.04.3 LTS on WSL2 (kernel 6.6.87.2-microsoft-standard-WSL2)
- CPUs: 6; RAM: 5.8Gi; Swap: 8.0Gi
- Disk free on /: 919G
- /dev/kvm: absent at first; enabled 2026-11-29 via `modprobe kvm_intel` (nested virtualisation was already on in `.wslconfig`). Host CPU flags include avx2 bmi2 adx sha_ni avx512f.
- git 2.43.0, gcc 13, python 3.12.3
