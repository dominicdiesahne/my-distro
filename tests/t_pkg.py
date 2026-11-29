"""Software app package tests (0.9.7): boots the live system, installs
packages from out/packages through a local web server (my-pkg), and tries
them: tcc compiles and runs hello.c, node, docker run hello-world (QEMU's
user network reaches the internet), Intel's iHD video driver is where libva
looks, rootless podman as a normal user (1.0.0), Samba sharing to itself,
ClamAV finds a test file.

    python3 tests/t_pkg.py PKGDIR [BUILD]

PKGDIR: the folder make packages wrote (out/packages); it is served on the
host at port 8000, which the VM reaches as 10.0.2.2. Runs inside WSL."""
import sys, time, os, subprocess
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from vm import VM

PKGS = os.path.abspath(sys.argv[1])
BUILD = sys.argv[2] if len(sys.argv) > 2 else os.path.expanduser('~/my-distro-build-hw')
O = BUILD + '/desktop-out/images'
results = []

def check(name, cmd, want, timeout=600):
    out = vm.run(cmd, timeout)
    body = VM.body(out)
    ok = want in body
    results.append((name, ok))
    print(('PASS ' if ok else 'FAIL ') + name + '\n    ' + body.strip()[-600:].replace('\n', '\n    '), flush=True)
    return body

# The release's package list is signed with the maintainer's key (make
# release-packages), which tests don't have: sign the list with a throw-away
# key, and put its public half into the VM (the real key is never touched).
import shutil
SERVE = '/tmp/pkg-serve'
shutil.rmtree(SERVE, ignore_errors=True); os.makedirs(SERVE)
for n in os.listdir(PKGS):
    if not n.endswith('.sig'):
        os.symlink(os.path.join(PKGS, n), os.path.join(SERVE, n))
subprocess.run(['openssl', 'genpkey', '-algorithm', 'ed25519', '-out', '/tmp/pkg-test-priv.pem'], check=True)
subprocess.run(['openssl', 'pkey', '-in', '/tmp/pkg-test-priv.pem', '-pubout', '-out', SERVE + '/test-key.pem'], check=True)
subprocess.run(['openssl', 'pkeyutl', '-sign', '-rawin', '-inkey', '/tmp/pkg-test-priv.pem',
                '-in', PKGS + '/my-pkg-index.json', '-out', SERVE + '/my-pkg-index.json.sig'], check=True)
