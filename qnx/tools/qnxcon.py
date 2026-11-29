#!/usr/bin/env python3
"""Send shell commands to the QNX target's serial console (QEMU unix socket) and print the output.

Usage: qnxcon.py 'cmd1' ['cmd2' ...]   (env QNXCON_SOCK overrides socket path, QNXCON_WAIT seconds per cmd)
"""
import os, socket, sys, time

SOCK = os.environ.get("QNXCON_SOCK", os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "image", "vm", "output", "console.sock"))
WAIT = float(os.environ.get("QNXCON_WAIT", "3"))

def drain(s, secs):
    out, end = b"", time.time() + secs
    while time.time() < end:
        try:
            d = s.recv(65536)
            if not d: break
            out += d; end = max(end, time.time() + 0.5)
        except socket.timeout:
            pass
    return out.decode(errors="replace")

s = socket.socket(socket.AF_UNIX); s.connect(SOCK); s.settimeout(0.3)
drain(s, 0.5); s.sendall(b"\n"); drain(s, 1)
for i, cmd in enumerate(sys.argv[1:]):
    mark = f"__END{i}__"
    s.sendall(f"{cmd}; echo {mark}\n".encode())
    buf, end = "", time.time() + WAIT * 20
    while time.time() < end and (mark + "\r\n") not in buf and (mark + "\n") not in buf.split(cmd, 1)[-1]:
        buf += drain(s, WAIT)
        if buf.count(mark) >= 2: break
    print(buf.replace(f"; echo {mark}", "").replace(mark, "").strip())
s.close()
