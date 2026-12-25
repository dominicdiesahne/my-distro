"""Live-system tests: boots the build's kernel + initrd like the ISO does
(rdinit=), with a root shell on the serial line, and checks the 0.9.6 items
(so they don't break) and the 0.9.7 ones. Runs inside WSL; QEMU without KVM
takes a few minutes to boot.

    python3 tests/t_live.py [SHOTDIR] [BUILD]

Screenshots go to SHOTDIR (default /tmp/vm-live), BUILD is the build folder
(default ~/my-distro-build-hw)."""
import sys, time, os, re, base64
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from vm import VM

SHOTS = sys.argv[1] if len(sys.argv) > 1 else '/tmp/vm-live'
BUILD = sys.argv[2] if len(sys.argv) > 2 else os.path.expanduser('~/my-distro-build-hw')
O = BUILD + '/desktop-out/images'
os.makedirs(SHOTS, exist_ok=True)
results = []

def check(name, cmd, want=None, timeout=300):
    out = vm.run(cmd, timeout)
    body = VM.body(out)
    ok = (' 0' in out.splitlines()[-1]) if want is None else (want in body)
    results.append((name, ok, body.strip()[-400:]))
    print(('PASS ' if ok else 'FAIL ') + name + '\n    ' + body.strip()[-400:].replace('\n', '\n    '), flush=True)
    return body

def as_user(cmd):
    """a command in dominic's desktop session (its D-Bus, PipeWire, X)"""
    return ("su dominic -c 'export DISPLAY=:0 XDG_RUNTIME_DIR=/run/user/1000; "
            "export $(tr \"\\0\" \"\\n\" < /proc/$(pidof openbox | cut -d\" \" -f1)/environ | "
            "grep DBUS_SESSION_BUS_ADDRESS); " + cmd + "'")

# 1.10.0: the app permissions are root's (/var/lib/my-distro/permissions/USER,
# 0644), changed only through my-perms: "tighten" (only takes permissions
# away) needs nothing, "set" the user's password on its first line (root
# needs none and names the user: --user NAME). (No single quotes: as_user.)
PERMS = '/var/lib/my-distro/permissions/dominic'
def perms_add(line):
    """shell, as dominic: LINE added to his permissions (takes away only)"""
    return '{ grep -v "^#" %s 2>/dev/null; echo "%s"; } | my-perms tighten' % (PERMS, line)

def perms_del(prog):
    """shell, as dominic: PROG's line taken out (gives back: his password)"""
    return '{ echo dominic; grep -v "^#" %s 2>/dev/null | grep -v "^%s "; } | my-perms set' % (PERMS, prog)

def perms_put(lines):
    """shell, as root: dominic's permissions are LINES ("\\\\n" after each)"""
    return 'printf "\\n%s" | my-perms set --user dominic' % lines

def procs(text):
    """shell: P = the PIDs whose command line contains TEXT (the image's
    BusyBox has no pgrep or pkill)"""
    return ('P=; for d in /proc/[0-9]*; do case "$(tr "\\0" " " < $d/cmdline 2>/dev/null)" in '
            '*"%s"*) P="$P ${d#/proc/}";; esac; done; ' % text)

def chromium_procs():
    """shell: P = the PIDs of Chromium's processes (1.7.0: Chromium names
    itself after its real program, chromium.bin, the image's or an update's;
    or after the starter /usr/lib/chromium/chromium)"""
    return ('P=; for d in /proc/[0-9]*; do case "$(tr "\\0" " " < $d/cmdline 2>/dev/null)" in '
            '*"/usr/lib/chromium/chromium --"*|*"/chromium.bin --"*) P="$P ${d#/proc/}";; esac; done; ')

def kill_f(text):
    """shell: kill the processes whose command line contains TEXT (pkill -f)"""
    return procs(text) + '[ -n "$P" ] && kill $P; true'

# A sound card (Intel HD Audio, no sound out of QEMU) for PipeWire
vm = VM('live', ['-m', '3072', '-smp', '4', '-kernel', O + '/bzImage', '-initrd', O + '/rootfs.cpio.gz',
                 '-append', 'rdinit=/sbin/my-init initramfs_options=size=90% console=tty1 console=ttyS0,115200',
                 '-vga', 'std', '-device', 'qemu-xhci', '-device', 'usb-tablet', '-nic', 'user,model=e1000',
                 '-audiodev', 'none,id=snd0', '-device', 'intel-hda', '-device', 'hda-duplex,audiodev=snd0'])
t0 = time.time()
vm.expect(r'login: ', 1800)
print('login prompt after %d s' % (time.time() - t0), flush=True)
vm.send('root\n'); vm.expect('Password: ', 60); vm.send('root\n')
vm.expect(r'# ', 120)
vm.send('stty cols 200; export PS1="# "\n'); vm.expect(r'# ', 30)

check('version 1.19.0', 'cat /etc/my-distro/version', '1.19.0')
for _ in range(120):
    if 'my-setup' in vm.run('ps | grep -v grep | grep my-setup || true', 30): break
    time.sleep(10)
vm.shot(SHOTS + '/01-setup.png')

# --- 0.9.6 items (regressions) ---------------------------------------------------
check('crond runs under my-keepalive', 'ps | grep -v grep | grep "crond -f"', 'crond')
check('crontab as a user', "su dominic -c 'echo \"* * * * * date >> /tmp/cron-ok\" | crontab - && crontab -l'", 'cron-ok')
check('CJK and emoji fonts', "fc-list | grep -i -E 'emoji|zen ?hei' | cut -c1-90", 'Emoji')
check('S46power cpu line', 'cat /var/log/power.log', 'cpu:')
check('hibernation in kernel (no Secure Boot here)', 'cat /sys/power/state', 'disk')
check('core_pattern', 'cat /proc/sys/kernel/core_pattern', 'my-distro/crash')
# 1.9.0: with the dump mode (%d); processes their user may not read hand
# their core dump to it too (2), never to a file
check('core_pattern passes the dump mode, fs.suid_dumpable is 2',
      'echo "$(cat /proc/sys/kernel/core_pattern) DUMPABLE=$(cat /proc/sys/fs/suid_dumpable)"', '%e %d DUMPABLE=2')
CRASH = 'su dominic -c \'python3 -c "import os, signal; os.kill(os.getpid(), signal.SIGSEGV)"\''
vm.run(CRASH + '; sleep 15', 120)
check('crash report written', 'cat /var/crash/crashes.log', 'crashed')
check('gdb', 'gdb --version | head -1', 'GNU gdb')
check('strace', 'strace -c true 2>&1 | tail -2', 'total')
check('perf', 'perf stat -e task-clock true 2>&1 | grep -i -E "task-clock|seconds"', 'task-clock')
# (0.9.9: bwrap runs on the live system too; these used to pass even when
# it failed with "pivot_root: Invalid argument", so they want its output)
# (rootfs is its own parent in mountinfo; init's bind mount has rootfs above it)
check('live root is a mount (bwrap can pivot_root)',
      'awk \'$5 == "/" { print ($1 == $2 ? "rootfs" : "mount" "ed") }\' /proc/self/mountinfo', 'mounted')
check('my-sandbox hides home', "su dominic -c 'touch ~/secret.txt; my-sandbox ls -a /home/dominic && echo SANDBOX-RAN-$((2+3))'",
      'SANDBOX-RAN-5')  # not in the echoed command line, only in the output
out = vm.run("su dominic -c 'my-sandbox ls -a /home/dominic; echo RC=$?'", 120)
body = out.split('\n', 1)[1]
results.append(('sandbox: secret.txt not visible', 'secret.txt' not in body and 'RC=0' in body, out[-300:]))
print(results[-1][:2], out[-300:], flush=True)
check('yama ptrace_scope', 'sysctl kernel.yama.ptrace_scope', '= 1')
check('LSMs', 'cat /sys/kernel/security/lsm', 'lockdown')
check('lockdown off without Secure Boot', 'cat /sys/kernel/security/lockdown', '[none]')
check('auditd running', 'ps | grep -v grep | grep auditd', 'auditd')
check('mount.cifs and cifs module', 'modprobe cifs && lsmod | grep cifs', 'cifs')
check('German locale', 'python3 -c "import locale; print(locale.setlocale(locale.LC_ALL, \'de_DE.UTF-8\'))"', 'de_DE.UTF-8')
check('pdftotext', 'pdftotext -v 2>&1 | head -1', 'pdftotext')
check('firewall loaded', 'nft list chain inet my-firewall input | head -3', 'policy drop')

# --- 0.9.7 items that need no desktop ---------------------------------------------
# 3. Intel 3D
check('Mesa iris, crocus, i915 drivers', 'ls /usr/lib/dri/ | tr "\\n" " "', 'iris_dri.so')
check('crocus', 'ls /usr/lib/dri/crocus_dri.so /usr/lib/dri/i915_dri.so', 'crocus')
check('Vulkan anv', 'ls /usr/share/vulkan/icd.d/ | tr "\\n" " "', 'intel')
# 4. firmware updates
check('fwupdmgr', 'fwupdmgr --version 2>&1 | head -5', 'fwupd')
check('fwupd-efi', 'ls /usr/libexec/fwupd/efi/ 2>&1', 'fwupdx64.efi')
check('firmware helper: devices', '/usr/lib/my-distro/firmware devices 2>&1 | head -5; true')
check('firmware helper: LVFS check', '/usr/lib/my-distro/firmware check 2>&1 | head -5', '', timeout=600)
# 5. Secure Boot files
check('shim, MokManager, GRUB, certificate', 'ls -l /usr/lib/my-distro/efi/', 'grubx64.efi')
check('mokutil', 'mokutil --version 2>&1; mokutil --sb-state 2>&1 | head -2; true')
check('kernel lockdown in Secure Boot built in', 'zcat /proc/config.gz 2>/dev/null | grep LOCK_DOWN_IN_EFI; '
      'dmesg | grep -i -E "secure ?boot" | head -3; true')
check('my-secureboot status', 'my-secureboot status', 'secureboot =')
# 10. developer tools: Docker's kernel parts
check('overlayfs and cgroup2', 'grep -E "overlay|cgroup2" /proc/filesystems | tr "\\n" " "', 'overlay')
check('bridge, veth, nat', 'ip link add t0 type bridge && ip link add v0 type veth peer name v1 && '
      'ip link del t0 && ip link del v0 && echo NETOK', 'NETOK')
# 9. languages
for lang in ('de', 'fr', 'es', 'it', 'pl', 'ro', 'tr'):
    check('translation ' + lang, 'python3 -c "import gettext; t = gettext.translation(\'my-distro\', '
          '\'/usr/share/locale\', [\'%s\']); print(t.gettext(\'Sound\'), t.gettext(\'Settings\'))"' % lang, '')
for loc in ('fr_FR', 'es_ES', 'it_IT', 'pl_PL', 'ro_RO', 'tr_TR'):
    check('locale ' + loc, 'python3 -c "import locale; print(locale.setlocale(locale.LC_ALL, \'%s.UTF-8\'))"' % loc,
          loc)
# 12. video codecs
check('FFmpeg decoders', "ffmpeg -hide_banner -decoders 2>/dev/null | grep -E ' (h264|hevc|vp9|libdav1d|av1) ' | "
      "awk '{print $2}' | tr '\\n' ' '", 'libdav1d')
# in libva's driverdir: Intel's i965 and Mesa's (radeonsi, ...; since 1.1 with libglvnd)
check('VA-API drivers in libva\'s folder', 'ls /usr/lib/va/ | grep -E "drv_video" | tr "\\n" " "', 'radeonsi_drv_video')
check('VA-API: none left in /usr/lib/dri', 'echo DRI=$(ls /usr/lib/dri/ | grep -c drv_video)', 'DRI=0')

# --- 1.0.0 items that need no desktop or hardware ---------------------------------
# OpenVPN next to WireGuard
check('openvpn', 'openvpn --version | head -1', 'OpenVPN')
check('tun device can be made', 'modprobe tun; ip tuntap add dev tt0 mode tun && ip link del tt0 && echo TUNOK', 'TUNOK')
check('FFmpeg: ALSA input and AAC encoder', "ffmpeg -hide_banner -devices 2>&1 | grep -w alsa; "
      "ffmpeg -hide_banner -encoders 2>&1 | grep -w aac", 'aac')
OVPN = ('client\\ndev tun\\nremote vpn.example.com 1194\\nauth-user-pass\\nredirect-gateway\\n'
        'up /bin/evil\\nscript-security 2\\n<ca>\\n-----BEGIN CERTIFICATE-----\\nMIIB\\n-----END CERTIFICATE-----\\n</ca>\\n')
check('my-vpnctl imports an .ovpn (redirect-gateway gets def1)',
      "printf '" + OVPN + "' > /tmp/t.ovpn; su dominic -c 'my-vpnctl import-ovpn tt < /tmp/t.ovpn'; "
      "cat /etc/my-distro/vpn/tt.ovpn", 'redirect-gateway def1')
check('.ovpn: up and script-security are not kept',
      'grep -c -E "^(up|script-security)" /etc/my-distro/vpn/tt.ovpn; true', '0')
check('my-vpnctl: OpenVPN login is root-only', "printf 'me\\nsecret\\n' | su dominic -c 'my-vpnctl auth tt'; "
      "ls -l /etc/my-distro/vpn/tt.auth", '-rw-------')
check('my-vpnctl lists it as ovpn', "su dominic -c 'my-vpnctl list' | tr '\\t' ' '", 'tt ovpn')
check('my-vpnctl refuses a file reference',
      "printf 'client\\nremote a 1\\nca /etc/shadow\\n' | su dominic -c 'my-vpnctl import-ovpn bad'; "
      "ls /etc/my-distro/vpn/bad.ovpn 2>&1", 'No such file')
# 1.2.0: a private key with a password (my-vpnctl keypass -> openvpn --askpass).
# No server: with the right password openvpn gets as far as sending to it.
vm.run('cd /tmp && openssl req -x509 -newkey rsa:2048 -keyout k.pem -passout pass:right -out c.pem '
       '-subj /CN=t -days 2 2>/dev/null; { printf "client\\ndev tun\\nproto udp\\nremote 127.0.0.1 1194\\n'
       '<ca>\\n"; cat c.pem; printf "</ca>\\n<cert>\\n"; cat c.pem; printf "</cert>\\n<key>\\n"; cat k.pem; '
       'printf "</key>\\n"; } > tk.ovpn; cd /', 120)
check('my-vpnctl imports an encrypted private key',
      "su dominic -c 'my-vpnctl import-ovpn tk < /tmp/tk.ovpn' && echo ENC=$(grep -c ENCRYPTED /etc/my-distro/vpn/tk.ovpn)",
      'ENC=2')
check('my-vpnctl: key password is root-only', "printf 'wrong\\n' | su dominic -c 'my-vpnctl keypass tk'; "
      "ls -l /etc/my-distro/vpn/tk.pass", '-rw-------')
check('vpn: a wrong key password is reported', '/usr/lib/my-distro/vpn up tk', 'password of the private key',
      timeout=120)
vm.run("printf 'right\\n' | su dominic -c 'my-vpnctl keypass tk'", 30)
vm.run('/usr/lib/my-distro/vpn up tk; true', 120)           # no server: it gives up after 45 s
check('vpn: the right key password opens the key',
      'echo PW=$(grep -c -i -E "private key password|load private key" /run/my-vpn.last.log)', 'PW=0')
check('vpn: ... and openvpn tries the server', 'grep -o "link remote" /run/my-vpn.last.log | head -1',
      'link remote')
check('my-vpnctl remove takes the key password too',
      "su dominic -c 'my-vpnctl remove tk'; ls /etc/my-distro/vpn/tk.pass 2>&1", 'No such file')
check('vpn status: disconnected', "su dominic -c 'my-vpnctl status'", 'disconnected')
# VPN reconnect after a network change: nothing to do without a VPN
check('vpn reconnect without a VPN does nothing', '/usr/lib/my-distro/vpn reconnect; echo RC=$?', 'RC=0')
check('DHCP hook runs on a new lease', 'sh /usr/share/udhcpc/default.script.d/my-vpn bound; echo RC=$?', 'RC=0')
check('my-vpnctl removes it', "su dominic -c 'my-vpnctl remove tt'; ls /etc/my-distro/vpn/ | grep -c '^tt'; true", '0')
# 1.3.0: .p12 files. The VPN window runs "openssl pkcs12" with the password on
# its stdin (tried on the build machine with real files); here: the image's
# openssl, and old files with -legacy.
vm.run('mkdir -p /tmp/vt && cd /tmp/vt && '
       'openssl req -x509 -newkey rsa:2048 -nodes -keyout ca.key -out ca.crt -subj /CN=vtca -days 2 2>/dev/null && '
       'for n in s c; do openssl req -newkey rsa:2048 -nodes -keyout $n.key -out $n.csr -subj /CN=$n 2>/dev/null && '
       'openssl x509 -req -in $n.csr -CA ca.crt -CAkey ca.key -CAcreateserial -out $n.crt -days 2 2>/dev/null; done; '
       'openssl pkcs12 -export -legacy -in c.crt -inkey c.key -certfile ca.crt -out old.p12 -passout pass:pw; '
       'openssl pkcs12 -export -in c.crt -inkey c.key -certfile ca.crt -out new.p12 -passout pass:pw; ls; cd /', 300)
check('openssl reads a .p12 (password on stdin)',
      'echo pw | openssl pkcs12 -in /tmp/vt/new.p12 -passin stdin -nocerts -nodes 2>/dev/null | grep -c "BEGIN PRIVATE KEY"',
      '1')
check('openssl reads an old .p12 with -legacy',
      'echo pw | openssl pkcs12 -in /tmp/vt/old.p12 -passin stdin -nocerts -nodes -legacy 2>/dev/null | '
      'grep -c "BEGIN PRIVATE KEY"', '1')
check('openssl refuses a wrong .p12 password',
      'echo no | openssl pkcs12 -in /tmp/vt/new.p12 -passin stdin -nocerts -nodes >/dev/null 2>&1; echo RC=$?', 'RC=1')
# 1.3.0: tap VPNs, against an OpenVPN server in this VM: one that pushes the
# address, one that leaves it to DHCP (a few lines of Python answer on its side)
DHCPD = base64.b64encode(b'''import socket, struct, sys
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
s.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
s.setsockopt(socket.SOL_SOCKET, 25, sys.argv[1].encode() + b"\\0")
s.bind(("0.0.0.0", 67))
ip, me = socket.inet_aton("10.9.0.50"), socket.inet_aton("10.9.0.1")
while True:
    d, a = s.recvfrom(2048)
    if len(d) < 240 or d[0] != 1:
        continue
    o, i, mt = d[240:], 0, 0
    while i < len(o) and o[i] != 255:
        if o[i] == 0:
            i += 1
            continue
        if o[i] == 53:
            mt = o[i + 2]
        i += 2 + o[i + 1]
    if mt not in (1, 3):
        continue
    rt = 2 if mt == 1 else 5
    p = bytes([2, 1, 6, 0]) + d[4:8] + b"\\0\\0\\x80\\0" + b"\\0" * 4 + ip + me + b"\\0" * 4 + d[28:44]
    p += b"\\0" * 192 + b"\\x63\\x82\\x53\\x63" + bytes([53, 1, rt, 54, 4]) + me + bytes([51, 4])
    p += struct.pack("!I", 3600) + bytes([1, 4, 255, 255, 255, 0, 3, 4]) + me
    p += bytes([6, 4]) + socket.inet_aton("10.9.0.53") + bytes([255])
    s.sendto(p, ("255.255.255.255", 68))
    print("sent", rt, flush=True)
''').decode()
# (in pieces: the serial console's line buffer is about 4 KB)
vm.run('rm -f /tmp/vt/dhcpd.b64', 30)
for i in range(0, len(DHCPD), 600):
    vm.run('printf %s ' + DHCPD[i:i + 600] + ' >> /tmp/vt/dhcpd.b64', 30)
vm.run('base64 -d /tmp/vt/dhcpd.b64 > /tmp/vt/dhcpd.py; wc -l /tmp/vt/dhcpd.py', 60)
SRV = ('mode server\\ntls-server\\ndev tap9\\nproto udp4\\nlocal 127.0.0.1\\nport 11940\\n'
       'ca /tmp/vt/ca.crt\\ncert /tmp/vt/s.crt\\nkey /tmp/vt/s.key\\ndh none\\nkeepalive 5 30\\nverb 3\\n')

def vpn_server(extra):
    vm.run("kill $(cat /tmp/vt/srv.pid 2>/dev/null) 2>/dev/null; sleep 2; printf '" + SRV + extra + "' > /tmp/vt/srv.conf; "
           'openvpn --config /tmp/vt/srv.conf --daemon vt-server --writepid /tmp/vt/srv.pid --log /tmp/vt/srv.log; '
           'sleep 10; ip address add 10.9.0.1/24 dev tap9; ip link set tap9 up; ip -4 -o address show tap9', 90)

vm.run('cd /tmp/vt && { printf "client\\ndev tap\\nproto udp4\\nremote 127.0.0.1 11940\\nnobind\\n<ca>\\n"; cat ca.crt; '
       'printf "</ca>\\n<cert>\\n"; cat c.crt; printf "</cert>\\n<key>\\n"; cat c.key; printf "</key>\\n"; } > tap.ovpn; cd /',
       30)
check('my-vpnctl imports a tap VPN',
      "su dominic -c 'my-vpnctl import-ovpn tp < /tmp/vt/tap.ovpn'; grep -c '^dev tap' /etc/my-distro/vpn/tp.ovpn", '1')
vpn_server('server-bridge 10.9.0.1 255.255.255.0 10.9.0.10 10.9.0.20\\n')
check('vpn: a tap VPN connects (address pushed)', '/usr/lib/my-distro/vpn up tp; tail -3 /tmp/vt/srv.log',
      'Connected to tp', timeout=240)
check('vpn: ovpn0 is a tap device', 'ip -d link show ovpn0 | grep -o "tun type tap"', 'tun type tap')
check('vpn: the pushed address', 'ip -4 -o address show ovpn0', 'inet 10.9.0.1')
vm.run('/usr/lib/my-distro/vpn down', 60)
vpn_server('server-bridge\\n')                       # no address: the clients use DHCP
# (the server's side is in this VM too, behind this computer's firewall,
# which lets no DHCP requests in: open it for tap9, as on a real server.
# The client's udhcpc needs nothing: it reads the answers before the firewall)
vm.run('nft insert rule inet my-firewall input iifname tap9 accept; '
       '(python3 /tmp/vt/dhcpd.py tap9 >/tmp/vt/dhcpd.log 2>&1 &); sleep 3', 30)
check('vpn: a tap VPN connects (no address pushed)', '/usr/lib/my-distro/vpn up tp', 'Connected to tp', timeout=240)
time.sleep(30)
check('vpn: tap address by DHCP over the VPN', 'ip -4 -o address show ovpn0; tail -3 /tmp/vt/dhcpd.log', 'inet 10.9.0.50')
check('vpn: the lease\'s DNS server is used', 'cat /etc/resolv.conf', '10.9.0.53')
check('vpn: no default route through the tap VPN', 'echo DEF=$(ip route show default | grep -c ovpn0)', 'DEF=0')
vm.run('/usr/lib/my-distro/vpn down', 60)
check('vpn down: udhcpc stopped, DNS back',
      'echo UD=$(ps | grep -v grep | grep -c "udhcpc -i ovpn0") NS=$(grep -c 10.9.0.53 /etc/resolv.conf)', 'UD=0 NS=0')
vm.run("kill $(cat /tmp/vt/srv.pid); " + kill_f('dhcpd.py') + "; su dominic -c 'my-vpnctl remove tp'; true", 30)
# Wi-Fi with certificates (EAP-TLS): the files go to a root-only place
check('my-wificert saves a key root-only', "echo KEYDATA | su dominic -c 'my-wificert save 6162 key'; "
      "ls -l /etc/my-distro/wifi-certs/", '-rw-------')
check('my-wificert refuses a bad kind', "echo x | su dominic -c 'my-wificert save 6162 ../../x'; echo RC=$?", 'RC=1')
check('my-wificert removes them', "su dominic -c 'my-wificert remove 6162'; "
      "ls /etc/my-distro/wifi-certs/ | grep -c 6162; true", '0')
# wpa_supplicant takes the network block the Wi-Fi window writes for EAP-TLS
vm.run("printf '%s\\n' 'ctrl_interface=DIR=/run/wpa_supplicant' 'network={' ' ssid=\"corp\"' "
       "' key_mgmt=WPA-EAP WPA-EAP-SHA256' ' ieee80211w=1' ' eap=TLS' ' identity=\"me@corp.example\"' "
       "' ca_cert=\"/etc/my-distro/wifi-certs/636f7270-ca\"' "
       "' client_cert=\"/etc/my-distro/wifi-certs/636f7270-cert\"' "
       "' private_key=\"/etc/my-distro/wifi-certs/636f7270-key\"' ' private_key_passwd=\"pw\"' "
       "' domain_suffix_match=\"corp.example\"' '}' > /tmp/tls.conf", 30)
check('wpa_supplicant reads an EAP-TLS network block',
      'out=$(timeout 8 wpa_supplicant -dd -c /tmp/tls.conf -i eth0 -D wired 2>&1); '
      'echo "$out" | grep -q "Priority group" && ! echo "$out" | grep -q -E "failed to parse|Failed to read" '
      '&& echo PARSE-OK', 'PARSE-OK', timeout=60)

# --- the desktop ----------------------------------------------------------------
# 1.3.0: the login screen speaks for the screen reader while this file exists
vm.run('mkdir -p /var/lib/my-distro; touch /var/lib/my-distro/login-reader; '
       'echo skipped > /etc/my-distro/setup-done; killall my-setup; true', 60)
time.sleep(20)
vm.shot(SHOTS + '/02-login.png')
vm.keys('shift-tab'); time.sleep(3)            # to the user name: "User, dominic"
vm.keys('tab'); time.sleep(3)                  # back to the password
vm.type('dominic\n')                           # the password; the user is filled in
time.sleep(150)
vm.shot(SHOTS + '/03-desktop.png')
out = vm.run('cat /run/my-login/speech.log; echo END', 30)
body = VM.body(out)
said = [l.strip() for l in body.splitlines() if l.strip() and not l.startswith('END')]
results.append(('login screen speaks its fields (never the password)',
                any('Log in' in l for l in said) and any('User, dominic' in l for l in said) and
                not any(len(l) == 1 for l in said), body[-300:]))
print(('PASS ' if results[-1][1] else 'FAIL ') + results[-1][0] + '\n    ' + body[-300:], flush=True)
vm.run('rm -f /var/lib/my-distro/login-reader', 30)

# 0. OpenGL through libglvnd (1.1): libGL/libEGL hand the calls to Mesa
check('libglvnd and Mesa\'s vendor libraries', 'test -e /usr/lib/libGLdispatch.so.0 && test -e /usr/lib/libGLX_mesa.so.0 '
      '&& test -e /usr/lib/libEGL_mesa.so.0 && echo GLVND""OK', 'GLVNDOK')
check('OpenGL on the desktop (GLX)', as_user('glxinfo -B 2>&1 | grep -E "OpenGL (vendor|renderer|version)|Error"'),
      'vendor string: Mesa')
check('EGL', as_user('eglinfo -B 2>&1 | grep -m3 -E "EGL vendor|renderer|Error"'), 'Mesa')

# 1.18.0: the X server lets in only who has its cookie (login/xauth-file.h):
# login-screen started it with -auth /run/my-login/xauth-0 (root's, 0600),
# my-login gave the session the same cookie in ~/.Xauthority (dominic's,
# 0600, XAUTHORITY). Another account (xspy, made here) can't open :0 nor
# read either file; dominic can, and not without the cookie; root with the
# server's file; a sandboxed program (my-sandbox: the file in its /tmp).
# /etc/xopen-test.py DISPLAY says X=open or X=refused (in /etc: the
# sandbox sees /etc, not /tmp).
XOPEN_PY = '''import ctypes, sys
x = ctypes.CDLL("libX11.so.6")
x.XOpenDisplay.restype = ctypes.c_void_p; x.XOpenDisplay.argtypes = [ctypes.c_char_p]
print("X=open" if x.XOpenDisplay(sys.argv[1].encode()) else "X=refused")
'''
vm.run('printf %s ' + base64.b64encode(XOPEN_PY.encode()).decode() +
       ' | base64 -d > /etc/xopen-test.py; chmod 644 /etc/xopen-test.py', 30)
XSPY_ADD = 'adduser -D -s /bin/sh xspy >/dev/null 2>&1; true'
XSPY_DEL = 'deluser --remove-home xspy >/dev/null 2>&1; true'
vm.run(XSPY_ADD, 30)
XCOOKIE = 'xauth -f %s list | awk "{print \\$3}"'
check('(1.18.0) the X server :0 runs with -auth',
      'for p in $(pidof Xorg); do tr "\\0" " " </proc/$p/cmdline; echo; done', ':0 vt7 -auth /run/my-login/xauth-0 -nolisten tcp')
check('... its cookie file is root\'s, 0600', 'ls -ln /run/my-login/xauth-0 | awk "{print \\$1, \\$3, \\$4}"', '-rw------- 0 0')
check('... the session\'s ~/.Xauthority is dominic\'s, 0600', 'ls -ln /home/dominic/.Xauthority | awk "{print \\$1, \\$3}"',
      '-rw------- 1000')
check('... the session has XAUTHORITY', 'tr "\\0" "\\n" </proc/$(pidof openbox | cut -d" " -f1)/environ | grep ^XAUTHORITY=',
      'XAUTHORITY=/home/dominic/.Xauthority')
check('... the same cookie (16 bytes)', 'A=$(' + XCOOKIE % '/run/my-login/xauth-0' + '); B=$(' + XCOOKIE % '/home/dominic/.Xauthority' +
      '); [ "$A" = "$B" ] && [ ${#A} = 32 ] && echo SA""ME', 'SAME')
check('... another account (xspy) can\'t open :0', 'su xspy -c "python3 /etc/xopen-test.py :0" 2>&1', 'X=refused')
check('... nor read the cookie files', 'su xspy -c "A=read; B=read; head -c1 /run/my-login/xauth-0 >/dev/null 2>&1 || A=no; '
      'head -c1 /home/dominic/.Xauthority >/dev/null 2>&1 || B=no; echo SERVER=\\$A SESSION=\\$B"', 'SERVER=no SESSION=no')
check('... dominic can (his session\'s cookie)', as_user('python3 /etc/xopen-test.py :0'), 'X=open')
check('... but not without the cookie', as_user('XAUTHORITY=/nonexistent python3 /etc/xopen-test.py :0 2>&1'), 'X=refused')
check('... root with the server\'s file', 'XAUTHORITY=/run/my-login/xauth-0 python3 /etc/xopen-test.py :0', 'X=open')
check('... a program in my-sandbox (its own home folder)', as_user('my-sandbox python3 /etc/xopen-test.py :0 2>&1'), 'X=open')
vm.run(XSPY_DEL, 30)

# 1. PipeWire
check('XDG_RUNTIME_DIR made by my-login', 'ls -ld /run/user/1000', 'dominic')
# 1.4.0: the session in the user's own control group (limits for podman)
check('the desktop session runs in the user\'s control group',
      'cat /proc/$(pidof openbox | cut -d" " -f1)/cgroup; ls -l /sys/fs/cgroup/my-users/1000/containers/cgroup.procs',
      '0::/my-users/1000/session')
check('pipewire, wireplumber, pipewire-pulse run', 'ps | grep -v grep | grep -E "pipewire|wireplumber" | '
      'awk "{print \\$NF}" | sort -u | tr "\\n" " "', 'wireplumber')
check('wpctl status', as_user('wpctl status 2>&1 | head -30'), 'Audio')
check('sound helper lists outputs', as_user('/usr/lib/my-distro/sound list'), 'out\t')
check('my-volume through PipeWire', as_user('my-volume up; my-volume get'), '%')
check('ALSA default is PipeWire', as_user('aplay -L 2>/dev/null | head -5'), 'pipewire')
# 1.15.0: Intel SOF laptops (digital microphones). QEMU has no SOF DSP, so
# only what such a laptop needs is checked to be in the image: the modules
# (SOF, SoundWire, DMIC, machine drivers), the firmware and topology files
# and ALSA's UCM profiles. Real SOF hardware: not tested.
# Each check prints one line (check() compares within one line of output).
def mods(names):
    return ('echo $(for m in %s; do echo "$m=$(find /lib/modules -name "$m.ko*" | wc -l)"; done)' % names)
check('SOF modules (PCI, Tiger Lake, Meteor Lake, Lunar Lake, HDA)',
      mods('snd-sof snd-sof-pci snd-sof-pci-intel-tgl snd-sof-pci-intel-mtl snd-sof-pci-intel-lnl '
           'snd-sof-intel-hda-generic'),
      'snd-sof=1 snd-sof-pci=1 snd-sof-pci-intel-tgl=1 snd-sof-pci-intel-mtl=1 snd-sof-pci-intel-lnl=1 '
      'snd-sof-intel-hda-generic=1')
check('SoundWire, DMIC and the SOF machine drivers',
      mods('soundwire-bus soundwire-intel snd-soc-dmic snd-soc-skl_hda_dsp snd-soc-sof-sdw'),
      'soundwire-bus=1 soundwire-intel=1 snd-soc-dmic=1 snd-soc-skl_hda_dsp=1 snd-soc-sof-sdw=1')
check('SOF firmware and topology files (xz-compressed like all firmware)',
      'cd /lib/firmware/intel; echo FW $(for f in sof/sof-tgl.ri sof/sof-adl.ri sof-ipc4/mtl/sof-mtl.ri '
      'sof-ipc4/lnl/sof-lnl.ri sof-tplg/sof-hda-generic-2ch.tplg sof-ipc4-tplg/sof-hda-generic-2ch.tplg; do '
      '[ -s $f.xz ] && echo ok; done) $([ -e sof-ace-tplg ] && echo ace)',
      'FW ok ok ok ok ok ok ace')
check('SOF firmware: the xz data is intact, no .ldc debug files',
      'echo $(python3 -c "import lzma; d=lzma.open(\'/lib/firmware/intel/sof/sof-tgl.ri.xz\').read(); print(\'ri bytes\', len(d) > 100000)") '
      'ldc=$(find /lib/firmware/intel -name "*.ldc*" | wc -l)', 'ri bytes True ldc=0')
check('ALSA UCM profiles (alsa-ucm-conf) for HDA and SOF cards',
      'echo UCM $(for f in ucm.conf HDA/HDA.conf sof-soundwire/sof-soundwire.conf Intel/sof-hda-dsp/sof-hda-dsp.conf; do '
      '[ -e /usr/share/alsa/ucm2/$f ] && echo ok; done)',
      'UCM ok ok ok ok')
check('alsa-lib has UCM and PipeWire\'s ALSA plugin uses it',
      'echo "alsa=$(grep -q snd_use_case_mgr_open /usr/lib/libasound.so.2 && echo y) '
      'spa=$(grep -q snd_use_case_mgr_open /usr/lib/spa-0.2/alsa/libspa-alsa.so && echo y)"', 'alsa=y spa=y')
# 1.19.0: AMD laptops (ACP digital microphones) and the speaker amplifiers
# beside HD Audio. QEMU has neither: only that the image has what they need.
check('AMD ACP PCI drivers (Renoir, Yellow Carp, ACP 6.3/7, Raphael, legacy)',
      mods('snd-rn-pci-acp3x snd-pci-acp6x snd-pci-ps snd-rpl-pci-acp6x snd-acp-pci'),
      'snd-rn-pci-acp3x=1 snd-pci-acp6x=1 snd-pci-ps=1 snd-rpl-pci-acp6x=1 snd-acp-pci=1')
