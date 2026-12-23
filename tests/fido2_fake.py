"""A pretend FIDO2 security key (1.19.0), for luks-token's tests: a USB HID
device made with the kernel's uhid driver (/dev/uhid, root), so libfido2's
fido2-token and fido2-assert, and systemd-cryptenroll, see it as a key that
is plugged in. It is "touched" at once. Python's standard library and
OpenSSL's libcrypto (AES) only, so it also runs in the live system.

    python3 fido2_fake.py [--seed TEXT] [--pin PIN]
        the key, until it is killed; its secrets come from the seed
    python3 fido2_fake.py --seed TEXT --token [--with-pin]
        prints a token for "cryptsetup token import" (as systemd-cryptenroll
        makes it, key slot 1) and, on the second line, the passphrase that
        belongs to it

CTAP 2.0 over HID: getInfo, clientPIN (protocol 1: key agreement, retries,
PIN token), makeCredential, getAssertion, with the hmac-secret extension."""
import base64, ctypes, hashlib, hmac, json, os, struct, sys

REPORTS = bytes.fromhex('06d0f10901a1010920150026ff007508954081020921150026ff00750895409102c0')

# --- P-256 ---------------------------------------------------------------------
P = 0xffffffff00000001000000000000000000000000ffffffffffffffffffffffff
N = 0xffffffff00000000ffffffffffffffffbce6faada7179e84f3b9cac2fc632551
G = (0x6b17d1f2e12c4247f8bce6e563a440f277037d812deb33a0f4a13945d898c296,
     0x4fe342e2fe1a7f9b8ee7eb4a7c0f9e162bce33576b315ececbb6406837bf51f5)


def add(a, b):
    if a is None or b is None:
        return a or b
    if a[0] == b[0]:
        if (a[1] + b[1]) % P == 0:
            return None
        m = (3 * a[0] * a[0] - 3) * pow(2 * a[1], -1, P)
    else:
        m = (b[1] - a[1]) * pow(b[0] - a[0], -1, P)
    x = (m * m - a[0] - b[0]) % P
    return x, (m * (a[0] - x) - a[1]) % P


def mul(k, pt):
    r = None
    while k:
        if k & 1:
            r = add(r, pt)
        pt = add(pt, pt)
        k >>= 1
    return r


def sign(d, digest):
    e = int.from_bytes(digest, 'big')
    k = int.from_bytes(os.urandom(32), 'big') % (N - 1) + 1
    r = mul(k, G)[0] % N
    s = pow(k, -1, N) * (e + r * d) % N

    def num(v):
        b = v.to_bytes(33, 'big').lstrip(b'\0')
        b = (b'\0' if b[0] & 0x80 else b'') + b
        return b'\x02' + bytes([len(b)]) + b
    body = num(r) + num(s)
    return b'\x30' + bytes([len(body)]) + body


def aes(key, data, encrypt):
    """AES-256-CBC, IV zero, no padding"""
    c = ctypes.CDLL('libcrypto.so.3')
    c.EVP_CIPHER_CTX_new.restype = c.EVP_aes_256_cbc.restype = ctypes.c_void_p
    ctx = ctypes.c_void_p(c.EVP_CIPHER_CTX_new())
    out, n = ctypes.create_string_buffer(len(data) + 32), ctypes.c_int(0)
    c.EVP_CipherInit_ex(ctx, ctypes.c_void_p(c.EVP_aes_256_cbc()), None, key, bytes(16), int(encrypt))
    c.EVP_CIPHER_CTX_set_padding(ctx, 0)
    c.EVP_CipherUpdate(ctx, out, ctypes.byref(n), data, len(data))
    c.EVP_CIPHER_CTX_free(ctx)
    return out.raw[:n.value]


# --- CBOR (what CTAP uses of it) ---------------------------------------------------
class Cose(dict):
    """a map whose order is kept as it is"""


def enc(v):
    def head(major, n):
        if n < 24:
            return bytes([major << 5 | n])
        for i, size in ((24, 1), (25, 2), (26, 4), (27, 8)):
            if n < 1 << 8 * size:
                return bytes([major << 5 | i]) + n.to_bytes(size, 'big')
    if v is True or v is False:
        return b'\xf5' if v else b'\xf4'
    if isinstance(v, int):
        return head(0, v) if v >= 0 else head(1, -1 - v)
    if isinstance(v, bytes):
        return head(2, len(v)) + v
    if isinstance(v, str):
        return head(3, len(v.encode())) + v.encode()
    if isinstance(v, (list, tuple)):
        return head(4, len(v)) + b''.join(map(enc, v))
    items = [(enc(k), enc(x)) for k, x in v.items()]
    if not isinstance(v, Cose):
        items.sort(key=lambda i: (len(i[0]), i[0]))
    return head(5, len(v)) + b''.join(a + b for a, b in items)


