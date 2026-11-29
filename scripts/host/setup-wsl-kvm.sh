#!/bin/bash
# Make KVM available after every WSL start: adds a [boot] command to /etc/wsl.conf that loads
# kvm_intel and gives /dev/kvm to the kvm group (0660). Run as root:
#   PowerShell:  wsl -u root -- bash /home/oluwa/truedraw/scripts/host/setup-wsl-kvm.sh
# Idempotent; keeps a backup; refuses to touch an existing [boot] section.
set -euo pipefail
CONF=/etc/wsl.conf
CMD='command = "modprobe kvm_intel; chown root:kvm /dev/kvm; chmod 0660 /dev/kvm"'
USER_NAME="${TD_USER:-oluwa}"

[ "$(id -u)" -eq 0 ] || { echo "run as root" >&2; exit 1; }
getent group kvm >/dev/null || groupadd -r kvm
id -nG "$USER_NAME" | grep -qw kvm || usermod -aG kvm "$USER_NAME"

touch "$CONF"
if grep -qF "$CMD" "$CONF"; then
    echo "already configured"
elif grep -q '^\[boot\]' "$CONF"; then
    echo "ERROR: $CONF already has a [boot] section; add this line under it by hand:" >&2
    echo "  $CMD" >&2
    exit 1
else
    cp -p "$CONF" "$CONF.bak.$(date +%Y%m%d%H%M%S)"
    printf '\n[boot]\n%s\n' "$CMD" >> "$CONF"
    echo "added [boot] command"
fi
# Don't tighten /dev/kvm now: sessions started before the group change would lose access.
modprobe kvm_intel
echo "--- $CONF ---"; cat "$CONF"; echo "--- now ---"; ls -l /dev/kvm
echo "Takes effect at next WSL start (wsl --shutdown, then reopen). $USER_NAME needs a new login to pick up the kvm group."
