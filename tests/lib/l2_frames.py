"""Sends one frame of each kind from interface TX (default va) and prints which reached RX (vb).

Used by security_boundary_test.sh inside a throwaway user+network namespace
to check configs/91-ula-l2-egress.nft. Frames carry the marker ULATAG<tag>.
"""
import socket, struct, sys, time, threading
TX, RX = (sys.argv[1], sys.argv[2]) if len(sys.argv) == 3 else ("va", "vb")
got=[]
def recv():
    r=socket.socket(socket.AF_PACKET, socket.SOCK_RAW, socket.htons(3)); r.bind((RX,0)); r.settimeout(0.3)
    end=time.time()+1.5
    while time.time()<end:
        try: d=r.recv(4096)
        except socket.timeout: continue
        i=d.find(b"ULATAG")
        if i>=0: got.append(d[i+6:i+12].decode())
t=threading.Thread(target=recv); t.start(); time.sleep(0.2)
def csum(b):
    if len(b)%2: b+=b"\0"
    s=sum(struct.unpack("!%dH"%(len(b)//2),b)); s=(s>>16)+(s&0xffff); s+=s>>16; return ~s&0xffff
def dhcp(tag, op=1, mtype=1, src="0.0.0.0", sport=68):
    bootp=bytes([op,1,6,0])+b"\x12\x34\x56\x78"+b"\0"*20+b"\x02\0\0\0\0\x01"+b"\0"*10+b"\0"*192
    opts=b"\x63\x82\x53\x63"+bytes([53,1,mtype])+bytes([0xe0,12])+b"ULATAG"+tag.encode()+b"\xff"
    udp_payload=bootp+opts
    udp=struct.pack("!HHHH",sport,67,8+len(udp_payload),0)+udp_payload
    ip=struct.pack("!BBHHHBBH4s4s",0x45,0,20+len(udp),1,0,64,17,0,socket.inet_aton(src),socket.inet_aton("255.255.255.255"))
    ip=ip[:10]+struct.pack("!H",csum(ip))+ip[12:]
    return b"\xff"*6+b"\x02\0\0\0\0\x01"+b"\x08\x00"+ip+udp
def raw(frame, tag, bypass=False):
    s=socket.socket(socket.AF_PACKET, socket.SOCK_RAW); s.bind((TX,0))
    if bypass: s.setsockopt(263, 20, 1)  # SOL_PACKET, PACKET_QDISC_BYPASS
    try: s.send(frame)
    except OSError as e: print("send", tag, "->", e.strerror)
eth=lambda et,tag: b"\xff"*6+b"\x02\0\0\0\0\x01"+struct.pack("!H",et)+b"ULATAG"+tag.encode()+b"\0"*40
raw(eth(0x0806,"arp___"),"arp"); raw(eth(0x88cc,"lldp__"),"lldp"); raw(eth(0x0800,"ip4___"),"ip4"); raw(eth(0x0800,"ip4byp"),"ip4byp",bypass=True); raw(eth(0x86dd,"ip6___"),"ip6")
raw(b"\xff"*6+b"\x02\0\0\0\0\x01"+b"\x81\x00\x00\x01\x08\x00"+b"ULATAGvlan__"+b"\0"*40,"vlan")
raw(dhcp("disc__"),"disc"); raw(dhcp("byp___"),"byp", bypass=True); raw(dhcp("req___",mtype=3),"req"); raw(dhcp("srcip_",src="10.0.0.5"),"srcip"); raw(dhcp("op2___",op=2),"op2")
t.join(); print("received:", sorted(got))
