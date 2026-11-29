#!/bin/bash
# Build a TrueDraw QNX 8.0 x86_64 QEMU image with mkqnximage (needs: source ~/qnx800/qnxsdp-env.sh).
#
#   build-image.sh plain    no security policy                     -> qnx/image/vm
#   build-image.sh open     --secpol=open: secpolgenerate running,  -> qnx/image/vm-secpol
#                           everything unrestricted (policy GENERATION only; enforces nothing)
#   build-image.sh secure   --secpol=secure: secpol/system.pol + secpol/truedraw.pol compiled and
#                           pushed to procnto at boot; ENFORCING      -> qnx/image/vm-secure
#
# Boot with:  TD_VM=$PWD/qnx/image/<dir> qnx/image/run-qemu.sh
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
MODE="${1:-}"
command -v mkqnximage >/dev/null || { echo "mkqnximage not found: source ~/qnx800/qnxsdp-env.sh first" >&2; exit 1; }

COMMON=(--type=qemu --arch=x86_64 --cpu=2 --ram=1G --hostname=truedraw
        --ssh-ident="$HOME/.ssh/truedraw_qnx.pub" --sshd-pregen=yes --noprompt)

case "$MODE" in
    plain)  DIR="$HERE/vm";        EXTRA=() ;;
    open)   DIR="$HERE/vm-secpol"; EXTRA=(--secpol=open) ;;
    secure) DIR="$HERE/vm-secure"; EXTRA=(--secpol=secure --policy="$HERE/vm-secure/policy.pol") ;;
    *) echo "usage: $0 plain|open|secure" >&2; exit 2 ;;
esac

if [ "$DIR" != "$HERE/vm" ]; then
    # Same local configuration (host keys, users, snippets) as the plain image
    mkdir -p "$DIR"
    rm -rf "$DIR/local"
    cp -a "$HERE/vm/local" "$DIR/"
fi
if [ "$MODE" = secure ]; then
    cat "$HERE/secpol/system.pol" "$HERE/secpol/truedraw.pol" > "$DIR/policy.pol"
    # Fail early, with the compiler's message, if the policy does not compile
    secpolcompile -o "$DIR/policy.check.bin" "$DIR/policy.pol"
    rm -f "$DIR/policy.check.bin"
fi
cd "$DIR"
mkqnximage "${COMMON[@]}" "${EXTRA[@]}"
echo "built $MODE image in $DIR"