check('AMD ACP machine drivers (digital microphones, I2S, SoundWire)',
      mods('snd-acp3x-rn snd-soc-acp6x-mach snd-soc-ps-mach snd-acp-legacy-mach snd-acp-sdw-legacy-mach soundwire-amd'),
      'snd-acp3x-rn=1 snd-soc-acp6x-mach=1 snd-soc-ps-mach=1 snd-acp-legacy-mach=1 snd-acp-sdw-legacy-mach=1 soundwire-amd=1')
check('udev can load them (PCI and platform aliases)',
      'echo "pci=$(grep -c "v00001022d000015E2.* snd_" /lib/modules/*/modules.alias) '
      'mic=$(grep -c -E "^alias platform:(acp_pdm_mach|acp_yc_mach|acp_ps_mach|acp-pdm-mach) " /lib/modules/*/modules.alias)"',
      'pci=5 mic=4')
check('speaker amplifier drivers (Cirrus, TI) and AMD SPI',
      mods('serial-multi-instantiate snd-hda-scodec-cs35l41-i2c snd-hda-scodec-cs35l41-spi '
           'snd-hda-scodec-cs35l56-i2c snd-hda-scodec-tas2781-i2c spi-amd'),
      'serial-multi-instantiate=1 snd-hda-scodec-cs35l41-i2c=1 snd-hda-scodec-cs35l41-spi=1 '
      'snd-hda-scodec-cs35l56-i2c=1 snd-hda-scodec-tas2781-i2c=1 spi-amd=1')
check('amplifier firmware, its links followed',
      'cd /lib/firmware; echo AMP $(for f in cirrus/cs35l41-dsp1-spk-prot.wmfw cirrus/cs35l41-dsp1-spk-prot.bin '
      'TAS2XXX3870.bin TAS2XXX0C94.bin realtek/rt1320/rt1320-patch-code-vc.bin; do [ -s $f.xz ] && echo ok; done) '
      'broken=$(find -L cirrus ti TAS* -type l | wc -l)', 'AMP ok ok ok ok ok broken=0')
check('ALSA UCM profiles for AMD ACP cards',
      'cd /usr/share/alsa/ucm2; echo UCM $(for f in HDA/HiFi-acp.conf conf.d/acp/acp.conf conf.d/acp6x/acp6x.conf '
      'conf.d/acp63/acp63.conf conf.d/acp-pdm-mach/acp-pdm-mach.conf conf.d/amd-soundwire/amd-soundwire.conf; do '
      '[ -s $f ] && echo ok; done)', 'UCM ok ok ok ok ok ok')
check('legacy HD Audio stays the driver of QEMU\'s sound card (snd_intel_dspcfg)',
      'basename $(readlink /sys/class/sound/card0/device/driver)', 'snd_hda_intel')
vm.run(as_user('(speaker-test -t sine >/dev/null 2>&1 &) ; sleep 3; my-sound >/dev/null 2>&1 &'), 60)
time.sleep(30)
vm.shot(SHOTS + '/04-sound-window.png')
check('a playing program in the list', as_user('/usr/lib/my-distro/sound list'), 'app\t')
vm.run('killall my-sound speaker-test; true', 30)
# 1.0.0: a screen recording has the sound that plays (QEMU's sound card is a
# null device, but PipeWire still runs its monitor, so there is an audio stream)
vm.run(as_user('(speaker-test -t sine >/dev/null 2>&1 &); sleep 2; my-record'), 60)
time.sleep(8)
vm.run(as_user('my-record'), 60)           # stops it
time.sleep(4)
vm.run('killall speaker-test; true', 30)
check('my-record file has video and AAC audio',
      as_user('f=$(ls -t ~/Videos/*.mp4 | head -1); ffmpeg -hide_banner -i "$f" 2>&1 | grep -E "Stream"'),
      'Audio: aac')
check('my-record log shows the sound input', 'grep -c "Input #1, alsa" /tmp/my-record-1000.log; true', '1')
# 1.2.0: the microphone, alone and mixed with the PC sound. QEMU has no
# microphone that sends anything: a virtual one (a null source) stands in
# and becomes the default.
vm.run(as_user('pw-cli create-node adapter "{ factory.name=support.null-audio-sink node.name=test-mic '
               'node.description=test-mic media.class=Audio/Source/Virtual object.linger=true '
               'audio.position=[FL FR] }" >/dev/null; sleep 2; '
               'wpctl set-default $(wpctl status | sed -n "s/^[^0-9]*\\([0-9][0-9]*\\)\\. test-mic.*/\\1/p" | head -n 1)'),
       60)
check('the virtual microphone is the default', as_user('wpctl inspect @DEFAULT_AUDIO_SOURCE@ | grep node.name'),
      'test-mic')
vm.run(as_user('my-record --sound mic'), 60)
time.sleep(6)
vm.run(as_user('my-record'), 60)
time.sleep(4)
check('my-record --sound mic: video with AAC audio',
      as_user('f=$(ls -t ~/Videos/*.mp4 | head -1); ffmpeg -hide_banner -i "$f" 2>&1 | grep -E "Stream"'),
      'Audio: aac')
vm.run(as_user('(speaker-test -t sine >/dev/null 2>&1 &); sleep 2; my-record --sound both'), 60)
time.sleep(5)
# while it records: one stream on the microphone, one on the output's monitor
check('my-record --sound both: the microphone is linked',
      as_user('pw-link -l | grep -A1 "^test-mic:capture_FL"'), '|->')
check('my-record --sound both: the PC sound (monitor) is linked',
      as_user('pw-link -l | grep -A1 ":monitor_FL"'), '|->')
time.sleep(3)
vm.run(as_user('my-record'), 60)
time.sleep(4)
vm.run('killall speaker-test; true', 30)
check('my-record --sound both: two sound inputs',
      'echo IN=$(grep -c -E "Input #[12], alsa" /tmp/my-record-1000.log)', 'IN=2')
check('my-record --sound both: the microphone by its serial',
      'grep -o "pipewire:NODE=[0-9]*" /tmp/my-record-1000.log | head -1', 'pipewire:NODE=')
check('my-record --sound both: one mixed AAC track',
      as_user('f=$(ls -t ~/Videos/*.mp4 | head -1); echo TRACKS=$(ffmpeg -hide_banner -i "$f" 2>&1 | grep -c "Audio: aac")'),
      'TRACKS=1')
# 6. screen reader
vm.run(as_user('MY_READER_LOG=/tmp/reader.log my-reader --toggle'), 60)
time.sleep(15)
check('my-reader runs', 'ps | grep -v grep | grep my-reader', 'my-reader')
check('AT-SPI registry runs', 'ps | grep -v grep | grep -E "at-spi" | head -3', 'at-spi')
vm.run(as_user('my-settings --page access >/dev/null 2>&1 &'), 30)
time.sleep(40)
vm.keys('tab'); time.sleep(3); vm.keys('tab'); time.sleep(5)
vm.shot(SHOTS + '/05-settings-access.png')
check('reader spoke the window and the focus', 'cat /tmp/reader.log', 'Settings')
vm.keys('meta_l'); time.sleep(8); vm.keys('down'); time.sleep(3); vm.keys('down'); time.sleep(3)
vm.shot(SHOTS + '/06-startmenu.png')
vm.keys('esc')
check('reader spoke the Start menu', 'tail -3 /tmp/reader.log', '')
vm.run('killall my-settings; true', 30)
# 1.3.0: the lock screen speaks while the reader is on
vm.run(as_user('MY_READER_LOG=/tmp/lock.log my-lock --background'), 60)
time.sleep(10)
vm.type('wrong\n'); time.sleep(10)
vm.shot(SHOTS + '/05b-lock.png')
for _ in range(3):                             # unlock (the next tests need the keyboard)
    vm.type('dominic\n'); time.sleep(10)
    if 'LOCKED' not in vm.run('ps | grep -v grep | grep -q "my-lock --background" && echo LOCK""ED; true', 30):
        break
check('lock screen spoke "Screen locked" and "Wrong password"', 'cat /tmp/lock.log', 'Wrong password')
check('... and "Screen locked"', 'cat /tmp/lock.log', 'Screen locked')
check('unlocked again', 'echo N=$(ps | grep -v grep | grep -c "my-lock --background")', 'N=0')
# 1.3.0: a window that runs as root (Disks, through my-admin) is read too
vm.run('rm -f /tmp/reader.log', 30)               # (root can't write the user's file in /tmp)
vm.run(as_user('echo root | my-admin --disks >/dev/null 2>&1 &'), 180)
time.sleep(60)
vm.keys('tab'); time.sleep(4); vm.keys('tab'); time.sleep(6)
vm.shot(SHOTS + '/05c-disks-as-root.png')
check('root window without NO_AT_BRIDGE while the reader runs',
      'p=$(pidof my-disks | cut -d" " -f1); [ -n "$p" ] && '
      'echo NAB=$(tr "\\0" "\\n" < /proc/$p/environ | grep -c NO_AT_BRIDGE) UID=$(awk "/^Uid:/{print \\$2}" /proc/$p/status)', 'NAB=0 UID=0')
out = vm.run('cat /tmp/reader.log; echo FOCUS=$(grep -v -c Disks /tmp/reader.log)', 30)
n = re.findall(r'FOCUS=(\d+)', out)              # (the echoed command has "FOCUS=$(")
results.append(('reader spoke the focus in the root window (more than its title)',
                bool(n) and int(n[-1]) > 0, out[-300:]))
print(('PASS ' if results[-1][1] else 'FAIL ') + results[-1][0], out[-300:], flush=True)
vm.run('killall my-disks; true', 30)
# 1.4.0: terminals: the xterm wrapper runs the shell through my-term while the
# reader runs, which hands the output to it (only letters typed: the VM's
# keyboard layout is German)
vm.run('rm -f /tmp/reader.log', 30)
vm.run(as_user('MY_READER_LOG=/tmp/reader.log my-reader --stop; MY_READER_LOG=/tmp/reader.log my-reader --toggle'), 60)
time.sleep(10)
vm.run(as_user('xterm -geometry 80x20+300+200 >/dev/null 2>&1 &'), 30)
time.sleep(15)
check('xterm runs the shell through my-term while the reader is on', 'ps | grep -v grep | grep my-term', 'my-term')
vm.type('echo readable terminal\n'); time.sleep(10)
vm.shot(SHOTS + '/05d-terminal-reader.png')
check('reader spoke what the terminal wrote', 'cat /tmp/reader.log', 'readable terminal')
# 1.5.0: review keys (my-term keeps them from the shell) ...
vm.type('echo second line\n'); time.sleep(6)
# (the reader log's line count now; vm.run's output ends with an END line
# and the exit code, so look for the number itself)
def mark():
    m = re.search(r'MARK=(\d+)', vm.run('echo MARK=$(wc -l < /tmp/reader.log)', 30))
    return m.group(1) if m else '0'
def said_since(m):
    return 'tail -n +%d /tmp/reader.log' % (int(m) + 1)
m = mark(); vm.keys('ctrl-shift-up'); time.sleep(4)
check('Ctrl+Shift+Up reads the line above the prompt', said_since(m), 'second line')
m = mark(); vm.keys('ctrl-shift-up'); time.sleep(4)
check('... and the one above that', said_since(m), 'echo second line')
m = mark(); vm.keys('ctrl-shift-home'); time.sleep(4)
check('Ctrl+Shift+Home reads the whole screen', said_since(m), 'readable terminal')
for _ in range(25):
    vm.keys('ctrl-shift-down')
time.sleep(4); m = mark(); vm.keys('ctrl-shift-down'); time.sleep(4)
check('an empty line is said as "blank"', said_since(m), 'blank')
# 1.13.0: caret keys on the command line (BusyBox ash's line editing): once
# the echo is quiet my-term reads its copy of the screen, as the reader does
# in text fields (only what was said since M, on one line: "S=e/")
def said_line(m):
    return 'echo S=$(tail -n +%d /tmp/reader.log | tr "\\n" "/")' % (int(m) + 1)
m = mark(); vm.keys('up'); time.sleep(4)
check('command line: Up says the command from the history, once, without the prompt',
      said_line(m), 'S=echo second line/')
vm.keys('ctrl-u'); time.sleep(2)
vm.type('echo hello world'); time.sleep(4)
m = mark(); vm.keys('home'); time.sleep(4)
check('command line: Home says the character at the cursor', said_line(m), 'S=e/')
m = mark(); vm.keys('right'); time.sleep(4)
check('command line: Right says the character now at the cursor', said_line(m), 'S=c/')
m = mark(); vm.keys('end'); time.sleep(4)
check('command line: End says "blank"', said_line(m), 'S=blank/')
m = mark(); vm.keys('ctrl-left'); time.sleep(4)
check('command line: Ctrl+Left says the word moved over', said_line(m), 'S=world/')
vm.keys('ctrl-left'); time.sleep(3)
m = mark(); vm.keys('left'); time.sleep(4)
check('command line: Left onto a space says "space"', said_line(m), 'S=space/')
vm.keys('right'); time.sleep(3)
m = mark(); vm.keys('ctrl-right'); time.sleep(4)
check('command line: Ctrl+Right says the word moved over', said_line(m), 'S=hello/')
vm.keys('end'); time.sleep(3)
m = mark(); vm.keys('backspace'); time.sleep(4)
check('command line: Backspace says the character it deleted', said_line(m), 'S=d/')
vm.keys('left'); time.sleep(2); vm.keys('left'); time.sleep(3)
m = mark(); vm.keys('delete'); time.sleep(4)
check('command line: Delete says the character now at the cursor', said_line(m), 'S=l/')
m = mark(); vm.keys('ctrl-shift-end'); time.sleep(4)
check('... and the line on the screen is that (Ctrl+Shift+End)', said_line(m), 'echo hello wol/')
vm.keys('ctrl-u'); time.sleep(2)
# 1.14.0: the shell marks its prompt (OSC 133, /etc/profile.d/prompt.sh), so my-term
# knows where the command line starts even after Ctrl+L (before: the whole row)
check('the xterm shell\'s prompt has the OSC 133 markers',
      'grep -q "133;B" /etc/profile.d/prompt.sh')
vm.keys('ctrl-c'); time.sleep(3)
vm.keys('ctrl-l'); time.sleep(3)
m = mark(); vm.keys('up'); time.sleep(4)
check('after Ctrl+L Up says only the command, not the prompt',
      said_line(m), 'S=echo second line/')
vm.keys('ctrl-a'); time.sleep(3)
m = mark(); vm.keys('right'); time.sleep(4)
check('... and Right says the character at the cursor (the prompt width is right)', said_line(m), 'S=c/')
vm.keys('end'); time.sleep(1); vm.keys('ctrl-u'); time.sleep(2)   # (End first: Ctrl+U clears only what is before the cursor)
# 1.15.0: the marks also around a prompt of the user's own: BusyBox ash reads
# ENV (prompt.sh sets it) after ~/.profile, bash /etc/bash.bashrc, zsh /etc/zshrc
check('the prompt-marks files are there (ash ENV, bash, zsh)',
      '[ -f /usr/lib/my-distro/prompt-marks.sh ] && [ -f /usr/lib/my-distro/prompt-marks.bash ] && '
      'grep -q prompt-marks.bash /etc/bash.bashrc && grep -q 133 /etc/zshrc')
check('a login shell sets ENV to the marks file', 'su dominic -l -c "echo E=\\$ENV"',
      'E=/usr/lib/my-distro/prompt-marks.sh')
# (a shell whose PS1 is the user's own, without marks: "sh ownsh" runs one;
# letters only, the VM's layout is German)
vm.run("printf 'PS1=\"own> \" exec sh -i\\n' > /home/dominic/ownsh; chown dominic /home/dominic/ownsh", 30)
vm.type('cd\n'); time.sleep(2)
vm.type('sh ownsh\n'); time.sleep(4)
vm.type('echo own shell\n'); time.sleep(4)
vm.keys('ctrl-l'); time.sleep(3)
m = mark(); vm.keys('up'); time.sleep(4)
check('a PS1 of the user\'s own in ash: after Ctrl+L Up says only the command (ENV put the marks in)',
      said_line(m), 'S=echo own shell/')
vm.keys('ctrl-u'); time.sleep(2)
vm.type('exit\n'); time.sleep(3)
if 'HAVE' + 'BASH' in vm.run('[ -x /bin/bash ] && echo HAVE""BASH; true', 30):
    # bash (a package): a PS1 of the user's own in ~/.bashrc, a bash that
    # isn't a login shell: /etc/bash.bashrc's PROMPT_COMMAND puts the marks in
    vm.run("printf 'PS1=\"own bash> \"\\n' > /home/dominic/.bashrc; chown dominic /home/dominic/.bashrc", 30)
    vm.type('bash\n'); time.sleep(4)
    vm.type('echo own bash\n'); time.sleep(4)
    vm.keys('ctrl-l'); time.sleep(3)
    m = mark(); vm.keys('up'); time.sleep(4)
    check('a PS1 of the user\'s own in ~/.bashrc: after Ctrl+L Up says only the command',
          said_line(m), 'S=echo own bash/')
    vm.keys('ctrl-u'); time.sleep(2)
    vm.type('exit\n'); time.sleep(3)
    vm.run('rm -f /home/dominic/.bashrc', 30)
else:
    print('SKIP bash with a PS1 of its own (bash is a package, not in this image)', flush=True)
vm.run('rm -f /home/dominic/ownsh', 30)
# 1.15.0: a click in the terminal reads the line clicked, a double click the
# word, a drag what it selected (my-reader hands the pointer to my-term's fifo
# /run/user/1000/my-term.WINDOWID). The clicks through XTEST, into the cells
# of xterm's text window (80 x 20, a border of 2: /tmp/termclick.py)
TERMCLICK_TOOL = '''#!/usr/bin/python3
# termclick.py COL ROW [N [COL2 ROW2]]: N clicks (1) at the cell COL, ROW of
# the xterm that runs my-term (its window: my-term's fifo), the last one let
# go at COL2, ROW2 (a drag). (1.16.0) BUTTON=n another button (3: the right
# one, 4 / 5: the wheel), L=pixels a scroll bar on the left, B=pixels
# another internalBorder (2)
import ctypes, glob, os, sys, time
btn, L, B = int(os.environ.get("BUTTON", "1")), int(os.environ.get("L", "0")), int(os.environ.get("B", "2"))
a = [int(v) for v in sys.argv[1:]]
col, row, n = a[0], a[1], a[2] if len(a) > 2 else 1
end = (a[3], a[4]) if len(a) > 4 else (col, row)
wid = int(glob.glob("/run/user/1000/my-term.*")[0].rsplit(".", 1)[1])
P, U, I = ctypes.c_void_p, ctypes.c_ulong, ctypes.c_int
x = ctypes.CDLL("libX11.so.6"); xt = ctypes.CDLL("libXtst.so.6")
x.XOpenDisplay.restype = P; x.XOpenDisplay.argtypes = [ctypes.c_char_p]
x.XDefaultRootWindow.restype = U; x.XDefaultRootWindow.argtypes = [P]
x.XQueryTree.argtypes = [P, U, ctypes.POINTER(U), ctypes.POINTER(U), ctypes.POINTER(ctypes.POINTER(U)), ctypes.POINTER(ctypes.c_uint)]
x.XGetGeometry.argtypes = [P, U, ctypes.POINTER(U), ctypes.POINTER(I), ctypes.POINTER(I), ctypes.POINTER(ctypes.c_uint),
                           ctypes.POINTER(ctypes.c_uint), ctypes.POINTER(ctypes.c_uint), ctypes.POINTER(ctypes.c_uint)]
x.XTranslateCoordinates.argtypes = [P, U, U, I, I, ctypes.POINTER(I), ctypes.POINTER(I), ctypes.POINTER(U)]
x.XSync.argtypes = [P, I]
xt.XTestFakeMotionEvent.argtypes = [P, I, I, I, U]
xt.XTestFakeButtonEvent.argtypes = [P, ctypes.c_uint, I, U]
dpy = x.XOpenDisplay(None)
root = x.XDefaultRootWindow(dpy)
def size(w):
    r, gx, gy, ww, wh, bw, d = U(), I(), I(), ctypes.c_uint(), ctypes.c_uint(), ctypes.c_uint(), ctypes.c_uint()
    x.XGetGeometry(dpy, w, ctypes.byref(r), ctypes.byref(gx), ctypes.byref(gy), ctypes.byref(ww), ctypes.byref(wh),
                   ctypes.byref(bw), ctypes.byref(d))
    return ww.value, wh.value
# the text window: the largest child of WINDOWID (xterm's vt100), else itself
r, p, kids, nk = U(), U(), ctypes.POINTER(U)(), ctypes.c_uint()
x.XQueryTree(dpy, wid, ctypes.byref(r), ctypes.byref(p), ctypes.byref(kids), ctypes.byref(nk))
win = max([kids[i] for i in range(nk.value)] or [wid], key=lambda k: size(k)[0] * size(k)[1])
w, h = size(win)
ox, oy, c = I(), I(), U()
x.XTranslateCoordinates(dpy, win, root, 0, 0, ctypes.byref(ox), ctypes.byref(oy), ctypes.byref(c))
fw, fh = (w - L - 2 * B) // 80, (h - 2 * B) // 20
def at(cc, rr):
    xt.XTestFakeMotionEvent(dpy, -1, ox.value + L + B + cc * fw + fw // 2, oy.value + B + rr * fh + fh // 2, 0)
    x.XSync(dpy, 0); time.sleep(0.1)
at(col, row)
for i in range(n):
    xt.XTestFakeButtonEvent(dpy, btn, 1, 0); x.XSync(dpy, 0); time.sleep(0.05)
    if i == n - 1 and end != (col, row):
        for k in range(1, 6):
            at(col + (end[0] - col) * k // 5, row + (end[1] - row) * k // 5)
    xt.XTestFakeButtonEvent(dpy, btn, 0, 0); x.XSync(dpy, 0); time.sleep(0.05)
print("CLICKED %d %d in %dx%d (cells %dx%d)" % (col, row, w, h, fw, fh))
'''
b64 = base64.b64encode(TERMCLICK_TOOL.encode()).decode()
vm.run('rm -f /tmp/tool.b64', 30)
for i in range(0, len(b64), 600):
    vm.run('printf %s ' + b64[i:i + 600] + ' >> /tmp/tool.b64', 30)
vm.run('base64 -d /tmp/tool.b64 > /tmp/termclick.py; chmod 755 /tmp/termclick.py', 30)
check('my-term made the click fifo for its window', 'ls /run/user/1000/', 'my-term.')
vm.type('clear\n'); time.sleep(3)
vm.type('echo alpha beta gamma\n'); time.sleep(4)   # (row 0: the command, row 1: its output)
def term_click(args, name, env=''):
    m = mark()
    check(name + ' (the click)', as_user(env + 'python3 /tmp/termclick.py ' + args), 'CLICKED')
    time.sleep(4)
    return m
m = term_click('3 1', 'terminal: a click on a line')
check('... reads the line clicked', said_line(m), 'S=alpha beta gamma/')
m = term_click('7 1 2', 'terminal: a double click on a word')
check('... says the word, selected', said_line(m), 'S=beta selected/')
m = term_click('0 1 1 4 1', 'terminal: a drag over a word')
check('... says what it selected', said_line(m), 'S=alpha selected/')
m = term_click('2 1 3', 'terminal: a triple click')
check('... says the line, selected', said_line(m), 'S=alpha beta gamma selected/')
m = mark(); vm.keys('ctrl-shift-end'); time.sleep(4)
check('... the shell\'s cursor stayed on the command line (Ctrl+Shift+End: the prompt)',
      said_line(m), 'S=dominic@')
vm.shot(SHOTS + '/05f-terminal-click.png')
# (1.16.0) terminal reading: the right button, xterm's scrollback (the wheel,
# Shift+Page Up), xterm's charClass from xrdb; the prompt without marks
# found by my-term (ash: a PS1 set at the prompt), bash's DEBUG trap, ash
# with an ENV of the user's own
m = term_click('7 1 2', '(1.16.0) terminal: a double click on beta')
m = term_click('16 1', '(1.16.0) terminal: the right button at gamma', env='BUTTON=3 ')
check('(1.16.0) ... the right button extends the selection by words', said_line(m), 'S=beta gamma selected/')
vm.type('clear\n'); time.sleep(3)
vm.type('seq 1 60\n'); time.sleep(5)    # (20 rows: row 0 shows 42, the prompt is on row 19)
m = term_click('0 0', '(1.16.0) terminal: a click at the top, at the bottom of the scrollback')
check('(1.16.0) ... reads the screen\'s line', said_line(m), 'S=42/')
term_click('5 5', '(1.16.0) terminal: the wheel up (5 lines)', env='BUTTON=4 ')
m = term_click('0 0', '(1.16.0) terminal: a click at the top, scrolled back')
check('(1.16.0) ... reads the line xterm shows there, from the scrollback', said_line(m), 'S=37/')
vm.keys('shift-pgup'); time.sleep(3)
m = term_click('0 0', '(1.16.0) terminal: a click after Shift+Page Up (half a screen)')
check('(1.16.0) ... reads the line 10 further back', said_line(m), 'S=27/')
vm.type('\n'); time.sleep(3)
m = term_click('0 0', '(1.16.0) terminal: a click after output (xterm is at the bottom again)')
check('(1.16.0) ... reads the screen\'s line again', said_line(m), 'S=43/')
vm.run("printf 'path/to-file end\\n' > /home/dominic/cctest; chown dominic /home/dominic/cctest; "
       "printf 'XTerm*charClass: 45-47:48\\n' > /tmp/cc.xres; chmod 644 /tmp/cc.xres", 30)
vm.run(as_user('xrdb -query > /tmp/xres.saved; xrdb -nocpp -merge /tmp/cc.xres'), 30)
vm.type('cd\n'); time.sleep(2)           # (before clear: its prompt would be row 1 then)
vm.type('clear\n'); time.sleep(3)
vm.type('cat cctest\n'); time.sleep(4)   # (row 0: the command, row 1: path/to-file end)
m = term_click('5 1 2', '(1.16.0) terminal: a double click with charClass 45-47:48 set by xrdb')
check('(1.16.0) ... the word by that class (- . / in words)', said_line(m), 'S=path/to-file selected/')
vm.run(as_user('xrdb -nocpp -load /tmp/xres.saved'), 30)   # (as it was)
vm.run('rm -f /home/dominic/cctest /tmp/cc.xres /tmp/xres.saved', 30)
check('(1.16.0) bash: the DEBUG trap that puts the marks back is set',
      'if [ -x /bin/bash ]; then TERM=xterm bash -i -c "trap -p DEBUG" 2>/dev/null; else echo __my_prompt_marks_trap; fi',
      '__my_prompt_marks_trap')
check('(1.16.0) ash: an ENV of the user\'s own set before the login shell is kept and read',
      "printf 'UENV=yes\\n' > /tmp/uenv; echo 'echo G=$UENV E=$ENV' | "
      "env -i TERM=xterm HOME=/tmp PATH=/bin:/usr/bin ENV=/tmp/uenv sh -l -i 2>&1; rm -f /tmp/uenv",
      'G=yes E=/usr/lib/my-distro/prompt-marks.sh')
# (a PS1 set at the prompt in ash: ". late" in a child shell; no marks then)
vm.run("printf \"PS1='late> '\\n\" > /home/dominic/late; chown dominic /home/dominic/late", 30)
vm.type('sh\n'); time.sleep(3)
vm.type('. late\n'); time.sleep(3)
vm.type('echo late shell\n'); time.sleep(4)
vm.keys('ctrl-l'); time.sleep(3)
m = mark(); vm.keys('up'); time.sleep(4)
check('(1.16.0) ash: a PS1 set at the prompt (no marks): after Ctrl+L Up says only the command (my-term found the prompt)',
      said_line(m), 'S=echo late shell/')
vm.keys('end'); time.sleep(1); vm.keys('ctrl-u'); time.sleep(2)
vm.type('exit\n'); time.sleep(3)
vm.run('rm -f /home/dominic/late', 30)
if 'HAVE' + 'BASH' in vm.run('[ -x /bin/bash ] && echo HAVE""BASH; true', 30):
    # bash: a PROMPT_COMMAND in ~/.bashrc that doesn't keep ours, and a PS1
    vm.run("printf 'PS1=\"pc bash> \"\\nPROMPT_COMMAND=true\\n' > /home/dominic/.bashrc; "
           "chown dominic /home/dominic/.bashrc", 30)
    vm.type('bash\n'); time.sleep(4)
    vm.type('echo pc bash\n'); time.sleep(4)
    vm.keys('ctrl-l'); time.sleep(3)
    m = mark(); vm.keys('up'); time.sleep(4)
    check('(1.16.0) bash with PROMPT_COMMAND=true in ~/.bashrc: after Ctrl+L Up says only the command',
          said_line(m), 'S=echo pc bash/')
    vm.keys('end'); time.sleep(1); vm.keys('ctrl-u'); time.sleep(2)
    vm.type('exit\n'); time.sleep(3)
    vm.run('rm -f /home/dominic/.bashrc', 30)
else:
    print('SKIP (1.16.0) bash with a PROMPT_COMMAND of its own (bash is a package, not in this image)', flush=True)
# no echo (a password): caret keys and Backspace say nothing
layout = re.findall(r'layout:\s+(\S+)', vm.run(as_user('setxkbmap -query'), 30))
vm.run(as_user('setxkbmap us'), 30)
vm.type('read -s pw\n'); time.sleep(4)
vm.run(as_user('setxkbmap ' + (layout[-1] if layout else 'us')), 30)
m = mark()
vm.keys('left'); time.sleep(2); vm.keys('backspace'); time.sleep(2); vm.type('abc'); time.sleep(4)
check('command line: without an echo (a password) the keys say nothing',
      'echo N=$(tail -n +%d /tmp/reader.log | wc -l)' % (int(m) + 1), 'N=0')
vm.type('\n'); time.sleep(3)
# ... and full-screen programs: what a key changes (nano)
# (in the home folder: "/" comes out as "-" with the German layout)
# (as root: as_user's su -c '...' can't hold printf's quotes)
vm.run("printf 'first line\\nsecond row here\\nthird line\\n' > /home/dominic/nanotest; "
       "chown dominic /home/dominic/nanotest", 30)
vm.type('cd\n'); time.sleep(3)
vm.type('nano nanotest\n'); time.sleep(8)
m = mark(); vm.keys('down'); time.sleep(4)
check('nano: Down reads the line the cursor goes to', said_since(m), 'second row here')
m = mark(); vm.type('q'); time.sleep(4)
check('nano: a typed letter is said', said_since(m), 'q')
m = mark(); vm.keys('ctrl-shift-home'); time.sleep(4)
check('nano: Ctrl+Shift+Home reads its screen', said_since(m), 'third line')
vm.shot(SHOTS + '/05e-terminal-nano.png')
vm.keys('ctrl-x'); time.sleep(3); vm.type('n'); time.sleep(3)
vm.type('exit\n'); time.sleep(5)
vm.run(kill_f('/usr/libexec/xterm -geometry 80x20') + '; rm -f /home/dominic/nanotest', 30)
# (1.16.0) an xterm with its scroll bar (on the left: 14 pixels and a border
# of 1) and a border of 6 (-b 6, not in the resources): the columns are right
vm.run(as_user('xterm -sb -b 6 -geometry 80x20+300+200 >/dev/null 2>&1 &'), 30)
time.sleep(12)
vm.type('clear\n'); time.sleep(3)
vm.type('echo alpha beta gamma\n'); time.sleep(4)
m = term_click('8 1', '(1.16.0) terminal with a scroll bar and -b 6: a click on beta', env='L=15 B=6 ')
check('(1.16.0) ... reads the line clicked', said_line(m), 'S=alpha beta gamma/')
m = term_click('7 1 2', '(1.16.0) terminal with a scroll bar and -b 6: a double click on beta', env='L=15 B=6 ')
check('(1.16.0) ... says the word (the columns are right)', said_line(m), 'S=beta selected/')
vm.run(kill_f('/usr/libexec/xterm -sb'), 30)
# (1.17.0) xterm's own command line (-sl 3: my-term reads it from /proc) and
# a triple click on a line that wraps over two rows (alpha, 95 zeros, omega)
wrapline = base64.b64encode(b"printf 'alpha %095d omega\\n' 0\n").decode()
vm.run('echo %s | base64 -d > /home/dominic/wrapline; chown dominic /home/dominic/wrapline' % wrapline, 30)
vm.run(as_user('xterm -sl 3 -geometry 80x20+300+200 >/dev/null 2>&1 &'), 30)
time.sleep(12)
vm.type('cd\n'); time.sleep(2)
vm.type('clear\n'); time.sleep(3)
vm.type('sh wrapline\n'); time.sleep(4)   # (row 0: the command, rows 1 and 2: the line)
m = term_click('3 2 3', '(1.17.0) terminal: a triple click on the second row of a wrapped line')
check('(1.17.0) ... selects and says the whole line', said_line(m), 'S=alpha ' + '0' * 95 + ' omega selected/')
vm.type('seq 1 60\n'); time.sleep(5)    # (65 rows in 20: row 0 shows 42)
term_click('5 5', '(1.17.0) terminal with -sl 3: the wheel up (5 lines)', env='BUTTON=4 ')
m = term_click('0 0', '(1.17.0) terminal with -sl 3: a click at the top')
check('(1.17.0) ... xterm went back only 3 lines (-sl 3 from its command line)', said_line(m), 'S=39/')
vm.run(kill_f('/usr/libexec/xterm -sl') + '; rm -f /home/dominic/wrapline', 30)
# (1.19.0) xterm says itself what its menus did and where it is scrolled to
# (desktop/patches/xterm, a socket to my-term): F7 to F9 do what "Do Full
# Reset", "Show Alternate Screen" and "Reset and Clear Saved Lines" do. The
# reset with the cursor at the top (sh topline), which couldn't be seen before
XTKEYS = """#!/bin/sh
exec xterm -geometry 80x20+300+200 -xrm 'XTerm*VT100.translations: #override \\n <Key>F7: hard-reset() \\n <Key>F8: set-altscreen(toggle) \\n <Key>F9: clear-saved-lines()'
"""
TOPLINE = """printf '\\033[?1049h\\033[Hleft there'; sleep 1; printf '\\033[?1049l'
seq 1 60; printf '\\033[H'; read x
"""
for path, text in (('/tmp/xtkeys', XTKEYS), ('/home/dominic/topline', TOPLINE)):
    vm.run('echo %s | base64 -d > %s; chmod 755 %s' % (base64.b64encode(text.encode()).decode(), path, path), 30)
vm.run(as_user('/tmp/xtkeys >/dev/null 2>&1 &'), 30)
time.sleep(12)
check('(1.19.0) my-term has the socket from xterm, the shell in it has neither the socket nor its number',
      'p=$(pidof my-term | cut -d" " -f1); c=$(ps -o pid,ppid | awk -v p=$p "\\$2 == p {print \\$1}"); '
      'echo T=$(ls -l /proc/$p/fd | grep -c socket) S=$(ls -l /proc/$c/fd | grep -c socket) '
      'E=$(tr "\\0" "\\n" < /proc/$c/environ | grep -c MY_TERM_CHANNEL)', 'T=1 S=0 E=0')