server = subprocess.Popen(['python3', '-m', 'http.server', '8000', '--directory', SERVE],
                          stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
vm = VM('pkg', ['-m', '4096', '-smp', '4', '-kernel', O + '/bzImage', '-initrd', O + '/rootfs.cpio.gz',
                '-append', 'rdinit=/sbin/my-init initramfs_options=size=90% console=tty1 console=ttyS0,115200',
                '-vga', 'std', '-nic', 'user,model=e1000'])
try:
    vm.expect(r'login: ', 1800)
    vm.send('root\n'); vm.expect('Password: ', 60); vm.send('root\n'); vm.expect(r'# ', 120)
    vm.send('stty cols 200; export PS1="# "\n'); vm.expect(r'# ', 30)
    vm.run("sed -i 's|^url *=.*|url = http://10.0.2.2:8000/|' /etc/my-distro/pkg.conf; "
           "grep -q '^url' /etc/my-distro/pkg.conf || echo 'url = http://10.0.2.2:8000/' >> /etc/my-distro/pkg.conf", 30)
    vm.run("python3 -c \"import urllib.request as u; open('/etc/my-distro/update-key.pem','wb')"
           ".write(u.urlopen('http://10.0.2.2:8000/test-key.pem').read())\"", 60)
    check('package list', 'my-pkg list | head -50', 'tinycc')

    # 10. a C compiler
    check('install tinycc', 'my-pkg install tinycc 2>&1 | tail -3', 'tinycc')
    vm.run("printf '#include <stdio.h>\\n#include <math.h>\\nint main(void) { printf(\"Hello from tcc %%d\\\\n\", "
           "(int)sqrt(1764.0)); return 0; }\\n' > /tmp/hello.c; cat /tmp/hello.c", 30)
    check('tcc compiles and runs hello.c', 'tcc /tmp/hello.c -o /tmp/hello -lm && /tmp/hello', 'Hello from tcc 42')
    check('tcc -run', 'tcc -run /tmp/hello.c -lm', 'Hello from tcc 42')
    check('tcc as a normal user', "su dominic -c 'cd /tmp && tcc hello.c -o h2 -lm && ./h2'", 'Hello from tcc 42')

    # 11. Node.js (if it was built)
    if 'nodejs' in vm.run('my-pkg list', 60):
        check('install nodejs', 'my-pkg install nodejs 2>&1 | tail -3', 'nodejs', timeout=1200)
        check('node runs', "node -e 'console.log(6 * 7, process.version)'", '42')
    else:
        print('SKIP nodejs (not in the package list)', flush=True)

    # 10. Docker
    check('install docker-engine', 'my-pkg install docker-engine 2>&1 | tail -3; test -x /usr/bin/dockerd && test -x /usr/bin/runc && echo DOCKER\'\'OK', 'DOCKEROK', timeout=1200)
    vm.run('/etc/init.d/S60docker start; sleep 30', 120)
    check('dockerd runs', 'docker info 2>&1 | grep -E "Server Version|Storage Driver|Cgroup"', 'Server Version')
    # the first pull right after dockerd started can time out: try again
    vm.run('for i in 1 2 3 4; do docker pull hello-world >/dev/null 2>&1 && break; sleep 15; done; docker pull busybox >/dev/null 2>&1; docker images', 900)
    check('docker run hello-world', 'docker run --rm hello-world 2>&1 | head -5', 'Hello from Docker', timeout=900)
    check('container reaches the internet', 'docker run --rm busybox wget -q -O /dev/null -T 20 '
          "http://example.com && echo NET''OK", 'NETOK', timeout=900)

    # 1.0.0: Intel's iHD video driver. QEMU has no Intel graphics, so vainfo
    # can't use it: only check that it is in libva's folder (next to i965)
    # and that the loader finds every library it needs (gmmlib & co.)
    check('install intel-mediadriver', 'my-pkg install intel-mediadriver 2>&1 | tail -3', 'intel-mediadriver',
          timeout=1200)
    check("iHD in libva's folder", 'ls /usr/lib/va/', 'iHD_drv_video.so')
    check('iHD finds its libraries', 'l=$(/lib64/ld-linux-x86-64.so.2 --list /usr/lib/va/iHD_drv_video.so 2>&1); '
          'echo "$l" | grep -E "not found|igdgmm"; echo "$l" | grep -q libigdgmm && ! echo "$l" | grep -q "not found" '
          "&& echo LIBS''OK", 'LIBSOK')

    # 1.0.0: rootless podman, as the normal user dominic
    check('install podman', 'my-pkg install podman 2>&1 | tail -3', 'podman', timeout=1200)
    check('newuidmap is setuid', 'ls -l /usr/bin/newuidmap /usr/bin/newgidmap', '-rwsr-xr-x')
    check('dominic has subordinate IDs', 'grep -h "^dominic:" /etc/subuid /etc/subgid', 'dominic:100000:65536')
    # podman's locks are POSIX shared memory in /dev/shm (my-init mounts it)
    check('/dev/shm is a tmpfs every user can write', "grep ' /dev/shm tmpfs ' /proc/mounts; "
          "su dominic -c 't=/dev/shm/t-$$ && : > $t && rm $t && echo SHM''OK'", 'SHMOK')
    info = check('podman info as a normal user (rootless)', "su dominic -c 'cd ~ && podman info 2>&1' | "
                 "grep -E 'rootless:|graphDriverName|cgroupManager|ociRuntime:|name: crun|level=(error|warn)|^Error'",
                 'rootless: true', timeout=300)
    results.append(('rootless storage on overlayfs', 'graphDriverName: overlay' in info))
    print(('PASS ' if results[-1][1] else 'FAIL ') + results[-1][0], flush=True)
    # the first pull can time out like docker's: try again
    vm.run("su dominic -c 'cd ~ && for i in 1 2 3 4; do podman pull docker.io/library/alpine >/dev/null 2>&1 "
           "&& break; sleep 15; done; podman images'", 900)
    check('rootless podman run alpine', "su dominic -c 'cd ~ && podman run --rm docker.io/library/alpine echo hi''podman'",
          'hipodman', timeout=900)
    # 1.4.0: limits, inside the user's own control group (my-subids; my-login
    # puts the desktop session there, this shell goes there by hand)
    check('dominic has a control group of his own', 'ls -ld /sys/fs/cgroup/my-users/1000/session '
          '/sys/fs/cgroup/my-users/1000/containers; cat /sys/fs/cgroup/my-users/1000/cgroup.subtree_control',
          'memory')
    check('rootless container with limits (--memory, --pids-limit)',
          "echo $$ > /sys/fs/cgroup/my-users/1000/session/cgroup.procs; su dominic -c 'cd ~ && podman run --rm "
          "--memory 64m --pids-limit 50 docker.io/library/alpine cat /sys/fs/cgroup/memory.max "
          "/sys/fs/cgroup/pids.max 2>&1'; echo $$ > /sys/fs/cgroup/cgroup.procs", '67108864', timeout=900)
    check('... and outside the session as before, without limits', "su dominic -c 'cd ~ && podman run --rm "
          "docker.io/library/alpine echo hi''there'", 'hithere', timeout=900)
    # 1.5.0: a console login goes into the user's control group by itself
    # (init gives login LOGIN_PRE_SUID_SCRIPT=login-session): log out of
    # root on this serial console, in as dominic, limits there, back to root
    vm.send('exit\n')
    vm.expect(r'login: ', 120)
    vm.send('dominic\n'); vm.expect('Password: ', 60); vm.send('dominic\n'); vm.expect(r'\$ ', 120)
    vm.send('stty cols 200; export PS1="$ "\n'); vm.expect(r'\$ ', 30)
    check('a console login is in the user\'s control group', 'id -u; cat /proc/self/cgroup', '0::/my-users/1000/session')
    check('... where rootless containers get their limits',
          'cd ~ && podman run --rm --memory 48m docker.io/library/alpine cat /sys/fs/cgroup/memory.max 2>&1',
          '50331648', timeout=900)
    vm.send('exit\n')
    vm.expect(r'login: ', 120)
    vm.send('root\n'); vm.expect('Password: ', 60); vm.send('root\n'); vm.expect(r'# ', 120)
    vm.send('stty cols 200; export PS1="# "\n'); vm.expect(r'# ', 30)
    check('root\'s console login stays where it was',
          'case $(cat /proc/self/cgroup) in *my-users*) echo IN''USERS ;; *) echo NOT''IN''USERS ;; esac', 'NOTINUSERS')
    check('rootless container reaches the internet (slirp4netns)', "su dominic -c 'cd ~ && podman run --rm "
          "docker.io/library/alpine wget -q -O /dev/null -T 20 http://example.com && echo NET''OK'", 'NETOK', timeout=900)
    check('remove podman (Docker keeps iptables)', 'my-pkg remove podman 2>&1 | tail -3; command -v podman || echo GONE; '
          'command -v iptables', 'GONE')

    # 2. Samba sharing
    check('install samba4', 'my-pkg install samba4 2>&1 | tail -3', 'samba', timeout=1200)
    vm.run("su dominic -c 'mkdir -p ~/Public && echo shared-ok > ~/Public/note.txt'", 30)
    check('sharing on', "echo sharepass1 | /usr/lib/my-distro/sharing on dominic /home/dominic/Public rw printers", 'DONE')
    time.sleep(10)
    check('sharing status', '/usr/lib/my-distro/sharing status', 'running = yes')
    check('firewall opened 445', 'nft list set inet my-firewall sharing_tcp', '445')
    check('smbclient reads the share', "smbclient //127.0.0.1/Public -U dominic%sharepass1 -c 'get note.txt /tmp/got.txt' "
          '2>&1 | tail -2; cat /tmp/got.txt', 'shared-ok')
    check('wrong password refused', "smbclient //127.0.0.1/Public -U dominic%nope -c ls 2>&1 | tail -1", 'NT_STATUS_LOGON_FAILURE')
    # 1.6.0: Network share lists a server's shared folders (list-shares: SMB 2.1,
    # NTLMv2, signed), not its printers or IPC$
    out = vm.run("echo sharepass1 | su dominic -c '/usr/lib/my-distro/list-shares 127.0.0.1 dominic'; echo RC=$?", 60)
    body = out.split('\n', 1)[1] if '\n' in out else out
    results.append(('list-shares lists the shared folder (not printers, IPC$)',
                    'Public' in body and 'RC=0' in body and 'IPC$' not in body and 'printers' not in body))
    print(results[-1], out[-300:], flush=True)
    check('... a wrong password: exit code 2',
          "echo nope | su dominic -c '/usr/lib/my-distro/list-shares 127.0.0.1 dominic'; echo RC=$?", 'RC=2')
    # 1.7.0: smb://SERVER (no share name) opens Network share and lists the
    # server's shared folders at once. my-share writes what it listed to the
    # file MY_SHARE_DUMP names (a test hook): "rc=N", then the names.
    # Samba here refuses guests (map to guest = never): rc=2, the window stays
    # and waits for a user name and password; then a guest-readable share is
    # added and the same address lists it.
    if vm.run('pidof openbox || echo NOOPENBOX', 30).split('\n', 1)[-1].strip().startswith('NOOPENBOX'):
        print('SKIP my-share smb://SERVER (no desktop session in this VM)', flush=True)
    else:
        def my_share(addr):
            vm.run('rm -f /tmp/share-dump', 30)
            vm.run("su dominic -c 'export DISPLAY=:0 MY_SHARE_DUMP=/tmp/share-dump; "
                   "(my-share " + addr + " >/dev/null 2>&1 &)'; sleep 20", 60)
            out = vm.run('cat /tmp/share-dump; pgrep -f "my-share smb" >/dev/null && echo WINDOW=OPEN', 30)
            vm.run('killall my-share; true', 30)
            return out
        out = my_share('smb://127.0.0.1')
        results.append(('my-share smb://SERVER lists as a guest first: refused (rc=2), window stays open',
                        'rc=2' in out and 'WINDOW=OPEN' in out))
        print(results[-1], out[-300:], flush=True)
        vm.run("mkdir -p /srv/guest-share && chmod 755 /srv/guest-share && printf '\\n[GuestFolder]\\n\\tpath = /srv/guest-share\\n"
               "\\tguest ok = yes\\n' >> /etc/samba/smb.conf && sed -i 's/^[[:space:]]*map to guest = never/\\tmap to guest = Bad User/' "
               "/etc/samba/smb.conf && smbcontrol smbd reload-config; sleep 5", 60)
        out = my_share('smb://127.0.0.1')
        results.append(('my-share smb://SERVER shows the server\'s shared folders (GuestFolder)',
                        'rc=0' in out and 'GuestFolder' in out and 'WINDOW=OPEN' in out))
        print(results[-1], out[-300:], flush=True)
    check('printers in smb.conf', 'grep -A3 "\\[printers\\]" /etc/samba/smb.conf', 'printable')
    check('sharing off', '/usr/lib/my-distro/sharing off; nft list set inet my-firewall sharing_tcp', 'DONE')
    out = vm.run('nft list set inet my-firewall sharing_tcp; pidof smbd || echo NOSMBD', 30)
    results.append(('firewall closed and smbd gone', '445' not in out.split('\n', 1)[1] and 'NOSMBD' in out))
    print(results[-1], out[-300:], flush=True)

    # 8. ClamAV
    check('install clamav', 'my-pkg install clamav 2>&1 | tail -3', 'clamav', timeout=1200)
    # the EICAR test file (harmless; every virus scanner reports it), base64
    vm.run("echo WDVPIVAlQEFQWzRcUFpYNTQoUF4pN0NDKTd9JEVJQ0FSLVNUQU5EQVJELUFOVElWSVJVUy1URVNULUZJTEUhJEgrSCo= "
           "| base64 -d > /tmp/eicar.com; cat /tmp/eicar.com; echo; "
           "python3 -c \"print('MyTest.EICAR:0:*:' + b'EICAR-STANDARD-ANTIVIRUS-TEST-FILE'.hex())\" > /tmp/t.ndb; cat /tmp/t.ndb", 30)
    check('clamscan finds the test file (own signature)', 'clamscan --no-summary -d /tmp/t.ndb /tmp/eicar.com', 'FOUND')
    check('freshclam reaches the signature mirror', "mkdir -p /tmp/cdb; printf 'DatabaseDirectory /tmp/cdb\\nDatabaseMirror "
          "database.clamav.net\\nDatabaseOwner root\\n' > /tmp/fc.conf; timeout 900 freshclam --config-file=/tmp/fc.conf "
          "--stdout 2>&1 | grep -q 'cvd updated' && echo FRESH''OK", 'FRESHOK', timeout=1000)
    check('clamscan with the real signatures', 'clamscan --no-summary -d /tmp/cdb /tmp/eicar.com 2>&1 | tail -2', 'FOUND',
          timeout=900)
    check('remove packages again', 'my-pkg remove tinycc 2>&1 | tail -2; ls /usr/bin/tcc /usr/share/tcc 2>&1 | head -3; test -e /usr/bin/tcc || echo GO\'\'NE', 'GONE')
finally:
    print('\n== SUMMARY packages')
    for n, ok in results:
        print(('PASS ' if ok else 'FAIL ') + n)
    vm.quit()
    server.terminate()