def dec(b, i=0):
    major, n = b[i] >> 5, b[i] & 31
    i += 1
    if major == 7:
        return {20: False, 21: True, 22: None}[n], i
    if n >= 24:
        size = 1 << n - 24
        n = int.from_bytes(b[i:i + size], 'big')
        i += size
    if major < 2:
        return (n if major == 0 else -1 - n), i
    if major < 4:
        v = b[i:i + n]
        return (v if major == 2 else v.decode()), i + n
    if major == 4:
        out = []
        for _ in range(n):
            v, i = dec(b, i)
            out.append(v)
        return out, i
    out = {}
    for _ in range(n):
        k, i = dec(b, i)
        out[k], i = dec(b, i)
    return out, i


# --- the key ---------------------------------------------------------------------------
class Refused(Exception):
    pass


class Key:
    def __init__(self, seed, pin):
        self.seed, self.pin = hashlib.sha256(seed.encode()).digest(), pin
        self.agree = int.from_bytes(self.h('agree'), 'big') % (N - 1) + 1
        self.pin_token = os.urandom(16)
        self.count = 0

    def h(self, what, data=b''):
        return hmac.digest(self.seed, what.encode() + b'\0' + data, 'sha256')

    @staticmethod
    def cose(d, alg):
        x, y = mul(d, G)
        return Cose({1: 2, 3: alg, -1: 1, -2: x.to_bytes(32, 'big'), -3: y.to_bytes(32, 'big')})

    def shared(self, theirs):
        pt = int.from_bytes(theirs[-2], 'big'), int.from_bytes(theirs[-3], 'big')
        return hashlib.sha256(mul(self.agree, pt)[0].to_bytes(32, 'big')).digest()

    def credential(self, rp, nonce):
        return nonce + self.h('credential', rp.encode() + nonce)[:16]

    def private(self, cred):
        return int.from_bytes(self.h('private', cred), 'big') % (N - 1) + 1

    def secret(self, cred, uv, salt):
        """hmac-secret: another secret with the PIN than without"""
        return hmac.digest(self.h('uv' if uv else 'no uv', cred), salt, 'sha256')

    def verified(self, m, auth, proto):
        """was the PIN given (its token's MAC over the client data)?"""
        if auth not in m:
            return False
        if m.get(proto) != 1 or not hmac.compare_digest(hmac.digest(self.pin_token, m[self.cdh], 'sha256')[:16], m[auth]):
            raise Refused(0x33)                       # PIN_AUTH_INVALID
        return True

    def data(self, rp, flags, rest=b''):
        self.count += 1
        return hashlib.sha256(rp.encode()).digest() + bytes([flags]) + struct.pack('>I', self.count) + rest

    def info(self):
        return {1: ['FIDO_2_0'], 2: ['hmac-secret'], 3: bytes(16),
                4: {'rk': False, 'up': True, 'plat': False, 'clientPin': self.pin is not None}, 5: 1200, 6: [1]}

    def client_pin(self, m):
        if m[2] == 1:
            return {3: 8}
        if m[2] == 2:
            return {1: self.cose(self.agree, -25)}
        if m[2] == 5:
            if self.pin is None:
                raise Refused(0x35)                   # PIN_NOT_SET
            key = self.shared(m[3])
            if aes(key, m[6], False) != hashlib.sha256(self.pin.encode()).digest()[:16]:
                raise Refused(0x31)                   # PIN_INVALID
            return {2: aes(key, self.pin_token, True)}
        raise Refused(0x3e)

    def make(self, m):
        self.cdh = 1
        uv = self.verified(m, 8, 9)
        rp = m[2]['id']
        cred = self.credential(rp, os.urandom(16))
        ext = {}
        if (m.get(6) or {}).get('hmac-secret'):
            ext = {'hmac-secret': True}
        auth = self.data(rp, 0x41 | (4 if uv else 0) | (0x80 if ext else 0),
                         bytes(16) + struct.pack('>H', len(cred)) + cred + enc(self.cose(self.private(cred), -7)) + (enc(ext) if ext else b''))
        return {1: 'packed', 2: auth, 3: {'alg': -7, 'sig': sign(self.private(cred), hashlib.sha256(auth + m[1]).digest())}}

    def get(self, m):
        self.cdh = 2
        uv = self.verified(m, 6, 7)
        rp = m[1]
        for c in m.get(3) or []:
            cred = c['id']
            if len(cred) == 32 and cred == self.credential(rp, cred[:16]):
                break
        else:
            raise Refused(0x2e)                       # NO_CREDENTIALS
        up = (m.get(5) or {}).get('up', True)
        ext = b''
        hs = (m.get(4) or {}).get('hmac-secret')
        if hs:
            key = self.shared(hs[1])
            if not hmac.compare_digest(hmac.digest(key, hs[2], 'sha256')[:16], hs[3]):
                raise Refused(0x33)
            salts = aes(key, hs[2], False)
            out = b''.join(self.secret(cred, uv, salts[i:i + 32]) for i in range(0, len(salts), 32))
            ext = enc({'hmac-secret': aes(key, out, True)})
        auth = self.data(rp, (1 if up else 0) | (4 if uv else 0) | (0x80 if ext else 0), ext)
        return {1: {'id': cred, 'type': 'public-key'}, 2: auth, 3: sign(self.private(cred), hashlib.sha256(auth + m[2]).digest())}

    def cbor(self, req):
        try:
            m = dec(req, 1)[0] if len(req) > 1 else {}
            what = {4: self.info, 6: lambda: self.client_pin(m), 1: lambda: self.make(m), 2: lambda: self.get(m)}.get(req[0])
            if not what:
                return b'\x01'
            return b'\0' + enc(what())
        except Refused as e:
            return bytes([e.args[0]])