vm.type('cd\n'); time.sleep(2)
vm.type('sh topline\n'); time.sleep(6)    # (20 rows: 41 to 60 and an empty one)
m = term_click('0 5', '(1.19.0) terminal: a click before the reset')
check('(1.19.0) ... reads the line', said_line(m), 'S=47/')
vm.keys('f7'); time.sleep(3)
m = term_click('0 5', '(1.19.0) terminal: a click after "Do Full Reset" with the cursor at the top')
check('(1.19.0) ... the screen is blank for my-term too', said_line(m), 'S=blank/')
vm.keys('shift-pgup'); time.sleep(3)
m = term_click('0 0', '(1.19.0) terminal: a click after Shift+Page Up (half a screen)')
check('(1.19.0) ... the lines saved before the reset are read', said_line(m), 'S=32/')
vm.keys('shift-pgdn'); time.sleep(2)
vm.keys('f8'); time.sleep(3)
m = term_click('0 0', '(1.19.0) terminal: a click after "Show Alternate Screen"')
check('(1.19.0) ... what the last full-screen program left there', said_line(m), 'S=left there/')
vm.keys('f8'); time.sleep(3)
vm.keys('f9'); time.sleep(3)
vm.keys('shift-pgup'); time.sleep(3)
m = term_click('0 0', '(1.19.0) terminal: a click after "Reset and Clear Saved Lines" and Shift+Page Up')
check('(1.19.0) ... no saved lines any more', said_line(m), 'S=blank/')
vm.type('\n'); time.sleep(2)
vm.run(kill_f('/usr/libexec/xterm -geometry 80x20') + '; rm -f /home/dominic/topline /tmp/xtkeys', 30)
vm.run(as_user('my-reader --stop'), 30)
time.sleep(3)
vm.run(as_user('xterm -geometry 80x20+300+200 >/dev/null 2>&1 &'), 30)
time.sleep(10)
check('... and without the reader xterm starts as it is', 'echo N=$(ps | grep -v grep | grep -c my-term)', 'N=0')
vm.run(kill_f('/usr/libexec/xterm -geometry 80x20'), 30)
# 7. permissions: mpv may not use the camera nor see the home folder
vm.run('modprobe vivid; sleep 3; ls /dev/video*', 60)
vm.run(perms_put('ls camera=no microphone=yes home=none\\n'), 30)
# (0.9.9: on the live system too; until 0.9.8 bwrap failed here with
# "pivot_root: Invalid argument" and this was only checked in t_install.py)
check('camera there outside the sandbox', 'ls /dev/video*', '/dev/video')
out = vm.run(as_user('my-run ls /dev | tr \"\n\" \" \"'), 60)
body = out.split('\n', 1)[1]
results.append(('permissions: sandbox shows /dev without camera',
                'null' in body and 'video' not in body and 'pivot_root' not in body, out[-300:]))
print(('PASS ' if results[-1][1] else 'FAIL ') + results[-1][0], out[-300:], flush=True)
out = vm.run(as_user('my-run ls /dev; my-run ls ~'), 60)
body = out.split('\n', 1)[1]
results.append(('permissions: camera and home hidden',
                'null' in body and 'video' not in body and 'secret.txt' not in body and 'pivot_root' not in body,
                out[-300:]))
print(('PASS ' if results[-1][1] else 'FAIL ') + results[-1][0], out[-300:], flush=True)
# (a program without a line in the permissions file: find, not ls)
check('permissions: without a line it runs normally',
      as_user('my-run --menu "find /dev -maxdepth 1 -name video*"'), '/dev/video')
# 1.10.0: the permissions are root's; the user (and so any program running
# as the user) can't change the file, can't give a permission back without
# the password, and can take one away without it
check('permissions: the file is root\'s, 0644', 'ls -l ' + PERMS + ' | awk \'{ print $1, $3, $4 }\'',
      '-rw-r--r-- root root')
check('... the user can\'t write, replace or remove it',
      'N=$(su dominic -c "echo ls > ' + PERMS + ' || echo NO; mv ' + PERMS + ' /tmp/p || echo NO; '
      'rm -f ' + PERMS + ' || echo NO; cp /dev/null ' + PERMS + ' || echo NO" 2>&1 | grep -c "^NO$"); '
      'echo REFUSED=$N KEPT=$(grep -c "^ls camera=no" ' + PERMS + ')',
      'REFUSED=4 KEPT=1')
check('... nor does the old file in ~/.config count: my-run doesn\'t read it',
      as_user('mkdir -p ~/.config/my-distro; echo "ls camera=yes microphone=yes home=full" '
              '> ~/.config/my-distro/permissions; echo SEEN=$(my-run ls ~ | grep -c secret.txt); '
              'rm -f ~/.config/my-distro/permissions'), 'SEEN=0')
KEPT = ' KEPT=$(grep -c "^ls camera=no" ' + PERMS + ')'
check('a program running as the user can\'t give a permission back (my-perms tighten: 3)',
      as_user('grep -v "^#" ' + PERMS + ' | grep -v "^ls " | my-perms tighten; echo RC=$?' + KEPT), 'RC=3 KEPT=1')
check('... nor with a wrong password (my-perms set: 2)',
      as_user('{ echo wrong; grep -v "^#" ' + PERMS + ' | grep -v "^ls "; } | my-perms set; echo RC=$?' + KEPT),
      'RC=2 KEPT=1')
check('... --user is for root only', as_user('echo | my-perms set --user root; echo RC=$?'), 'RC=1')
SEEN = ' SEEN=$(my-run ls ~ | grep -c secret.txt)'
check('with the right password it can (the home folder back: ls sees it)',
      as_user(perms_del('ls') + '; echo RC=$?' + SEEN), 'RC=0 SEEN=1')
check('taking it away again needs no password (tighten)',
      as_user(perms_add('ls camera=no microphone=yes home=none') + '; echo RC=$?' + SEEN), 'RC=0 SEEN=0')
# 1.11.0: wrong passwords in a row: one check at a time per user, and after
# the Nth wrong one no password of his is checked for 2^N s (exit 4, the
# right one neither); the count is root's (/var/lib/my-distro/perms-fail,
# 0700), the right password sets it back, root (--user) is never counted.
# (The right password above set it to 0.)
FAILS = '/var/lib/my-distro/perms-fail'
SAME = '{ echo dominic; grep -v "^#" ' + PERMS + '; } | my-perms set'    # (the right password, the same list)
check('3 wrong passwords side by side: one check at a time, the 3rd finds the wait (2, 2, 4)',
      as_user('{ for i in 1 2 3; do (echo wrong | my-perms set 2>/dev/null; echo RC=$?) & done; wait; } | '
              'sort | tr "\\n" " "'), 'RC=2 RC=2 RC=4 ')
check('... then the right one isn\'t checked either (4, it says how long)',
      as_user(SAME + ' 2>&1; echo RC=$?' + KEPT), 'RC=4 KEPT=1')
check('... root still changes the list (--user: no password, not counted)',
      '{ echo; grep -v "^#" ' + PERMS + '; } | my-perms set --user dominic; echo RC=$?' + KEPT, 'RC=0 KEPT=1')
check('... the count is root\'s, the user can\'t read it',
      'echo $(ls -ld ' + FAILS + ' | awk \'{ print $1, $3 }\') $(ls -l ' + FAILS + '/dominic | awk \'{ print $1, $3 }\') '
      'COUNT=$(awk \'{ print $1 }\' ' + FAILS + '/dominic) $(su dominic -c "cat ' + FAILS + '/dominic" >/dev/null 2>&1 || echo 1)',
      'drwx------ root -rw------- root COUNT=2 1')
time.sleep(6)                                    # (4 s after the 2nd wrong one)
check('after the wait the right password works and sets the count back',
      'echo $(' + as_user(SAME + ' >/dev/null 2>&1; echo RC=$?') + ') COUNT=$(awk \'{ print $1 }\' ' + FAILS + '/dominic)', 'RC=0 COUNT=0')
# 1.5.0: by full path too: my-guard put a guard at /usr/bin/mpv; the
# sandbox shows as a mount namespace of its own, its name stays /usr/bin/mpv.
# 1.7.0: the program is in /usr/bin/.my-guard (root, group my-guard, 0710),
# 0711; only my-guard-exec (setgid my-guard) opens it
out = vm.run('head -3 /usr/bin/mpv; ls -ld /usr/bin/.my-guard; ls -l /usr/bin/.my-guard/mpv '
             '/usr/libexec/my-guard-exec; ls /usr/bin/.mpv.real 2>&1; grep ^my-guard: /etc/group', 30)
body = VM.body(out)
results.append(('mpv: a guard at its path, the program in .my-guard (root:my-guard 0710, the program 0711, '
                'my-guard-exec setgid, no .mpv.real)',
                'exec /usr/bin/my-run /usr/bin/mpv' in body and 'drwx--x---' in body and ' my-guard ' in body and
                '-rwx--x--x' in body and '-rwxr-sr-x' in body and 'No such file' in body and
                re.search(r'^my-guard:x:\d+:\s*$', body, re.M) is not None, body.strip()[-500:]))
print(('PASS ' if results[-1][1] else 'FAIL ') + results[-1][0] + '\n    ' + body.strip()[-500:], flush=True)
check('xcalc and the web browser are guarded too, xterm and my-* tools are not',
      'echo G=$(grep -l "my-run guard" /usr/bin/xcalc /usr/bin/chromium /usr/bin/xterm /usr/bin/my-settings 2>/dev/null | wc -l)',
      'G=2')
# a normal user can't start it past its guard, list the folder, read or copy it
check('started directly by a user, the program behind the guard says Permission denied',
      'su dominic -c "/usr/bin/.my-guard/mpv --version" 2>&1', 'Permission denied')
check('... nor can the user look into .my-guard, read or copy the program',
      'su dominic -c "ls /usr/bin/.my-guard; cat /usr/bin/.my-guard/mpv >/tmp/mpv-copy; '
      'cp /usr/bin/.my-guard/mpv /tmp/mpv-copy2" 2>&1 | grep -c "Permission denied"', '3')
check('my-guard-exec opens nothing but a guard\'s program',
      'su dominic -c "/usr/libexec/my-guard-exec /usr/bin/ls; /usr/libexec/my-guard-exec /usr/bin/.my-guard/mpv; '
      '/usr/libexec/my-guard-exec mpv" 2>&1 | grep -c "not a guard\\|no guarded program"', '3')
# (the process whose command line starts with /usr/bin/mpv: in a sandbox,
# bwrap's has it further on)
MPV_P = ('P=; for d in /proc/[0-9]*; do case "$(tr "\\0" " " < $d/cmdline 2>/dev/null)" in '
         '"/usr/bin/mpv --idle"*) P="$P ${d#/proc/}";; esac; done; p=${P# }; p=${p%% *}; ')
MPV_NS = (MPV_P + 'echo P=$p; tr "\\0" " " < /proc/$p/cmdline; echo; '
          'if [ -z "$p" ]; then echo NO-PROCESS; '
          'elif [ "$(readlink /proc/$p/ns/mnt)" != "$(readlink /proc/1/ns/mnt)" ]; then echo OWN-MOUNTS; '
          'else echo SAME-MOUNTS; fi')
# while it runs, /proc/PID/exe doesn't give it to the user either (the
# kernel keeps a program nobody may read out of others' reach)
MPV_EXE = MPV_P + 'su dominic -c "cat /proc/$p/exe >/tmp/mpv-copy3" 2>&1; ls -l /tmp/mpv-copy3 2>&1'
vm.run(as_user(perms_add('mpv camera=no microphone=yes home=none')), 30)
vm.run(as_user('(/usr/bin/mpv --idle=yes --vo=null --ao=null >/tmp/mpv.log 2>&1 &); sleep 8'), 60)
check('started by its full path, mpv runs in its sandbox, named /usr/bin/mpv', MPV_NS, 'OWN-MOUNTS')
check('... and it is the program from .my-guard (my-guard-exec\'s open file)',
      MPV_P + 'readlink /proc/$p/exe', '/usr/bin/.my-guard/mpv')
check('... the user can\'t copy it through /proc/PID/exe', MPV_EXE, 'Permission denied')

# 1.9.0: a guarded program that crashes makes a crash report (until 1.8.0 the
# kernel skipped its core dump: fs.suid_dumpable = 0 and a program its user
# may not read). Root sends it SIGSEGV; the report (/var/crash/crashes.log,
# which the user reads) is under its name, says it is guarded and has no
# function arguments in its backtrace (if gdb made one: it needs 1 GB free
# in /var/crash, which the live system may not have); no core file is left,
# the program stays unreadable.
FRAMES_BEFORE = [0]
def guarded_crash(where, replaced=False):
    out = vm.run(MPV_P + 'echo CRASH-P=$p; n0=$(cat /var/crash/crashes.log 2>/dev/null | grep -c "  mpv crashed  "); '
                 '[ -n "$p" ] && kill -SEGV $p; i=0; '
                 'while [ $i -lt 90 ] && [ "$(cat /var/crash/crashes.log 2>/dev/null | grep -c "  mpv crashed  ")" -le "$n0" ]; '
                 'do sleep 1; i=$((i + 1)); done; echo WAITED=$i', 150)
    print('crash of the guarded mpv (%s):' % where, VM.body(out).strip()[-200:], flush=True)
    out = vm.run('su dominic -c "tail -n 120 /var/crash/crashes.log" | '
                 'awk \'/^=== / { b = "" } { b = b $0 "\\n" } /^=== .*  mpv crashed  / { last = 1 } '
                 '/^$/ && last { r = b; last = 0 } END { printf "%s", r }\'; echo END-OF-REPORT', 30)
    body = VM.body(out)
    results.append(('a crash of the guarded mpv (%s) makes a report its user reads: under its name, '
                    '"guarded: started through /usr/bin/mpv", program in .my-guard' % where,
                    'mpv crashed' in body and 'guarded: started through /usr/bin/mpv ' in body and
                    'program: /usr/bin/.my-guard/mpv' in body and 'user:    dominic' in body, body.strip()[-600:]))
    print(('PASS ' if results[-1][1] else 'FAIL ') + results[-1][0] + '\n    ' + body.strip()[-600:], flush=True)
    if replaced:
        # 1.10.0: an update replaced its file while it ran: the report says so and
        # still has a backtrace (gdb reads the old file through /proc/PID/exe)
        results.append(('... and it says an update replaced the program file ("replaced:")',
                        re.search(r'^replaced: ', body, re.M) is not None and not re.search(r'^closed: ', body, re.M),
                        body.strip()[-400:]))
        print(('PASS ' if results[-1][1] else 'FAIL ') + results[-1][0], flush=True)
    bt = re.findall(r'^#\d+ .*$', body, re.M)
    if replaced:
        # (gdb runs only with 1 GB free in /var/crash, which the live VM may not
        # have: a backtrace is needed when the crash before this one had one)
        results.append(('... and has a backtrace from the old, replaced file when the one before had one (%d frames, before %d)'
                        % (len(bt), FRAMES_BEFORE[0]),
                        len(bt) > 0 or FRAMES_BEFORE[0] == 0, body.strip()[-400:]))
    else:
        FRAMES_BEFORE[0] = len(bt)
        print(('PASS ' if results[-1][1] else 'FAIL ') + results[-1][0], flush=True)
    args = [l for l in bt if re.search(r'\(\w+=', l)]
    results.append(('... its backtrace (%d frames) shows no function arguments' % len(bt), not args,
                    '\n'.join(args[:5]) or ('backtrace: %d frames' % len(bt))))
    print(('PASS ' if results[-1][1] else 'FAIL ') + results[-1][0] + ('' if bt else ' (gdb made none)'), flush=True)
    # 1.14.0: root keeps the core dump (/var/crash/root/<crash>/core.*, 0600,
    # the folder 0700) and report.txt with "bt full" (arguments, locals); the
    # user's report points to it. A core dump is only kept with more than
    # 1 GB free in /var/crash (the live VM may not have it: then the report
    # says "not kept" and the core checks expect that). The binaries are
    # stripped: frames may have no argument names, so the root report is
    # checked for its header and its frames, not for particular values.
    free = int((re.findall(r'FREE=(\d+)', VM.body(vm.run(
        "echo FREE=$(df -m /var/crash | awk 'END { print $(NF - 2) + 0 }')", 30))) or ['0'])[0])
    out = VM.body(vm.run(
        "d=$(ls -1d /var/crash/root/[0-9]* 2>/dev/null | tail -1); echo RDIR=$d; "
        "echo RMODE=$(ls -ldn /var/crash/root | awk '{ print $1, $3, $4 }'); "
        "echo CMODE=$(ls -ln $d/core* 2>/dev/null | awk '{ print $1, $3, $4 }' | head -1); "
        "echo PMODE=$(ls -ln $d/report.txt 2>/dev/null | awk '{ print $1, $3, $4 }'); "
        "echo FULL=$(grep -c '^full backtrace (gdb, bt full' $d/report.txt 2>/dev/null); "
        "echo FRAMES=$(grep -c '^#' $d/report.txt 2>/dev/null); "
        "echo USERLS=$(su dominic -c 'ls /var/crash/root' 2>&1 | grep -c 'Permission denied')", 60))
    def field(k):
        m = re.search(r'^%s=(.*)$' % k, out, re.M)
        return m.group(1).strip() if m else ''
    kept = re.search(r'^core: .*kept for administrators only.*/var/crash/root/', body, re.M) is not None
    says_no = re.search(r'^core: +not kept \(', body, re.M) is not None
    results.append(('... root\'s folder /var/crash/root is 0700 root:root, and the user can\'t list it',
                    field('RMODE') == 'drwx------ 0 0' and field('USERLS') == '1', out.strip()[-300:]))
    print(('PASS ' if results[-1][1] else 'FAIL ') + results[-1][0], flush=True)
    results.append(('... the user\'s report names where the core is kept, or why not (%d MB free)' % free,
                    kept if free > 1024 else (kept or says_no), body.strip()[-400:]))
    print(('PASS ' if results[-1][1] else 'FAIL ') + results[-1][0], flush=True)
    results.append(('... the user\'s report says an administrator opens it (sudo gdb PROGRAM CORE)',
                    'sudo gdb PROGRAM CORE' in body or not kept, body.strip()[-400:]))
    print(('PASS ' if results[-1][1] else 'FAIL ') + results[-1][0], flush=True)
    if kept:
        results.append(('... the core file is mode 600, owned by root, and report.txt too',
                        field('CMODE') == '-rw------- 0 0' and field('PMODE') == '-rw------- 0 0', out.strip()[-300:]))
        print(('PASS ' if results[-1][1] else 'FAIL ') + results[-1][0], flush=True)
        results.append(('... the root report is the full one (bt full) and has at least as many frames as the user\'s',
                        field('FULL') == '1' and int(field('FRAMES') or 0) >= len(bt), out.strip()[-300:]))
        print(('PASS ' if results[-1][1] else 'FAIL ') + results[-1][0], flush=True)
    elif free > 1024:
        results.append(('... a core was expected with %d MB free' % free, False, body.strip()[-400:]))
        print('FAIL ' + results[-1][0], flush=True)
    results.append(('... the user\'s report has none of the root report (no "bt full" text, no arguments)',
                    'full backtrace' not in body and not args, body.strip()[-300:]))
    print(('PASS ' if results[-1][1] else 'FAIL ') + results[-1][0], flush=True)

guarded_crash('in its sandbox')
vm.run(kill_f('/usr/bin/mpv --idle') + '; sleep 1', 30)
vm.run(as_user(perms_del('mpv')), 30)
vm.run(as_user('(/usr/bin/mpv --idle=yes --vo=null --ao=null >/tmp/mpv.log 2>&1 &); sleep 8'), 60)
check('... without its line it runs as it is', MPV_NS, 'SAME-MOUNTS')
check('... named /usr/bin/mpv, the program from .my-guard',
      MPV_P + 'tr "\\0" " " < /proc/$p/cmdline; echo; readlink /proc/$p/exe', '/usr/bin/.my-guard/mpv')
check('... nor then through /proc/PID/exe', MPV_EXE, 'Permission denied')
# (1.9.0: with fs.suid_dumpable = 2 it stays out of its user's reach while it
# runs: the files in /proc/PID are root's, its memory map and memory can't be read)
check('... nor its memory (/proc/PID/maps, /proc/PID/mem)',
      MPV_P + 'su dominic -c "head -c 1 /proc/$p/maps; head -c 1 /proc/$p/mem" 2>&1 | grep -c "Permission denied"', '2')
check('... the files in its /proc/PID belong to root', MPV_P + 'ls -l /proc/$p/maps /proc/$p/environ | tr -s " " | cut -d " " -f 3 | sort -u | xargs echo FILES-OWNED-BY', 'FILES-OWNED-BY root')
guarded_crash('without a sandbox')
check('... the log stays readable for everyone (0644)',
      'ls -l /var/crash/crashes.log | cut -c 1-10', '-rw-r--r--')
check('... no core file in /var/crash', 'ls /var/crash | grep -c "^core" || true', '0')
# 1.10.0: an update replaces the program while it runs (copy, then rename over
# it, as my-update does): the report still has a backtrace and says "replaced"
vm.run(as_user('(/usr/bin/mpv --idle=yes --vo=null --ao=null >/tmp/mpv.log 2>&1 &); sleep 8'), 60)
vm.run('cp -p /usr/bin/.my-guard/mpv /usr/bin/.my-guard/mpv.new && mv /usr/bin/.my-guard/mpv.new /usr/bin/.my-guard/mpv', 60)
check('a guarded program replaced while it runs: its file shows as deleted',
      MPV_P + 'readlink /proc/$p/exe', '/usr/bin/.my-guard/mpv (deleted)')
guarded_crash('replaced by an update while it ran', True)
check('... the new file is root\'s and still unreadable to the user, no mpv.new left',
      'ls -l /usr/bin/.my-guard/mpv | cut -c 1-10; ls /usr/bin/.my-guard | grep -c "mpv.new" || true', '-rwx--x--x')
check('... and the user still can\'t read or copy the guarded program',
      'su dominic -c "cat /usr/bin/.my-guard/mpv >/dev/null; cp /usr/bin/.my-guard/mpv /tmp/mpv-copy4" 2>&1 | '
      'grep -c "Permission denied"', '2')
vm.run(kill_f('/usr/bin/mpv --idle') + '; sleep 1', 30)
check('the Start menu still starts it (my-run --menu)', as_user('my-run --menu "mpv --version" | head -1'), 'mplayer2')
check('... by name and by full path, with and without a line',
      as_user('mpv --version | head -1; /usr/bin/mpv --version | head -1; ' +
              perms_add('mpv camera=no microphone=no home=read') + '; '
              'mpv --version | head -1; /usr/bin/mpv --version | head -1; ' +
              perms_del('mpv')) + ' | grep -c mplayer2', '4')
# my-sandbox goes past the starter (in the hidden home folder) and the guard
# (1.7.0: through my-guard-exec --sandbox and my-run --guarded)
vm.run(as_user(perms_add('mpv camera=no microphone=yes home=read') + '; my-run --sync'), 30)
check('my-sandbox starts a program that has a starter and a guard',
      as_user('PATH=$HOME/.local/share/my-run/bin:$PATH my-sandbox mpv --version 2>&1 | head -1'), 'mplayer2')
vm.run(as_user(perms_del('mpv') + '; my-run --sync'), 30)
# 1.3.0: without the microphone a program still plays sound (PipeWire's
# play-only socket), but can't record or see the microphone (it sees the speakers);
# and the permissions apply when it is started by name from anywhere
# (my-run --sync's starters, first in PATH)
vm.run(perms_put('speaker-test camera=yes microphone=no home=full\\n'
                 'arecord camera=yes microphone=no home=full\\npw-cli camera=yes microphone=no home=full\\n'), 30)
check('my-run --sync makes the starters', as_user('my-run --sync; ls ~/.local/share/my-run/bin | tr "\\n" " "'),
      'speaker-test')
check('the starter calls my-run with the real program', as_user('cat ~/.local/share/my-run/bin/arecord'),
      'my-run /usr/bin/arecord')
check('PipeWire\'s play-only socket', 'ls -l /run/user/1000/pipewire-0-play', 'pipewire-0-play')
vm.run(as_user('(PATH=$HOME/.local/share/my-run/bin:$PATH speaker-test -t sine -c 2 >/tmp/st.log 2>&1 &); sleep 10'), 60)
check('started by name, speaker-test runs in the sandbox', 'ps | grep -v grep | grep bwrap', 'speaker-test')
check('the sandboxed program\'s sound reaches the speakers',
      as_user('pw-link -l | grep -A2 "alsa_playback.speaker-test"'), '|->')
check('its PipeWire client is play-only', as_user('pw-cli ls Client | grep -o "my-play" | head -1'), 'my-play')
vm.run('killall speaker-test; true', 30)
out = vm.run(as_user('timeout 20 my-run pw-cli ls Node >/tmp/nodes.txt 2>&1; echo PWCLI-RC=$?; '
                       'grep -E "node.name|media.class" /tmp/nodes.txt; echo END-OF-LIST'), 60)
body = VM.body(out)
results.append(('the sandbox sees the speakers, but no microphone',
                'END-OF-LIST' in body and 'PWCLI-RC=0' in body and 'test-mic' not in body and
                'alsa_input' not in body and 'Audio/Source' not in body and 'Audio/Sink' in body, body[-300:]))
print(('PASS ' if results[-1][1] else 'FAIL ') + results[-1][0] + '\n    ' + body[-300:], flush=True)
# a recording: outside the sandbox it is linked to the microphone (the
# control), from the sandbox its stream is removed and never linked
vm.run(as_user('(/usr/bin/arecord -f cd /tmp/ctrl.wav >/dev/null 2>&1 &); sleep 8'), 60)
out = vm.run(as_user('echo LINKS=$(pw-link -l | grep -c "alsa_capture.arecord")'), 30)
n = re.findall(r'LINKS=(\d+)', out)              # (the echoed command has "LINKS=$(")
results.append(('control: an unrestricted recording is linked', bool(n) and int(n[-1]) > 0, out[-200:]))
print(('PASS ' if results[-1][1] else 'FAIL ') + results[-1][0], out[-200:], flush=True)
vm.run('killall arecord; true', 30)
vm.run(as_user('(PATH=$HOME/.local/share/my-run/bin:$PATH arecord -f cd /tmp/rec.wav >/tmp/arec.log 2>&1 &); sleep 10'), 60)
check('a sandboxed recording is never linked, its stream removed',
      as_user('echo LINKS=$(pw-link -l | grep -c "alsa_capture.arecord") '
              'NODES=$(pw-cli ls Node | grep -c "alsa_capture.arecord")'), 'LINKS=0 NODES=0')
print('arecord in the sandbox said:', vm.run('killall arecord; sleep 1; head -5 /tmp/arec.log; true', 30)[-300:],
      flush=True)
# (its stream is gone, so it hangs after "Aborted by signal": end it for good, or
# its sandbox and that sandbox's accessibility filter stay and are counted below)
vm.run('killall -9 arecord; sleep 2; true', 30)
check('... it and its sandbox are gone', procs('/tmp/rec.wav') + 'n=0; for p in $P; do [ "$p" = $$ ] || n=$((n + 1)); done; echo LEFT=$n', 'LEFT=0')
# 1.4.0: a PulseAudio program without the microphone: pulse/native-play,
# play-only like pipewire-0-play, and its own property list can't undo that
# (tests/pa_probe.py speaks the PulseAudio protocol; the image has no libpulse)
PROBE = base64.b64encode(open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'pa_probe.py'), 'rb').read()).decode()
vm.run('rm -f /tmp/probe.b64', 30)
for i in range(0, len(PROBE), 600):
    vm.run('printf %s ' + PROBE[i:i + 600] + ' >> /tmp/probe.b64', 30)
vm.run('base64 -d /tmp/probe.b64 > /home/dominic/pa_probe.py; chown dominic /home/dominic/pa_probe.py', 30)
check('PulseAudio\'s play-only socket', 'ls -l /run/user/1000/pulse/native-play', 'native-play')
check('control: an unrestricted PulseAudio client sees the microphone',
      as_user('python3 ~/pa_probe.py /run/user/1000/pulse/native'), 'SINKS-HAVE-OUTPUT=1 SOURCES-HAVE-INPUT=1')
vm.run(as_user(perms_add('python3 camera=yes microphone=no home=full')), 30)
vm.run(as_user('(my-run python3 ~/pa_probe.py /run/user/1000/pulse/native 20 >/tmp/pa.log 2>&1 &); sleep 8'), 60)
check('a sandboxed PulseAudio client is play-only, even when it says otherwise',
      as_user('pw-cli ls Client | grep -B12 -A12 pa-probe | grep -o "client.access = \\"[a-z-]*\\""'), 'my-play')
time.sleep(14)
check('... it sees the speakers, but no microphone', 'cat /tmp/pa.log', 'SINKS-HAVE-OUTPUT=1 SOURCES-HAVE-INPUT=0')
vm.run(perms_put('') + '; ' + as_user('my-run --sync'), 30)
check('no starters left without permissions', as_user('echo N=$(ls ~/.local/share/my-run/bin | wc -l)'), 'N=0')
# 1.10.0: the old ~/.config/my-distro/permissions of 1.9.0 is brought over
# once by "my-run --sync" (each login): as "my-perms tighten", so only when
# it takes away from what root's file says; then renamed permissions.old
vm.run(as_user('mkdir -p ~/.config/my-distro; echo "xcalc camera=no microphone=yes home=none" '
               '> ~/.config/my-distro/permissions; my-run --sync'), 30)
check('migration: my-run --sync brings the old file into root\'s place',
      'echo LINE=$(grep "^xcalc" ' + PERMS + ') MODE=$(ls -l ' + PERMS + ' | cut -c 1-10)',
      'LINE=xcalc camera=no microphone=yes home=none MODE=-rw-r--r--')
check('... renames the old one, makes the starter',
      as_user('echo OLD=$(ls ~/.config/my-distro/ | grep permissions) STARTER=$(ls ~/.local/share/my-run/bin)'),
      'OLD=permissions.old STARTER=xcalc')
vm.run(as_user('echo "xcalc camera=yes microphone=yes home=full" > ~/.config/my-distro/permissions; my-run --sync'), 30)
check('... an old file that gives back changes nothing (root\'s counts), and is renamed too',
      'echo KEPT=$(grep -c "^xcalc camera=no" ' + PERMS + ') OLD=$(ls /home/dominic/.config/my-distro/permissions '
      '2>/dev/null | wc -l)', 'KEPT=1 OLD=0')
vm.run(perms_put('') + '; ' + as_user('rm -f ~/.config/my-distro/permissions.old; my-run --sync'), 30)
vm.run(as_user('my-settings --page permissions >/dev/null 2>&1 &'), 30)
time.sleep(40)
vm.shot(SHOTS + '/07-settings-permissions.png')
vm.run('killall my-settings; true', 30)
# 2. sharing window without Samba: offers to install it
vm.run(as_user('my-sharing >/dev/null 2>&1 &'), 30)
time.sleep(30)
vm.shot(SHOTS + '/08-sharing.png')
check('sharing status without Samba', '/usr/lib/my-distro/sharing status', 'installed = no')
vm.run('killall my-sharing; true', 30)
# 1.3.0: smb:// addresses open in Network share (my-share): links (the
# x-scheme-handler) and the file manager's address bar (our PCManFM patch)
check('smb:// links open with my-share',
      as_user('gio mime x-scheme-handler/smb 2>/dev/null || grep smb /etc/xdg/mimeapps.list'), 'my-share.desktop')
vm.run(as_user('pcmanfm /tmp >/dev/null 2>&1 &'), 30)
time.sleep(30)
vm.keys('ctrl-l'); time.sleep(3)
# (vm.type sends US key codes; the session has the German layout here, which
# would type "smbÖ--anna"nas...")
layout = re.findall(r'layout:\s+(\S+)', vm.run(as_user('setxkbmap -query'), 30))
vm.run(as_user('setxkbmap us'), 30)
vm.type('smb://anna@nas/files/photos\n'); time.sleep(20)
vm.run(as_user('setxkbmap ' + (layout[-1] if layout else 'us')), 30)
vm.shot(SHOTS + '/08b-smb-from-file-manager.png')
check('PCManFM hands smb:// to my-share', 'ps | grep -v grep | grep my-share', 'smb://anna@nas/files/photos')
vm.run('killall my-share; true', 30)
# a share that is mounted already opens at once, without the window
vm.run('mkdir -p /media/nas-files && mount -t tmpfs tmpfs /media/nas-files && mkdir /media/nas-files/photos', 30)
vm.run(as_user('my-share smb://nas/files/photos >/dev/null 2>&1 &'), 30)
time.sleep(15)
vm.shot(SHOTS + '/08c-smb-mounted-already.png')
check('a mounted share opens without asking', 'echo N=$(ps | grep -v grep | grep -c "my-share smb")', 'N=0')
# 1.10.0: smb://server/share/sub/dir opens the file manager inside the mount
# (the folder is written to MY_SHARE_OPEN_LOG too); %20 is a space; a file
# opens its folder; a path that isn't there opens the share's top folder
vm.run('mkdir -p "/media/nas-files/photos/2024 holiday" /media/nas-files/docs && '
       'echo x > "/media/nas-files/photos/2024 holiday/a b.txt" && chmod -R a+rX /media/nas-files; true', 30)
OPENED = 'rm -f /tmp/ms.log; MY_SHARE_OPEN_LOG=/tmp/ms.log my-share "%s" >/dev/null 2>&1; sleep 1; cat /tmp/ms.log | tr "\\n" "|"'
check('smb:// with a sub folder opens it in the mount', as_user(OPENED % 'smb://nas/files/photos'),
      '/media/nas-files/photos|')
check('... a deeper folder, with %20', as_user(OPENED % 'smb://nas/files/photos/2024%20holiday/'),
      '/media/nas-files/photos/2024 holiday|')
check('... with a user name in the link', as_user(OPENED % 'smb://anna@nas/files/photos/2024%20holiday'),
      '/media/nas-files/photos/2024 holiday|')
check('... a file opens its folder', as_user(OPENED % 'smb://nas/files/photos/2024%20holiday/a%20b.txt'),
      '/media/nas-files/photos/2024 holiday|')
# 1.12.0: ... with the file selected (pcmanfm --select, our PCManFM patch
# 0002; its hidden --select-log, which my-share passes on when
# MY_SHARE_OPEN_LOG is set, adds "selected: PATH" once the view has selected
# it). PCManFM runs already here (pcmanfm --desktop, and the window above),
# so the option goes to it over its socket; then a first instance (its own
# XDG_RUNTIME_DIR, so its own socket) with a new window. (The check above
# selected the same file too, a moment later: sleep 5 before the rm.)
SELFILE = '/media/nas-files/photos/2024 holiday/a b.txt'
check('... with the file selected (PCManFM running already)',
      as_user('sleep 5; rm -f /tmp/ms.log; MY_SHARE_OPEN_LOG=/tmp/ms.log my-share "smb://nas/files/photos/2024%20holiday/a%20b.txt" '
              '>/dev/null 2>&1; sleep 8; echo SEL=$(grep -cx "selected: ' + SELFILE + '" /tmp/ms.log)'), 'SEL=1')
vm.shot(SHOTS + '/08c2-smb-file-selected.png')
check('... and in a new PCManFM (pcmanfm --select, first instance)',
      as_user('rm -rf /tmp/ms.log /tmp/pcm-rt; mkdir -m 700 /tmp/pcm-rt; XDG_RUNTIME_DIR=/tmp/pcm-rt pcmanfm '
              '--select-log /tmp/ms.log --select "' + SELFILE + '" >/dev/null 2>&1 & P=$!; sleep 10; kill $P; '
              'echo SEL=$(grep -cx "selected: ' + SELFILE + '" /tmp/ms.log)'), 'SEL=1')
