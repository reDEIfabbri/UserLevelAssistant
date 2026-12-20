"""Fake DHCP server and LLDP switch on one interface, for ula-net-diag tests.

Usage: l2_responder.py <iface> <server-ipv4> <seconds>

Runs inside a throwaway user+network namespace (security_boundary_test.sh).
Answers every DHCPDISCOVER with a DHCPOFFER, sends an LLDP frame every
0.5 s, and at the end prints what it saw from the probe side:
  seen: discover=<n> request=<n> selftest=<n> other_ip=<n>
"""
import socket, struct, sys, time

IFACE, SERVER, SECONDS = sys.argv[1], socket.inet_aton(sys.argv[2]), float(sys.argv[3])
s = socket.socket(socket.AF_PACKET, socket.SOCK_RAW, socket.htons(3))
s.bind((IFACE, 0))
s.settimeout(0.1)
mac = s.getsockname()[4][:6]

def csum(b):
    if len(b) % 2:
        b += b"\0"
    v = sum(struct.unpack("!%dH" % (len(b) // 2), b))
    v = (v >> 16) + (v & 0xFFFF)
    v += v >> 16
    return ~v & 0xFFFF

def offer(xid, chaddr):
    yiaddr = SERVER[:3] + b"\x32"
    bootp = bytes([2, 1, 6, 0]) + xid + b"\0\0\x80\0" + b"\0" * 4 + yiaddr + SERVER + b"\0" * 4
    bootp += chaddr + b"\0" * 10 + b"\0" * 192
    opts = b"\x63\x82\x53\x63" + bytes([53, 1, 2]) + bytes([54, 4]) + SERVER + bytes([1, 4, 255, 255, 255, 0])
    opts += bytes([3, 4]) + SERVER + bytes([6, 8]) + SERVER + socket.inet_aton("9.9.9.9")
    opts += bytes([26, 2, 0x05, 0x78]) + bytes([51, 4, 0, 0, 0x0E, 0x10])
    opts += bytes([15, 8]) + b'lab"x\x01yz' + b"\xff"
    payload = bootp + opts
    udp = struct.pack("!HHHH", 67, 68, 8 + len(payload), 0) + payload
    ip = struct.pack("!BBHHHBBH4s4s", 0x45, 0, 20 + len(udp), 0, 0, 64, 17, 0, SERVER, b"\xff" * 4)
    ip = ip[:10] + struct.pack("!H", csum(ip)) + ip[12:]
    return b"\xff" * 6 + mac + b"\x08\x00" + ip + udp

def tlv(t, v):
    return struct.pack("!H", (t << 9) | len(v)) + v

LLDP = (b"\x01\x80\xc2\x00\x00\x0e" + mac + b"\x88\xcc"
        + tlv(1, b"\x04" + mac) + tlv(2, b"\x05Gi1/0/12") + tlv(3, b"\x00\x78")
        + tlv(4, b"uplink to lab") + tlv(5, b'sw"1\\lab') + tlv(6, b"Test switch \x07OS 1.0")
        + tlv(8, b"\x05\x01" + SERVER + b"\x02\x00\x00\x00\x01\x00")
        + tlv(127, b"\x00\x80\xc2\x01\x00\x0a") + tlv(0, b""))

seen = {"discover": 0, "request": 0, "selftest": 0, "other_ip": 0}
end = time.time() + SECONDS
next_lldp = 0.0
while time.time() < end:
    if time.time() >= next_lldp:
        s.send(LLDP)
        next_lldp = time.time() + 0.5
    try:
        d, addr = s.recvfrom(2048)
    except socket.timeout:
        continue
    if addr[2] == socket.PACKET_OUTGOING or len(d) < 14:
        continue
    et = struct.unpack("!H", d[12:14])[0]
    if et == 0x88B5:
        seen["selftest"] += 1
    elif et == 0x0800 and len(d) >= 14 + 20 + 8 + 240 + 3 and d[23] == 17:
        ihl = (d[14] & 15) * 4
        b = 14 + ihl + 8
        if struct.unpack("!H", d[14 + ihl + 2:14 + ihl + 4])[0] == 67 and d[b + 240:b + 242] == b"\x35\x01":
            if d[b + 242] == 1:
                seen["discover"] += 1
                s.send(offer(d[b + 4:b + 8], d[b + 28:b + 34]))
            else:
                seen["request"] += 1
        else:
            seen["other_ip"] += 1
    elif et == 0x0800:
        seen["other_ip"] += 1
print("seen: " + " ".join("%s=%d" % kv for kv in seen.items()), flush=True)
