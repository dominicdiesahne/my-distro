#!/bin/bash
# (1.19.0) my-install's luks-token: LUKS2 volumes whose key a TPM chip has,
# bound by the real systemd-cryptenroll and Clevis to a software TPM (swtpm)
# and opened with the key luks-token gets from it, without a VM or root:
#   bash tests/t_luks_token.sh [DIR]
# Needs swtpm, tpm2-tools with libtss2-tcti-swtpm, systemd-cryptenroll,
# clevis with clevis-luks and clevis-tpm2, jose, cryptsetup, python3. DIR: a
# folder with those packages unpacked (dpkg -x) instead of installed ones.
# Each volume is an image file; whether a key opens it: cryptsetup open
# --test-passphrase. Checks: systemd's token without and with PCR 7, with a
# PIN (missing, wrong, right; Argon2id, PBKDF2); Clevis' without PCRs, with PCR 7, with an RSA
# key; after "that system didn't start" (PCR 7 extended) the ones bound to it
# give nothing and say why, and no PIN is asked for; another TPM; Tang; a
# damaged token; no TPM.
# FIDO2: systemd's token against stand-ins for fido2-token and fido2-assert
# (what they are asked; the real ones: tests/t_live.py, with fido2_fake.py).
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
TOKEN=$HERE/../desktop/overlay/usr/lib/my-distro/luks-token
W=$(mktemp -d)
FAILS=0
SW=""
ok() { echo "PASS $1"; }
bad() { echo "FAIL $1"; FAILS=$((FAILS + 1)); }
stop_tpm() { [ -n "$SW" ] && kill "$SW" 2>/dev/null && wait "$SW" 2>/dev/null; SW=""; }
trap 'stop_tpm; rm -rf "$W"' EXIT
if [ -n "${1:-}" ]; then
	D=$(cd "$1" && pwd)
	L=$D/usr/lib/x86_64-linux-gnu
	export PATH=$D/usr/bin:$PATH:/usr/sbin:/sbin LD_LIBRARY_PATH=$L:$L/swtpm:$L/systemd
else
	export PATH=$PATH:/usr/sbin:/sbin
fi
for c in swtpm tpm2 tpm2_pcrextend systemd-cryptenroll clevis clevis-luks-bind jose cryptsetup python3; do
	command -v "$c" >/dev/null || { echo "SKIP: needs $c (see the top of $0)"; exit 2; }
done

# luks-token as it is, but its TPM is swtpm's socket instead of /dev/tpmrm0
cat >"$W/run.py" <<'EOF'
import importlib.machinery, importlib.util, socket, sys
path, port = sys.argv[1], int(sys.argv[2])
loader = importlib.machinery.SourceFileLoader('luks_token', path)
sys.dont_write_bytecode = True
m = importlib.util.module_from_spec(importlib.util.spec_from_loader('luks_token', loader))
loader.exec_module(m)
class SocketTpm(m.Tpm):
    def open(self):
        self.s = socket.create_connection(('127.0.0.1', port))
    def transfer(self, data):
        self.s.sendall(data)
        return self.s.recv(4096)
    def close(self):
        if hasattr(self, 's'):
            self.s.close()
if port:
    m.Tpm = SocketTpm
else:
    m.DEVICE = '/nonexistent/tpmrm0'
