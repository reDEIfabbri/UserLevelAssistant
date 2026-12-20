"""Loopback TCP through the link-layer egress table (security_boundary_test.sh).

argv[1] = 4 or 6. A listener marked 0x55 (the test template's stand-in for a
socket owned by ula, e.g. x11vnc) must be able to answer an unmarked client;
a marked socket must not open a connection from port 6099 (bare SYN).
"""
import socket, threading, sys
fam, host = (socket.AF_INET, "127.0.0.1") if sys.argv[1] == "4" else (socket.AF_INET6, "::1")
s = socket.socket(fam); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
s.setsockopt(socket.SOL_SOCKET, socket.SO_MARK, 0x55)          # the "ula" listener (x11vnc)
s.bind((host, 5900)); s.listen(1)
threading.Thread(target=lambda: s.accept()[0].sendall(b"RFB 003.008\n"), daemon=True).start()
try:
    c = socket.create_connection((host, 5900), timeout=1)
    print("lo%s-5900-reply:" % sys.argv[1], "pass" if c.recv(12) == b"RFB 003.008\n" else "short")
except Exception as e:
    print("lo%s-5900-reply: dropped" % sys.argv[1], e)
# a "ula" socket opening a connection FROM port 5900 (bare SYN) must not leave
t = socket.socket(fam); t.setsockopt(socket.SOL_SOCKET, socket.SO_MARK, 0x55)
t.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
o = socket.socket(fam); o.bind((host, 0)); o.listen(1); port = o.getsockname()[1]
t.bind((host, 6099)); t.settimeout(1)
try:
    t.connect((host, port)); print("lo%s-syn-from-6099: LEFT" % sys.argv[1])
except Exception:
    print("lo%s-syn-from-6099: dropped" % sys.argv[1])