def run(key):
    fd = os.open('/dev/uhid', os.O_RDWR)
    os.write(fd, struct.pack('<I128s64s64sHHIIII4096s', 11, b'my-distro pretend security key', b'', b'', len(REPORTS), 3,
                             0x1209, 0xf1d0, 1, 0, REPORTS))

    def reply(cid, cmd, data):
        pkts = [cid + bytes([cmd | 0x80]) + struct.pack('>H', len(data)) + data[:57]]
        rest, seq = data[57:], 0
        while rest:
            pkts.append(cid + bytes([seq]) + rest[:59])
            rest, seq = rest[59:], seq + 1
        for p in pkts:
            os.write(fd, struct.pack('<IH64s', 12, 64, p))
    pending = {}
    print('ready', flush=True)
    while True:
        ev = os.read(fd, 4500)
        if struct.unpack_from('<I', ev)[0] != 6:       # UHID_OUTPUT: data[4096], size, type
            continue
        size = struct.unpack_from('<H', ev, 4 + 4096)[0]
        pkt = ev[4:4 + size]
        if size == 65:
            pkt = pkt[1:]                              # (the report number)
        cid = pkt[:4]
        if pkt[4] & 0x80:
            pending[cid] = [pkt[4] & 0x7f, struct.unpack('>H', pkt[5:7])[0], pkt[7:]]
        elif cid in pending:
            pending[cid][2] += pkt[5:]
        if cid not in pending or len(pending[cid][2]) < pending[cid][1]:
            continue
        cmd, n, data = pending.pop(cid)
        data = data[:n]
        if cmd == 0x06:
            reply(cid, cmd, data[:8] + os.urandom(4) + bytes([2, 1, 0, 0, 0x04 | 0x08]))
        elif cmd == 0x10:
            reply(cid, cmd, key.cbor(data))
        elif cmd == 0x01:
            reply(cid, cmd, data)
        elif cmd != 0x11:
            reply(cid, 0x3f, b'\x01')


def main():
    a = sys.argv[1:]
    seed = a[a.index('--seed') + 1] if '--seed' in a else 'seed'
    pin = a[a.index('--pin') + 1] if '--pin' in a else None
    key = Key(seed, pin)
    if '--token' not in a:
        run(key)
    rp, with_pin = 'io.systemd.cryptsetup', '--with-pin' in a
    cred, salt = key.credential(rp, os.urandom(16)), os.urandom(32)
    print(json.dumps({'type': 'systemd-fido2', 'keyslots': ['1'], 'fido2-credential': base64.b64encode(cred).decode(),
                      'fido2-salt': base64.b64encode(salt).decode(), 'fido2-rp': rp, 'fido2-clientPin-required': with_pin,
                      'fido2-up-required': True, 'fido2-uv-required': False}))
    print(base64.b64encode(key.secret(cred, with_pin, salt)).decode())


if __name__ == '__main__':
    main()