sys.argv = [path] + sys.argv[3:]
sys.exit(m.main())
EOF
PORT=$((20000 + RANDOM % 5000 * 2))   # (below the ports clients get: 32768 and up)
start_tpm() {   # start_tpm STATEDIR: a TPM that keeps its state there
	stop_tpm
	mkdir -p "$1"
	PORT=$((PORT + 2))
	swtpm socket --tpm2 --tpmstate dir="$1" --server type=tcp,port=$PORT,bindaddr=127.0.0.1 \
		--ctrl type=tcp,port=$((PORT + 1)),bindaddr=127.0.0.1 --flags not-need-init,startup-clear >"$W/swtpm.log" 2>&1 &
	SW=$!
	export TPM2TOOLS_TCTI="swtpm:host=127.0.0.1,port=$PORT"
	for _ in $(seq 50); do tpm2_pcrread sha256:7 >/dev/null 2>&1 && return 0; sleep 0.1; done
	echo "FAIL swtpm did not start: $(cat "$W/swtpm.log")"; exit 1
}
clean_tpm() { tpm2_flushcontext -t >/dev/null 2>&1; tpm2_flushcontext -l >/dev/null 2>&1; tpm2_flushcontext -s >/dev/null 2>&1; }
newvol() {   # newvol NAME: a LUKS2 image with the passphrase "pass NAME"
	truncate -s 20M "$W/$1"
	printf 'pass %s' "$1" >"$W/$1.pass"
	cryptsetup luksFormat --type luks2 --pbkdf pbkdf2 --pbkdf-force-iterations 1000 --batch-mode "$W/$1" "$W/$1.pass"
}
enroll() {   # enroll NAME ARGUMENTS: systemd-cryptenroll with the software TPM
	local n=$1; shift
	newvol "$n" && systemd-cryptenroll --unlock-key-file="$W/$n.pass" --tpm2-device="swtpm:host=127.0.0.1,port=$PORT" "$@" "$W/$n" \
		>"$W/enroll.log" 2>&1 || { bad "(systemd-cryptenroll $*: $(tail -3 "$W/enroll.log"))"; return 1; }
	clean_tpm
}
bind() {   # bind NAME CONFIG: clevis luks bind
	newvol "$1" && clevis luks bind -f -k "$W/$1.pass" -d "$W/$1" tpm2 "$2" >"$W/enroll.log" 2>&1 ||
		{ bad "(clevis luks bind $2: $(tail -3 "$W/enroll.log"))"; return 1; }
	clean_tpm
}
tok() { python3 -I "$W/run.py" "$TOKEN" "$PORT" "$@" >"$W/key" 2>"$W/why"; }   # luks-token's exit code
opens() { [ -s "$W/key" ] && ! cmp -s "$W/key" "$W/$1.pass" && cryptsetup open --test-passphrase --key-file=- "$W/$1" <"$W/key" 2>/dev/null; }
good() { [ "$2" = 0 ] && opens "$1" && ok "$3" || bad "$3 (exit code $2): $(cat "$W/why")"; }
none() {   # none RC WHY NAME: no key, this reason
	[ "$1" = 1 ] && [ ! -s "$W/key" ] && grep -q "$2" "$W/why" && ok "$3" || bad "$3 (exit code $1): $(cat "$W/why")"
}

start_tpm "$W/tpm1"
echo "== $(systemd-cryptenroll --version | head -n 1), $(swtpm --version | cut -d, -f1)"
enroll sd0 --tpm2-pcrs= && { tok "$W/sd0"; good sd0 $? "systemd's token without PCRs"; }
enroll sd7 --tpm2-pcrs=7 && { tok "$W/sd7"; good sd7 $? "systemd's token bound to PCR 7"; }
enroll sd027 --tpm2-pcrs=0+2+7 && { tok "$W/sd027"; good sd027 $? "systemd's token bound to PCRs 0, 2 and 7"; }
PIN="my pin 12"
if NEWPIN=$PIN enroll sdpin --tpm2-pcrs=7 --tpm2-with-pin=yes; then
	tok "$W/sdpin"; rc=$?
	[ "$rc" = 4 ] && [ ! -s "$W/key" ] && ok "systemd's token with a PIN: it asks for it" || bad "PIN asked for (exit code $rc): $(cat "$W/why")"
	printf 'wrong\n' | tok "$W/sdpin" --pin; none $? "did not take that PIN" "... a wrong PIN: says so"
	printf '%s\n' "$PIN" | tok "$W/sdpin" --pin; good sdpin $? "... the right PIN"