vm.run('rm -rf /tmp/pcm-rt /tmp/ms.log; true', 30)
check('... a missing path opens the share\'s top folder', as_user(OPENED % 'smb://nas/files/photos/nothere/deeper'),
      '/media/nas-files|')
check('... a path going up opens the share\'s top folder', as_user(OPENED % 'smb://nas/files/photos/../../etc'),
      '/media/nas-files|')
check('... the share alone opens its top folder', as_user(OPENED % 'smb://nas/files'), '/media/nas-files|')
# (a link with ".." never uses a mount of a folder alone: here the whole share)
vm.run('umount -l /media/nas-files; rmdir /media/nas-files; true', 30)
# 1.13.0: a link with a folder mounts only that folder (mount.cifs
# //server/share/sub/dir, at /media/SERVER-SHARE~sub~dir). The VM has no
# server to mount from, so mounts of folders are made here by hand, tmpfs
# with the source name mount.cifs gives (/proc/mounts shows the folder in the
# source, or prefixpath= in the options; tests/t_share_path.sh covers both):
# my-share has to find them, and a mount of a folder above the link.
F1 = '/media/nas-files~photos~2024_holiday'
vm.run('mkdir -p "%s" /media/nas-files~docs && mount -t tmpfs "//nas/files/photos/2024 holiday" "%s" && '
       'mount -t tmpfs //nas/files/docs /media/nas-files~docs && mkdir "%s/sub" && echo x > "%s/a b.txt" && '
       'chmod -R a+rX "%s" /media/nas-files~docs; true' % (F1, F1, F1, F1, F1), 30)
check('smb:// link to a file in a mounted folder reuses that mount',
      as_user(OPENED % 'smb://nas/files/photos/2024%20holiday/a%20b.txt'), F1 + '|')
check('... a folder below the mounted folder', as_user(OPENED % 'smb://nas/files/photos/2024%20holiday/sub'),
      F1 + '/sub|')
check('... another folder of the same share, mounted on its own', as_user(OPENED % 'smb://nas/files/docs'),
      '/media/nas-files~docs|')
# 1.15.0: a space or $ in a name is %20 or %24 in the mount point's name (no
# more _, so "a b" and "a_b" don't clash); a mount under that name, and one
# under the old name with _ (F1 above, made before an update), are both found
# by their source
vm.run('mkdir -p "/media/nas-files~new%20name" && mount -t tmpfs "//nas/files/new name" "/media/nas-files~new%20name" && '
       'mkdir "/media/nas-files~new%20name/sub"; chmod -R a+rX "/media/nas-files~new%20name"; true', 30)
check('... a mount under the 1.15.0 name (%20 for a space) is reused',
      as_user(OPENED % 'smb://nas/files/new%20name/sub'), '/media/nas-files~new%20name/sub|')
vm.run('umount -l "/media/nas-files~new%20name"; rmdir "/media/nas-files~new%20name"; true', 30)
# a folder that no mount shows (and no mount of the share or a folder above
# it): the window comes up (nothing is opened)
check('... a folder of the share that is not mounted asks (window stays)',
      as_user('rm -f /tmp/ms.log; MY_SHARE_OPEN_LOG=/tmp/ms.log my-share smb://nas/files/music >/dev/null 2>&1 & '
              'sleep 8; echo N=$(ps | grep -v grep | grep -c "my-share smb") L=$(cat /tmp/ms.log 2>/dev/null | wc -l)'),
      'N=1 L=0')
vm.run('killall my-share; true', 30)
check('... a link with .. and only a folder mounted: not opened inside it (window stays)',
      as_user('rm -f /tmp/ms.log; MY_SHARE_OPEN_LOG=/tmp/ms.log my-share "smb://nas/files/docs/../photos" '
              '>/dev/null 2>&1 & sleep 8; echo N=$(ps | grep -v grep | grep -c "my-share smb") '
              'L=$(cat /tmp/ms.log 2>/dev/null | wc -l)'), 'N=1 L=0')
vm.run('killall my-share; true', 30)
# a mount of a folder above the link is used; the deepest one wins
vm.run('mkdir -p /media/nas-files~photos && mount -t tmpfs //nas/files/photos /media/nas-files~photos && '
       'mkdir -p "/media/nas-files~photos/2024 holiday/sub" "/media/nas-files~photos/other" && '
       'chmod -R a+rX /media/nas-files~photos; true', 30)
check('... the deepest mount is used', as_user(OPENED % 'smb://nas/files/photos/2024%20holiday/sub'),
      F1 + '/sub|')
check('... a folder of the mount above', as_user(OPENED % 'smb://nas/files/photos/other'),
      '/media/nas-files~photos/other|')
vm.run('umount -l "%s"; rmdir "%s"; true' % (F1, F1), 30)
check('... a folder above the link is used when the folder itself is not mounted',
      as_user(OPENED % 'smb://nas/files/photos/2024%20holiday/sub'),
      '/media/nas-files~photos/2024 holiday/sub|')
# whole share mounted first: reused for every folder, the folder mounts stay
vm.run('mkdir -p /media/nas-files && mount -t tmpfs //nas/files /media/nas-files && mkdir /media/nas-files/music && '
       'chmod -R a+rX /media/nas-files; true', 30)
check('... the whole share mounted: a folder not mounted on its own opens inside it',
      as_user(OPENED % 'smb://nas/files/music'), '/media/nas-files/music|')
check('... a mount of the folder itself still wins', as_user(OPENED % 'smb://nas/files/docs'),
      '/media/nas-files~docs|')
# my-power (the root helper) refuses a path with "..", a comma or a quote
# before it reads a password or mounts anything: exit code 2
check('mount-share refuses a path going up (exit code)',
      'my-power mount-share //nas/files/../x </dev/null >/dev/null 2>&1; echo RC=$?', 'RC=2')
check('... a comma in a folder name (exit code)',
      'my-power mount-share "//nas/files/a,uid=0" </dev/null >/dev/null 2>&1; echo RC=$?', 'RC=2')
check('... a quote in a folder name (exit code)',
      'my-power mount-share "//nas/files/a\\"b" </dev/null >/dev/null 2>&1; echo RC=$?', 'RC=2')
vm.run('umount -l /media/nas-files /media/nas-files~docs /media/nas-files~photos; '
       'rmdir /media/nas-files /media/nas-files~docs /media/nas-files~photos; true', 30)
# 1.7.0: udev's "remove" for a partition (also when the installer changes a
# partition table) unmounts it only if automount mounted it in /media; the
# installer's /mnt/target once went away in the middle of the copy
# (automount goes by the device name in /proc/mounts: a tmpfs mounted with
# the source "/dev/amtest" stands for the partition; the live system has no
# loop devices)
vm.run('mkdir -p /mnt/am-test /media/AMTEST', 30)
check('automount "remove" leaves a partition mounted elsewhere alone',
      'mount -t tmpfs /dev/amtest /mnt/am-test; /usr/lib/my-distro/automount remove amtest; '
      'grep -q "^/dev/amtest /mnt/am-test " /proc/mounts && echo STILL''MOUNTED; umount /mnt/am-test', 'STILLMOUNTED')
check('... and unmounts one it mounted in /media',
      'mount -t tmpfs /dev/amtest /media/AMTEST; /usr/lib/my-distro/automount remove amtest; sleep 1; '
      'grep -q " /media/AMTEST " /proc/mounts || [ -e /media/AMTEST ] || echo UNMOUNTED-AND-DIR''GONE',
      'UNMOUNTED-AND-DIRGONE')
vm.run('umount /media/AMTEST /mnt/am-test 2>/dev/null; rmdir /mnt/am-test /media/AMTEST 2>/dev/null; true', 30)
# (1.19.0) the installer's luks-token: a LUKS volume whose key a FIDO2 security
# key has (a pretend one, tests/fido2_fake.py, plugged in with the kernel's
# uhid; the real fido2-token and fido2-assert talk to it); this VM has no TPM
FIDO = base64.b64encode(open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'fido2_fake.py'), 'rb').read()).decode()
vm.run('mkdir -m 700 /tmp/fido', 30)
for i in range(0, len(FIDO), 600):
    vm.run('printf %s ' + FIDO[i:i + 600] + ' >> /tmp/fido/f.b64', 30)
vm.run('cd /tmp/fido; base64 -d f.b64 > f.py; modprobe uhid; (python3 f.py --seed one >log 2>&1 & echo $! >pid); '
       'printf pw >p; dd if=/dev/zero of=v bs=1M count=20 2>/dev/null; F="--pbkdf pbkdf2 --pbkdf-force-iterations 1000"; '
       'cryptsetup luksFormat --type luks2 $F --batch-mode v p; python3 f.py --seed one --token >t; sed -n 1p t >t.json; '
       "sed -n 2p t | tr -d '\\n' >k; cryptsetup luksAddKey $F --key-file p v k; cryptsetup token import --json-file t.json v; cd /", 180)
check('(1.19.0) luks-token: a security key opens a LUKS volume',
      'sleep 3; python3 -I /usr/lib/my-distro/luks-token /tmp/fido/v --fido2 >/tmp/fido/key; '
      'cryptsetup open --test-passphrase --key-file /tmp/fido/key /tmp/fido/v && echo FIDO-OP""ENS', 'FIDO-OPENS')
vm.run('kill $(cat /tmp/fido/pid); sleep 2', 30)
check('... unplugged: it says so', 'python3 -I /usr/lib/my-distro/luks-token /tmp/fido/v --fido2 2>&1', 'no security key is plugged in')
check('... the kernel has the TPM driver', 'echo TPM=$(grep -c "tpm" /proc/devices)', 'TPM=1')
vm.run('rm -rf /tmp/fido', 30)
# 1.6.0: the web browser is Chromium (Debian 13's build, desktop/package/
# my-chromium) instead of NetSurf. A page with JavaScript and two links.
PAGE = base64.b64encode(b'<!doctype html><html><head><title>Test page</title></head><body>'
                        b'<h1 id="h">CHROMIUM-RENDERED</h1><p><a href="#a">First link here</a> '
                        b'<a href="#b">Second link here</a> <a href="read.html">Go to the reading test</a></p>'
                        b'<script>document.getElementById("h")'
                        b'.textContent += "-JS";</script></body></html>').decode()
vm.run('echo %s | base64 -d > /tmp/page.html; chmod 644 /tmp/page.html' % PAGE, 30)
# 1.7.0: a page of text for the screen reader's reading keys (the third
# link above goes there)
READ = base64.b64encode(b'<!doctype html><html><head><title>Reading page</title></head><body>'
                        b'<h1>Reading test</h1><p>Alpha paragraph one.</p>'
                        b'<p>Bravo paragraph two, with <a href="#x">a link</a> in it.</p>'
                        b'<ul><li>Charlie item</li></ul><p>Delta paragraph four.</p><p>Echo paragraph five.</p>'
                        b'<p>Foxtrot paragraph six.</p><p>Golf paragraph seven.</p><p>Hotel paragraph eight.</p>'
                        b'</body></html>').decode()
vm.run('echo %s | base64 -d > /tmp/read.html; chmod 644 /tmp/read.html' % READ, 30)
# 1.8.0: a page for the reader's jump keys: headings of three levels,
# links, form fields, two landmarks (nav, main) and a table with column and
# row headers
NAV = base64.b64encode(b'<!doctype html><html><head><title>Navigation page</title></head><body>'
                       b'<nav aria-label="Site"><a href="#n1">Home link</a> <a href="#n2">News link</a></nav>'
                       b'<main><h1>Main title</h1><p>Intro text paragraph.</p>'
                       b'<h2>Section two heading</h2><p>Text with <a href="#p">inline link</a> here.</p>'
                       b'<h3>Deep heading three</h3>'
                       b'<form><p><label>Name <input type="text" name="n"></label></p>'
                       b'<p><label><input type="checkbox" name="c"> Agree box</label></p>'
                       b'<p><button type="button">Send button</button></p></form>'
                       b'<h2>Prices table</h2><table><caption>Fruit prices</caption>'
                       b'<tr><th scope="col">Fruit</th><th scope="col">Price</th><th scope="col">Stock</th></tr>'
                       b'<tr><th scope="row">Apple</th><td>1 euro</td><td>in stock</td></tr>'
                       b'<tr><th scope="row">Pear</th><td>2 euro</td><td>sold out</td></tr></table>'
                       b'<p>Last paragraph.</p></main></body></html>').decode()
# (in pieces: BusyBox ash's line editing holds about 1 KB)
vm.run('rm -f /tmp/nav.b64', 30)
for i in range(0, len(NAV), 600):
    vm.run('printf %s ' + NAV[i:i + 600] + ' >> /tmp/nav.b64', 30)
vm.run('base64 -d /tmp/nav.b64 > /tmp/nav.html; chmod 644 /tmp/nav.html', 30)
check('Chromium is the web browser, guarded like the other Start menu programs',
      'head -3 /usr/bin/chromium; ls -l /usr/bin/.my-guard/chromium; grep chromium /etc/my-panel/menu',
      'exec /usr/bin/my-run /usr/bin/chromium')
check('... NetSurf is gone', 'ls /usr/bin/netsurf-gtk3 2>&1; echo N=$(grep -c netsurf /etc/my-panel/menu)', 'N=0')
check('chromium --version', as_user('chromium --version'), 'Chromium 156')
check('it shows a page and runs its JavaScript (headless)',
      as_user('chromium --headless --disable-gpu --dump-dom file:///tmp/page.html 2>/tmp/chr-headless.log | '
              'grep -o CHROMIUM-RENDERED-JS'), 'CHROMIUM-RENDERED-JS', 600)
check('... with its own sandbox (user namespaces work here)',
      'grep -q "No usable sandbox" /tmp/chr-headless.log || echo SAND""BOX-OK; tail -3 /tmp/chr-headless.log', 'SANDBOX-OK')
check('"Web browser (sandbox)": Chromium inside my-sandbox, its own sandbox inside that',
      as_user('my-sandbox chromium --headless --disable-gpu --dump-dom data:text/html,SANDBOXED-PAGE 2>/tmp/chr-sb.log | '
              'grep -o SANDBOXED-PAGE; grep -c "No usable sandbox" /tmp/chr-sb.log'), 'SANDBOXED-PAGE', 600)
# 1.8.0: the browser itself, chromium.bin, starts only through the guard of
# /usr/bin/chromium, with the permissions: my-guard closed it (it names it in
# "# my-guard-also:"). It is in /usr/lib/chromium/.my-guard (root:my-guard
# 0710; the program 0755: Chromium's own sandbox needs it readable), its
# place has a file nobody may start; my-guard-exec opens it for the starter.
out = vm.run('ls -l /usr/lib/chromium/chromium.bin /usr/lib/chromium/.my-guard/chromium.bin /usr/lib/libmy-guard-exe.so '
             '| awk \'{ print $1, $3, $NF }\'; ls -ld /usr/lib/chromium/.my-guard | awk \'{ print $1, $3, $4 }\'; '
             'head -c 17 /usr/lib/chromium/chromium.bin; echo; cat /var/lib/my-guard/closed; '
             'grep -c "^# my-guard-also: /usr/lib/chromium/chromium.bin" /usr/bin/.my-guard/chromium', 30)
body = VM.body(out)
results.append(('chromium.bin closed: in .my-guard (root:my-guard 0710, the program 0755), a file nobody may start '
                'at its place, listed in /var/lib/my-guard/closed',
                '-rw-r--r-- root /usr/lib/chromium/chromium.bin' in body and
                '-rwxr-xr-x root /usr/lib/chromium/.my-guard/chromium.bin' in body and
                'drwx--x--- root my-guard' in body and '# my-guard closed' in body and
                '/usr/lib/libmy-guard-exe.so' in body and
                re.search(r'^/usr/lib/chromium/chromium\.bin\s*$', body, re.M) is not None, body.strip()[-600:]))
print(('PASS ' if results[-1][1] else 'FAIL ') + results[-1][0] + '\n    ' + body.strip()[-600:], flush=True)
check('started directly by a user, chromium.bin says Permission denied (at its place and in .my-guard)',
      'su dominic -c "/usr/lib/chromium/chromium.bin --version; /usr/lib/chromium/.my-guard/chromium.bin --version" 2>&1 | '
      'grep -c "Permission denied"', '2')
check('... my-guard-exec doesn\'t take its place for a guard',
      'su dominic -c "/usr/libexec/my-guard-exec /usr/lib/chromium/chromium.bin --version" 2>&1', 'not a guard')
check('... the starter behind it, started directly, goes through the guard',
      as_user('/usr/lib/chromium/chromium --version'), 'Chromium 156')
# with permissions that take something from it: the starter in my-run's
# sandbox, chromium.bin from its open file there, Chromium's sandbox inside
# (home=downloads: a home of its own it can write; with home=read Chromium
# can't make its profile, also not headless's temporary one)
vm.run(as_user(perms_add('chromium camera=no microphone=yes home=downloads')), 30)
check('with restricted permissions Chromium shows a page (headless, in its sandbox)',
      as_user('chromium --headless --disable-gpu --dump-dom data:text/html,RESTRICTED-PAGE 2>/tmp/chr-perm.log | '
              'grep -o RESTRICTED-PAGE; echo NOSANDBOX=$(grep -c "No usable sandbox" /tmp/chr-perm.log)'),
      'RESTRICTED-PAGE', 600)
vm.run(as_user('(chromium --headless --disable-gpu --remote-debugging-port=9226 about:blank >/dev/null 2>&1 &)'), 30)
time.sleep(25)
check('... it runs in a mount namespace of its own (my-run\'s sandbox), from .my-guard',
      chromium_procs() + 'for p in $P; do case "$(tr "\\0" " " < /proc/$p/cmdline)" in *--type=*) ;; *) B=$p ;; esac; '
      'done; echo B=$B; readlink /proc/$B/exe; [ -n "$B" ] && '
      '[ "$(readlink /proc/$B/ns/mnt)" != "$(readlink /proc/1/ns/mnt)" ] && echo OWN-MOUNTS', 'OWN-MOUNTS')
vm.run(kill_f('remote-debugging-port=9226') + '; sleep 2; ' +
       as_user(perms_del('chromium')), 30)
# its window, with the screen reader on: Chromium then tells AT-SPI what is
# on the page (the chromium wrapper adds --force-renderer-accessibility).
# Which page it shows: asked through its debugging port (test only; that
# needs a profile folder of its own)
vm.run('rm -f /tmp/reader.log', 30)
vm.run(as_user('MY_READER_LOG=/tmp/reader.log my-reader --stop; MY_READER_LOG=/tmp/reader.log my-reader --toggle'), 60)
time.sleep(10)
vm.run(as_user('(chromium --user-data-dir=/tmp/chr-profile --remote-debugging-port=9222 file:///tmp/page.html '
               '>/tmp/chr.log 2>&1 &)'), 30)
time.sleep(90)
vm.shot(SHOTS + '/11-chromium.png')
check('the browser window shows the page', 'wget -qO- http://127.0.0.1:9222/json/list', 'Test page')
# (1.8.0: the screen reader finds Chromium by /proc/PID/exe, which its user
# may read: the program from .my-guard, named after /usr/lib/chromium/)
check('the running browser is chromium.bin from .my-guard, as its user sees it',
      chromium_procs() + 'for p in $P; do case "$(tr "\\0" " " < /proc/$p/cmdline)" in *--type=*) ;; *) B=$p ;; esac; '
      'done; su dominic -c "readlink /proc/$B/exe"', '/usr/lib/chromium/.my-guard/chromium.bin')
check('its pages run in a sandbox of their own (another user namespace)',
      procs('--type=renderer') + 'p=${P# }; p=${p%% *}; echo P=$p; [ -n "$p" ] && '
      '[ "$(readlink /proc/$p/ns/user)" != "$(readlink /proc/1/ns/user)" ] && echo OWN-USERNS', 'OWN-USERNS')
check('with the screen reader on it was started with accessibility',
      chromium_procs() + 'for p in $P; do tr "\\0" " " < /proc/$p/cmdline; echo; done | head -2',
      '--force-renderer-accessibility')
m = mark(); vm.keys('tab'); time.sleep(6)
check('the reader says the link Tab goes to', said_since(m), 'First link here')
m = mark(); vm.keys('tab'); time.sleep(6)
check('... and the next one', said_since(m), 'Second link here')
# 1.7.0: while the reader runs, org.a11y.Status says so (IsEnabled: GTK 4,
# Qt and a starting Chromium look at it); off again after it
A11Y = ('dbus-send --session --print-reply --dest=org.a11y.Bus /org/a11y/bus '
        'org.freedesktop.DBus.Properties.Get string:org.a11y.Status string:IsEnabled')
check('org.a11y.Status IsEnabled is on while the reader runs', as_user(A11Y), 'boolean true')
vm.run(kill_f('/usr/lib/chromium/chromium') + '; ' + as_user('my-reader --stop') + '; rm -rf /tmp/chr-profile', 60)
time.sleep(5)
check('... and off again after it', as_user(A11Y), 'boolean false')
# 1.7.0: the reader switched on while Chromium is open: Chromium shows its
# pages to AT-SPI only when it was started so, so the reader starts it again
# (SIGTERM saves its tabs, --restore-last-session brings them back)
BROWSER = (chromium_procs() +
           'for p in $P; do tr "\\0" " " < /proc/$p/cmdline; echo; done | grep -v -- --type=')
vm.run(as_user('(chromium --user-data-dir=/tmp/chr-profile --remote-debugging-port=9222 file:///tmp/page.html '
               '>/tmp/chr.log 2>&1 &)'), 30)
time.sleep(60)
check('Chromium started without the reader: no accessibility',
      BROWSER + ' | grep -c force-renderer-accessibility | sed "s/^/N=/"', 'N=0')
vm.run('rm -f /tmp/reader.log', 30)
vm.run(as_user('MY_READER_LOG=/tmp/reader.log my-reader --toggle'), 60)
time.sleep(60)
vm.shot(SHOTS + '/11b-chromium-restarted.png')
check('the reader switched on later starts Chromium again, with accessibility',
      BROWSER, '--force-renderer-accessibility')
check('... with its tabs back (--restore-last-session)', BROWSER, '--restore-last-session')
check('... and says so', 'cat /tmp/reader.log', 'Restarting the web browser')
check('... the page is open again', 'wget -qO- http://127.0.0.1:9222/json/list', 'Test page')
m = mark(); vm.keys('tab'); time.sleep(6)
check('reader started after Chromium: Tab reads the link', said_since(m), 'First link here')
# ... the title of a page that loads (the third link: the reading page)
vm.keys('tab'); time.sleep(4); vm.keys('tab'); time.sleep(4)
m = mark(); vm.keys('ret'); time.sleep(12)
vm.shot(SHOTS + '/11c-chromium-reading-page.png')
check('the title of a page that has loaded is said', said_since(m), 'Reading page')
# ... the reading keys (the same as the terminal's review keys): a new page
# is read from its top
m = mark(); vm.keys('ctrl-shift-end'); time.sleep(5)
check('Ctrl+Shift+End in Chromium reads the reading line (the top: the heading)', said_since(m), 'Reading test')
m = mark(); vm.keys('ctrl-shift-down'); time.sleep(5)
check('Ctrl+Shift+Down reads the next paragraph', said_since(m), 'Alpha paragraph one.')
m = mark(); vm.keys('ctrl-shift-down'); time.sleep(5)
check('... and the next, with its link in its place', said_since(m), 'Bravo paragraph two, with a link')
m = mark(); vm.keys('ctrl-shift-up'); time.sleep(5)
check('Ctrl+Shift+Up reads the paragraph before', said_since(m), 'Alpha paragraph one.')
m = mark(); vm.keys('ctrl-shift-home'); time.sleep(40)
check('Ctrl+Shift+Home reads all from there: several paragraphs', said_since(m), 'Delta paragraph four.')
check('... to the end of the page', said_since(m), 'Hotel paragraph eight.')
# ... and any key stops it (this needs speech that takes its time: eSpeak
# playing through aplay; it is the line the reading stopped at then)
for _ in range(8):
    vm.keys('ctrl-shift-up'); time.sleep(2)
time.sleep(4)
m = mark(); vm.keys('ctrl-shift-home'); time.sleep(3); vm.keys('esc'); time.sleep(20)
check('... a key stops reading all', 'echo N=$(' + said_since(m) + ' | grep -c "Hotel paragraph"); ' +
      said_since(m) + ' | tail -12', 'N=0')
# 1.8.0: the jump keys, on the navigation page in a new Chromium (the reader
# keeps running): Ctrl+Shift+H/L/F/S/X the next heading, link, form field,
# landmark, table, with Alt the previous one; Ctrl+Alt+Shift+arrows move
# through a table. A new page starts before its first line (the nav's links).
vm.run(kill_f('/usr/lib/chromium/chromium') + '; sleep 5; rm -rf /tmp/chr-profile', 60)
vm.run(as_user('(chromium --user-data-dir=/tmp/chr-profile --remote-debugging-port=9222 file:///tmp/nav.html '
               '>/tmp/chr.log 2>&1 &)'), 30)
time.sleep(90)
vm.shot(SHOTS + '/11d-chromium-navigation-page.png')
check('the navigation page is open', 'wget -qO- http://127.0.0.1:9222/json/list', 'Navigation page')
def nav(keys, name, want, wait=5):
    """press KEYS, check that the reader said WANT; returns the mark before"""
    m = mark(); vm.keys(keys); time.sleep(wait)
    check(name, said_since(m), want)
    return m
m = nav('ctrl-shift-h', 'Ctrl+Shift+H: the first heading', 'Main title')
check('... with its level', said_since(m), 'level 1')
nav('ctrl-shift-h', '... the next heading, level 2', 'Section two heading')
nav('ctrl-shift-down', 'Ctrl+Shift+Down goes on from the heading jumped to', 'Text with inline link')
nav('ctrl-alt-shift-h', 'Ctrl+Alt+Shift+H: the previous heading', 'Section two heading')
nav('ctrl-shift-h', '... next again: level 3', 'Deep heading three')
nav('ctrl-shift-h', '... and the next', 'Prices table')
nav('ctrl-shift-h', 'no heading after the last: "No next heading"', 'No next heading')
nav('ctrl-shift-end', '... the reading line stayed at the last heading', 'Prices table')
nav('ctrl-alt-shift-l', 'Ctrl+Alt+Shift+L: the previous link', 'inline link')
nav('ctrl-alt-shift-l', '... the one before it', 'News link')
nav('ctrl-alt-shift-l', '... and the first', 'Home link')
nav('ctrl-alt-shift-l', '"No previous link" before the first', 'No previous link')
nav('ctrl-shift-down', 'the reading line moved to the link (Ctrl+Shift+Down: the line after it)', 'Main title')
nav('ctrl-shift-f', 'Ctrl+Shift+F: the next form field (a text field)', 'Name')
nav('ctrl-shift-f', '... from the text field (it has the focus now) the next one: the check box', 'Agree box')
nav('ctrl-shift-f', '... the button', 'Send button')
nav('ctrl-shift-f', '"No next form field" after the last', 'No next form field')
nav('ctrl-alt-shift-f', 'Ctrl+Alt+Shift+F: the previous form field', 'Agree box')
m = nav('ctrl-alt-shift-s', 'Ctrl+Alt+Shift+S: the previous landmark (main)', 'main landmark')
check('... its first line read after it', said_since(m), 'Main title')
nav('ctrl-alt-shift-s', '... the one before: the navigation, with its name', 'Site, navigation landmark')
nav('ctrl-alt-shift-s', '"No previous landmark" before the first', 'No previous landmark')
nav('ctrl-shift-s', 'Ctrl+Shift+S: the next landmark', 'main landmark')
m = nav('ctrl-shift-x', 'Ctrl+Shift+X: the next table says its size', '3 rows, 3 columns')
check('... its caption and its first cell', said_since(m), 'Fruit prices. Fruit')
nav('ctrl-alt-shift-right', 'Ctrl+Alt+Shift+Right: the cell to the right', 'Price')
nav('ctrl-alt-shift-down', 'Ctrl+Alt+Shift+Down: the cell below, with the row header', 'Apple, 1 euro')
nav('ctrl-alt-shift-right', '... right: with the column header', 'Stock, in stock')
nav('ctrl-alt-shift-right', '"End of row" at the last column', 'End of row')
nav('ctrl-alt-shift-down', '... down again', 'Pear, sold out')
nav('ctrl-alt-shift-down', '"Bottom of column" at the last row', 'Bottom of column')
nav('ctrl-alt-shift-left', 'Ctrl+Alt+Shift+Left: the cell to the left, with its column header', 'Price, 2 euro')
nav('ctrl-alt-shift-up', 'Ctrl+Alt+Shift+Up: the cell above, with its row header', 'Apple, 1 euro')
nav('ctrl-shift-end', 'the reading line moved with the table keys', '1 euro')
nav('ctrl-shift-down', '... Ctrl+Shift+Down goes on from that cell', 'in stock')
for _ in range(4):
    vm.keys('ctrl-shift-down'); time.sleep(2)
nav('ctrl-shift-end', 'out of the table, on its last line', 'Last paragraph.')
nav('ctrl-alt-shift-left', 'the table keys outside a table: "Not in a table"', 'Not in a table')
nav('ctrl-alt-shift-x', 'Ctrl+Alt+Shift+X: the previous table', '3 rows, 3 columns')
nav('ctrl-alt-shift-x', '"No previous table" before the first', 'No previous table')
nav('ctrl-shift-up', 'Ctrl+Shift+Up from the first cell: the caption', 'Fruit prices')
nav('ctrl-shift-up', '... out of the table: the heading before it', 'Prices table')
nav('ctrl-shift-down', 'Ctrl+Shift+Down into the table says the table first', 'Table, 3 rows, 3 columns')
nav('ctrl-alt-shift-h', 'jumping back from the table: the heading before it', 'Prices table')
m = mark(); vm.keys('ctrl-shift-home'); time.sleep(40)
check('Ctrl+Shift+Home after jumping still reads all from there: the table', said_since(m), 'Pear')
check('... to the end of the page', said_since(m), 'Last paragraph.')
# a link jumped to has the keyboard focus: Enter follows it
nav('ctrl-alt-shift-l', 'from the end, the previous link', 'inline link')
nav('ctrl-alt-shift-l', '... and the one before', 'News link')
vm.keys('ret'); time.sleep(6)
check('Enter follows the link jumped to (it has the focus)', 'wget -qO- http://127.0.0.1:9222/json/list', 'nav.html#n2')
# 1.9.0: more jump keys, on a page of their own (the navigation page's
# checks stay as they are): Ctrl+Shift+K the next list, E the next image,
# 1...6 the next heading of that level, with Alt the previous one; and
# Ctrl+Shift+F7, the spoken list of the page's headings (Right: its links)
GIF = b'data:image/gif;base64,R0lGODlhAQABAIAAAP///wAAACH5BAEAAAAALAAAAAABAAEAAAICRAEAOw=='
MORE = base64.b64encode(b'<!doctype html><html><head><title>More page</title></head><body>'
                        b'<h1>Top heading</h1><p>Picture: <img src="' + GIF + b'" width="20" height="20" '
                        b'alt="Red square picture"></p>'
                        b'<h2>Fruits heading</h2><ul><li>Apple item</li><li>Pear item</li><li>Plum item</li></ul>'
                        b'<p>Middle text with <img src="' + GIF + b'" width="20" height="20" '
                        b'alt="Blue circle picture"> inside.</p>'
                        b'<h3>Small heading three</h3><ol><li>Step one item</li><li>Step two item</li></ol>'
                        b'<h2>Second level two</h2><p><a href="#m1">Alpha link</a> <a href="#m2">Bravo link</a></p>'
                        b'<h4>Tiny heading four</h4><p>End paragraph.</p></body></html>').decode()
vm.run('rm -f /tmp/more.b64', 30)
for i in range(0, len(MORE), 600):
    vm.run('printf %s ' + MORE[i:i + 600] + ' >> /tmp/more.b64', 30)
vm.run('base64 -d /tmp/more.b64 > /tmp/more.html; chmod 644 /tmp/more.html', 30)
vm.run(kill_f('/usr/lib/chromium/chromium') + '; sleep 5; rm -rf /tmp/chr-profile', 60)
vm.run(as_user('(chromium --user-data-dir=/tmp/chr-profile --remote-debugging-port=9222 file:///tmp/more.html '
               '>/tmp/chr.log 2>&1 &)'), 30)
time.sleep(90)
vm.shot(SHOTS + '/11e-chromium-more-page.png')
check('the page with lists and images is open', 'wget -qO- http://127.0.0.1:9222/json/list', 'More page')
m = nav('ctrl-shift-k', 'Ctrl+Shift+K: the first list, with its size', 'List, 3 items')
check('... and its first line', said_since(m), 'Apple item')
m = nav('ctrl-shift-k', '... the next list', 'List, 2 items')
check('... its first line', said_since(m), 'Step one item')
nav('ctrl-shift-k', '"No next list" after the last', 'No next list')
nav('ctrl-alt-shift-k', 'Ctrl+Alt+Shift+K: the previous list', 'List, 3 items')
nav('ctrl-alt-shift-k', '"No previous list" before the first', 'No previous list')
nav('ctrl-shift-e', 'Ctrl+Shift+E: the next image, its alt text and "image"', 'Blue circle picture, image')
nav('ctrl-shift-e', '"No next image" after the last', 'No next image')
nav('ctrl-alt-shift-e', 'Ctrl+Alt+Shift+E: the previous image', 'Red square picture, image')
nav('ctrl-alt-shift-e', '"No previous image" before the first', 'No previous image')
m = nav('ctrl-shift-2', 'Ctrl+Shift+2: the next heading of level 2', 'Fruits heading')
check('... with its level', said_since(m), 'level 2')
nav('ctrl-shift-2', '... the next one of level 2, past the level 3', 'Second level two')
nav('ctrl-shift-2', '"No next heading at level 2" after the last', 'No next heading at level 2')
nav('ctrl-alt-shift-3', 'Ctrl+Alt+Shift+3: the previous heading of level 3', 'Small heading three')
nav('ctrl-alt-shift-1', 'Ctrl+Alt+Shift+1: the previous one of level 1', 'Top heading')
nav('ctrl-shift-4', 'Ctrl+Shift+4: the next one of level 4, past the others', 'Tiny heading four')
nav('ctrl-shift-5', '"No next heading at level 5"', 'No next heading at level 5')
m = nav('ctrl-shift-f7', 'Ctrl+Shift+F7: the list of headings, with its size', 'List of headings, 5 items')
check('... it starts at the heading of the reading line, with its level and place',
      said_since(m), 'Tiny heading four, heading, level 4, 5 of 5')
# 1.10.0: and shows it in a window (my-reader-list), closed with the list
check('... and shows it in a window too (my-reader-list runs)',
      'echo N=$(ps | grep -v grep | grep -c my-reader-list)', 'N=1')
vm.shot(SHOTS + '/11e2-reader-list-window.png')
nav('up', 'in the list, Up: the heading before', 'Second level two, heading, level 2, 4 of 5')
nav('home', '... Home: the first', 'Top heading, heading, level 1, 1 of 5')
nav('up', '... "Top of list" above the first', 'Top of list')
nav('down', '... Down: the next', 'Fruits heading, heading, level 2, 2 of 5')
nav('end', '... End: the last', 'Tiny heading four, heading, level 4, 5 of 5')
m = nav('right', '... Right: the list of links', 'List of links, 2 items')
check('... at the last link before the reading line', said_since(m), 'Bravo link, link, 2 of 2')
nav('down', '... "Bottom of list" below the last', 'Bottom of list')
nav('left', '... Left: the headings again', 'List of headings, 5 items')
nav('esc', 'Escape closes the list', 'List closed')
check('... and its window (1.10.0)', 'echo N=$(ps | grep -v grep | grep -c my-reader-list)', 'N=0')
m = mark(); vm.keys('down'); time.sleep(5)
check('... the arrows are Chromium\'s again (the list says nothing)',
      'echo N=$(' + said_since(m) + ' | grep -c " of 5")', 'N=0')
