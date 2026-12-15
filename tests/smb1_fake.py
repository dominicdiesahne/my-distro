"""A pretend old file server that only speaks SMB 1 (1.16.0 test for
list-shares): NT LM 0.12, signed in with NTLMv2 (inside SPNEGO, or with the
older challenge of the negotiate answer), the IPC$ share, srvsvc's
NetrShareEnum over the named pipe (SMB_COM_TRANSACTION, the rest of a long
answer with SMB_COM_READ_ANDX), or the RAP NetShareEnum of \\PIPE\\LANMAN.
Like an old Samba, it closes the connection on an SMB 2 question. No files.

python3 smb1_fake.py ADDRESS PORT SECONDS [options]
  --user NAME:PASSWORD   only this user (no guests), checked with NTLMv2
  --plain                no SPNEGO: the challenge comes with the negotiate answer
  --rap                  no srvsvc pipe: only RAP
  --many N               N more shares (a long answer, several fragments)
  --smb2                 picks "SMB 2.002" when an SMB 1 negotiate offers it
                         (a newer server: list-shares must not use SMB 1 then)
  --smb1-error           answers an SMB 2 question with an SMB 1 error
                         instead of closing the connection
  --sign                 wants signed messages (1.17.0: and checks them): after
                         a user's sign-in every request must carry the right
                         signature (MD5 over the MAC key, the message and its
                         sequence number), else "access denied"; its answers
                         are signed the same way ("signed request N ok" in
                         its output for each one)
  --bad-sig              (with --sign) signs its answers with a wrong key
  --unsigned-answer      (with --sign) the sign-in's answer is not signed
                         ("BSRSPYL "), nor anything after it (like Samba after
                         NTLMv2 without SPNEGO)
"""
import hashlib, hmac, importlib.machinery, importlib.util, os, socket, struct, sys, time

addr, port, secs = sys.argv[1], int(sys.argv[2]), float(sys.argv[3])
opts = sys.argv[4:]


def opt(name, default=None):
    return opts[opts.index(name) + 1] if name in opts else default


USER = opt('--user')
MANY = int(opt('--many', '0'))
SHARES = [('files', 0, 'Files'), ('Public Docs', 0, 'Public documents'), ('IPC$', 0x80000003, 'IPC'),
          ('printer1', 1, 'A printer'), ('hidden$', 0, 'Hidden')]
SHARES += [('share%03d' % i, 0, 'More share number %d' % i) for i in range(MANY)]
FRAG = 4280

# MD4 from list-shares (here in the repo, or on the system)
here = os.path.dirname(os.path.abspath(__file__))
for path in (os.path.join(here, '..', 'desktop', 'overlay', 'usr', 'lib', 'my-distro', 'list-shares'),
             '/usr/lib/my-distro/list-shares'):
    if os.path.exists(path):
        loader = importlib.machinery.SourceFileLoader('list_shares', path)
        ls = importlib.util.module_from_spec(importlib.util.spec_from_loader('list_shares', loader))
        loader.exec_module(ls)
        break


def log(*a):
    print(*a, flush=True)


def der(tag, data):
    n = len(data)
    ln = bytes([n]) if n < 128 else bytes([0x82]) + struct.pack('>H', n)
    return bytes([tag]) + ln + data


def utf16z(s):
    return (s + '\0').encode('utf-16-le')


def read_utf16z(b, i):
    """-> (string, index after its terminator)"""
    j = i
    while j + 1 < len(b) and b[j:j + 2] != b'\0\0':
        j += 2
    return b[i:j].decode('utf-16-le', 'replace'), j + 2


def ntlmv2_ok(challenge, user, domain, nt):
    """Is NT (proof + blob) the NTLMv2 answer of the configured user? (1.17.0:
    then the session base key, else None; True for anyone without --user)"""
    if not USER:
        return True                              # (anyone, as a guest)
    name, password = USER.split(':', 1)
    if user.lower() != name.lower() or len(nt) < 24:
        return None
    ntowf = hmac.new(ls.md4(password.encode('utf-16-le')), (user.upper() + domain).encode('utf-16-le'),
                     'md5').digest()
    if not hmac.compare_digest(hmac.new(ntowf, challenge + nt[16:], 'md5').digest(), nt[:16]):
        return None
    return hmac.new(ntowf, nt[:16], 'md5').digest()


def mac(key, msg, seq):
    """The SMB 1 signature of MSG with sequence number SEQ (written independently
    of list-shares' own)"""
    m = msg[:14] + struct.pack('<I', seq) + b'\0' * 4 + msg[22:]
    return hashlib.md5(key + m).digest()[:8]