fi
if NEWPIN=$PIN enroll sddirect --tpm2-pcrs=7 --tpm2-with-pin=direct; then   # (as before systemd 262: PBKDF2, not Argon2id)
	cryptsetup luksDump --dump-json-metadata "$W/sddirect" | grep -q argon2id_memcost && bad "(its PIN isn't PBKDF2)"
	printf '%s\n' "$PIN" | tok "$W/sddirect" --pin; good sddirect $? "... a PIN stretched with PBKDF2"
fi
bind cl0 '{}' && { tok "$W/cl0"; good cl0 $? "Clevis' token without PCRs (its default)"; }
bind cl7 '{"pcr_bank":"sha256","pcr_ids":"7"}' && { tok "$W/cl7"; good cl7 $? "Clevis' token bound to PCR 7"; }
bind clrsa '{"key":"rsa","pcr_bank":"sha256","pcr_ids":"0,7"}' && { tok "$W/clrsa"; good clrsa $? "Clevis' token with an RSA key, PCRs 0 and 7"; }
bind clno '{}' && {
	python3 - "$W/clno" "$W/tang.json" <<'EOF'
import base64, json, subprocess, sys
h = base64.urlsafe_b64encode(json.dumps({"alg": "ECDH-ES", "enc": "A256GCM", "clevis": {"pin": "tang", "tang": {"url": "http://x"}}}).encode()).decode().rstrip('=')
json.dump({"type": "clevis", "keyslots": ["0"], "jwe": {"protected": h, "ciphertext": "", "iv": "", "tag": "", "encrypted_key": ""}}, open(sys.argv[2], 'w'))
EOF
	newvol tang && cryptsetup token import --json-file "$W/tang.json" "$W/tang" && { tok "$W/tang"; none $? "Tang server" "a Tang token: says it is not supported"; }
}
newvol junk && echo '{"type":"systemd-tpm2","keyslots":["0"],"tpm2-pcrs":[7],"tpm2-blob":"AAAA"}' |
	cryptsetup token import --json-file - "$W/junk" && { tok "$W/junk"; none $? "token is damaged" "a damaged token: says so"; }
left=$(for k in transient loaded-session saved-session; do tpm2_getcap "handles-$k"; done | grep -c 0x)
[ "$left" = 0 ] && ok "nothing left in the TPM" || bad "$left objects left in the TPM"

echo "== PCR 7 differs (another start than when the keys were made)"
tpm2_pcrextend "7:sha256=$(printf x | sha256sum | cut -d' ' -f1)"
tok "$W/sd7"; none $? "only when that system itself starts (bound to PCR 7)" "systemd's: no key, says why"
tok "$W/sdpin"; none $? "only when that system itself starts" "... with a PIN: not asked for in vain"
tok "$W/cl7"; none $? "only when that system itself starts (bound to PCR 7)" "Clevis': no key, says why"
tok "$W/sd0"; good sd0 $? "systemd's without PCRs still opens"
tok "$W/cl0"; good cl0 $? "Clevis' without PCRs still opens"

echo "== another TPM (the disk in another computer), no TPM"
start_tpm "$W/tpm2"
tok "$W/cl0"; none $? "not made with this TPM chip" "Clevis': says so"
tok "$W/sd0"; rc=$?; [ "$rc" = 1 ] && [ ! -s "$W/key" ] && [ -s "$W/why" ] && ok "systemd's: no key ($(cat "$W/why"))" || bad "systemd's, another TPM (exit code $rc)"
P2=$PORT; PORT=0; tok "$W/cl0"; none $? "no TPM chip was found" "no TPM: says so"; PORT=$P2