nav('ctrl-shift-f7', 'the list again', 'List of headings')
nav('right', '... its links', 'Bravo link')
nav('up', '... the first link', 'Alpha link, link, 1 of 2')
nav('ret', 'Enter in the list goes to the link', 'Alpha link, link')
nav('ctrl-shift-end', '... the reading line went there', 'Alpha link')
vm.keys('ret'); time.sleep(6)
check('... the link has the focus: the next Enter (Chromium\'s again) follows it',
      'wget -qO- http://127.0.0.1:9222/json/list', 'more.html#m1')
# 1.10.0: the list's window follows Up/Down (MY_READER_LIST_LOG: what it
# shows) and never takes the keyboard: Chromium keeps it (Tab, Chromium's,
# goes on from the link that has the focus)
vm.run('rm -f /tmp/reader.log /tmp/list.log', 30)
vm.run(as_user('my-reader --stop; MY_READER_LOG=/tmp/reader.log MY_READER_LIST_LOG=/tmp/list.log my-reader --toggle'), 60)
time.sleep(10)
nav('ctrl-shift-f7', '1.10.0: the list again (a new reader)', 'List of headings')
time.sleep(3)
check('the window shows the list of headings, at the reader\'s entry', 'cat /tmp/list.log',
      'show: List of headings, 5 rows, row ')
nav('home', '... Home', 'Top heading, heading, level 1, 1 of 5')
check('... the window follows', 'tail -1 /tmp/list.log', 'select: List of headings, 5 rows, row 1: Top heading')
nav('down', '... Down', 'Fruits heading')
check('... the window follows Down', 'tail -1 /tmp/list.log', 'row 2: Fruits heading, heading, level 2')
nav('right', '... Right: the links', 'List of links, 2 items')
check('... the window shows the links', 'tail -1 /tmp/list.log', 'show: List of links, 2 rows')
vm.shot(SHOTS + '/11e3-reader-list-links.png')
nav('esc', '... Escape', 'List closed')
check('... the window is gone', 'echo N=$(ps | grep -v grep | grep -c my-reader-list)', 'N=0')
nav('tab', 'Chromium kept the keyboard while the window was open: Tab goes to the next link', 'Bravo link')
vm.run(kill_f('/usr/lib/chromium/chromium') + '; sleep 5; rm -rf /tmp/chr-profile', 60)
# 1.10.0: browse mode and focus mode (Ctrl+Shift+Space), on the navigation
# page: focus mode comes by itself in a text field (Tab), not in one jumped
# to; browse mode comes back when the focus leaves it; the key switches
vm.run(as_user('(chromium --user-data-dir=/tmp/chr-profile --remote-debugging-port=9222 file:///tmp/nav.html '
               '>/tmp/chr.log 2>&1 &)'), 30)
time.sleep(90)
check('the navigation page is open again', 'wget -qO- http://127.0.0.1:9222/json/list', 'Navigation page')
m = nav('ctrl-shift-f', 'Ctrl+Shift+F to the text field', 'Name')
check('... stays in browse mode (it was jumped to)', 'echo N=$(' + said_since(m) + ' | grep -c "Focus mode")', 'N=0')
nav('ctrl-shift-f', '... so Ctrl+Shift+F goes on from there', 'Agree box')
m = nav('shift-tab', 'Shift+Tab into the text field: "Focus mode" by itself', 'Focus mode')
check('... and the field', said_since(m), 'Name')
m = mark(); vm.type('ab'); time.sleep(5)
check('in focus mode typed letters are said', 'echo N=$(' + said_since(m) + ' | grep -c -x b)', 'N=1')
m = mark(); vm.keys('ctrl-shift-h'); time.sleep(5)
check('... and Ctrl+Shift+H is the page\'s (no heading said)',
      'echo N=$(' + said_since(m) + ' | grep -c heading)', 'N=0')
nav('ctrl-shift-spc', 'Ctrl+Shift+Space: "Browse mode"', 'Browse mode')
nav('ctrl-shift-h', '... the reader\'s keys again, in the text field: the next heading', 'Prices table')
nav('ctrl-shift-spc', 'Ctrl+Shift+Space again: "Focus mode"', 'Focus mode')
m = nav('tab', 'focus mode chosen with the key stays when the focus leaves the text field', 'Agree box')
check('... (no "Browse mode")', 'echo N=$(' + said_since(m) + ' | grep -c "Browse mode")', 'N=0')
nav('ctrl-shift-spc', '... the key: "Browse mode"', 'Browse mode')
nav('shift-tab', 'into the text field again: "Focus mode"', 'Focus mode')
m = nav('tab', 'out of it: "Browse mode" by itself', 'Browse mode')
check('... before what got the focus', said_since(m), 'Agree box')
nav('ctrl-alt-shift-h', '... and the reader\'s keys work again', 'Deep heading three')
# 1.11.0: the text around the caret is read as it moves, by the key that
# moved it (Left/Right the character, Ctrl+Left/Right the word moved over,
# Up/Down the line, Home/End the character, Ctrl+Home/End the line, with
# Shift what got selected), Backspace says what it deleted, Delete the
# character now at the caret; not in password fields, not in browse mode.
# And a Chromium window that comes back to the front with a text field
# focused brings focus mode. (Keys only, no letters but e, q, w: the
# session's layout is German.)
vm.run(kill_f('/usr/lib/chromium/chromium') + '; sleep 5; rm -rf /tmp/chr-profile', 60)
EDIT = base64.b64encode(b'<!doctype html><html><head><title>Edit page</title></head><body>'
                        b'<h1>Edit test</h1><p><label>Words <input type="text" value="ab cd"></label></p>'
                        b'<p><label>Notes <textarea rows="5">First row text\nSecond row words\n\nFourth row'
                        b'</textarea></label></p>'
                        b'<p><label>Secret <input type="password"></label></p>'
                        b'<p><a href="#e">Edit link</a></p></body></html>').decode()
vm.run('echo %s | base64 -d > /tmp/edit.html; chmod 644 /tmp/edit.html' % EDIT, 30)
vm.run(as_user('(chromium --user-data-dir=/tmp/chr-profile --remote-debugging-port=9222 file:///tmp/edit.html '
               '>/tmp/chr.log 2>&1 &)'), 30)
time.sleep(90)
check('the edit page is open', 'wget -qO- http://127.0.0.1:9222/json/list', 'Edit page')
def said_x(m, text):
    """shell: N = how many lines said since M are exactly TEXT"""
    return 'echo N=$(' + said_since(m) + ' | grep -c -x "%s")' % text
def key_says(keys, name, text, n=1, wait=5):
    """press KEYS, check that the reader said the line TEXT (N times)"""
    m = mark(); vm.keys(keys); time.sleep(wait)
    check(name, said_x(m, text), 'N=%d' % n)
    return m
nav('tab', 'Tab into the text field: "Focus mode"', 'Focus mode')
key_says('end', 'End: the character at the caret, at the end "blank"', 'blank')
key_says('home', 'Home: the first character', 'a')
key_says('right', 'Right: the character at the caret', 'b')
key_says('right', '... a space is said as "space"', 'space')
vm.keys('home'); time.sleep(3)
key_says('ctrl-right', 'Ctrl+Right: the word moved over', 'ab')
vm.keys('end'); time.sleep(3)
key_says('ctrl-left', 'Ctrl+Left: the word moved over', 'cd')
key_says('shift-right', 'Shift+Right: what got selected', 'c selected')
key_says('shift-right', '... and the next', 'd selected')
key_says('shift-left', 'Shift+Left: what got unselected', 'd unselected')
key_says('backspace', 'Backspace says what it deleted (the selected c)', 'c')
key_says('delete', 'Delete: the character now at the caret (the end: "blank")', 'blank')
m = key_says('e', 'a typed letter is said once (not as a caret move too)', 'e')
nav('tab', 'Tab to the text area', 'Notes')
vm.keys('ctrl-home'); time.sleep(3)              # (so that Ctrl+End moves, wherever the caret was)
key_says('ctrl-end', 'Ctrl+End: the line', 'Fourth row')
key_says('ctrl-home', 'Ctrl+Home: the line', 'First row text')
key_says('down', 'Down: the next line', 'Second row words')
key_says('down', '... an empty line: "blank"', 'blank')
key_says('up', 'Up: the line above', 'Second row words')
key_says('end', 'End: at the end of the line "blank"', 'blank')
key_says('ctrl-left', 'Ctrl+Left: the word', 'words')
nav('tab', 'Tab to the password field', 'Secret')
m = mark(); vm.type('qw'); vm.keys('left'); time.sleep(5)
check('a password field: neither typing nor the caret is said', 'echo N=$(' + said_since(m) + ' | wc -l)', 'N=0')
nav('shift-tab', 'back in the text area (still focus mode)', 'Notes')
# ... another window and back: focus mode again, said with the field
vm.run(as_user('my-settings >/dev/null 2>&1 &'), 30)
time.sleep(40)
vm.shot(SHOTS + '/11f-reader-other-window.png')
m = mark(); vm.run('killall my-settings; true', 30); time.sleep(10)
check('back in Chromium (another window closed): "Focus mode" with the text field', said_since(m), 'Focus mode')
check('... the field is said', said_since(m), 'Notes')
check('... "Focus mode" once', 'echo N=$(' + said_since(m) + ' | grep -c "Focus mode")', 'N=1')
m = mark(); vm.keys('ctrl-shift-h'); time.sleep(5)
check('... it is focus mode: Ctrl+Shift+H is the page\'s', 'echo N=$(' + said_since(m) + ' | grep -c heading)', 'N=0')
nav('ctrl-shift-spc', 'the key: "Browse mode"', 'Browse mode')
m = mark(); vm.keys('left'); time.sleep(5)
check('in browse mode the caret moving in a text field isn\'t read', 'echo N=$(' + said_since(m) + ' | wc -l)', 'N=0')
nav('tab', 'Tab to the link (the password field: Tab again)', 'Secret')
nav('tab', '... the link', 'Edit link')
vm.run(as_user('my-settings >/dev/null 2>&1 &'), 30)
time.sleep(40)
m = mark(); vm.run('killall my-settings; true', 30); time.sleep(10)
check('back in Chromium on a link: no mode said (it stays browse mode)',
      'echo N=$(' + said_since(m) + ' | grep -c -E "Focus mode|Browse mode")', 'N=0')
nav('ctrl-alt-shift-h', '... the reader\'s keys work', 'Edit test')
# 1.12.0: a click into a text reads the line it put the caret on; a drag what
# it selected (once the button is let go); a click that gave the text the
# focus says only the focus (with the text), not the line again. The clicks
# come through XTEST (like a mouse: XInput 2 raw button events too), where
# AT-SPI says the text area is on the screen (/tmp/click.py, ctypes: the
# image has no xdotool nor PyGObject).
CLICK_TOOL = '''#!/usr/bin/python3
# click.py APP NAME ROLE [DX DY [DX2 DY2]]: clicks DX, DY from the top left
# of the first showing object of the program APP (part of its AT-SPI name)
# named NAME ("-": any) with the role ROLE (AT-SPI's number, -1: any; 7, a
# check box: one not ticked), its middle without DX DY; drags to DX2 DY2
import ctypes, sys, time
app_part, want_name, want_role = sys.argv[1], sys.argv[2], int(sys.argv[3])
pts = [int(v) for v in sys.argv[4:]]
P, I = ctypes.c_void_p, ctypes.c_int
class Rect(ctypes.Structure):
    _fields_ = [("x", I), ("y", I), ("width", I), ("height", I)]
a = ctypes.CDLL("libatspi.so.0")
for n, r, t in (("atspi_get_desktop", P, [I]), ("atspi_accessible_get_child_count", I, [P, P]),
                ("atspi_accessible_get_child_at_index", P, [P, I, P]), ("atspi_accessible_get_name", P, [P, P]),
                ("atspi_accessible_get_role", I, [P, P]), ("atspi_accessible_get_state_set", P, [P]),
                ("atspi_state_set_contains", I, [P, I]), ("atspi_accessible_get_component_iface", P, [P]),
                ("atspi_component_get_extents", ctypes.POINTER(Rect), [P, I, P])):
    f = getattr(a, n); f.restype = r; f.argtypes = t
a.atspi_init()
def text(p):
    return ctypes.string_at(p).decode("utf-8", "replace") if p else ""
def find(o, depth):
    role = a.atspi_accessible_get_role(o, None)
    if (want_role < 0 or role == want_role) and (want_name == "-" or text(a.atspi_accessible_get_name(o, None)) == want_name):
        st = a.atspi_accessible_get_state_set(o)
        if st and a.atspi_state_set_contains(st, 25) and not (role == 7 and a.atspi_state_set_contains(st, 4)):
            return o
    if depth < 40:
        for i in range(a.atspi_accessible_get_child_count(o, None)):
            c = a.atspi_accessible_get_child_at_index(o, i, None)
            f = find(c, depth + 1) if c else None
            if f:
                return f
    return None
d = a.atspi_get_desktop(0)
found = None
for i in range(a.atspi_accessible_get_child_count(d, None)):
    app = a.atspi_accessible_get_child_at_index(d, i, None)
    if app and app_part.lower() in text(a.atspi_accessible_get_name(app, None)).lower():
        found = find(app, 0)
        if found:
            break
if not found:
    print("NOT-FOUND"); sys.exit(1)
r = a.atspi_component_get_extents(a.atspi_accessible_get_component_iface(found), 0, None).contents
if not pts:
    pts = [r.width // 2, r.height // 2]
x11 = ctypes.CDLL("libX11.so.6"); xt = ctypes.CDLL("libXtst.so.6")
x11.XOpenDisplay.restype = P; x11.XOpenDisplay.argtypes = [ctypes.c_char_p]
x11.XSync.argtypes = [P, I]
xt.XTestFakeMotionEvent.argtypes = [P, I, I, I, ctypes.c_ulong]
xt.XTestFakeButtonEvent.argtypes = [P, ctypes.c_uint, I, ctypes.c_ulong]
dpy = x11.XOpenDisplay(None)
def move(x, y):
    xt.XTestFakeMotionEvent(dpy, -1, r.x + x, r.y + y, 0); x11.XSync(dpy, 0); time.sleep(0.2)
move(pts[0], pts[1])
xt.XTestFakeButtonEvent(dpy, 1, 1, 0); x11.XSync(dpy, 0); time.sleep(0.3)
if len(pts) >= 4:
    for k in range(1, 6):
        move(pts[0] + (pts[2] - pts[0]) * k // 5, pts[1] + (pts[3] - pts[1]) * k // 5)
    time.sleep(0.5)
xt.XTestFakeButtonEvent(dpy, 1, 0, 0); x11.XSync(dpy, 0)
print("CLICKED %d %d (%d %d %dx%d)" % (r.x + pts[-2], r.y + pts[-1], r.x, r.y, r.width, r.height))
'''
GRAB_TOOL = '''#!/usr/bin/python3
# grab.py SECONDS: holds the keyboard (XGrabKeyboard on the root window)
import ctypes, sys, time
x11 = ctypes.CDLL("libX11.so.6")
x11.XOpenDisplay.restype = ctypes.c_void_p; x11.XOpenDisplay.argtypes = [ctypes.c_char_p]
x11.XDefaultRootWindow.restype = ctypes.c_ulong; x11.XDefaultRootWindow.argtypes = [ctypes.c_void_p]
x11.XGrabKeyboard.argtypes = [ctypes.c_void_p, ctypes.c_ulong, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_ulong]
x11.XSync.argtypes = [ctypes.c_void_p, ctypes.c_int]
dpy = x11.XOpenDisplay(None)
print("GRAB=%d" % x11.XGrabKeyboard(dpy, x11.XDefaultRootWindow(dpy), 0, 1, 1, 0), flush=True)
x11.XSync(dpy, 0)
time.sleep(float(sys.argv[1]))
'''
# 1.14.0: keys.py SECONDS: what a program on the display sees of the
# keyboard without having the focus (the holes of README, Limitations):
# XInput 2 raw key events (root window, all master devices), XQueryKeymap
# polled every 20 ms, and the RECORD extension (the key presses of all
# clients, through a second connection); prints the counts and SEES=yes
# (all three saw keys), SEES=none (none did) or SEES=some
KEYS_TOOL = '''#!/usr/bin/python3
import ctypes, sys, time
P, I, U = ctypes.c_void_p, ctypes.c_int, ctypes.c_ulong
x = ctypes.CDLL("libX11.so.6"); xi = ctypes.CDLL("libXi.so.6"); xt = ctypes.CDLL("libXtst.so.6")
x.XOpenDisplay.restype = P; x.XOpenDisplay.argtypes = [ctypes.c_char_p]
x.XDefaultRootWindow.restype = U; x.XDefaultRootWindow.argtypes = [P]
x.XQueryExtension.argtypes = [P, ctypes.c_char_p, ctypes.POINTER(I), ctypes.POINTER(I), ctypes.POINTER(I)]
x.XPending.argtypes = [P]; x.XNextEvent.argtypes = [P, P]; x.XSync.argtypes = [P, I]
x.XQueryKeymap.argtypes = [P, ctypes.c_char_p]
class Mask(ctypes.Structure):
    _fields_ = [("deviceid", I), ("mask_len", I), ("mask", ctypes.POINTER(ctypes.c_ubyte))]
xi.XIQueryVersion.argtypes = [P, ctypes.POINTER(I), ctypes.POINTER(I)]
xi.XISelectEvents.argtypes = [P, U, ctypes.POINTER(Mask), I]
dpy = x.XOpenDisplay(None)
op, ev, err = I(), I(), I()
x.XQueryExtension(dpy, b"XInputExtension", ctypes.byref(op), ctypes.byref(ev), ctypes.byref(err))
maj, mnr = I(2), I(2)
xi.XIQueryVersion(dpy, ctypes.byref(maj), ctypes.byref(mnr))
bits = (ctypes.c_ubyte * 4)(); bits[1] = 1 << 5                  # XI_RawKeyPress (13)
m = Mask(1, 4, bits)                                             # XIAllMasterDevices
xi.XISelectEvents(dpy, x.XDefaultRootWindow(dpy), ctypes.byref(m), 1)
x.XSync(dpy, 0)
class Data(ctypes.Structure):
    _fields_ = [("id_base", U), ("server_time", U), ("client_seq", U), ("category", I),
                ("client_swapped", I), ("data", ctypes.POINTER(ctypes.c_ubyte)), ("data_len", U)]
CB = ctypes.CFUNCTYPE(None, P, ctypes.POINTER(Data))
xt.XRecordAllocRange.restype = P
xt.XRecordCreateContext.restype = U
xt.XRecordCreateContext.argtypes = [P, I, ctypes.POINTER(U), I, ctypes.POINTER(P), I]
xt.XRecordEnableContextAsync.argtypes = [P, U, CB, P]
xt.XRecordProcessReplies.argtypes = [P]
xt.XRecordFreeData.argtypes = [ctypes.POINTER(Data)]
n = {"raw": 0, "poll": 0, "record": 0}
def on_record(closure, d):
    if d.contents.category == 0 and d.contents.data and d.contents.data[0] == 2:
        n["record"] += 1
    xt.XRecordFreeData(d)
cb = CB(on_record)
rdpy = x.XOpenDisplay(None)
rng = xt.XRecordAllocRange()
ctypes.memmove(rng + 18, bytes([2, 2]), 2)                       # device_events: KeyPress
clients = (U * 1)(3)                                             # XRecordAllClients
rngs = (P * 1)(rng)
ctx = xt.XRecordCreateContext(dpy, 0, clients, 1, rngs, 1)
x.XSync(dpy, 0)
rec = ctx != 0 and xt.XRecordEnableContextAsync(rdpy, ctx, cb, None) != 0
buf = ctypes.create_string_buffer(256); keys = ctypes.create_string_buffer(32)
down = False
end = time.time() + float(sys.argv[1])
while time.time() < end:
    while x.XPending(dpy):
        x.XNextEvent(dpy, buf)
        b = buf.raw
        if (int.from_bytes(b[0:4], "little") == 35 and int.from_bytes(b[32:36], "little") == op.value
                and int.from_bytes(b[36:40], "little") == 13):
            n["raw"] += 1
    x.XQueryKeymap(dpy, keys)
    now = any(keys.raw)
    if now and not down:
        n["poll"] += 1
    down = now
    if rec:
        xt.XRecordProcessReplies(rdpy)
    time.sleep(0.02)
print("RAW=%d POLL=%d RECORD=%d%s" % (n["raw"], n["poll"], n["record"], "" if rec else " (no RECORD)"), flush=True)
print("SEES=" + ("yes" if all(n.values()) else "none" if not any(n.values()) else "some"), flush=True)
'''
# 1.13.0: cdp.py STEP runs the JavaScript STEP in Chromium's page (the
# click page) through its DevTools (port 9222, a WebSocket by hand: the
# image has no websocket module): the program moving the caret itself,
# without a key or a click; prints DONE and the value
CDP_TOOL = '''#!/usr/bin/python3
import base64, json, os, socket, sys, urllib.request
T = "var t = document.querySelector('textarea'); "
STEPS = {
    "line3": T + "var i = t.value.indexOf('Row three'); t.setSelectionRange(i, i); i",
    "two": T + "var i = t.value.indexOf('two'); t.setSelectionRange(i, i + 3); i",
    "end": T + "t.setSelectionRange(t.value.length, t.value.length); t.value.length",
    "log": T + "var n = 0; var iv = setInterval(function () { n++; t.setRangeText(String.fromCharCode(10) + "
           "'Log line ' + n, t.value.length, t.value.length, 'end'); if (n >= 8) clearInterval(iv); }, 300); 8",
    "focus": "var f = document.querySelector('input'); f.focus(); f.setSelectionRange(0, 3); 3",
    "find": "document.getElementById('ff').focus(); 0",
}
pages = [p for p in json.load(urllib.request.urlopen("http://127.0.0.1:9222/json/list", timeout=10))
         if p.get("type") == "page"]
url = pages[0]["webSocketDebuggerUrl"]
host, path = url.split("//", 1)[1].split("/", 1)
s = socket.create_connection((host.split(":")[0], int(host.split(":")[1])), 10)
s.sendall(("GET /%s HTTP/1.1\\r\\nHost: %s\\r\\nUpgrade: websocket\\r\\nConnection: Upgrade\\r\\n"
           "Sec-WebSocket-Key: %s\\r\\nSec-WebSocket-Version: 13\\r\\n\\r\\n"
           % (path, host, base64.b64encode(os.urandom(16)).decode())).encode())
buf = b""
while b"\\r\\n\\r\\n" not in buf:
    d = s.recv(4096)
    if not d:
        print("NO-HANDSHAKE"); sys.exit(1)
    buf += d
if b" 101 " not in buf.split(b"\\r\\n", 1)[0]:
    print("REFUSED", buf.split(b"\\r\\n", 1)[0]); sys.exit(1)
rest = buf.split(b"\\r\\n\\r\\n", 1)[1]
msg = json.dumps({"id": 1, "method": "Runtime.evaluate",
                  "params": {"expression": STEPS[sys.argv[1]], "returnByValue": True}}).encode()
mask = os.urandom(4)
n = len(msg)
head = bytes([0x81]) + (bytes([0x80 | n]) if n < 126 else bytes([0x80 | 126]) + n.to_bytes(2, "big"))
s.sendall(head + mask + bytes(b ^ mask[i % 4] for i, b in enumerate(msg)))
def recv(k):
    global rest
    while len(rest) < k:
        d = s.recv(65536)
        if not d:
            print("CLOSED"); sys.exit(1)
        rest += d
    r, rest = rest[:k], rest[k:]
    return r
while True:
    b0, b1 = recv(2)
    k = b1 & 0x7f
    if k == 126:
        k = int.from_bytes(recv(2), "big")
    elif k == 127:
        k = int.from_bytes(recv(8), "big")
    data = recv(k)
    if b0 & 0x0f == 1:
        r = json.loads(data.decode())
        if r.get("id") == 1:
            print("DONE", json.dumps(r.get("result", {}).get("result", {}).get("value")))
            break
'''
for fname, src in (('click.py', CLICK_TOOL), ('grab.py', GRAB_TOOL), ('cdp.py', CDP_TOOL),
                   ('keys.py', KEYS_TOOL)):
    b64 = base64.b64encode(src.encode()).decode()
    vm.run('rm -f /tmp/tool.b64', 30)
    for i in range(0, len(b64), 600):
        vm.run('printf %s ' + b64[i:i + 600] + ' >> /tmp/tool.b64', 30)
    vm.run('base64 -d /tmp/tool.b64 > /tmp/%s; chmod 755 /tmp/%s' % (fname, fname), 30)
vm.run(kill_f('/usr/lib/chromium/chromium') + '; sleep 5; rm -rf /tmp/chr-profile', 60)
CLICKP = base64.b64encode(b'<!doctype html><html><head><title>Click page</title></head><body>'
                          b'<p><input aria-label="Jotfield" value="one two" autofocus></p>'
                          b'<p><textarea aria-label="Jotter" rows="6" cols="30" '
                          b'style="font: 20px/30px monospace; padding: 0; border: 1px solid">'
                          b'Row one text\nRow two words\nRow three here\nRow four end</textarea></p>'
                          # (1.14.0) a find field of the page's own, which
                          # selects the match in the text area below without
                          # giving it the focus (Enter: the next one), and
                          # two paragraphs for Chromium's own Find (Ctrl+F)
                          b'<p><input aria-label="Findfield" id="ff"></p>'
                          b'<p><textarea aria-label="Haystack" id="hs" rows="5" cols="30">'
                          b'Apples are red\nPears are green\nPlums are blue\nGrapes are green</textarea></p>'
                          b'<p>Zebra quokka meadow</p><p>Second quokka here</p>'
                          b'<script>var ff = document.getElementById("ff"), hs = document.getElementById("hs");'
                          b'function find(from) { var q = ff.value; if (!q) return;'
                          b' var i = hs.value.indexOf(q, from); if (i < 0) i = hs.value.indexOf(q);'
                          b' if (i >= 0) hs.setSelectionRange(i, i + q.length); }'
                          b'ff.addEventListener("input", function () { find(0); });'
                          b'ff.addEventListener("keydown", function (e) { if (e.key === "Enter") {'
                          b' e.preventDefault(); find(hs.selectionEnd); } });</script>'
                          b'</body></html>').decode()
vm.run('rm -f /tmp/click.b64', 30)                # (1.14.0: longer, in parts like the tools)
for i in range(0, len(CLICKP), 600):
    vm.run('printf %s ' + CLICKP[i:i + 600] + ' >> /tmp/click.b64', 30)
vm.run('base64 -d /tmp/click.b64 > /tmp/click.html; chmod 644 /tmp/click.html', 30)
vm.run(as_user('(chromium --user-data-dir=/tmp/chr-profile --remote-debugging-port=9222 file:///tmp/click.html '
               '>/tmp/chr.log 2>&1 &)'), 30)
time.sleep(90)
check('the click page is open', 'wget -qO- http://127.0.0.1:9222/json/list', 'Click page')
def click_says(args, name, wait=5):
    """click.py ARGS in Chromium's text area (the line k: 30 * k - 14 from its
    top); returns the mark before"""
    m = mark()
    check(name + ' (the click)', as_user('python3 /tmp/click.py chromium Jotter -1 ' + args), 'CLICKED')
    time.sleep(wait)
    return m
def count_x(m, text):
    return '$(' + said_since(m) + ' | grep -c -x "%s")' % text
m = click_says('40 46', 'a click into the text area that has no focus yet')
check('... says the text area (the focus)', said_since(m), 'Jotter')
# (the focus says the text with it, a line each in the log, the first one
# after "Jotter, entry, ": the line clicked is there once, not twice)
check('... not its line once more', 'echo N=%s' % count_x(m, 'Row two words'), 'N=1')
m = click_says('40 76', 'a click into the text area that has the focus')
check('... reads the line it put the caret on', 'echo N=' + count_x(m, 'Row three here'), 'N=1')
m = click_says('40 76', 'a click where the caret is already')
check('... says nothing', 'echo N=$(' + said_since(m) + ' | wc -l)', 'N=0')
m = click_says('3 16 40 16', 'a drag over the first line\'s start')
check('... says what it selected', 'echo N=$(' + said_since(m) + ' | grep -c " selected$")', 'N=1')
check('... not the line (it waited for the button)', 'echo N=' + count_x(m, 'Row one text'), 'N=0')
m = click_says('40 106', 'a click that ends the selection')
check('... reads the line', 'echo N=' + count_x(m, 'Row four end'), 'N=1')
vm.shot(SHOTS + '/12a-reader-click.png')
# 1.13.0: a caret the program moves itself (here the page's script, through
# DevTools: no key, no click) reads the line it went to, or what got
# selected, once; text the program appends at the caret (a log) isn't read;
# a typed letter is still said once, without the line; nothing in browse
# mode, nor when the program moves the focus too (the focus is said)
def cdp_says(step, name, wait=5):
    """cdp.py STEP; returns the mark before"""
    m = mark()
    check(name + ' (the script)', 'python3 /tmp/cdp.py ' + step, 'DONE')
    time.sleep(wait)
    return m
m = cdp_says('line3', 'the page puts the caret on the third line')
check('... reads that line', 'echo N=' + count_x(m, 'Row three here'), 'N=1')
check('... once, nothing else', 'echo N=$(' + said_since(m) + ' | wc -l)', 'N=1')
m = cdp_says('two', 'the page selects a word')
check('... says what is selected', 'echo N=' + count_x(m, 'two selected'), 'N=1')
m = cdp_says('end', 'the page puts the caret at the end')
check('... reads the last line', 'echo N=' + count_x(m, 'Row four end'), 'N=1')
m = cdp_says('log', 'the page appends 8 lines at the caret, 300 ms apart', wait=8)
check('... none of them is read', 'echo N=$(' + said_since(m) + ' | grep -c "Log line")', 'N=0')
m = mark(); vm.type('e'); time.sleep(5)
check('a typed letter is still said once', said_x(m, 'e'), 'N=1')
check('... not the line it moved the caret on', 'echo N=$(' + said_since(m) + ' | grep -c "Log line")', 'N=0')
nav('ctrl-shift-spc', 'the key: "Browse mode"', 'Browse mode')
m = cdp_says('line3', 'in browse mode the page moves the caret')
check('... nothing is read', 'echo N=$(' + said_since(m) + ' | wc -l)', 'N=0')
nav('ctrl-shift-spc', 'the key: "Focus mode" again', 'Focus mode')
m = cdp_says('focus', 'the page moves the focus to the text field and selects in it')
check('... the field is said', said_since(m), 'Jotfield')
check('... not what got selected (it came with the focus)',
      'echo N=$(' + said_since(m) + ' | grep -c " selected$")', 'N=0')
# 1.14.0: a Find bar keeps the focus in its field and selects the match in
# another text: the letter typed is said, then the line of the match, once
# (the rules are tested on the host, t_reader_caret.sh). Chromium reports
# nothing for a selection a page's script makes in a text area that hasn't
# the focus (no event at all: seen with an AT-SPI event log in the VM), so a
# page's own find field ("Findfield", selecting in "Haystack") gets only its
# letters read. Chromium's own Find bar (Ctrl+F) selects a paragraph of the
# page: its line is read, and the reading line goes there, also after
# Escape closed the bar.
m = cdp_says('find', "the page's find field gets the focus")
check('... it is said', said_since(m), 'Findfield')
m = mark(); vm.type('g'); time.sleep(5)
check("a letter typed in the page's find field is said once", said_x(m, 'g'), 'N=1')
check('... nothing else (Chromium reports no selection in the text area)',
      'echo N=$(' + said_since(m) + ' | wc -l)', 'N=1')
vm.shot(SHOTS + '/14a-reader-find-field.png')
m = mark(); vm.keys('ctrl-f'); time.sleep(5)
check('Chromium\'s Find bar (Ctrl+F) gets the focus (nothing found yet)',
      'echo N=$(' + said_since(m) + ' | grep -c quokka)', 'N=0')
m = mark(); vm.type('quokka'); time.sleep(6)
vm.shot(SHOTS + '/14b-reader-chromium-find.png')
check('typing in it reads the paragraph of the first match', said_x(m, 'Zebra quokka meadow'), 'N=1')
check('... once, not after every letter', 'echo N=$(' + said_since(m) + ' | grep -c "quokka")', 'N=1')
key_says('ret', 'Enter (find next): the next match\'s paragraph', 'Second quokka here')
# (Escape closes the bar; Chromium gives the page the focus, browse mode,
# and the reader keeps the reading line at the match read last; focus mode
# was chosen with the key above and stays so: the key again, browse mode)
vm.keys('esc'); time.sleep(5)
nav('ctrl-shift-spc', 'after Escape the key: "Browse mode"', 'Browse mode')
m = mark(); vm.keys('ctrl-shift-end'); time.sleep(5)
check('the reading line is at the match: Ctrl+Shift+End reads its paragraph',
      said_x(m, 'Second quokka here'), 'N=1')
# 1.18.0: also on a busy machine: the reader asked Chromium about the text
# before it looked at the key, which was too long ago then, and the match
# wasn't read (most times with six busy loops, now and then without: so
# three times)
vm.run('for i in 1 2 3 4 5 6; do (while :; do :; done) & echo $!; done > /tmp/busy.pids', 30)
for n in (1, 2, 3):
    vm.keys('esc'); time.sleep(2)
    vm.run('python3 /tmp/cdp.py find', 60); time.sleep(3)
    vm.keys('ctrl-f'); time.sleep(4)
    vm.keys('backspace'); time.sleep(4)          # (the bar has the last word in it, selected)
    m = mark(); vm.type('quokka'); time.sleep(10)
    check('(1.18.0) a busy machine, time %d: the first match is read, once' % n,
          'echo N=$(' + said_since(m) + ' | grep -c " quokka ")', 'N=1')
vm.run('kill $(cat /tmp/busy.pids); rm -f /tmp/busy.pids', 30)
vm.keys('esc'); time.sleep(5)
# 1.12.0: the Settings app's warning that the keyboard couldn't be reserved
# for the password dialog is an alert and announced: my-reader says it.
# Another program holds the keyboard (/tmp/grab.py: XGrabKeyboard); giving
# xcalc the camera back (a click on its check box: the pointer isn't
# grabbed) opens the dialog, which can't get it; after 2 s the warning.
# (1.14.0) The dialog is only the fallback when the password screen of its
# own is switched off, as here (/etc/my-distro/perms-prompt-off,
# root's), so "my-perms ask" says 5; the dialog then says that in red too.
vm.run(perms_put('xcalc camera=no microphone=yes home=full\\n'), 30)
vm.run('touch /etc/my-distro/perms-prompt-off', 30)
vm.run(as_user('my-settings --page permissions >/dev/null 2>&1 &'), 30)
time.sleep(40)
vm.run(as_user('(python3 /tmp/grab.py 60 >/tmp/grab.log 2>&1 &)'), 30)
time.sleep(3)
check('another program holds the keyboard', 'cat /tmp/grab.log', 'GRAB=0')
m = mark()
check('a click gives xcalc the camera back (its check box)', as_user('python3 /tmp/click.py settings - 7'), 'CLICKED')
time.sleep(10)
vm.shot(SHOTS + '/12b-password-dialog-warning.png')
check('(1.14.0) the screen of its own switched off: the dialog says it asks in the session instead',
      said_since(m), 'The password can\'t be asked on a screen of its own now')
