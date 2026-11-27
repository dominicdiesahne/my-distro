"""A pretend old file server that only speaks NetBIOS (1.5.0 test for
find-servers): answers node status requests (UDP 137) with its names, one
of them a file server (suffix 0x20).
python3 nbns_fake.py ADDRESS NAME SECONDS"""
import socket, struct, sys, time

addr, name, secs = sys.argv[1], sys.argv[2].upper()[:15], float(sys.argv[3])
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
s.bind((addr, 137))
s.settimeout(0.5)


def entry(n, suffix, flags):
    return n.encode().ljust(15, b' ') + bytes([suffix]) + struct.pack('>H', flags)


end = time.time() + secs
while time.time() < end:
    try:
        data, peer = s.recvfrom(1024)
    except socket.timeout:
        continue
    if len(data) < 50 or struct.unpack('>H', data[-4:-2])[0] != 0x21:
        continue                                 # only node status requests
    names = [entry(name, 0x00, 0x0400), entry('WORKGROUP', 0x00, 0x8400), entry(name, 0x20, 0x0400)]
    rdata = bytes([len(names)]) + b''.join(names) + b'\0' * 46
    q = data[12:12 + 34]                         # the name of the question
    answer = (data[:2] + struct.pack('>HHHHH', 0x8400, 0, 1, 0, 0) + q +
              struct.pack('>HHIH', 0x21, 1, 0, len(rdata)) + rdata)
    s.sendto(answer, peer)
    print('answered', peer, flush=True)