def ndr_str(s):
    w = utf16z(s)
    b = struct.pack('<III', len(w) // 2, 0, len(w) // 2) + w
    return b + b'\0' * (-len(b) % 4)


def share_enum_stub():
    n = len(SHARES)
    b = struct.pack('<IIIIII', 1, 1, 0x20000, n, 0x20004, n)
    for k, (_, stype, _) in enumerate(SHARES):
        b += struct.pack('<III', 0x20008 + 8 * k, stype, 0x2000c + 8 * k)
    for name, _, remark in SHARES:
        b += ndr_str(name) + ndr_str(remark)
    return b + struct.pack('<IIII', n, 0x30000, 0, 0)


def rpc(pdu):
    """A DCE/RPC request on the srvsvc pipe -> the answer (fragments of at most FRAG)"""
    ptype, call_id = pdu[2], struct.unpack('<I', pdu[12:16])[0]
    if ptype == 11:                              # bind -> bind_ack
        sec = b'\\PIPE\\srvsvc\0'
        body = struct.pack('<HHIH', FRAG, FRAG, 0x1234, len(sec)) + sec
        body += b'\0' * (-(16 + len(body)) % 4)
        body += struct.pack('<B3sHH', 1, b'\0' * 3, 0, 0) + pdu[16 + 12 + 4 + 20:16 + 12 + 4 + 40]
        return struct.pack('<BBBB4sHHI', 5, 0, 12, 3, b'\x10\0\0\0', 16 + len(body), 0, call_id) + body
    opnum, = struct.unpack('<H', pdu[22:24])
    if ptype != 0 or opnum != 15:
        body = struct.pack('<IHBBI', 0, 0, 0, 0, 0x1c010002)       # fault: op range error
        return struct.pack('<BBBB4sHHI', 5, 0, 3, 3, b'\x10\0\0\0', 16 + len(body), 0, call_id) + body
    stub, out, first = share_enum_stub(), b'', True
    total = len(stub)
    while stub or first:
        part, stub = stub[:FRAG - 24], stub[FRAG - 24:]
        flags = (1 if first else 0) | (0 if stub else 2)
        out += struct.pack('<BBBB4sHHIIHBB', 5, 0, 2, flags, b'\x10\0\0\0', 24 + len(part), 0, call_id,
                           total, 0, 0, 0) + part
        first = False
    return out


def rap_answer():
    entries, remarks = b'', b''
    base = 20 * len(SHARES)
    for name, stype, remark in SHARES:
        entries += name.encode('cp850')[:12].ljust(13, b'\0') + b'\0' + struct.pack('<HI', stype & 0xffff,
                                                                                     base + len(remarks))
        remarks += remark.encode('cp850') + b'\0'
    return struct.pack('<4H', 0, 0, len(SHARES), len(SHARES)), entries + remarks


class Conn:
    def __init__(self, s):
        self.s = s
        self.challenge = os.urandom(8)
        self.pipe = b''
        self.uid = 0
        self.mac_key = None                      # (1.17.0) signing, after a user's sign-in
        self.seq = 0                             # ... the number the next request must have
        self.cur = 0                             # ... the number of the request being answered

    def sign_from_now(self, key):
        """--sign: the sign-in's answer (number 1) and all after it are signed"""
        if '--sign' in opts and '--unsigned-answer' not in opts and isinstance(key, bytes):
            self.mac_key, self.cur, self.seq = key, 0, 2
            log('signing on')

    def recv_exact(self, n):
        buf = b''
        while len(buf) < n:
            part = self.s.recv(n - len(buf))
            if not part:
                raise EOFError
            buf += part
        return buf

    def reply(self, req, status, words=b'', data=b'', tid=None):
        cmd, pid, mid = req[4], struct.unpack('<H', req[26:28])[0], struct.unpack('<H', req[30:32])[0]
        rtid = struct.unpack('<H', req[24:26])[0] if tid is None else tid
        hdr = struct.pack('<4sBIBHH8sHHHHH', b'\xffSMB', cmd, status, 0x98, 0xc801, 0, b'\0' * 8, 0,
                          rtid, pid, self.uid, mid)
        msg = hdr + bytes([len(words) // 2]) + words + struct.pack('<H', len(data)) + data
        if self.mac_key:
            key = b'wrong key 123456' if '--bad-sig' in opts else self.mac_key
            msg = msg[:14] + mac(key, msg, self.cur + 1) + msg[22:]
        elif '--unsigned-answer' in opts and cmd == 0x73:
            msg = msg[:14] + b'BSRSPYL ' + msg[22:]
        self.s.sendall(struct.pack('>I', len(msg)) + msg)

    def serve(self):
        while True:
            n, = struct.unpack('>I', self.recv_exact(4))
            req = self.recv_exact(n & 0xffffff)
            if req[:4] == b'\xfeSMB':
                log('SMB 2 question')
                if '--smb1-error' in opts:
                    self.reply(b'\xffSMB\x72' + b'\0' * 27, 0xC0000002)
                    continue
                return                           # (an old Samba closes the connection)
            if req[:4] != b'\xffSMB':
                return
            cmd, wc = req[4], req[32]
            w = req[33:33 + 2 * wc]
            bc, = struct.unpack('<H', req[33 + 2 * wc:35 + 2 * wc])
            d = req[35 + 2 * wc:35 + 2 * wc + bc]
            log('command 0x%02x' % cmd)
            if self.mac_key:                     # (1.17.0) --sign: each request signed right?
                self.cur, self.seq = self.seq, self.seq + 2
                if not hmac.compare_digest(req[14:22], mac(self.mac_key, req, self.cur)):
                    log('bad signature on request %d' % self.cur)
                    self.reply(req, 0xC0000022)
                    continue
                log('signed request %d ok' % self.cur)
            elif '--sign' in opts and '--unsigned-answer' not in opts and cmd not in (0x72, 0x73) and USER:
                log('unsigned request')          # (a user must have signed in, and sign)
                self.reply(req, 0xC0000022)
                continue
            getattr(self, 'cmd_%02x' % cmd, self.unknown)(req, w, d)

    def unknown(self, req, w, d):
        self.reply(req, 0xC00000BB)

    def cmd_72(self, req, w, d):                 # negotiate
        dialects = [x for x in d.split(b'\x02') if x]
        dialects = [x.rstrip(b'\0') for x in dialects]
        log('dialects', dialects)
        if '--smb2' in opts and b'SMB 2.002' in dialects:
            body = struct.pack('<HHHH16sIIIIQQHHI', 65, 1, 0x0202, 0, b'F' * 16, 0x7, 65536, 65536, 65536,
                               0, 0, 128, 0, 0)
            hdr = struct.pack('<4sHHIHHIIQIIQ16s', b'\xfeSMB', 64, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, b'\0' * 16)
            msg = hdr + body
            self.s.sendall(struct.pack('>I', len(msg)) + msg)
            return
        if b'NT LM 0.12' not in dialects:
            self.reply(req, 0, struct.pack('<H', 0xffff))
            return
        plain = '--plain' in opts
        caps = 0x4 | 0x10 | 0x40 | 0x8 | (0 if plain else 0x80000000)
        words = struct.pack('<HBHHIIIIQhB', dialects.index(b'NT LM 0.12'), 0x0f if '--sign' in opts else 0x03,
                            50, 1, 16644, 65536, 0x12345678, caps, 0, 0, 8 if plain else 0)
        data = self.challenge + utf16z('FAKE') if plain else b'G' * 16
        self.reply(req, 0, words, data)

    def cmd_73(self, req, w, d):                 # session setup
        if len(w) == 24:                         # SPNEGO
            blob = d[:struct.unpack('<H', w[14:16])[0]]
            i = blob.find(b'NTLMSSP\0')
            if i < 0:
                return self.reply(req, 0xC000000D)
            msg = blob[i:]
            mtype, = struct.unpack('<I', msg[8:12])
            if mtype == 1:
                self.uid = 0x0800
                tn = utf16z('FAKE')[:-2]
                ti = (struct.pack('<HH', 2, len(tn)) + tn + struct.pack('<HH', 7, 8) +
                      struct.pack('<Q', int((time.time() + 11644473600) * 10000000)) + struct.pack('<HH', 0, 0))
                chal = (b'NTLMSSP\0' + struct.pack('<IHHII', 2, len(tn), len(tn), 56, 0xe2898215) +
                        self.challenge + b'\0' * 8 + struct.pack('<HHI', len(ti), len(ti), 56 + len(tn)) +
                        b'\x06\x01\xb1\x1d\0\0\0\x0f' + tn + ti)
                blob = der(0xa1, der(0x30, der(0xa0, b'\x0a\x01\x01') + der(0xa2, der(0x04, chal))))
                return self.reply(req, 0xC0000016, struct.pack('<BBHHH', 0xff, 0, 0, 0, len(blob)), blob)

            def field(off):
                ln, _, o = struct.unpack('<HHI', msg[off:off + 8])
                return msg[o:o + ln]
            nt, dom, user = field(20), field(28).decode('utf-16-le'), field(36).decode('utf-16-le')
            log('user', repr(user), 'domain', repr(dom))
            anon = not user and len(nt) == 0
            ok = (not USER) if anon else ntlmv2_ok(self.challenge, user, dom, nt)
            if not ok:
                return self.reply(req, 0xC000006D)
            if isinstance(ok, bytes):            # the session key: exchanged (RC4) or the base key
                enc, flags = field(52), struct.unpack('<I', msg[60:64])[0]
                self.sign_from_now(ls.rc4(ok, enc) if flags & 0x40000000 and len(enc) == 16 else ok)
            blob = der(0xa1, der(0x30, der(0xa0, b'\x0a\x01\x00')))
            return self.reply(req, 0, struct.pack('<BBHHH', 0xff, 0, 0, 1 if anon or not USER else 0, len(blob)),
                              blob)
        if len(w) == 26:                         # the challenge of the negotiate answer
            oem, uni = struct.unpack('<HH', w[14:18])
            nt = d[oem:oem + uni]
            pos = 61 + oem + uni
            pos += pos % 2
            user, pos = read_utf16z(req, pos)
            dom, pos = read_utf16z(req, pos)
            log('plain user', repr(user), 'domain', repr(dom))
            self.uid = 0x0801
            ok = (not USER) if not user else ntlmv2_ok(self.challenge, user, dom, nt)
            if not ok:
                return self.reply(req, 0xC000006D)
            if isinstance(ok, bytes):            # MAC key: the session key and the NTLMv2 answer
                self.sign_from_now(ok + nt)
            return self.reply(req, 0, struct.pack('<BBHH', 0xff, 0, 0, 0), b'\0\0' * 3)
        self.reply(req, 0xC000000D)

    def cmd_75(self, req, w, d):                 # tree connect
        path, _ = read_utf16z(req, 33 + 8 + 2 + struct.unpack('<H', w[6:8])[0])
        log('tree', path)
        if not path.upper().endswith('\\IPC$'):
            return self.reply(req, 0xC00000CC)
        self.reply(req, 0, struct.pack('<BBHH', 0xff, 0, 0, 0), b'IPC\0', tid=1)

    def cmd_a2(self, req, w, d):                 # NT create: the srvsvc pipe
        name = d[1:].decode('utf-16-le', 'replace').rstrip('\0')
        log('open', name)
        if '--rap' in opts or name.lower().lstrip('\\') != 'srvsvc':
            return self.reply(req, 0xC0000034)
        self.reply(req, 0, struct.pack('<BBHBHI', 0xff, 0, 0, 0, 0x4000, 1) + b'\0' * 57)

    def cmd_25(self, req, w, d):                 # transaction
        tp, td, mp, md, _, _, _, _, _, pc, po, dc, do, sc, _ = struct.unpack('<HHHHBBHIHHHHHBB', w[:28])
        setup = struct.unpack('<%dH' % sc, w[28:28 + 2 * sc])
        params, data = req[po:po + pc], req[do:do + dc]
        if sc == 2 and setup[0] == 0x26:         # TransactNmPipe
            self.pipe += rpc(data)
            out, self.pipe = self.pipe[:md], self.pipe[md:]
            return self.trans_reply(req, 0x80000005 if self.pipe else 0, b'', out, len(out))
        if sc == 0 and params[:2] == b'\0\0':    # RAP NetShareEnum
            p, out = rap_answer()
            return self.trans_reply(req, 0, p, out, 200)    # (in pieces: several messages)
        self.reply(req, 0xC00000BB)

    def trans_reply(self, req, status, params, data, piece):
        """the answer, its data in messages of at most PIECE bytes"""
        disp = 0
        while True:
            part = data[disp:disp + piece]
            p = params if disp == 0 else b''
            start = 32 + 1 + 20 + 2
            po = start + (-start % 4)
            do = po + len(p) + (-(po + len(p)) % 4)
            words = struct.pack('<HHHHHHHHHBB', len(params), len(data), 0, len(p), po, 0, len(part), do, disp, 0, 0)
            body = b'\0' * (po - start) + p
            body += b'\0' * (do - start - len(body)) + part
            self.reply(req, status, words, body)
            disp += len(part)
            if disp >= len(data):
                return

    def cmd_2e(self, req, w, d):                 # read: the rest of the pipe's answer
        maxc, = struct.unpack('<H', w[10:12])
        out, self.pipe = self.pipe[:maxc], self.pipe[maxc:]
        words = struct.pack('<BBHHHHHHH8s', 0xff, 0, 0, 0, 0, 0, len(out), 60, 0, b'\0' * 8)
        self.reply(req, 0x80000005 if self.pipe else 0, words, b'\0' + out)


srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
srv.bind((addr, port))
srv.listen(4)
srv.settimeout(0.5)
log('listening', addr, port)
end = time.time() + secs
while time.time() < end:
    try:
        s, peer = srv.accept()
    except socket.timeout:
        continue
    s.settimeout(10)
    log('connection', peer)
    try:
        Conn(s).serve()
    except (EOFError, OSError, struct.error, IndexError, ValueError) as e:
        log('ended', type(e).__name__, e)
    s.close()