check('the password dialog\'s warning is said', said_since(m), 'The keyboard could not be reserved for this window')
check('... once', 'echo N=$(' + said_since(m) + ' | grep -c "keyboard could not be reserved")', 'N=1')
vm.run(kill_f('/tmp/grab.py') + '; sleep 3', 30)
vm.keys('esc'); time.sleep(3)                    # (Cancel: the dialog has the keyboard now)
# 1.14.0: the same click with the screen on: the password is asked on a
# console of its own (my-perms-prompt), which says what is given back
# (the screen reader runs); the right password saves, Settings goes on
vm.run('rm -f /etc/my-distro/perms-prompt-off', 30)
check('a click gives xcalc the camera back again', as_user('python3 /tmp/click.py settings - 7'), 'CLICKED')
time.sleep(30)
vm.shot(SHOTS + '/12c-password-screen-from-settings.png')
check('... now the password is asked on a console of its own (12)', 'echo VT=$(cat /sys/class/tty/tty0/active)', 'VT=tty12')
check('... which says what is given back', 'cat /run/my-login/perms-prompt-speech.log', 'xcalc: the camera')
vm.keys('ctrl-alt-delete'); time.sleep(4)        # (1.19.0: no password field before that)
vm.type('dominic\n'); time.sleep(15)
check('... the right password: saved, the session\'s console back',
      'echo VT=$(cat /sys/class/tty/tty0/active) N=$(grep -c "^xcalc " ' + PERMS + ') S=$(pidof my-settings | wc -w)',
      'VT=tty7 N=0 S=1')
vm.run('killall my-settings; true', 30)
vm.run(perms_put(''), 30)
# 1.15.0: System logs' search field (it has the focus when the window opens):
# a letter typed is said once, Backspace says what it deleted, and nothing
# of the lines it filters is said (the list changes only where it differs).
# A field a program fills anew with each letter is read the same way (the
# rules: t_reader_caret.sh).
vm.run(as_user('(my-logs >/dev/null 2>&1 &)'), 30)
time.sleep(20)
m = mark(); vm.type('k'); time.sleep(6)
vm.shot(SHOTS + '/14c-reader-logs-search.png')
check('1.15.0: a letter typed in System logs\' search is said once', said_x(m, 'k'), 'N=1')
m = mark(); vm.type('e'); time.sleep(6)
check('... the next one too', said_x(m, 'e'), 'N=1')
check('... and nothing else (not the lines it filters)', 'echo N=$(' + said_since(m) + ' | wc -l)', 'N=1')
key_says('backspace', '... Backspace says what it deleted', 'e')
vm.run('killall my-logs; true', 30)
vm.run(kill_f('/usr/lib/chromium/chromium') + '; ' + as_user('my-reader --stop') + '; rm -rf /tmp/chr-profile', 60)
# 1.14.0: "my-perms ask" (what the Settings app runs) asks for the password
# on a screen of its own: an X server (:20) on console 12, root's. While it
# is shown a program on :0 sees none of the keys typed (/tmp/keys.py: XI2
# raw events, XQueryKeymap, RECORD; it does see them in the session).
# Escape, 2 minutes without a key and a crashed screen all cancel (exit 6)
# and bring console 7 back. The login screen's reader switch makes it
# speak (its log: /run/my-login/perms-prompt-speech.log). (vm.type and
# vm.keys go to the console that is shown.)
vm.run('touch /var/lib/my-distro/login-reader', 30)
ASK = ('({ grep -v "^#" ' + PERMS + ' | grep -v "^xcalc "; } | my-perms ask >/dev/null 2>&1; '
       'echo $? >/tmp/ask.rc) &')
STATE = ('echo RC=$(cat /tmp/ask.rc 2>/dev/null) VT=$(cat /sys/class/tty/tty0/active) '
         'N=$(grep -c "^xcalc " ' + PERMS + ')')
def ask_start(wait=30, key=True):
    """my-perms ask, its screen up; KEY: (1.19.0) Ctrl+Alt+Del pressed there"""
    vm.run(perms_put('xcalc camera=no microphone=yes home=full\\n') + '; rm -f /tmp/ask.rc; sleep 4', 30)
    vm.run(as_user('(' + ASK + ')'), 30)
    time.sleep(wait)
    if key:
        vm.keys('ctrl-alt-delete'); time.sleep(4)
# (1.19.0) xtest.py CODES SECONDS: presses the keys (X key codes, together) with
# XTEST, twice a second: 37 Ctrl, 64 Alt, 67 F1, 119 Del
XTEST_TOOL = '''import ctypes, sys, time
x = ctypes.CDLL("libX11.so.6"); t = ctypes.CDLL("libXtst.so.6")
x.XOpenDisplay.restype = ctypes.c_void_p
d = ctypes.c_void_p(x.XOpenDisplay(None))
codes = [int(c) for c in sys.argv[1].split(",")]
end = time.time() + float(sys.argv[2])
while time.time() < end:
    for c in codes: t.XTestFakeKeyEvent(d, c, 1, 0)
    for c in reversed(codes): t.XTestFakeKeyEvent(d, c, 0, 0)
    x.XSync(d, 0)
    time.sleep(0.5)
'''
b64 = base64.b64encode(XTEST_TOOL.encode()).decode()
vm.run('rm -f /tmp/xtest.b64', 30)
for i in range(0, len(b64), 600):
    vm.run('printf %s ' + b64[i:i + 600] + ' >> /tmp/xtest.b64', 30)
vm.run('base64 -d /tmp/xtest.b64 > /tmp/xtest.py; chmod 755 /tmp/xtest.py', 30)
def keys_start(seconds):
    vm.run('rm -f /tmp/keys.log', 30)
    vm.run(as_user('(python3 /tmp/keys.py %d >/tmp/keys.log 2>&1 &)' % seconds), 30)
    time.sleep(3)
# (each Shift held 500 ms: QEMU's 100 ms can fall between two polls of the
# key map when the VM is busy)
keys_start(8)
vm.keys('shift 500'); time.sleep(1); vm.keys('shift 500'); time.sleep(6)
check('in the session a program on :0 sees the keys (raw events, the key map, RECORD)', 'cat /tmp/keys.log', 'SEES=yes')
ask_start(key=False)
vm.shot(SHOTS + '/12d-password-screen.png')
check('my-perms ask: the password screen is on console 12', 'echo VT=$(cat /sys/class/tty/tty0/active)', 'VT=tty12')
check('... its X server (:20) runs as root', procs('Xorg :20 vt12') +
      'echo N=$(echo $P | wc -w) $(grep "^Uid:" /proc/${P# }/status | tr -s "\\t" " ")', 'N=1 Uid: 0 0 0 0')
check('... in a /tmp of its own: no lock file of :20 in the system\'s', 'echo L=$(ls /tmp/.X20-lock 2>/dev/null | wc -l)', 'L=0')
check('... it says what is given back, who asked and the field',
      'cat /run/my-login/perms-prompt-speech.log', 'xcalc: the camera')
# 1.19.0: no password before Ctrl+Alt+Del (my-secure-key)
check('(1.19.0) ... and to press Ctrl+Alt+Del', 'echo N=$(grep -c "Press Ctrl+Alt+Del to type your password" '
      '/run/my-login/perms-prompt-speech.log) P=$(grep -c "^Password" /run/my-login/perms-prompt-speech.log)', 'N=1 P=0')
vm.type('dominic\n'); time.sleep(10)
check('... the password typed without it: nothing happens', STATE, 'RC= VT=tty12 N=1')
vm.run(as_user('python3 /tmp/xtest.py 37,64,67 3') + '; sleep 3', 30)
check('... a program of the session can\'t switch the console away (Ctrl+Alt+F1 with XTEST)', STATE, 'RC= VT=tty12 N=1')
vm.run(as_user('python3 /tmp/xtest.py 37,64,119 3') + '; sleep 3', 30)
check('... nor press Ctrl+Alt+Del', 'echo P=$(grep -c "^Password" /run/my-login/perms-prompt-speech.log)', 'P=0')
vm.keys('ctrl-alt-delete'); time.sleep(4)
vm.shot(SHOTS + '/12d2-password-screen-key.png')
check('... Ctrl+Alt+Del: the password field ("Password")',
      'echo N=$(grep -c "^Password" /run/my-login/perms-prompt-speech.log)', 'N=1')
check('... my-perms is root\'s altogether now: the user can\'t stop it',
      as_user('P=; for d in /proc/[0-9]*; do [ "$(cat $d/comm 2>/dev/null)" = my-perms ] && P="$P ${d#/proc/}"; done; '
              'if [ -n "$P" ]; then kill -STOP $P 2>/dev/null; echo RC=$?; else echo NONE; fi'), 'RC=1')
keys_start(14)
vm.type('wrong\n'); time.sleep(8)
check('... a wrong password: it says so, the screen stays', 'echo VT=$(cat /sys/class/tty/tty0/active) N=$(grep -c "Wrong password" '
      '/run/my-login/perms-prompt-speech.log)', 'VT=tty12 N=1')
time.sleep(6)
check('... a program on :0 saw none of the keys typed there', 'cat /tmp/keys.log', 'SEES=none')
vm.type('dominic\n'); time.sleep(15)
check('... the right password: saved (0), console 7 back', STATE, 'RC=0 VT=tty7 N=0')
check('... the X server of the screen ended', procs('Xorg :20 vt12') + 'echo N=$(echo $P | wc -w)', 'N=0')
ask_start(key=False)
check('Escape: (the screen is up)', 'echo VT=$(cat /sys/class/tty/tty0/active)', 'VT=tty12')
vm.keys('esc'); time.sleep(10)
check('... cancels (6), console 7 back, nothing saved', STATE, 'RC=6 VT=tty7 N=1')
ask_start(key=False)
check('2 minutes without a key: (the screen is up)', 'echo VT=$(cat /sys/class/tty/tty0/active)', 'VT=tty12')
time.sleep(125)
check('... cancel it (6), console 7 back', STATE, 'RC=6 VT=tty7 N=1')
ask_start(key=False)
check('a crashed screen: (it is up)', 'echo VT=$(cat /sys/class/tty/tty0/active)', 'VT=tty12')
vm.run(procs('my-perms-prompt --user') + '[ -n "$P" ] && kill -9 $P', 30)
time.sleep(15)
check('... killed (kill -9): cancelled (6), console 7 back', STATE, 'RC=6 VT=tty7 N=1')
check('... its X server ended with it', procs('Xorg :20 vt12') + 'echo N=$(echo $P | wc -w)', 'N=0')
# 1.19.0: Ctrl+Alt+Del with no password screen open (my-secure-key): a screen
# of the system's own says that no password is asked for, whatever the
# session does with the keyboard; it closes nothing and doesn't restart the
# computer. SECURE: what it said.
SECURE = ('echo VT=$(cat /sys/class/tty/tty0/active) N=$(grep -c "not asking for a password.*%s" '
          '/run/my-login/perms-prompt-speech.log)')
VT_WM = 'echo VT=$(cat /sys/class/tty/tty0/active) WM=$(pidof openbox | wc -w) UP=$(( $(cut -d. -f1 /proc/uptime) > 300 ))'
RDR = procs('/usr/sbin/my-secure-key') + 'for p in $P; do grep -q "^Uid:.65531" /proc/$p/status && R=$p; done; '
check('(1.19.0) my-secure-key: its reader has no rights but the keyboards (its user, group, no capabilities, seccomp)',
      RDR + 'echo $(grep -E "^(Uid|CapEff|NoNewPrivs|Seccomp):" /proc/$R/status | tr -s "\\t\\n" "  ") '
      'ROOT=$(readlink /proc/$R/root)',
      'Uid: 65531 65531 65531 65531 CapEff: 0000000000000000 NoNewPrivs: 1 Seccomp: 2 ROOT=/dev/input')
check('... a user can\'t read or make keyboards nor take the screen',
      as_user('for f in /dev/input/event0 /dev/uinput /dev/dri/card0 /dev/fb0; do [ -r $f ] || [ -w $f ] || echo NO; done | '
              'grep -c NO'), '4')
vm.run(as_user('(python3 /tmp/grab.py 45 >/tmp/grab.log 2>&1 &)') + '; sleep 3', 30)
check('... a program of the session holds the keyboard', 'cat /tmp/grab.log', 'GRAB=0')
for key, what in (('ctrl-alt-delete', 'Ctrl+Alt+Del'), ('ctrl-alt-end', 'Ctrl+Alt+End')):
    vm.run('rm -f /run/my-login/perms-prompt-speech.log', 30)
    vm.keys(key); time.sleep(25)
    vm.shot(SHOTS + '/12e-%s.png' % key)
    check('... %s all the same: the system\'s own screen, whose session it was' % what, SECURE % 'session of dominic',
          'VT=tty12 N=1')
    vm.keys('ctrl-alt-f1'); time.sleep(3)
    check('... which can\'t be left with Ctrl+Alt+F1', VT_WM, 'VT=tty12')
    vm.keys('esc'); time.sleep(10)
    check('... Escape: the session again, as it was', VT_WM, 'VT=tty7 WM=1 UP=1')
vm.monitor('system_powerdown'); time.sleep(25)
check('... the power button does the same', VT_WM, 'VT=tty12 WM=1 UP=1')
vm.run(procs('my-perms-prompt --key') + '[ -n "$P" ] && kill -9 $P', 30)
time.sleep(12)
check('... that screen killed: the session again', VT_WM, 'VT=tty7 WM=1')
vm.monitor('mouse_button 3'); time.sleep(1.5)     # (left 1 + right 2)
check('... both mouse buttons for a second: nothing', VT_WM, 'VT=tty7')
time.sleep(25)
vm.monitor('mouse_button 0'); time.sleep(1)
check('... for 3 seconds: the system\'s own screen', VT_WM, 'VT=tty12')
vm.keys('esc'); time.sleep(10)
vm.run('chvt 1; sleep 3', 30)
check('... the consoles can be switched again', VT_WM, 'VT=tty1 WM=1')
vm.keys('ctrl-alt-delete'); time.sleep(25)
check('... Ctrl+Alt+Del on a text console: that screen, no restart', VT_WM, 'VT=tty12 WM=1 UP=1')
vm.keys('ret'); time.sleep(10)
check('... Enter: the text console again', VT_WM, 'VT=tty1 WM=1')
vm.run('chvt 7; sleep 3', 30)
vm.run('/etc/init.d/S47securekey stop; sleep 2', 30)
ask_start(10, key=False)
check('... without my-secure-key no password is asked (8)', STATE, 'RC=8 VT=tty7 N=1')
vm.run('/etc/init.d/S47securekey start; sleep 3', 30)
# 1.15.0: the password takes any character the session's layout types (the
# live system's German one: o umlaut and a umlaut on their own keys, the
# euro sign with AltGr, e acute with the dead key), as UTF-8; Backspace takes
# away a whole character; none of it is said. dominic's password is one
# with such characters meanwhile (openssl's hash of its UTF-8 bytes; the
# serial line stays ASCII: printf), then his own again. The Settings app's
# dialog ("my-perms set") takes it too.
# (the screen's X server writes its log into the screen's own /tmp (/var/log
# is /tmp in the image): read it through that X server's /proc/PID/root)
XLOG = procs('Xorg :20 vt12') + 'P=${P# }; XL=/proc/${P%% *}/root/tmp/Xorg.perms-prompt.log; '
PW8 = 'd\\303\\266\\342\\202\\254\\303\\251'          # (for printf: d, o umlaut, euro sign, e acute)
vm.run('cp /etc/shadow /tmp/shadow.bak; H=$(printf "%s" | openssl passwd -6 -stdin); '
       'sed -i "s|^dominic:[^:]*:|dominic:$H:|" /etc/shadow' % PW8, 30)
check('(1.15.0) a UTF-8 password: the dialog\'s way (my-perms set) takes it',
      as_user('{ printf "%s\\n"; grep -v "^#" %s; } | my-perms set; echo RC=$?' % (PW8, PERMS)), 'RC=0')
ask_start()
check('... on the screen: (it is up)', 'echo VT=$(cat /sys/class/tty/tty0/active)', 'VT=tty12')
check('... its X server has the session\'s layout (its keyboard section)',
      XLOG + 'grep -q "Applying InputClass \\"my-perms-prompt keyboard\\"" $XL && '
      'grep -q -i "xkb_*layout\\" \\"de\\"" $XL && echo LAYOUT=session', 'LAYOUT=session')
for k in ('d', 'semicolon', 'alt_r-e', 'equal', 'e', 'apostrophe', 'backspace', 'ret'):
    vm.keys(k); time.sleep(0.3)
time.sleep(15)
check('... d, o umlaut, AltGr+E (euro), the dead key and e (e acute), a umlaut and Backspace: '
      'the right password, saved (0), console 7 back', STATE, 'RC=0 VT=tty7 N=0')
check('... none of its characters said', 'echo SAID=$(grep -c -e "$(printf "\\303\\266")" -e "$(printf "\\342\\202\\254")" '
      '-e "$(printf "\\303\\251")" /run/my-login/perms-prompt-speech.log)', 'SAID=0')
# 1.15.0: a keyboard and a mouse plugged in while the screen is shown work:
# QEMU's USB ones added then (device_add); its X server adds them (udevd's
# events relayed into its network namespace: its log), with the session's
# layout, and the password is typed again (QEMU sends the keys to the
# keyboard added last)
ask_start()
check('a keyboard plugged in while the screen is shown: (it is up)', 'echo VT=$(cat /sys/class/tty/tty0/active)', 'VT=tty12')
vm.monitor('device_add usb-kbd,id=hotkbd')
vm.monitor('device_add usb-mouse,id=hotmouse')
time.sleep(8)
check('... its X server adds the keyboard', XLOG + 'grep -q "config/udev: Adding input device.*USB Keyboard" '
      '$XL && echo ADDED', 'ADDED')
check('... and the mouse', XLOG + 'grep -q "config/udev: Adding input device.*USB Mouse" '
      '$XL && echo ADDED', 'ADDED')
for k in ('d', 'semicolon', 'alt_r-e', 'equal', 'e', 'ret'):
    vm.keys(k); time.sleep(0.3)
time.sleep(15)
check('... the password typed on it: saved (0), console 7 back', STATE, 'RC=0 VT=tty7 N=0')
vm.monitor('device_del hotkbd')
vm.monitor('device_del hotmouse')
time.sleep(3)
# (1.16.0) the password screen starts on the session's current group, not the
# first. The session has "de,us" with a key that switches (grp:alt_shift_toggle);
# dominic's password is "yz" meanwhile: on the group "de" the keys Z then Y
# type it, on "us" the keys Y then Z (the physical keys QEMU sends: Y is z on
# the German layout). /tmp/lockgrp.py N switches the session to group N (as
# the switch key would: XkbLockGroup). Group "us" first (the bug: the screen
# started with "de" and typed "zy"), then "de", then "us" again on a keyboard
# plugged in while the screen is shown (the group is locked again for it).
LOCKGRP = '''import ctypes, sys
x = ctypes.CDLL("libX11.so.6")
x.XOpenDisplay.restype = ctypes.c_void_p; x.XOpenDisplay.argtypes = [ctypes.c_char_p]
x.XkbLockGroup.argtypes = [ctypes.c_void_p, ctypes.c_uint, ctypes.c_uint]
x.XSync.argtypes = [ctypes.c_void_p, ctypes.c_int]
d = x.XOpenDisplay(None)
x.XkbLockGroup(d, 0x100, int(sys.argv[1]))
x.XSync(d, 0)
'''
b64 = base64.b64encode(LOCKGRP.encode()).decode()
vm.run('printf %s ' + b64 + ' | base64 -d > /tmp/lockgrp.py; chmod 755 /tmp/lockgrp.py', 30)
layout0 = re.findall(r'layout:\s+(\S+)', vm.run(as_user('setxkbmap -query'), 30))
layout0 = layout0[-1] if layout0 else 'de'
vm.run('cp /etc/shadow /tmp/shadow.bak; H=$(printf "yz" | openssl passwd -6 -stdin); '
       'sed -i "s|^dominic:[^:]*:|dominic:$H:|" /etc/shadow', 30)
vm.run(as_user('setxkbmap de,us -option grp:alt_shift_toggle; python3 /tmp/lockgrp.py 1'), 30)
ask_start()
check('(1.16.0) the session is on the second group (us): the password screen is up',
      'echo VT=$(cat /sys/class/tty/tty0/active)', 'VT=tty12')
check('... its X server has the layout "de,us"', XLOG + 'grep -q -i "xkb_*layout\\" \\"de,us\\"" $XL && echo LAYOUT=both',
      'LAYOUT=both')
for k in ('y', 'z', 'ret'):
    vm.keys(k); time.sleep(0.3)
time.sleep(15)
check('... Y, Z typed on group "us" (not "de": that would type zy): the right password, saved (0)',
      STATE, 'RC=0 VT=tty7 N=0')
vm.run(as_user('python3 /tmp/lockgrp.py 0'), 30)
ask_start()
for k in ('z', 'y', 'ret'):
    vm.keys(k); time.sleep(0.3)
time.sleep(15)
check('... the session on the first group (de): Z, Y type "yz", saved (0)', STATE, 'RC=0 VT=tty7 N=0')
vm.run(as_user('python3 /tmp/lockgrp.py 1'), 30)
ask_start()
vm.monitor('device_add usb-kbd,id=hotkbd2')
time.sleep(8)
check('... a keyboard plugged in while the screen is shown (session on "us"): added',
      XLOG + 'grep -q "config/udev: Adding input device.*USB Keyboard" $XL && echo ADDED', 'ADDED')
for k in ('y', 'z', 'ret'):
    vm.keys(k); time.sleep(0.3)
time.sleep(15)
check('... Y, Z typed on it: the group "us" was locked for it too, saved (0)', STATE, 'RC=0 VT=tty7 N=0')
vm.monitor('device_del hotkbd2')
vm.run(as_user('setxkbmap -layout %s -option ""; setxkbmap -query | grep -c grp:' % layout0), 30)
vm.run('cp /tmp/shadow.bak /etc/shadow; rm -f /tmp/shadow.bak /tmp/ask.rc; ' + perms_put(''), 30)
time.sleep(3)
# 1.15.0: the screen lock takes the UTF-8 password too (the session's
# layout; my-checkpass gets the bytes as typed): a wrong one first (d,
# o umlaut), then the right one with Backspace. (Killed afterwards in any
# case, so the checks after it have the keyboard.)
LOCKED = 'echo LOCKS=$(ps | grep -v grep | grep -c "my-lock --background")'
vm.run(as_user('my-lock --background'), 60)
time.sleep(10)
for k in ('d', 'semicolon', 'ret'):
    vm.keys(k); time.sleep(0.3)
time.sleep(8)
check('(1.15.0) the screen lock: a wrong UTF-8 password keeps it locked', LOCKED, 'LOCKS=1')
for k in ('d', 'semicolon', 'alt_r-e', 'equal', 'e', 'apostrophe', 'backspace', 'ret'):
    vm.keys(k); time.sleep(0.3)
time.sleep(10)
check('... d, o umlaut, AltGr+E, the dead key and e, a umlaut and Backspace unlock it', LOCKED, 'LOCKS=0')
vm.run(kill_f('my-lock --background'), 30)
# (1.16.0) The text consoles have the system's layout (German here) in
# Unicode: my-console-keymap at the start (S01keymap) and when the layout
# changes. A console reads the UTF-8 the desktop types: a reader on console
# 3 (openvt) gets o umlaut, a umlaut, AltGr+E (euro), the dead keys ´, `
# and ^ with e, sharp s, and an a umlaut taken back with Backspace (UTF-8
# line editing: all of its two bytes). With the US layout loaded instead
# (as after a change in "Users and system") the o umlaut's key types ";".
# Then BusyBox login on console 2 takes dominic's UTF-8 password typed
# there (still "d, o umlaut, euro sign, e acute", as above). Console 7 back.
TYPED = 'echo TYPED=$(od -An -tx1 /tmp/vt3.typed 2>/dev/null | tr -d " \\n")'
def vt3_reader():
    # (-f: after the first reader console 3 stays allocated (in front), and
    # kbd's openvt refuses a VT in use without it: "vt 3 is in use", nothing read)
    vm.run('rm -f /tmp/vt3.typed; openvt -f -c 3 -s -- sh -c "head -n 1 >/tmp/vt3.typed"', 30)
    time.sleep(3)
check('(1.16.0) the consoles at the start: console 2 in Unicode mode', 'kbd_mode -C /dev/tty2', 'Unicode')
check('... the German layout loaded (the euro sign on a key)',
      '[ "$(dumpkeys -C /dev/tty2 2>/dev/null | grep -c -i -e euro -e "u+20ac")" -gt 0 ] && echo EURO=yes', 'EURO=yes')
vt3_reader()
for k in ('semicolon', 'apostrophe', 'alt_r-e', 'equal', 'e', 'shift-equal', 'e', 'grave_accent', 'e',
          'minus', 'apostrophe', 'backspace', 'ret'):
    vm.keys(k); time.sleep(0.3)
time.sleep(3)
vm.shot(SHOTS + '/12e-console-keys.png')
check('... console 3 reads o umlaut, a umlaut, euro sign, e acute, e grave, e circumflex, sharp s as UTF-8 '
      '(the last a umlaut and Backspace: gone)', TYPED, 'TYPED=c3b6c3a4e282acc3a9c3a8c3aac39f0a')
vm.run('my-console-keymap us', 30)
vt3_reader()
for k in ('semicolon', 'ret'):
    vm.keys(k); time.sleep(0.3)
time.sleep(3)
check('... "my-console-keymap us" (a change of layout): that key types ";"', TYPED, 'TYPED=3b0a')
# (the whole German layout loads again, its dead keys' table too: with 256
# combinations the kernel refused that one, "KDSKBDIACRUC: Invalid argument")
check('... "my-console-keymap" back to the German layout: loaded (0), its dead keys\' table too',
      'my-console-keymap; echo RC=$? COMPOSE=$(dumpkeys -C /dev/tty2 --compose-only 2>/dev/null | grep -c "^compose")',
      'RC=0 COMPOSE=255')
# (1.17.0) Shift+AltGr (keymap 3) and Caps Lock (our keymaps' ShiftL_Lock,
# keymaps 16 and up: capitals beyond Latin-1, the Czech number row as in
# X); the Caps Lock light follows it. Then the passphrase prompt's way
# (my-console-keymap --initramfs: loadkmap, then the compose lines alone
# with loadkeys): the dead keys make letters beyond Latin-1 there too.
vt3_reader()
for k in ('shift-alt_r-s', 'caps_lock', 'apostrophe', 'q', '1', 'alt_r-l', 'shift-apostrophe', 'caps_lock',
          'apostrophe', 'ret'):
    vm.keys(k); time.sleep(0.3)
time.sleep(3)
check('(1.17.0) console 3: Shift+AltGr+S capital sharp s; Caps Lock: A umlaut, Q, 1, AltGr+L L stroke, '
      'Shift a umlaut; off: a umlaut', TYPED, 'TYPED=e1ba9ec3845131c581c3a4c3a40a')
vt3_reader()
vm.keys('caps_lock'); time.sleep(2)
check('... the Caps Lock light follows it (kbd-shiftllock)',
      'echo LIGHT=$(cat /sys/class/leds/*::capslock/brightness | head -n 1) '
      'TRIGGER=$(grep -c "\\[kbd-shiftllock\\]" /sys/class/leds/*::capslock/trigger | head -n 1)', 'LIGHT=1 TRIGGER=1')
for k in ('caps_lock', 'ret'):
    vm.keys(k); time.sleep(0.3)
vm.run('my-console-keymap cz', 30)
vt3_reader()
for k in ('2', 'caps_lock', '2', 'shift-2', '4', 'caps_lock', 'ret'):
    vm.keys(k); time.sleep(0.3)
time.sleep(3)
check('... Czech: e caron; Caps Lock: E caron, Shift 2, C caron (as in X)', TYPED, 'TYPED=c49bc49a32c48c0a')
vm.run('rm -rf /tmp/ird; mkdir /tmp/ird; my-console-keymap --initramfs /tmp/ird de; loadkeys -d; '
       'loadkmap </tmp/ird/keymap; loadkeys -q -u /tmp/ird/keymap.compose', 60)
vt3_reader()
for k in ('equal', 'c', 'shift-alt_r-s', 'ret'):
    vm.keys(k); time.sleep(0.3)
time.sleep(3)
check('... the passphrase prompt\'s way (loadkmap, compose lines): dead acute and c is c acute, then '
      'capital sharp s', TYPED, 'TYPED=c487e1ba9e0a')
vm.run('my-console-keymap; rm -rf /tmp/ird', 30)
VT2 = ('N=0; for d in /proc/[0-9]*; do [ "$(readlink $d/fd/0 2>/dev/null)" = /dev/tty2 ] && '
       'grep -q "^Uid:[[:space:]]*1000[[:space:]]" $d/status && N=$((N+1)); done; '
       '[ $N -gt 0 ] && echo LOGGEDIN=yes || echo LOGGEDIN=no')
vm.run('openvt -c 2 -s -- /bin/login', 30)
time.sleep(5)
vm.type('dominic\n')
time.sleep(4)
for k in ('d', 'semicolon', 'alt_r-e', 'equal', 'e', 'apostrophe', 'backspace', 'ret'):
    vm.keys(k); time.sleep(0.3)
time.sleep(10)
vm.shot(SHOTS + '/12f-console-login.png')
check('... BusyBox login on console 2: dominic, d, o umlaut, AltGr+E, the dead key and e, a umlaut and '
      'Backspace: logged in', VT2, 'LOGGEDIN=yes')
vm.run('for d in /proc/[0-9]*; do [ "$(readlink $d/fd/0 2>/dev/null)" = /dev/tty2 ] && kill -HUP ${d#/proc/}; done; '
       'rm -f /tmp/vt3.typed; chvt 7; sleep 3', 30)
check('... console 7 back', 'cat /sys/class/tty/tty0/active', 'tty7')
vm.run('cp /tmp/shadow.bak /etc/shadow; rm -f /tmp/shadow.bak', 30)
time.sleep(3)
vm.run('rm -f /var/lib/my-distro/login-reader /tmp/keys.log /tmp/ask.rc; ' + perms_put(''), 30)
# 1.9.0: a Chromium in a sandbox (restricted permissions: my-run's) open
# when the reader is switched on is started again too, through
# /usr/bin/chromium, so it comes back in its sandbox. my-run marks its
# sandboxes in bubblewrap's command line (MY_RUN_SANDBOX) and, while the
# reader runs, puts the accessibility bus' socket in and MY_READER_RUNS=1
# (the starter in the sandbox can't see the reader). Its page is in
# ~/Downloads (the sandbox has a /tmp of its own); its profile in the
# sandbox's home (~/.local/share/my-sandbox/chromium), where its tabs stay.
vm.run('mkdir -p /home/dominic/Downloads; cp /tmp/page.html /home/dominic/Downloads/page.html; '
       'chown -R dominic /home/dominic/Downloads', 30)
# (1.19.0: a sandbox has the bus from its start, through xdg-dbus-proxy, and
# nothing in it is restarted; without that filter it is as it was. So these
# checks start their programs with the filter away and put it back before the
# reader is switched on; the checks with it come after them)
NO_FILTER = 'mv /usr/bin/xdg-dbus-proxy /usr/bin/xdg-dbus-proxy.away'
FILTER = 'mv /usr/bin/xdg-dbus-proxy.away /usr/bin/xdg-dbus-proxy'
vm.run(NO_FILTER, 30)
vm.run(as_user(perms_add('chromium camera=no microphone=yes home=downloads') + '; my-run --sync'), 30)
vm.run(as_user('(chromium --no-first-run --remote-debugging-port=9222 file:///home/dominic/Downloads/page.html '
               '>/tmp/chr-sbx.log 2>&1 &)'), 30)
time.sleep(90)
vm.run(FILTER, 30)
SBX = (chromium_procs() + 'for p in $P; do case "$(tr "\\0" " " < /proc/$p/cmdline)" in *--type=*) ;; *) B=$p ;; esac; '
       'done; echo B=$B; ')
OWN = SBX + '[ -n "$B" ] && [ "$(readlink /proc/$B/ns/mnt)" != "$(readlink /proc/1/ns/mnt)" ] && echo OWN-MOUNTS'
check('a Chromium with restricted permissions, started without the reader: no accessibility',
      BROWSER + ' | grep -c force-renderer-accessibility | sed "s/^/N=/"', 'N=0')
check('... in its sandbox', OWN, 'OWN-MOUNTS')
check('... which my-run marked as a permissions sandbox',
      procs('--setenv MY_RUN_SANDBOX permissions') + '[ -n "$P" ] && echo MARK""ED', 'MARKED')
vm.run('rm -f /tmp/reader.log', 30)
vm.run(as_user('MY_READER_LOG=/tmp/reader.log my-reader --toggle'), 60)
time.sleep(90)
vm.shot(SHOTS + '/11f-chromium-sandbox-restarted.png')
check('the reader switched on later starts the sandboxed Chromium again, with accessibility',
      BROWSER, '--force-renderer-accessibility')
check('... with its tabs back (--restore-last-session)', BROWSER, '--restore-last-session')
check('... and says so', 'cat /tmp/reader.log', 'Restarting the web browser')
check('... (not "Close the web browser")',
      'echo N=$(grep -c "Close the web browser" /tmp/reader.log)', 'N=0')
check('... back in its sandbox', OWN, 'OWN-MOUNTS')
check('... a permissions sandbox again (through /usr/bin/chromium and my-run)',
      procs('--setenv MY_RUN_SANDBOX permissions') + '[ -n "$P" ] && echo MARK""ED', 'MARKED')
check('... with the accessibility bus\' socket in it', SBX + 'ls /proc/$B/root/run/user/1000/at-spi', 'bus')
check('... the page is open again', 'wget -qO- http://127.0.0.1:9222/json/list', 'Test page')
m = mark(); vm.keys('tab'); time.sleep(6)
check('the reader reads the sandboxed Chromium: Tab reads the link', said_since(m), 'First link here')
nav('ctrl-alt-shift-h', '... and its page (its window names the PID it has in the sandbox)', 'CHROMIUM-RENDERED-JS')
# ... and "Web browser (sandbox)" (my-sandbox chromium, no permissions line):
# through my-sandbox again, with its options
vm.run(kill_f('/usr/lib/chromium/chromium') + '; sleep 5; ' +
       as_user('my-reader --stop; ' + perms_del('chromium') + '; my-run --sync'), 60)
time.sleep(5)
vm.run(NO_FILTER, 30)
vm.run(as_user('(my-sandbox chromium --no-first-run --remote-debugging-port=9222 '
               'file:///home/dominic/Downloads/page.html >/tmp/chr-sbx.log 2>&1 &)'), 30)
time.sleep(90)
vm.run(FILTER, 30)
check('"Web browser (sandbox)": my-run marked it with my-sandbox\'s options',
      procs('--setenv MY_RUN_SANDBOX yes') + '[ -n "$P" ] && echo MARK""ED', 'MARKED')
vm.run('rm -f /tmp/reader.log', 30)
vm.run(as_user('MY_READER_LOG=/tmp/reader.log my-reader --toggle'), 60)
time.sleep(90)
check('the reader switched on later starts it again, with accessibility', BROWSER, '--force-renderer-accessibility')
check('... in my-sandbox\'s sandbox again (no permissions line: only my-sandbox puts it there)',
      procs('--setenv MY_RUN_SANDBOX yes') + '[ -n "$P" ] && echo MARK""ED', 'MARKED')