echo "== FIDO2 security keys (stand-ins for libfido2's programs)"
B=$W/standins; mkdir "$B" || exit 1
cat >"$B/fido2-token" <<'EOF'
#!/bin/sh
[ "$*" = -L ] || exit 1
cat "$KEYS"
EOF
cat >"$B/fido2-assert" <<'EOF'
#!/usr/bin/env python3
# "/dev/hidraw7" is the key it was made with
import base64, os, sys
sys.path.insert(0, os.environ['HERE'])
sys.dont_write_bytecode = True
from fido2_fake import Key
lines = sys.stdin.read().split('\n')
a = sys.argv[1:]
open(os.environ['ASKED'], 'w').write(' '.join(a))
if a[:2] != ['-G', '-h'] or lines[0] != base64.b64encode(bytes(32)).decode() or lines[1] != 'io.systemd.cryptsetup' or len(lines) != 5:
    sys.exit(2)
key = Key('one' if a[-1] == '/dev/hidraw7' else 'other', None)
cred = base64.b64decode(lines[2])
if cred != key.credential(lines[1], cred[:16]):
    sys.exit('fido2-assert: fido_dev_get_assert: FIDO_ERR_NO_CREDENTIALS')
print('\n'.join(lines[:2] + ['YXV0aA==', 'c2ln', base64.b64encode(key.secret(cred, 'pin=true' in a, base64.b64decode(lines[3]))).decode()]))
EOF
chmod 755 "$B/fido2-token" "$B/fido2-assert"
export HERE KEYS=$W/keys ASKED=$W/asked
OLDPATH=$PATH; PATH=$B:$PATH
for v in fido fidopin; do
	newvol $v
	python3 -B "$HERE/fido2_fake.py" --seed one --token $([ $v = fidopin ] && echo --with-pin) >"$W/t"
	sed -n 1p "$W/t" >"$W/t.json"; sed -n 2p "$W/t" | tr -d '\n' >"$W/t.key"
	cryptsetup luksAddKey --pbkdf pbkdf2 --pbkdf-force-iterations 1000 --key-file "$W/$v.pass" "$W/$v" "$W/t.key" &&
		cryptsetup token import --json-file "$W/t.json" "$W/$v" || bad "(making $v)"
done
printf '/dev/hidraw3: vendor=0x1, product=0x1 (A B)\n/dev/hidraw7: vendor=0x1, product=0x1 (A B)\n' >"$KEYS"
tok "$W/fido" --fido2; good fido $? "the second of two keys plugged in opens it"
[ "$(cat "$ASKED")" = "-G -h -t up=true /dev/hidraw7" ] && ok "... no PIN asked for" || bad "asked: $(cat "$ASKED")"
tok "$W/fidopin" --fido2; good fidopin $? "one made with the key's PIN"
grep -q "pin=true" "$ASKED" && ok "... the PIN is asked for" || bad "asked: $(cat "$ASKED")"
tok "$W/fido"; rc=$?; [ "$rc" = 1 ] && [ ! -s "$W/key" ] && ok "without --fido2 it isn't tried" || bad "without --fido2 (exit code $rc)"
sed -i /hidraw7/d "$KEYS"; tok "$W/fido" --fido2; none $? "another one than it was set up with" "another key: says so"
: >"$KEYS"; tok "$W/fido" --fido2; none $? "no security key is plugged in" "none plugged in: says so"
printf '/dev/hidraw7: x\n' >"$KEYS"
sed 's#"fido2-salt": "[^"]*"#"fido2-salt": "x\\ny"#; s/"keyslots": \["1"\]/"keyslots": ["0"]/' "$W/t.json" >"$W/t2.json"
newvol fidobad; cryptsetup token import --json-file "$W/t2.json" "$W/fidobad" || bad "(making fidobad)"
rm -f "$ASKED"; tok "$W/fidobad" --fido2; none $? "token is damaged" "a line break in the token: refused"
[ -e "$ASKED" ] && bad "... but the key was asked" || ok "... the key isn't asked"
PATH=$OLDPATH
if ! command -v fido2-token >/dev/null; then tok "$W/fido" --fido2; none $? "no program for security keys" "without libfido2: says so"; fi

echo
if [ "$FAILS" = 0 ]; then echo "== all passed"; else echo "== $FAILS failed"; fi
[ "$FAILS" = 0 ]