check('... and says so', 'cat /tmp/reader.log', 'Restarting the web browser')
check('... the page is open again', 'wget -qO- http://127.0.0.1:9222/json/list', 'Test page')
vm.run('rm -f /home/dominic/Downloads/page.html', 30)
vm.run(kill_f('/usr/lib/chromium/chromium') + '; ' + as_user('my-reader --stop') + '; rm -rf /tmp/chr-profile', 60)
# 1.10.0: other GTK programs in a my-run sandbox made before the reader ran
# are started again too, back in their sandbox: System logs (my-logs, with a
# permissions line; not guarded, so the reader sees GTK in /proc/PID/maps).
# A guarded program that is no GTK program (xcalc) is left as it is; my-guard
# lists the guarded GTK programs (the reader can't read their maps).
check('my-guard lists the guarded programs that talk to the accessibility bus',
      '[ -f /var/lib/my-guard/accessible ] && echo LIST-OK; cat /var/lib/my-guard/accessible', 'LIST-OK')
check('... xcalc isn\'t one', 'echo N=$(grep -c xcalc /var/lib/my-guard/accessible)', 'N=0')
# 1.12.0: by the real libraries, not only by naming them: guard-libs follows
# the ELF dependencies through the image's libraries (a guarded program is
# unreadable for its user; my-guard runs as root)
check('guard-libs finds GTK for System logs by its libraries',
      'echo G=$(python3 -I /usr/lib/my-distro/guard-libs / /usr/bin/my-logs >/dev/null 2>&1; echo $?)', 'G=0')
check('... and for the file manager',
      'echo G=$(python3 -I /usr/lib/my-distro/guard-libs / /usr/bin/pcmanfm >/dev/null 2>&1; echo $?)', 'G=0')
check('... and none for xcalc (Xaw) nor for a script',
      'echo G=$(python3 -I /usr/lib/my-distro/guard-libs / /usr/bin/xcalc /usr/lib/my-distro/autostart >/dev/null 2>&1; echo $?)', 'G=1')
check('another run of my-guard leaves the list as it is (xcalc still not in it)',
      'cp /var/lib/my-guard/accessible /tmp/acc1; sh /usr/sbin/my-guard / >/dev/null 2>&1; '
      'echo S=$(cmp -s /tmp/acc1 /var/lib/my-guard/accessible; echo $?) X=$(grep -c xcalc /var/lib/my-guard/accessible)', 'S=0 X=0')
vm.run(as_user(perms_add('my-logs camera=no microphone=yes home=read') + '; ' +
               perms_add('xcalc camera=no microphone=yes home=read') + '; my-run --sync'), 30)
vm.run(NO_FILTER, 30)
vm.run(as_user('(my-run /usr/bin/my-logs >/dev/null 2>&1 &); (/usr/bin/xcalc >/dev/null 2>&1 &)'), 30)
time.sleep(30)
vm.run(FILTER, 30)
LOGS = (procs('MY_RUN_SANDBOX permissions') +
        'for p in $P; do tr "\\0" " " < /proc/$p/cmdline; echo; done | grep /usr/bin/my-logs | head -1')
XCALC = ('for d in /proc/[0-9]*; do case "$(tr "\\0" " " < $d/cmdline 2>/dev/null)" in '
         '"/usr/bin/xcalc"*) echo ${d#/proc/};; esac; done')
check('System logs runs in a permissions sandbox', LOGS, '/usr/bin/my-logs')
check('... made without the reader (no accessibility bus in it)', LOGS + ' | grep -c MY_READER_RUNS | sed "s/^/N=/"', 'N=0')
check('xcalc runs in a permissions sandbox too', XCALC + ' > /tmp/xcalc.pid; cat /tmp/xcalc.pid; [ -s /tmp/xcalc.pid ] && '
      '[ "$(readlink /proc/$(head -1 /tmp/xcalc.pid)/ns/mnt)" != "$(readlink /proc/1/ns/mnt)" ] && echo OWN-MOUNTS', 'OWN-MOUNTS')
vm.run('rm -f /tmp/reader.log', 30)
vm.run(as_user('MY_READER_LOG=/tmp/reader.log my-reader --toggle'), 60)
time.sleep(40)
vm.shot(SHOTS + '/11g-sandboxed-gtk-restarted.png')
check('the reader switched on later starts System logs again, its sandbox with the accessibility bus',
      LOGS, 'MY_READER_RUNS 1')
check('... back in a sandbox of its own',
      'for d in /proc/[0-9]*; do case "$(tr "\\0" " " < $d/cmdline 2>/dev/null)" in "/usr/bin/my-logs"*) B=${d#/proc/};; esac; done; '
      'echo B=$B; [ -n "$B" ] && [ "$(readlink /proc/$B/ns/mnt)" != "$(readlink /proc/1/ns/mnt)" ] && echo OWN-MOUNTS', 'OWN-MOUNTS')
check('... and says so', 'cat /tmp/reader.log', 'Restarting my-logs for the screen reader')
check('xcalc (no GTK program) is left as it was (the same process)',
      XCALC + ' > /tmp/xcalc.pid2; [ -s /tmp/xcalc.pid ] && cmp -s /tmp/xcalc.pid /tmp/xcalc.pid2 && echo SAME''PID', 'SAMEPID')
# (1.16.0: a restart wouldn't help it: the reader names it once, with its
# toolkit, which my-power libs tells it, as xcalc is guarded)
check('(1.16.0) ... and is named once, with its toolkit, as one the reader can\'t read',
      'echo N=$(grep -c "xcalc (Xaw)" /tmp/reader.log)', 'N=1')
check('(1.16.0) ... in the sentence for those', 'cat /tmp/reader.log', 'The screen reader can\'t read xcalc (Xaw)')
# (the window that came back is the active one: Tab goes from its search
# field to its Refresh button, which the reader now says)
m = mark(); vm.keys('tab'); time.sleep(5)
check('the reader reads the restarted program: Tab reads its button', said_since(m), 'Refresh')
vm.run(kill_f('/usr/bin/my-logs') + '; ' + kill_f('/usr/bin/xcalc') + '; sleep 2; ' +
       as_user('my-reader --stop; ' + perms_del('my-logs') + '; ' + perms_del('xcalc') + '; my-run --sync') + '; rm -f /tmp/xcalc.pid /tmp/xcalc.pid2', 60)
# 1.11.0: a script (#!/usr/bin/python3) in a my-run sandbox made before the
# reader ran: its process is "/usr/bin/python3 SCRIPT", which my-run would
# start without its sandbox (your permissions name the script). The reader
# starts the script itself again (its full path, its first line names
# python3), back in its sandbox. The image has no PyGObject: the script
# draws its GTK 3 window through ctypes (GTK in its maps, like a PyGObject
# program's). Started by a relative path (./a11y-rel) it couldn't be until
# 1.16.0 (the reader left it and said so); now the path is made full with
# the folder it runs in (the same file: the same inode). (No Qt program in the image: the Qt part of
# the detection is checked on the host, tests/t_reader_restart.sh, and with
# the Software app's Qt program, Pixeltool, in tests/t_pkg.py (1.12.0: the
# live system here installs no packages); here that the restarted program
# gets Qt's accessibility switch.)
A11Y_TOOL = '''#!/usr/bin/python3
import ctypes, os, sys
name = os.path.basename(sys.argv[0]).encode()
glib = ctypes.CDLL("libglib-2.0.so.0")
gtk = ctypes.CDLL("libgtk-3.so.0")
glib.g_set_prgname(name)
gtk.gtk_init(None, None)
gtk.gtk_window_new.restype = ctypes.c_void_p
gtk.gtk_button_new_with_label.restype = ctypes.c_void_p
w = ctypes.c_void_p(gtk.gtk_window_new(0))
gtk.gtk_window_set_title(w, name + b" window")
b = ctypes.c_void_p(gtk.gtk_button_new_with_label(b"Script button"))
gtk.gtk_container_add(w, b)
gtk.gtk_widget_show_all(w)
gtk.gtk_main()
'''
TOOL_B64 = base64.b64encode(A11Y_TOOL.encode()).decode()
vm.run('rm -f /tmp/tool.b64', 30)
for i in range(0, len(TOOL_B64), 600):
    vm.run('printf %s ' + TOOL_B64[i:i + 600] + ' >> /tmp/tool.b64', 30)
vm.run('base64 -d /tmp/tool.b64 > /home/dominic/a11y-tool; cp /home/dominic/a11y-tool /home/dominic/a11y-rel; '
       'chown dominic /home/dominic/a11y-tool /home/dominic/a11y-rel; chmod 755 /home/dominic/a11y-tool /home/dominic/a11y-rel', 30)
vm.run(as_user(perms_add('a11y-tool camera=no microphone=yes home=read') + '; ' +
               perms_add('a11y-rel camera=no microphone=yes home=read') + '; my-run --sync'), 30)
vm.run(NO_FILTER, 30)
vm.run(as_user('(my-run /home/dominic/a11y-tool >/tmp/a11y-tool.log 2>&1 &); '
               '(cd /home/dominic && my-run ./a11y-rel >/tmp/a11y-rel.log 2>&1 &)'), 30)
time.sleep(30)
vm.run(FILTER, 30)
TOOL_BOX = (procs('MY_RUN_SANDBOX permissions') +
            'for p in $P; do tr "\\0" " " < /proc/$p/cmdline; echo; done | grep /home/dominic/a11y-tool | head -1')
TOOL = ('B=; for d in /proc/[0-9]*; do case "$(tr "\\0" " " < $d/cmdline 2>/dev/null)" in '
        '"/usr/bin/python3 /home/dominic/a11y-tool"*) B=${d#/proc/};; esac; done; echo B=$B; ')
REL = ('for d in /proc/[0-9]*; do case "$(tr "\\0" " " < $d/cmdline 2>/dev/null)" in '
       '"/usr/bin/python3 ./a11y-rel"*) echo ${d#/proc/};; esac; done')
check('a Python script runs in a permissions sandbox, as "/usr/bin/python3 SCRIPT"', TOOL +
      '[ -n "$B" ] && [ "$(readlink /proc/$B/ns/mnt)" != "$(readlink /proc/1/ns/mnt)" ] && echo OWN-MOUNTS', 'OWN-MOUNTS')
check('... made without the reader', TOOL_BOX + ' | grep -c MY_READER_RUNS | sed "s/^/N=/"', 'N=0')
check('... with GTK 3 in its maps (a GTK program for the reader)',
      TOOL + 'grep -q libgtk-3 /proc/$B/maps && echo GTK-MAPPED', 'GTK-MAPPED')
check('the same script by a relative path runs in a sandbox too', REL + ' > /tmp/rel.pid; cat /tmp/rel.pid; [ -s /tmp/rel.pid ] && '
      '[ "$(readlink /proc/$(head -1 /tmp/rel.pid)/ns/mnt)" != "$(readlink /proc/1/ns/mnt)" ] && echo OWN-MOUNTS', 'OWN-MOUNTS')
vm.run('rm -f /tmp/reader.log', 30)
vm.run(as_user('MY_READER_LOG=/tmp/reader.log my-reader --toggle'), 60)
time.sleep(40)
vm.shot(SHOTS + '/11h-sandboxed-script-restarted.png')
check('the reader switched on later starts the script again, its sandbox with the accessibility bus',
      TOOL_BOX, 'MY_READER_RUNS 1')
check('... and Qt\'s accessibility switched on in it (my-run while the reader runs)',
      TOOL_BOX, 'QT_LINUX_ACCESSIBILITY_ALWAYS_ON 1')
check('... as "/usr/bin/python3 SCRIPT" again (my-run started the script, the kernel its interpreter), in a sandbox',
      TOOL + '[ -n "$B" ] && [ "$(readlink /proc/$B/ns/mnt)" != "$(readlink /proc/1/ns/mnt)" ] && echo OWN-MOUNTS', 'OWN-MOUNTS')
check('... with Qt\'s accessibility in its environment (the reader\'s restart)',
      TOOL + 'tr "\\0" "\\n" < /proc/$B/environ | grep QT_LINUX_ACCESSIBILITY_ALWAYS_ON', 'QT_LINUX_ACCESSIBILITY_ALWAYS_ON=1')
# (1.16.0: in one sentence with a11y-rel, which comes back too)
check('... and says so, by the script\'s name',
      'grep -q "Restarting .*a11y-tool.* for the screen reader" /tmp/reader.log && echo SA""ID', 'SAID')
check('(1.16.0) the script by a relative path is started again too, by its full path, in a sandbox',
      'for d in /proc/[0-9]*; do case "$(tr "\\0" " " < $d/cmdline 2>/dev/null)" in '
      '"/usr/bin/python3 /home/dominic/a11y-rel"*) B=${d#/proc/};; esac; done; echo B=$B; '
      '[ -n "$B" ] && [ "$(readlink /proc/$B/ns/mnt)" != "$(readlink /proc/1/ns/mnt)" ] && echo OWN-MOUNTS', 'OWN-MOUNTS')
check('(1.16.0) ... the old process is gone', REL + ' | wc -l | sed "s/^ */N=/"', 'N=0')
check('(1.16.0) ... and said', 'cat /tmp/reader.log', 'a11y-rel')
check('(1.16.0) ... not as one the reader can\'t start again',
      'echo N=$(grep -c "runs under an interpreter" /tmp/reader.log)', 'N=0')
check('(1.16.0) GTK 2\'s modules in the sandbox made while the reader runs (my-run)',
      TOOL_BOX, 'GTK2_MODULES gail:atk-bridge')
m = mark(); vm.keys('tab'); time.sleep(5)
check('the reader reads the restarted script: Tab reads its button', said_since(m), 'Script button')
vm.run(kill_f('/home/dominic/a11y-tool') + '; ' + kill_f('a11y-rel') + '; sleep 2; ' +
       as_user('my-reader --stop; ' + perms_del('a11y-tool') + '; ' + perms_del('a11y-rel') + '; my-run --sync') +
       '; rm -f /tmp/rel.pid /tmp/rel.pid2 /tmp/tool.b64 /home/dominic/a11y-tool /home/dominic/a11y-rel', 60)
# 1.16.0: what the reader asks about a program it can't read itself (a
# guarded one: its /proc/PID/maps and fd are root's): "my-power libs PID"
# (setuid root) names the toolkit libraries the running process loaded, only
# for the caller's own processes, only names from its list; the at-spi
# module GTK 2 needs is in the image (GTK 2 itself isn't)
check('(1.16.0) GTK 2\'s at-spi module is in the image',
      '[ -f /usr/lib/gtk-2.0/modules/libatk-bridge.so ] && echo HAS''IT', 'HASIT')
check('(1.16.0) my-power libs: one of the user\'s own programs (openbox: X11)',
      as_user('echo L=$(my-power libs $(pidof openbox | cut -d" " -f1))'), '/libX11.so')
check('(1.16.0) ... not another user\'s (PID 1: exit 1)', as_user('my-power libs 1 >/dev/null 2>&1; echo RC=$?'), 'RC=1')
check('(1.16.0) ... no folders, no addresses',
      as_user('echo N=$(my-power libs $(pidof openbox | cut -d" " -f1) | grep -c -v -e "^/lib[A-Za-z0-9._+-]*$" -e "^pty$")'), 'N=0')
vm.run(as_user('(/usr/bin/xcalc >/dev/null 2>&1 &)'), 30)
time.sleep(10)
vm.run(XCALC + ' > /tmp/xc.pid', 30)
check('(1.16.0) a guarded program (xcalc): its user can\'t read its maps',
      as_user('cat /proc/$(head -1 /tmp/xc.pid)/maps >/dev/null 2>&1; echo RC=$?'), 'RC=1')
check('(1.16.0) ... my-power libs names its toolkit (Xaw)',
      as_user('echo L=$(my-power libs $(head -1 /tmp/xc.pid))'), '/libXaw7.so')
vm.run(kill_f('/usr/bin/xcalc') + '; rm -f /tmp/xc.pid', 30)
# 1.16.0: a script given as code ("python3 -c CODE") in a sandbox made before
# the reader ran: a shell script with a permissions line (a11y-code) runs it
# with exec, so the sandbox's program is python3 with the code in its command
# line. my-run names the sandbox's program to bubblewrap (MY_RUN_PROGRAM);
# the reader starts the same command line again with its permissions
# (my-run --as a11y-code --cwd FOLDER), its folder and its environment
# (A11Y_MARK, which the script set, comes back)
CODE_TOOL = A11Y_TOOL.replace('name = os.path.basename(sys.argv[0]).encode()', 'name = b"a11y-code"')
assert CODE_TOOL != A11Y_TOOL
CODE_B64 = base64.b64encode(CODE_TOOL.encode()).decode()
vm.run('rm -f /tmp/code.b64', 30)
for i in range(0, len(CODE_B64), 600):
    vm.run('printf %s ' + CODE_B64[i:i + 600] + ' >> /tmp/code.b64', 30)
vm.run('base64 -d /tmp/code.b64 > /home/dominic/a11y-code.py; '
       'printf "#!/bin/sh\\nexport A11Y_MARK=kept\\ncd /tmp\\nexec /usr/bin/python3 -c \\"\\$(cat /home/dominic/a11y-code.py)\\"\\n" '
       '> /home/dominic/a11y-code; chown dominic /home/dominic/a11y-code /home/dominic/a11y-code.py; '
       'chmod 755 /home/dominic/a11y-code', 30)
vm.run(as_user(perms_add('a11y-code camera=no microphone=yes home=read') + '; my-run --sync'), 30)
vm.run(NO_FILTER, 30)
vm.run(as_user('(cd /tmp && my-run /home/dominic/a11y-code >/tmp/a11y-code.log 2>&1 &)'), 30)
time.sleep(30)
vm.run(FILTER, 30)
# (the code begins with its "#!" line; B= first: the shell keeps B from
# the checks before)
CODE = ('B=; for d in /proc/[0-9]*; do case "$(tr "\\0" " " < $d/cmdline 2>/dev/null)" in '
        '"/usr/bin/python3 -c #!/usr/bin/python3"*) B=${d#/proc/};; esac; done; echo B=$B; ')
CODE_BOX = (procs('MY_RUN_PROGRAM a11y-code') +
            'for p in $P; do tr "\\0" " " < /proc/$p/cmdline; echo; done | grep MY_RUN_SANDBOX | head -1')
check('(1.16.0) python3 -c CODE runs in a permissions sandbox', CODE +
      '[ -n "$B" ] && [ "$(readlink /proc/$B/ns/mnt)" != "$(readlink /proc/1/ns/mnt)" ] && echo OWN-MOUNTS', 'OWN-MOUNTS')
check('(1.16.0) ... bubblewrap names the sandbox\'s program (MY_RUN_PROGRAM)', CODE_BOX, 'MY_RUN_PROGRAM a11y-code')
check('(1.16.0) ... made without the reader', CODE_BOX + ' | grep -c MY_READER_RUNS | sed "s/^/N=/"', 'N=0')
vm.run(CODE + ' echo $B > /tmp/code.pid', 30)
vm.run('rm -f /tmp/reader.log', 30)
vm.run(as_user('MY_READER_LOG=/tmp/reader.log my-reader --toggle'), 60)
time.sleep(40)
vm.shot(SHOTS + '/11i-sandboxed-code-restarted.png')
check('(1.16.0) the reader switched on later starts it again, the same command line, in a sandbox',
      CODE + '[ -n "$B" ] && [ "$B" != "$(cat /tmp/code.pid)" ] && '
      '[ "$(readlink /proc/$B/ns/mnt)" != "$(readlink /proc/1/ns/mnt)" ] && echo NEW-OWN-MOUNTS', 'NEW-OWN-MOUNTS')
check('(1.16.0) ... with a11y-code\'s permissions (my-run --as), its sandbox with the accessibility bus',
      CODE_BOX, 'MY_READER_RUNS 1')
check('(1.16.0) ... with its environment (A11Y_MARK, which its script set)',
      CODE + 'tr "\\0" "\\n" < /proc/$B/environ | grep A11Y_MARK', 'A11Y_MARK=kept')
check('(1.16.0) ... in its folder', CODE + 'readlink /proc/$B/cwd', '/tmp')
check('(1.16.0) ... and says so, by the sandbox\'s program', 'cat /tmp/reader.log', 'Restarting a11y-code for the screen reader')
check('(1.16.0) ... not as one it can\'t start again', 'echo N=$(grep -c "runs under an interpreter" /tmp/reader.log)', 'N=0')
m = mark(); vm.keys('tab'); time.sleep(5)
check('(1.16.0) the reader reads the restarted code: Tab reads its button', said_since(m), 'Script button')
vm.run(kill_f('/usr/bin/python3 -c #!/usr/bin/python3') + '; sleep 2; ' +
       as_user('my-reader --stop; ' + perms_del('a11y-code') + '; my-run --sync') +
       '; rm -f /tmp/code.pid /tmp/code.b64 /home/dominic/a11y-code /home/dominic/a11y-code.py', 60)
# 1.17.0: code read from standard input (a11y-stdin: python3 < FILE) or from
# an open file (a11y-fd: python3 /dev/fd/3 3< FILE) comes back, the file
# opened again by a shell; from a pipe (a11y-pipe) it can't and is said. A
# sandbox of my-run's from before 1.16.0 (a my-run without MY_RUN_PROGRAM:
# a11y-old, python3 -c) by the program in bubblewrap's command line. A
# script in my-sandbox's own sandbox (now marked: MY_SANDBOX_PROGRAM) comes
# back in it (my-sandbox --as). xcalc outside a sandbox is named too.
FD_CODE = A11Y_TOOL.replace('name = os.path.basename(sys.argv[0]).encode()',
                            'name = os.environ.get("A11Y_NAME", "a11y").encode()')
assert FD_CODE != A11Y_TOOL
FD_B64 = base64.b64encode(FD_CODE.encode()).decode()
vm.run('rm -f /tmp/fdc.b64', 30)
for i in range(0, len(FD_B64), 600):
    vm.run('printf %s ' + FD_B64[i:i + 600] + ' >> /tmp/fdc.b64', 30)
vm.run('base64 -d /tmp/fdc.b64 > /home/dominic/a11y-fdc.py; cp /home/dominic/a11y-fdc.py /home/dominic/a11y-sb.py; '
       'printf "#!/bin/sh\\nexport A11Y_NAME=a11y-stdin\\nexec /usr/bin/python3 < /home/dominic/a11y-fdc.py\\n" > /home/dominic/a11y-stdin; '
       'printf "#!/bin/sh\\nexport A11Y_NAME=a11y-fd\\nexec /usr/bin/python3 /dev/fd/3 3< /home/dominic/a11y-fdc.py\\n" > /home/dominic/a11y-fd; '
       'printf "#!/bin/sh\\nexport A11Y_NAME=a11y-pipe\\ncat /home/dominic/a11y-fdc.py | /usr/bin/python3\\n" > /home/dominic/a11y-pipe; '
       'printf "#!/bin/sh\\nexport A11Y_NAME=a11y-old\\nexec /usr/bin/python3 -c \\"\\$(cat /home/dominic/a11y-fdc.py)\\"\\n" > /home/dominic/a11y-old; '
       'chown dominic /home/dominic/a11y-*; chmod 755 /home/dominic/a11y-stdin /home/dominic/a11y-fd /home/dominic/a11y-pipe /home/dominic/a11y-old; '
       'sed "s/^progmark=\\"--setenv MY_RUN_PROGRAM \\$prog\\"\\$/progmark=\\"\\"/" /usr/bin/my-run > /tmp/old-my-run; chmod 755 /tmp/old-my-run', 30)
check('(1.17.0) a my-run without MY_RUN_PROGRAM, as before 1.16.0', 'grep -c "^progmark=\\"\\"$" /tmp/old-my-run | sed "s/^/N=/"', 'N=1')
vm.run(as_user(perms_add('a11y-stdin camera=no microphone=yes home=read') + '; ' +
               perms_add('a11y-fd camera=no microphone=yes home=read') + '; ' +
               perms_add('a11y-pipe camera=no microphone=yes home=read') + '; ' +
               perms_add('a11y-old camera=no microphone=yes home=read') + '; my-run --sync'), 30)
vm.run(NO_FILTER, 30)
vm.run(as_user('(my-run /home/dominic/a11y-stdin >/dev/null 2>&1 &); (my-run /home/dominic/a11y-fd >/dev/null 2>&1 &); '
               '(my-run /home/dominic/a11y-pipe >/dev/null 2>&1 &); (/tmp/old-my-run /home/dominic/a11y-old >/dev/null 2>&1 &); '
               '(cd /home/dominic && A11Y_NAME=a11y-sb.py my-sandbox --home /usr/bin/python3 /home/dominic/a11y-sb.py >/dev/null 2>&1 &); '
               '(/usr/bin/xcalc >/dev/null 2>&1 &)'), 30)
time.sleep(30)
vm.run(FILTER, 30)
FDS = ('for d in /proc/[0-9]*; do c=$(tr "\\0" " " < $d/cmdline 2>/dev/null); case "$c" in "/usr/bin/python3"*) '
       'echo "${d#/proc/} $(readlink $d/fd/0) $(readlink $d/fd/3) $([ "$(readlink $d/ns/mnt)" != "$(readlink /proc/1/ns/mnt)" ] && echo BOXED) $(echo "$c" | cut -c1-40)";; esac; done')
check('(1.17.0) python3 reads its code from a file on standard input, in a sandbox', FDS, '/home/dominic/a11y-fdc.py')
check('(1.17.0) my-sandbox names its own sandbox (MY_SANDBOX_PROGRAM)',
      procs('MY_SANDBOX_PROGRAM python3') + '[ -n "$P" ] && echo MARK""ED', 'MARKED')
vm.run(FDS + ' > /tmp/fds.before', 30)
vm.run('rm -f /tmp/reader.log', 30)
vm.run(as_user('MY_READER_LOG=/tmp/reader.log my-reader --toggle'), 60)
time.sleep(45)
vm.shot(SHOTS + '/11j-fd-code-restarted.png')
check('(1.17.0) the reader restarts code from standard input, from an open file, an old sandbox\'s and my-sandbox\'s script',
      'cat /tmp/reader.log', 'a11y-stdin')
for n in ('a11y-fd', 'a11y-old', 'a11y-sb.py'):
    check('(1.17.0) ... ' + n, 'grep -o "Restarting .* for the screen reader" /tmp/reader.log', n)
check('(1.17.0) ... with the file on the same descriptor again, in sandboxes made while the reader runs',
      FDS + ' > /tmp/fds.after; ' + procs('MY_READER_RUNS 1') +
      'R=$(for p in $P; do tr "\\0" " " < /proc/$p/cmdline; echo; done | grep "a11y-fdc.py" | grep -c "MY_RUN_PROGRAM a11y-"); '
      'echo N=$(grep -c "a11y-fdc.py.*BOXED" /tmp/fds.after) $([ "$R" -ge 2 ] && echo BUS-OK)', 'N=2 BUS-OK')
check('(1.17.0) ... my-sandbox\'s script in its sandbox again (--as python3, with the bus)',
      procs('MY_SANDBOX_PROGRAM python3') + '[ "$(for p in $P; do tr "\\0" " " < /proc/$p/cmdline; echo; done | grep -c "MY_READER_RUNS 1")" -gt 0 ] && echo HAS-BUS', 'HAS-BUS')
check('(1.17.0) code from a pipe is said, not restarted', 'cat /tmp/reader.log', 'a11y-pipe runs under an interpreter')
check('(1.17.0) xcalc outside a sandbox is named', 'cat /tmp/reader.log', 'can\'t read xcalc (Xaw)')
# (in parts: one long command line is cut by the console)
vm.run(kill_f('a11y-fdc.py') + '; ' + kill_f('/usr/bin/python3 -c') + '; ' + kill_f('a11y-sb.py'), 60)
vm.run(kill_f('MY_RUN_PROGRAM a11y-pipe') + '; ' + kill_f('/usr/bin/xcalc') + '; sleep 2', 60)
vm.run(as_user('my-reader --stop; ' + perms_del('a11y-stdin') + '; ' + perms_del('a11y-fd')), 60)
vm.run(as_user(perms_del('a11y-old') + '; my-run --sync'), 60)
# 1.19.0: with the filter: code from a pipe (a11y-pipe, still with its
# permissions) is on the accessibility bus from the start of its sandbox, so
# the reader reads it without a restart. Electron: a pretend one (System
# logs' program, a GTK one, copied next to a resources/app.asar; no Electron
# program in the image).
vm.run('for n in menu direct; do mkdir -p /usr/local/el-$n/resources; cp /usr/bin/my-logs /usr/local/el-$n/el-$n; '
       'echo pretend > /usr/local/el-$n/resources/app.asar; chmod -R a+rX /usr/local/el-$n; done', 30)
check('(1.19.0) the session\'s programs: Chromium and Qt on the bus from the start (session-env)',
      'echo N=$(tr "\\0" "\\n" < /proc/$(pidof openbox | cut -d" " -f1)/environ | '
      'grep -c -e "^ACCESSIBILITY_ENABLED=1" -e "^QT_LINUX_ACCESSIBILITY_ALWAYS_ON=1")', 'N=2')
vm.run(as_user('(my-run /home/dominic/a11y-pipe >/dev/null 2>&1 &)'), 30)
time.sleep(20)
PIPE = ('echo PID=$(for d in /proc/[0-9]*; do case "$(tr "\\0" " " < $d/cmdline 2>/dev/null)" in '
        '"/usr/bin/python3 ") echo ${d#/proc/};; esac; done)')
m = re.search(r'PID=(\d+)', vm.run(PIPE, 30))
PIPE_PID = m.group(1) if m else 'none'
check('(1.19.0) a sandbox made without the reader has the accessibility bus, through a filter of its own',
      'echo N=$(for d in /proc/[0-9]*; do tr "\\0" " " < $d/cmdline 2>/dev/null; echo; done | '
      'grep "^xdg-dbus-proxy .*my-a11y/bus.* --filter" | wc -l)', 'N=1')
vm.run('rm -f /tmp/reader.log', 30)
vm.run(as_user('MY_READER_LOG=/tmp/reader.log my-reader --toggle'), 60)
time.sleep(40)
check('(1.19.0) code from a pipe: the same process with the reader on', PIPE, 'PID=' + PIPE_PID)
check('(1.19.0) ... nothing said of it but its window',
      'echo N=$(grep -c -e "Restarting" -e "interpreter" -e "Close a11y" /tmp/reader.log)', 'N=0')
m = mark(); vm.keys('tab'); time.sleep(5)
check('(1.19.0) ... and it is read: Tab reads its button', said_since(m), 'Script button')
vm.run(kill_f('MY_RUN_PROGRAM a11y-pipe') + '; sleep 2', 60)
check('(1.19.0) ... the filter ends with its sandbox',
      'echo N=$(for d in /proc/[0-9]*; do tr "\\0" " " < $d/cmdline 2>/dev/null; echo; done | grep -c "^xdg-dbus-proxy ")', 'N=0')
EL = ('for d in /proc/[0-9]*; do c=$(tr "\\0" " " < $d/cmdline 2>/dev/null); case "$c" in "/usr/local/el-"*) echo "EL $c";; esac; done')
vm.run(as_user('(my-run /usr/local/el-menu/el-menu >/dev/null 2>&1 &)'), 30)
time.sleep(10)
check('(1.19.0) an Electron program started by my-run while the reader runs has the switch from the start',
      EL, 'EL /usr/local/el-menu/el-menu --force-renderer-accessibility')
check('(1.19.0) ... so it isn\'t restarted', 'echo N=$(grep -c "Restarting" /tmp/reader.log)', 'N=0')
vm.run(kill_f('/usr/local/el-menu/el-menu'), 30)
vm.run(as_user('(/usr/local/el-direct/el-direct >/dev/null 2>&1 &)'), 30)
time.sleep(25)
check('(1.19.0) one started another way is restarted with it by the reader',
      EL, 'EL /usr/local/el-direct/el-direct --force-renderer-accessibility')
check('(1.19.0) ... once, and said', 'echo N=$(grep -c "Restarting el-direct for the screen reader" /tmp/reader.log)', 'N=1')
vm.run(kill_f('/usr/local/el-direct/el-direct') + '; ' + as_user('my-reader --stop; ' + perms_del('a11y-pipe') + '; my-run --sync'), 60)
vm.run('rm -rf /usr/local/el-menu /usr/local/el-direct', 30)
vm.run('rm -f /tmp/fdc.b64 /tmp/fds.before /tmp/fds.after /tmp/old-my-run /home/dominic/a11y-*', 30)
# ... the filter's bounds, with the reader off: the same questions about
# another program (the desktop's, pcmanfm) from outside a sandbox (answered)
# and from inside one (refused)
vm.run('printf "%s\\n" "A=unix:path=/run/user/1000/at-spi/bus_0; R=/org/a11y/atspi/accessible/root; I=org.a11y.atspi" '
       '"q() { dbus-send --bus=\\$A --print-reply --reply-timeout=8000 \\"\\$@\\" >/dev/null 2>&1 && echo \\$L=OPEN || echo \\$L=NO; }" '
       '"L=own; q --dest=\\$I.Registry /org/a11y/atspi/registry \\$I.Registry.GetRegisteredEvents" '
       '"L=list; q --dest=\\$I.Registry \\$R \\$I.Accessible.GetChildren" '
       '"L=other; q --dest=\\$1 \\$R \\$I.Accessible.GetChildren" '
       '> /usr/bin/a11y-ask; chmod 755 /usr/bin/a11y-ask', 30)
ASK = ('N=$(dbus-send --bus=unix:path=/run/user/1000/at-spi/bus_0 --print-reply --dest=org.a11y.atspi.Registry '
       '/org/a11y/atspi/accessible/root org.a11y.atspi.Accessible.GetChildren | grep -o ":1[.][0-9]*" | tail -1); '
       'echo ASK=$(%s sh /usr/bin/a11y-ask $N)')
check('(1.19.0) outside a sandbox the accessibility bus answers about other programs', as_user(ASK % ''), 'ASK=own=OPEN list=OPEN other=OPEN')
check('(1.19.0) ... in one it answers what a program needs itself, nothing about others',
      as_user(ASK % 'my-sandbox'), 'ASK=own=OPEN list=NO other=NO')
vm.run('rm -f /usr/bin/a11y-ask', 30)
# ... and Chromium in a sandbox: asked for its page instead of restarted
vm.run('cp /tmp/page.html /home/dominic/Downloads/page.html; chown dominic /home/dominic/Downloads/page.html', 30)
vm.run(as_user('(my-sandbox chromium --no-first-run file:///home/dominic/Downloads/page.html >/dev/null 2>&1 &)'), 30)
time.sleep(90)
m = re.search(r'B=(\d+)', vm.run(SBX + 'true', 30))
CHR_PID = m.group(1) if m else 'none'
vm.run('rm -f /tmp/reader.log', 30)
vm.run(as_user('MY_READER_LOG=/tmp/reader.log my-reader --toggle'), 60)
time.sleep(60)
check('(1.19.0) a sandboxed Chromium: the same process with the reader on', SBX + 'true', 'B=' + CHR_PID)
check('(1.19.0) ... started without the switch', BROWSER + ' | grep -c force-renderer-accessibility | sed "s/^/N=/"', 'N=0')
check('(1.19.0) ... not restarted', 'echo N=$(grep -c "Restarting" /tmp/reader.log)', 'N=0')
m = mark(); vm.keys('tab'); time.sleep(6)
check('(1.19.0) ... and it is read: Tab reads the link', said_since(m), 'First link here')
nav('ctrl-alt-shift-h', '(1.19.0) ... and its page', 'CHROMIUM-RENDERED-JS', wait=6)
vm.run('rm -f /home/dominic/Downloads/page.html', 30)
vm.run(kill_f('/usr/lib/chromium/chromium') + '; ' + as_user('my-reader --stop'), 60)
# 1.4.0: the servers of the network: a NAS announced by mDNS (this VM's own
# Avahi, which may announce for the test) and a Windows PC that answers
# WS-Discovery (tests/wsd_fake.py)
# (1.5.0: and an old server that only speaks NetBIOS, tests/nbns_fake.py)
# (1.16.0: and one that only speaks SMB 1, tests/smb1_fake.py, below)
for fake in ('wsd_fake', 'nbns_fake', 'smb1_fake'):
    FAKE = base64.b64encode(open(os.path.join(os.path.dirname(os.path.abspath(__file__)), fake + '.py'),
                                 'rb').read()).decode()
    vm.run('rm -f /tmp/fake.b64', 30)
    for i in range(0, len(FAKE), 600):
        vm.run('printf %s ' + FAKE[i:i + 600] + ' >> /tmp/fake.b64', 30)
    vm.run('base64 -d /tmp/fake.b64 > /tmp/%s.py' % fake, 30)
vm.run('cp /etc/avahi/avahi-daemon.conf /tmp/avahi.conf; sed -i "s/^disable-publishing=yes/disable-publishing=no/; '
       's/^disable-user-service-publishing=yes/disable-user-service-publishing=no/; '
       's/^publish-addresses=no/publish-addresses=yes/" /etc/avahi/avahi-daemon.conf; '
       'avahi-daemon -k; sleep 2; avahi-daemon -D; sleep 5; '
       '(avahi-publish -a -R nas.local 10.0.2.15 >/dev/null 2>&1 &); sleep 2; '
       '(avahi-publish-service -H nas.local "Test NAS" _smb._tcp 445 >/dev/null 2>&1 &); sleep 3; '
       'ip addr add 10.0.2.200/24 dev eth0; '
       # (the pretend PC is in this VM: its own firewall would drop the
       # question to it, which a real PC on the network gets)
       'nft insert rule inet my-firewall input udp dport 3702 accept; '
       '(python3 /tmp/wsd_fake.py 10.0.2.200 WINPC 120 >/tmp/wsd.log 2>&1 &); '
       'ip addr add 10.0.2.201/24 dev eth0; nft insert rule inet my-firewall input udp dport 137 accept; '
       '(python3 /tmp/nbns_fake.py 10.0.2.201 OLDNAS 120 >/tmp/nbns.log 2>&1 &); sleep 5', 60)
check('find-servers finds the NAS (mDNS) and the Windows PC (WS-Discovery)',
      as_user('/usr/lib/my-distro/find-servers | tr "\\t" "="'), 'WINPC=10.0.2.200')
check('... both', as_user('/usr/lib/my-distro/find-servers | tr "\\t" "="'), 'Test NAS=10.0.2.15')
check('... and the NetBIOS-only server', as_user('/usr/lib/my-distro/find-servers | tr "\\t" "="'), 'OLDNAS=10.0.2.201')
# 1.8.0: pretending the network is a /16 (a test hook): the nearest addresses
# are asked, and the servers found are remembered in ~/.cache/my-distro
check('find-servers on a pretend /16 asks the nearest first', as_user(
      'rm -f ~/.cache/my-distro/servers; MY_FIND_ARP=/dev/null MY_FIND_IFACE=10.0.2.15/16 /usr/lib/my-distro/find-servers --targets | head -2 | tr "\\n" " "'), '10.0.2.16 10.0.2.14')
check('... and still finds the NetBIOS-only server', as_user(
      'MY_FIND_IFACE=10.0.2.15/16 /usr/lib/my-distro/find-servers | tr "\\t" "="'), 'OLDNAS=10.0.2.201')
check('... and remembers the servers it found', as_user('cat ~/.cache/my-distro/servers | tr "\\t" "="'), 'OLDNAS=10.0.2.201')
check('... a remembered far-away address comes first', as_user(
      'printf "FARNAS\\t10.0.200.7\\n" >> ~/.cache/my-distro/servers; '
      'MY_FIND_IFACE=10.0.2.15/16 /usr/lib/my-distro/find-servers --targets | head -8 | tr "\\n" " "'), '10.0.200.7')
# 1.9.0: the background walk over the rest of a big network (in ascending
# order: 10.0.2.201 is about the 713th address of the pretend /16; faster
# and shorter than usual with the test hooks), remembered and resumable
check('find-servers --background walks the pretend /16 and finds the NetBIOS-only server', as_user(
      'rm -rf ~/.cache/my-distro/servers ~/.cache/my-distro/scan-progress; MY_FIND_IFACE=10.0.2.15/16 '
      'MY_FIND_BG_RATE=200 MY_FIND_BG_LIMIT=800 /usr/lib/my-distro/find-servers --background | tr "\\t" "="'),
      'OLDNAS=10.0.2.201', 120)
check('... remembers it', as_user('cat ~/.cache/my-distro/servers | tr "\\t" "="'), 'OLDNAS=10.0.2.201')
check('... and where it stopped', as_user('cat ~/.cache/my-distro/scan-progress; echo'), '"10.0.0.0/16": {"done": 800')
# 1.10.0: the same walk from the session, without the window (find-servers
# --session, started by the autostart ~45 s after login: stop that one first,
# keepalive too, or it starts again)
vm.run(kill_f('my-keepalive /usr/lib/my-distro/find-servers') + '; ' + kill_f('find-servers --session') + '; sleep 2; '
       + kill_f('find-servers --session'), 30)
check('the autostart starts the session walk (find-servers --session)', 'grep -c "find-servers --session" '
      '/usr/lib/my-distro/autostart', '1')
SESSION_HOOKS = 'MY_FIND_IFACE=10.0.2.15/16 MY_FIND_BG_RATE=200 MY_FIND_BG_LIMIT=800 '
CLEAN_WALK = 'rm -rf ~/.cache/my-distro/servers ~/.cache/my-distro/scan-progress ~/.cache/my-distro/scan.lock; '
check('the session walk is off by default (asks nothing)', as_user(
      CLEAN_WALK + 'MY_FIND_SETTINGS=/dev/null ' + SESSION_HOOKS + '/usr/lib/my-distro/find-servers --session; '
      'ls ~/.cache/my-distro/scan-progress 2>&1'), 'No such file')
check('switched on (MY_FIND_AUTO=1), the session walk starts and finds the NetBIOS-only server', as_user(
      CLEAN_WALK + 'MY_FIND_AUTO=1 ' + SESSION_HOOKS + '/usr/lib/my-distro/find-servers --session; '
      'cat ~/.cache/my-distro/servers | tr "\\t" "="'), 'OLDNAS=10.0.2.201', 120)
check('... and keeps where it stopped', as_user('cat ~/.cache/my-distro/scan-progress; echo'), '"10.0.0.0/16": {"done": 800')
check('... the off switch (MY_FIND_AUTO=0) asks nothing', as_user(
      CLEAN_WALK + 'MY_FIND_AUTO=0 ' + SESSION_HOOKS + '/usr/lib/my-distro/find-servers --session; '
      'ls ~/.cache/my-distro/scan-progress 2>&1'), 'No such file')
check('... switched on in the settings (find_servers = on) it walks too', as_user(
      CLEAN_WALK + 'mkdir -p ~/.config/my-distro; cp ~/.config/my-distro/settings /tmp/settings.save 2>/dev/null; '
      'echo "find_servers = on" >> ~/.config/my-distro/settings; ' + SESSION_HOOKS +
      '/usr/lib/my-distro/find-servers --session; cat ~/.cache/my-distro/servers | tr "\\t" "="; '
      'if [ -f /tmp/settings.save ]; then cp /tmp/settings.save ~/.config/my-distro/settings; '
      'else rm -f ~/.config/my-distro/settings; fi'), 'OLDNAS=10.0.2.201', 120)
# Network share's window takes over from a running session walk (it asks it
# to step aside), and gets the server at its own, higher rate
vm.run(as_user(CLEAN_WALK + '(MY_FIND_AUTO=1 MY_FIND_IFACE=10.0.2.15/16 MY_FIND_BG_RATE=5 /usr/lib/my-distro/find-servers --session '
               '>/dev/null 2>&1 &); sleep 3'), 60)
check('the lock file names the session walk', as_user('cat ~/.cache/my-distro/scan.lock'), 'session')
check('the window\'s walk takes over from it and finds the server', as_user(
      SESSION_HOOKS + '/usr/lib/my-distro/find-servers --background | tr "\\t" "="'), 'OLDNAS=10.0.2.201', 120)
vm.run(kill_f('find-servers --session'), 30)
# (1.16.0) A network bigger than /16 is walked in /16 pieces, the one around
# this computer first (a pretend /8: 10.0.2.201 is about the 713th address
# of 10.0.0.0/16), then outward; the session walk stays off by default.
# A fresh NetBIOS-only server (the first one's 120 s may be over).
vm.run(kill_f('nbns_fake') + '; sleep 1; (python3 /tmp/nbns_fake.py 10.0.2.201 OLDNAS 120 >/tmp/nbns.log 2>&1 &); sleep 3', 30)
check('(1.16.0) find-servers --background on a pretend /8 finds the NetBIOS-only server in the own /16', as_user(
      CLEAN_WALK + 'MY_FIND_LIKELY=0 MY_FIND_IFACE=10.0.2.15/8 MY_FIND_BG_RATE=200 MY_FIND_BG_LIMIT=800 '
      '/usr/lib/my-distro/find-servers --background | tr "\\t" "="'), 'OLDNAS=10.0.2.201', 120)
check('(1.16.0) ... the own /16 piece keeps its place', as_user('cat ~/.cache/my-distro/scan-progress; echo'),
      '"10.0.0.0/16": {"done": 800')
check('(1.16.0) ... the own /16 piece first, then the next one outward', as_user(
      CLEAN_WALK + 'rm -f /tmp/bg8.log; MY_FIND_LIKELY=0 MY_FIND_BG_LOG=/tmp/bg8.log MY_FIND_IFACE=10.77.5.9/8 MY_FIND_BG_RATE=50000 '
      'MY_FIND_BG_LIMIT=65600 /usr/lib/my-distro/find-servers --background; '
      'echo FIRST=$(head -1 /tmp/bg8.log) NEXT=$(sed -n 65536p /tmp/bg8.log) N=$(wc -l < /tmp/bg8.log)'),
      'FIRST=10.77.0.0 NEXT=10.78.0.0 N=65600', 120)
check('(1.16.0) ... the session walk on a /8 is still off by default (asks nothing)', as_user(
      CLEAN_WALK + 'rm -f /tmp/bg8.log; MY_FIND_SETTINGS=/dev/null MY_FIND_BG_LOG=/tmp/bg8.log MY_FIND_IFACE=10.0.2.15/8 '
      'MY_FIND_BG_RATE=200 MY_FIND_BG_LIMIT=800 /usr/lib/my-distro/find-servers --session; '
      'echo N=$(cat /tmp/bg8.log 2>/dev/null | wc -l)'), 'N=0')
# A fresh NetBIOS-only server again: the 65600-address walk above takes about
# two minutes without KVM, longer than the last one's 120 s.
vm.run(kill_f('nbns_fake') + '; sleep 1; (python3 /tmp/nbns_fake.py 10.0.2.201 OLDNAS 120 >/tmp/nbns.log 2>&1 &); sleep 3', 30)
check('(1.16.0) ... switched on, the session walk on a /8 finds the server too', as_user(
      CLEAN_WALK + 'MY_FIND_LIKELY=0 MY_FIND_AUTO=1 MY_FIND_IFACE=10.0.2.15/8 MY_FIND_BG_RATE=200 MY_FIND_BG_LIMIT=800 '
      '/usr/lib/my-distro/find-servers --session; echo $(cat ~/.cache/my-distro/servers | tr "\\t" "=")'),
      'OLDNAS=10.0.2.201', 120)
# (1.17.0) Likely addresses first on a /8: a NetBIOS-only server on 10.0.9.100
# (a .100, seven /24s away: about the 2400th address of the plain walk) is
# found within the first 300 (the router 10.0.2.2, the DNS server, their
# neighbours, then .1 .2 .10 .100 .254 of each /24 of the own /16, the own
# /24 first); without them (MY_FIND_LIKELY=0) the 300 don't reach it.
vm.run(kill_f('nbns_fake') + '; sleep 1; ip addr add 10.0.9.100/32 dev eth0; '
       '(python3 /tmp/nbns_fake.py 10.0.9.100 LIKELYNAS 120 >/tmp/nbns2.log 2>&1 &); sleep 3', 30)
check('(1.17.0) find-servers --background on a pretend /8 asks likely addresses first: finds a .100 far away', as_user(
      CLEAN_WALK + 'MY_FIND_IFACE=10.0.2.15/8 MY_FIND_BG_RATE=200 MY_FIND_BG_LIMIT=300 '
      '/usr/lib/my-distro/find-servers --background | tr "\\t" "="'), 'LIKELYNAS=10.0.9.100', 120)
check('(1.17.0) ... the likely list of the own /16 keeps its place', as_user('cat ~/.cache/my-distro/scan-progress; echo'),
      '"likely 10.0.0.0/16": {"done": ')
check('(1.17.0) ... without them the same 300 addresses don\'t reach it', as_user(
      CLEAN_WALK + 'MY_FIND_LIKELY=0 MY_FIND_IFACE=10.0.2.15/8 MY_FIND_BG_RATE=200 MY_FIND_BG_LIMIT=300 '
      '/usr/lib/my-distro/find-servers --background | grep -c LIKELYNAS'), '0', 120)
# (1.17.0) A network bigger than /8: walked only when switched on
check('(1.17.0) find-servers --background on a pretend /7 asks nothing by default', as_user(
      CLEAN_WALK + 'rm -f /tmp/bg7.log; MY_FIND_SETTINGS=/dev/null MY_FIND_BG_LOG=/tmp/bg7.log MY_FIND_IFACE=10.0.2.15/7 '
      'MY_FIND_BG_RATE=1000 MY_FIND_BG_LIMIT=50 /usr/lib/my-distro/find-servers --background; '
      'echo N=$(cat /tmp/bg7.log 2>/dev/null | wc -l)'), 'N=0', 120)
check('(1.17.0) ... switched on (MY_FIND_AUTO=1) it walks it, the own /16 first', as_user(
      CLEAN_WALK + 'rm -f /tmp/bg7.log; MY_FIND_AUTO=1 MY_FIND_LIKELY=0 MY_FIND_BG_LOG=/tmp/bg7.log '
      'MY_FIND_IFACE=10.0.2.15/7 MY_FIND_BG_RATE=1000 MY_FIND_BG_LIMIT=50 /usr/lib/my-distro/find-servers --background; '
      'echo FIRST=$(head -1 /tmp/bg7.log) N=$(wc -l < /tmp/bg7.log)'), 'FIRST=10.0.0.1 N=50', 120)
vm.run(kill_f('nbns_fake') + '; ip addr del 10.0.9.100/32 dev eth0; rm -f /tmp/nbns2.log /tmp/bg7.log; '
       '(python3 /tmp/nbns_fake.py 10.0.2.201 OLDNAS 120 >/tmp/nbns.log 2>&1 &); sleep 2', 30)
vm.run(as_user(CLEAN_WALK + 'rm -f /tmp/bg8.log'), 30)
# (1.16.0) A server that speaks only SMB 1 (tests/smb1_fake.py on
# 10.0.2.202:445; it closes the connection on an SMB 2 question, like an old
# Samba): list-shares lists it over SMB 1 and says so, Network share says
# "Old protocol, SMB 1", and a share of it is mounted with --smb1 (vers=1.0)
# after the first try fails (the fake has no files: the mount itself fails
# at the share, after the kernel spoke SMB 1 with it).
vm.run('ip addr add 10.0.2.202/24 dev eth0; (python3 /tmp/smb1_fake.py 10.0.2.202 445 300 >/tmp/smb1.log 2>&1 &); '
       'sleep 3', 30)
check('(1.16.0) list-shares lists an SMB 1-only server over SMB 1, and says so', as_user(
      'L=$(/usr/lib/my-distro/list-shares --with-protocol 10.0.2.202); R=$?; echo $L RC=$R'),
      'protocol: SMB 1 files Public Docs RC=0', 60)
check('(1.16.0) ... list-shares --probe says SMB 1', as_user(
      'echo P=$(/usr/lib/my-distro/list-shares --probe 10.0.2.202)'), 'P=SMB 1', 60)
check('(1.16.0) ... both times it was asked over SMB 2, then over SMB 1', 'echo Q2=$(grep -c "SMB 2 question" /tmp/smb1.log) '
      'Q1=$(grep -c "dialects" /tmp/smb1.log)', 'Q2=2 Q1=2')
vm.run(as_user('rm -f /tmp/share-dump; (MY_SHARE_DUMP=/tmp/share-dump my-share smb://10.0.2.202 >/dev/null 2>&1 &); '
               'sleep 15'), 60)
vm.shot(SHOTS + '/08e-share-smb1.png')
check('(1.16.0) Network share lists the SMB 1-only server\'s folders', 'echo $(cat /tmp/share-dump)',
      'rc=0 protocol=SMB 1 files Public Docs')
check('(1.16.0) ... and says "old protocol, SMB 1" under them', 'echo $(cat /tmp/share-dump)',
      'Old protocol, SMB 1: this server speaks nothing newer')
vm.run('killall my-share; true', 30)
# a link to a share of it (not listed first): the first mount fails, the
# probe says SMB 1, the second try has --smb1 (the window stays: the fake
# has no files); the user name in the link puts the focus on the password,
# where Enter connects
vm.run(as_user('rm -f /tmp/mount.log; (MY_SHARE_MOUNT_LOG=/tmp/mount.log my-share smb://x@10.0.2.202/files '
               '>/dev/null 2>&1 &); sleep 10'), 60)
vm.keys('ret'); time.sleep(30)
vm.shot(SHOTS + '/08f-share-smb1-mount.png')
check('(1.16.0) a share of an SMB 1-only server: mounted again with --smb1 after the first try',
      'echo $(cat /tmp/mount.log)', 'mount-share //10.0.2.202/files x mount-share --smb1 //10.0.2.202/files x')
check('(1.16.0) ... the kernel spoke SMB 1 (vers=1.0) with it', 'echo $(dmesg | grep -o "less secure dialect vers=1.0" | head -1)',
      'less secure dialect vers=1.0')
check('(1.16.0) ... and nothing is mounted from it', 'echo N=$(grep -c 10.0.2.202 /proc/mounts)', 'N=0')
# (1.17.0) One that wants signed SMB 1 messages (smb1_fake.py --sign: it
# checks the signature of each request after the sign-in and signs its
# answers): listed as a user, every request signed right (tree connect,
# open of the pipe, bind, share list: numbers 2, 4, 6, 8)
vm.run('ip addr add 10.0.2.203/24 dev eth0; (python3 /tmp/smb1_fake.py 10.0.2.203 445 120 --sign --user anna:x '
       '>/tmp/smb1s.log 2>&1 &); sleep 3', 30)
check('(1.17.0) list-shares lists an SMB 1-only server that wants signed messages, as a user', as_user(
      'L=$(echo x | /usr/lib/my-distro/list-shares --with-protocol 10.0.2.203 anna); R=$?; echo $L RC=$R'),
      'protocol: SMB 1 files Public Docs RC=0', 60)
check('(1.17.0) ... every request after the sign-in signed right', 'echo S=$(grep -c "signed request [0-9]* ok" '
      '/tmp/smb1s.log) B=$(grep -c -e "bad signature" -e "unsigned request" /tmp/smb1s.log)', 'S=4 B=0')
vm.run('killall my-share mount.cifs; ' + kill_f('smb1_fake') + '; ip addr del 10.0.2.202/24 dev eth0; '
       'ip addr del 10.0.2.203/24 dev eth0; rm -f /tmp/share-dump /tmp/mount.log /tmp/smb1s.log; true', 30)
# (1.17.0) my-windows without a window manager's list (MY_WINDOWS_NO_LIST=1:
# from the X server's window tree, here through Openbox's frames) counts the
# same as with it: PCManFM's desktop doesn't count, an Xt program named
# pcmanfm (xcalc -name pcmanfm) does, and not after it closed
MW = 'L=$(my-windows pcmanfm) T=$(MY_WINDOWS_NO_LIST=1 my-windows pcmanfm); echo SAME=$([ "$L" = "$T" ] && echo yes) T=$T'
before = check('(1.17.0) my-windows from the X server\'s window tree counts as from the window manager\'s list',
               as_user(MW), 'SAME=yes')
vm.run(as_user('(xcalc -name pcmanfm >/dev/null 2>&1 &); sleep 8'), 60)
m = re.search(r'T=(\d+)', before)
n0 = int(m.group(1)) if m else -1
check('(1.17.0) ... a window named pcmanfm counts once more, in both ways', as_user(MW), 'SAME=yes T=%d' % (n0 + 1))
vm.run('killall xcalc; sleep 3', 30)
check('(1.17.0) ... closed: not any more', as_user(MW), 'SAME=yes T=%d' % n0)
vm.run(as_user("rm -f ~/.cache/my-distro/servers"), 30)
vm.run(as_user('my-share >/dev/null 2>&1 &'), 30)
time.sleep(25)
vm.shot(SHOTS + '/08d-share-servers.png')
vm.run('killall my-share avahi-publish-service avahi-publish; ' + kill_f('wsd_fake') + '; ' + kill_f('nbns_fake') + '; cp /tmp/avahi.conf /etc/avahi/avahi-daemon.conf; '
       'ip addr del 10.0.2.200/24 dev eth0; ip addr del 10.0.2.201/24 dev eth0; avahi-daemon -k; sleep 2; avahi-daemon -D; true', 60)
# 9. a French session's Settings window
vm.run("su dominic -c 'sed -i \"s/^language = .*/language = fr_FR.UTF-8/\" ~/.config/my-distro/settings'; "
       "grep language /home/dominic/.config/my-distro/settings", 30)
vm.run(as_user('LANG=fr_FR.UTF-8 LANGUAGE=fr_FR:fr my-settings --page language >/dev/null 2>&1 &'), 30)
time.sleep(40)
vm.shot(SHOTS + '/09-settings-french.png')
vm.run('killall my-settings; true', 30)
# Users and system's new pages (as root)
vm.run('DISPLAY=:0 XAUTHORITY=/run/my-login/xauth-0 my-setup --manage >/dev/null 2>&1 &', 30)
time.sleep(40)
vm.shot(SHOTS + '/10-users-and-system.png')
vm.run('killall my-setup; true', 30)
# 1.15.0: the login screen takes a UTF-8 password (the system's layout,
# German here). Last, as it ends the session: dominic logs out (openbox
# --exit), his password is "d, o umlaut, euro sign, e acute" meanwhile (as
# for the password screen above), a wrong one first, then the right one
# typed with AltGr, the dead key and a Backspace; then his own again.
vm.run('cp /etc/shadow /tmp/shadow.bak; H=$(printf "%s" | openssl passwd -6 -stdin); '
       'sed -i "s|^dominic:[^:]*:|dominic:$H:|" /etc/shadow' % PW8, 30)
# (1.18.0) the cookie of the session that ends, kept (as someone who logged
# out could have kept it): the next session's X server has another
vm.run('cp /home/dominic/.Xauthority /tmp/old-xauth; chmod 644 /tmp/old-xauth; '
       'echo $(pidof Xorg) > /tmp/old-xorg; ' + XSPY_ADD, 30)
# (1.19.0) an entry of another display (as "ssh -X" makes them): it stays
vm.run(as_user('xauth -f ~/.Xauthority add other/unix:12 MIT-MAGIC-COOKIE-1 00112233445566778899aabbccddeeff'), 30)
vm.run(as_user('openbox --exit'), 30)
time.sleep(25)
check('(1.15.0) logged out: the login screen is back', 'cat /run/my-login/0', 'waiting')
# (1.19.0) the wallpaper was painted on the console's own picture (fb0; the
# text console's is black but for its letters) for the time without X server
check('(1.19.0) ... the wallpaper on console 7 meanwhile (most of fb0 not black)',
      'N=$(head -c 1000000 /dev/fb0 | tr -d "\\0" | wc -c); [ $N -gt 400000 ] && echo COV""ER || echo N=$N', 'COVER')
for k in ('d', 'semicolon', 'ret'):
    vm.keys(k); time.sleep(0.3)
time.sleep(8)
check('... a wrong UTF-8 password: still the login screen', 'cat /run/my-login/0', 'waiting')
for k in ('d', 'semicolon', 'alt_r-e', 'equal', 'e', 'apostrophe', 'backspace', 'ret'):
    vm.keys(k); time.sleep(0.3)
time.sleep(90)
vm.shot(SHOTS + '/11-utf8-login.png')
check('... d, o umlaut, AltGr+E, the dead key and e, a umlaut and Backspace: logged in',
      'echo STATE=$(cat /run/my-login/0) WM=$(pidof openbox | wc -w)', 'STATE=dominic WM=1')
check('(1.18.0) a new session: a new X server', '[ "$(pidof Xorg)" != "$(cat /tmp/old-xorg)" ] && echo N""EW', 'NEW')
check('... with a new cookie', 'A=$(' + XCOOKIE % '/run/my-login/xauth-0' + '); B=$(' + XCOOKIE % '/tmp/old-xauth' +
      '); [ ${#A} = 32 ] && [ "$A" != "$B" ] && echo OTH""ER', 'OTHER')
check('... the last session\'s cookie doesn\'t open it (xspy with it)',
      'su xspy -c "XAUTHORITY=/tmp/old-xauth python3 /etc/xopen-test.py :0" 2>&1', 'X=refused')
check('... the new session\'s does', as_user('python3 /etc/xopen-test.py :0'), 'X=open')
check('(1.19.0) ... ~/.Xauthority: the other display\'s entry kept, one of this display',
      'echo N=$(xauth -f /home/dominic/.Xauthority list | grep -c "unix:12 .*00112233445566778899aabbccddeeff") '
      'ALL=$(xauth -f /home/dominic/.Xauthority list | wc -l)', 'N=1 ALL=2')
vm.run('rm -f /tmp/old-xauth /tmp/old-xorg; ' + XSPY_DEL, 30)
vm.run('cp /tmp/shadow.bak /etc/shadow; rm -f /tmp/shadow.bak', 30)
# (1.16.0) the login screen takes the user's layout: dominic switches the
# session to "us" (the system's is German), logs out (my-login writes it down
# in /var/lib/my-distro/layouts/dominic), and the login screen has "us" when
# his name is there, before the password is typed; an unknown name has the
# system's layout, his name again his. His password is "zyzy" meanwhile (on
# "us" the keys Z, Y, Z, Y; on "de" they would type yzyz). The screen reader
# says the layout (its log).
LAY = 'echo L=$(DISPLAY=:0 XAUTHORITY=/run/my-login/xauth-0 setxkbmap -query | grep ^layout | tr -s " ")'
vm.run('cp /etc/shadow /tmp/shadow.bak; H=$(printf "zyzy" | openssl passwd -6 -stdin); '
       'sed -i "s|^dominic:[^:]*:|dominic:$H:|" /etc/shadow; touch /var/lib/my-distro/login-reader', 30)
vm.run(as_user('setxkbmap us'), 30)
vm.run(as_user('openbox --exit'), 30)
time.sleep(25)
check('(1.16.0) logged out: the layout he left is written down',
      'echo F=$(grep -c "^layout: us$" /var/lib/my-distro/layouts/dominic) M=$(ls -l /var/lib/my-distro/layouts/dominic | cut -c 1-10)',
      'F=1 M=-rw-------')
check('... the login screen has it (his name is filled in)', LAY, 'L=layout: us')
check('... and says it', 'echo N=$(grep -c "Keyboard layout: us" /run/my-login/speech.log)', 'N=1')
vm.shot(SHOTS + '/11b-login-user-layout.png')
for k in ('tab', 'esc'):
    vm.keys(k); time.sleep(0.5)
vm.type('xyzzy'); time.sleep(0.5)
vm.keys('tab'); time.sleep(3)
check('... another name (unknown): the system\'s layout again', LAY, 'L=layout: de')
for k in ('tab', 'esc'):
    vm.keys(k); time.sleep(0.5)
vm.type('dominic'); time.sleep(0.5)
vm.keys('tab'); time.sleep(3)
check('... his name again: his layout', LAY, 'L=layout: us')
vm.type('zyzy\n')
time.sleep(90)
check('... the password typed on it: logged in', 'echo STATE=$(cat /run/my-login/0) WM=$(pidof openbox | wc -w)',
      'STATE=dominic WM=1')
check('... and his session has his layout', as_user('setxkbmap -query | grep ^layout | tr -s " "'), 'layout: us')
# (1.17.0) while the session runs, the text consoles follow its layout (my-login
# loads the current group's with my-console-keymap, only one of the setup's:
# /run/my-login/kbd-0 is its wish, console-layout what is loaded), and the
# layout is written down whenever it changes, not only at logout (a crash
# leaves the last one). "us" since the login (the o umlaut's key types ";" on
# console 3), then "fr", "de,us" on group 1 ("us"), "se" (no console keymap:
# the system's). After the logout the consoles have the system's again; the
# login screen has his "us" for the password, the user name field the system's.
CON = ('echo K=[$(cat /run/my-login/kbd-0 2>/dev/null)] C=[$(cat /run/my-login/console-layout)] '
       'F=$(grep -c "^layout: %s$" /var/lib/my-distro/layouts/dominic) '
       'G=$(grep "^group" /var/lib/my-distro/layouts/dominic | tr -d " ")')
check('(1.17.0) his session on "us": the consoles have it too', CON % 'us', 'K=[us] C=[us] F=1 G=group:0')
vt3_reader()
for k in ('semicolon', 'ret'):
    vm.keys(k); time.sleep(0.3)
time.sleep(3)
check('... console 3: the o umlaut\'s key types ";"', TYPED, 'TYPED=3b0a')
vm.run('rm -f /tmp/vt3.typed; chvt 7; sleep 3', 30)
vm.run(as_user('setxkbmap fr'), 30)
time.sleep(4)
check('... setxkbmap fr in the session: written down at once, the consoles fr', CON % 'fr', 'K=[fr] C=[fr] F=1 G=group:0')
vm.run(as_user('setxkbmap de,us -option grp:alt_shift_toggle; python3 /tmp/lockgrp.py 1'), 30)
time.sleep(4)
check('... "de,us" on group 1: the group written down, the consoles us', CON % 'de,us', 'K=[us] C=[us] F=1 G=group:1')
vm.run(as_user('setxkbmap -layout se -option ""'), 30)
time.sleep(4)
check('... "se" (no console keymap of ours): the consoles the system\'s', CON % 'se', 'K=[] C=[] F=1 G=group:0')
# (1.19.0) a variant: the consoles have it (the key right of the sharp s types
# an acute accent, not a dead key); one without a keymap: the layout's
vm.run(as_user('setxkbmap de nodeadkeys'), 30)
time.sleep(4)
check('(1.19.0) "de(nodeadkeys)": the consoles too', CON % 'de', 'K=[de-nodeadkeys] C=[de-nodeadkeys] F=1 G=group:0')
vt3_reader()
for k in ('equal', 'e', 'ret'):
    vm.keys(k); time.sleep(0.3)
time.sleep(3)
check('... console 3: acute accent, e (no dead key)', TYPED, 'TYPED=c2b4650a')
vm.run('rm -f /tmp/vt3.typed; chvt 7; sleep 3', 30)
vm.run(as_user('setxkbmap de neo'), 30)
time.sleep(4)
check('... "de(neo)" (no keymap of ours): "de"', CON % 'de', 'K=[de] C=[de] F=1 G=group:0')
# (1.19.0) two sessions (Switch user): the consoles have the layout of the
# one in front, on a text console of the one that was last. anna logs in on
# :1 (console 8). Then dominic's session ends behind hers: she stays in
# front, and :0's next X server comes when console 7 is shown again.
vm.run('adduser -D -s /bin/sh anna; H=$(printf "anna" | openssl passwd -6 -stdin); '
       'sed -i "s|^anna:[^:]*:|anna:$H:|" /etc/shadow', 30)
vm.run(as_user('my-power switch-user'), 30)
time.sleep(60)
vm.keys('shift-tab'); time.sleep(1); vm.keys('esc'); time.sleep(1)
vm.type('anna'); vm.keys('tab'); time.sleep(3)
vm.type('anna\n')
time.sleep(60)
def as_anna(cmd):
    return "su anna -c 'export DISPLAY=:1; " + cmd + "'"
TWO = ('echo 0=[$(cat /run/my-login/kbd-0 2>/dev/null)] 1=[$(cat /run/my-login/kbd-1 2>/dev/null)] '
       'C=[$(cat /run/my-login/console-layout)] VT=$(cat /sys/class/tty/tty0/active)')
vm.run(as_anna('setxkbmap us intl'), 30)
time.sleep(4)
check('(1.19.0) a second session in front: hers', TWO, '0=[de] 1=[us-intl] C=[us-intl] VT=tty8')
vm.run("su dominic -c 'DISPLAY=:0 setxkbmap fr'", 30)
time.sleep(4)
check('... a change behind it: still hers', TWO, '0=[fr] 1=[us-intl] C=[us-intl] VT=tty8')
vm.run('chvt 7', 30)
time.sleep(4)
check('... dominic\'s in front: his', TWO, '0=[fr] 1=[us-intl] C=[fr] VT=tty7')
vm.run('chvt 1', 30)
time.sleep(4)
check('... a text console: his, the last one in front', TWO, 'C=[fr] VT=tty1')
vm.run("su dominic -c 'DISPLAY=:0 setxkbmap us'", 30)
time.sleep(3)
vm.run('chvt 8', 30)
time.sleep(4)
vm.run("su dominic -c 'DISPLAY=:0 openbox --exit'", 30)
time.sleep(25)
check('... his session ends behind hers: she stays in front, no X server for :0 yet',
      'echo VT=$(cat /sys/class/tty/tty0/active) X=$(pidof Xorg | wc -w) S=$(cat /run/my-login/0)', 'VT=tty8 X=1 S=waiting')
vm.run(as_anna('openbox --exit'), 30)
time.sleep(40)
check('... hers ends: console 7, the login screen, the consoles the system\'s',
      'echo VT=$(cat /sys/class/tty/tty0/active) X=$(pidof Xorg | wc -w) C=[$(cat /run/my-login/console-layout)]',
      'VT=tty7 X=1 C=[]')
vm.run('deluser --remove-home anna; true', 30)
check('... logged out: the consoles the system\'s again, "us" written down', CON % 'us', 'K=[] C=[] F=1 G=group:0')
check('... the German keymap loaded (the euro sign on a key)',
      '[ "$(dumpkeys -C /dev/tty2 2>/dev/null | grep -c -i -e euro -e "u+20ac")" -gt 0 ] && echo EURO=yes', 'EURO=yes')
check('(1.17.0) the login screen: his layout for the password', LAY, 'L=layout: us')
vm.keys('shift-tab'); time.sleep(3)
check('... the user name field: the system\'s', LAY, 'L=layout: de')
vm.keys('tab'); time.sleep(3)
check('... the password again: his', LAY, 'L=layout: us')
vm.run('cp /tmp/shadow.bak /etc/shadow; rm -f /tmp/shadow.bak /var/lib/my-distro/login-reader '
       '/var/lib/my-distro/layouts/dominic', 30)
vm.run('rm -f /etc/xopen-test.py', 30)

print('\n== SUMMARY')
for n, ok, _ in results:
    print(('PASS ' if ok else 'FAIL ') + n)
vm.quit()
