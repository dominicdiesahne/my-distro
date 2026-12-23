"""Software app package tests (0.9.7): boots the live system, installs
packages from out/packages through a local web server (my-pkg), and tries
them: tcc compiles and runs hello.c, node, docker run hello-world (QEMU's
user network reaches the internet), Intel's iHD video driver is where libva
looks, rootless podman as a normal user (1.0.0), Samba sharing to itself,
ClamAV finds a test file. 1.7.0: the Chromium update (the real one if the
list has one, after make chromium-update; fake ones for a damaged download,
one that doesn't start, a killed install, removing it). 1.8.0: chromium.bin
(the image's and each update's) is closed: a normal user can't start it
directly, Chromium still runs through /usr/bin/chromium, in my-sandbox and
with restricted permissions. 1.12.0: the Qt program Pixeltool (with Qt 5 as
a package of its own) starts in a sandbox, and the screen reader started
after it starts it again and reads it (needs the desktop session). 1.14.0:
the same for Qt 6 with the D-Bus Viewer (qt6tools, Qt 6 as the package
qt6base), installed next to Pixeltool and Qt 5.

    python3 tests/t_pkg.py PKGDIR [BUILD]

PKGDIR: the folder make packages wrote (out/packages); it is served on the
host at port 8000, which the VM reaches as 10.0.2.2. Runs inside WSL."""
import sys, time, os, subprocess, base64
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

# 1.7.0: the Chromium update. The list of make packages has one only after
# make chromium-update (when Debian has a newer Chromium): then it is tried
# for real. Fake ones (a script that says "Chromium 999...") check the rest:
# a damaged download, a Chromium that doesn't start, a killed install. The
# test changes the served list and signs it again with the test key.
import json, hashlib, io, re, tarfile
ORIG_INDEX = json.load(open(PKGS + '/my-pkg-index.json'))
REAL_CHROMIUM = next((p for p in ORIG_INDEX['packages'] if p.get('kind') == 'chromium'), None)


def serve_index(extra=()):
    """The release's list, its Chromium update replaced by EXTRA, signed"""
    idx = dict(ORIG_INDEX)
    idx['packages'] = [p for p in ORIG_INDEX['packages'] if not extra or p['name'] != 'chromium'] + list(extra)
    path = SERVE + '/my-pkg-index.json'
    if os.path.lexists(path):
        os.remove(path)                          # (a link to PKGS: never write through it)
    with open(path, 'w') as f:
        json.dump(idx, f, indent=1)
    subprocess.run(['openssl', 'pkeyutl', '-sign', '-rawin', '-inkey', '/tmp/pkg-test-priv.pem',
                    '-in', path, '-out', path + '.sig'], check=True)


def fake_chromium(version, works=True, damaged=False):
    """A Chromium update package as make-packages.py makes it, with a script
    for chromium.bin; damaged: the file served is not the one in the list"""
    safe = re.sub(r'[^A-Za-z0-9._-]', '_', version)[:40]
    top = 'usr/lib/chromium-update/' + safe
    script = ('#!/bin/sh\necho "Chromium %s test build"\n' % version.split('-')[0] if works else
              '#!/bin/sh\necho "error while loading shared libraries: libfoo.so.1" >&2\nexit 127\n').encode()
    fname = 'pkg-chromium-%s.tar.xz' % safe
    path = SERVE + '/' + fname
    with tarfile.open(path, 'w:xz') as t:
        for name, data, mode in ((top, None, 0o755), (top + '/chromium.bin', script, 0o755),
                                 (top + '/my-version', (version + '\n').encode(), 0o644)):
            ti = tarfile.TarInfo(name)
            ti.mode, ti.mtime = mode, int(time.time())
            if data is None:
                ti.type = tarfile.DIRTYPE
                t.addfile(ti)
            else:
                ti.size = len(data)
                t.addfile(ti, io.BytesIO(data))
    entry = {'name': 'chromium', 'kind': 'chromium', 'version': version, 'title': 'Chromium update',
             'category': 'Internet', 'description': 'test', 'size': os.path.getsize(path),
             'installed_size': len(script), 'dependencies': [], 'file': fname, 'menu': [],
             'sha256': hashlib.sha256(open(path, 'rb').read()).hexdigest()}
    if damaged:
        with open(path, 'ab') as f:
            f.write(b'changed on the way')
    return entry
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

    # 1.7.0: the Chromium update (in RAM here: the live system)
    def as_user(cmd):
        return "su dominic -c '%s'" % cmd
    base = re.search(r'^(\d+\.\S+)\s*$', VM.body(vm.run('cat /usr/lib/chromium/my-version', 30)), re.M).group(1)
    base_up = base.split('-')[0]
    print('the image\'s Chromium: %s' % base, flush=True)
    check('the image\'s Chromium is chromium.bin behind the starter',
          'head -2 /usr/lib/chromium/chromium; ls /usr/lib/chromium/chromium.bin', '/usr/lib/chromium/chromium.bin')
    # 1.8.0: closed by my-guard (in .my-guard; its place: a file nobody may
    # start); it starts only through the guard of /usr/bin/chromium
    check('... closed: in .my-guard, a file nobody may start at its place',
          'ls -l /usr/lib/chromium/.my-guard/chromium.bin | cut -c1-10; head -c 17 /usr/lib/chromium/chromium.bin',
          '# my-guard closed')
    DIRECT = ('/usr/lib/chromium-update/current/chromium.bin --version; '
              '/usr/lib/chromium-update/current/.my-guard/chromium.bin --version')
    check('no Chromium update yet: the image\'s runs', as_user('chromium --version'), 'Chromium ' + base_up)
    if REAL_CHROMIUM:
        new_up = REAL_CHROMIUM['version'].split('-')[0]
        check('my-pkg chromium: update available', 'my-pkg chromium --refresh; echo RC=$?', 'RC=10')
        check('... in the Software app\'s list', 'my-pkg list --porcelain | grep "^@chromium"',
              '@chromium_update=' + REAL_CHROMIUM['version'])
        check('install the Chromium update', 'my-pkg install chromium 2>&1 | tail -3', 'is ready', timeout=1200)
        check('chromium --version shows the new version', as_user('chromium --version'), 'Chromium ' + new_up)
        check('"current" leads to it, made for this system',
              'readlink /usr/lib/chromium-update/current; cat /usr/lib/chromium-update/current/my-system '
              '/etc/my-distro/version', re.sub(r'[^A-Za-z0-9._-]', '_', REAL_CHROMIUM['version'])[:40])
        check('the new Chromium shows a page and runs its JavaScript (headless)',
              as_user('chromium --headless --disable-gpu --dump-dom "data:text/html,<p id=p></p><script>'
                      'document.getElementById(\\"p\\").textContent=\\"NEW\\"+\\"-CHROMIUM-JS\\"</script>" '
                      '2>/tmp/chr-new.log | grep -o NEW-CHROMIUM-JS'), 'NEW-CHROMIUM-JS', 600)
        check('... in my-sandbox too', as_user('my-sandbox chromium --headless --disable-gpu --dump-dom '
                                               'data:text/html,SANDBOXED-NEW 2>/dev/null | grep -o SANDBOXED-NEW'),
              'SANDBOXED-NEW', 600)
        # 1.8.0: closed like the image's, before it was switched to
        check('... its chromium.bin started directly by a user: Permission denied',
              as_user(DIRECT) + ' 2>&1 | grep -c "Permission denied"', '2')
        check('... with restricted permissions (my-run\'s sandbox, its open file there)',
              # (1.10.0: the permissions are root's, changed through my-perms;
              # root sets them for dominic, no password)
              'printf "\\nchromium camera=no microphone=yes home=read\\n" | my-perms set --user dominic; ' +
              as_user('chromium --headless --disable-gpu --dump-dom '
                      'data:text/html,RESTRICTED-NEW 2>/dev/null | grep -o RESTRICTED-NEW') +
              '; echo | my-perms set --user dominic', 'RESTRICTED-NEW', 600)
        vm.run(as_user('(chromium --headless --disable-gpu --remote-debugging-port=9223 about:blank '
                       '>/dev/null 2>&1 &)'), 30)
        time.sleep(20)
        check('the running browser is the update, under the starter\'s name (screen reader checks still match)',
              'P=; for d in /proc/[0-9]*; do case "$(tr "\\0" " " < $d/cmdline 2>/dev/null)" in '
              '"/usr/lib/chromium/chromium --"*|*"/chromium.bin --"*) P="$P ${d#/proc/}";; esac; done; p=${P# }; p=${p%% *}; '
              'echo P=$p; readlink /proc/$p/exe', '/usr/lib/chromium-update/')
        vm.run('P=; for d in /proc/[0-9]*; do case "$(tr "\\0" " " < $d/cmdline 2>/dev/null)" in '
               '*remote-debugging-port=9223*) P="$P ${d#/proc/}";; esac; done; [ -n "$P" ] && kill $P; true', 30)
        check('the guard and the screen reader starter are as before',
              'head -3 /usr/bin/chromium; grep -c "force-renderer-accessibility\\|/usr/lib/chromium/chromium" '
              '/usr/bin/.my-guard/chromium', 'exec /usr/bin/my-run /usr/bin/chromium')
        check('remove the Chromium update: the image\'s again',
              'my-pkg remove chromium 2>&1 | tail -2; ' + as_user('chromium --version') +
              '; ls /usr/lib/chromium-update 2>&1', 'Chromium ' + base_up)
    else:
        print('SKIP the real Chromium update (none in the package list: make chromium-update)', flush=True)
    # A damaged download: refused, nothing changes
    serve_index([fake_chromium('999.0.0.1-1~test1', damaged=True)])
    check('a damaged Chromium update is refused', 'my-pkg install chromium 2>&1 | tail -2', 'damaged')
    check('... the image\'s Chromium still runs, nothing left',
          as_user('chromium --version') + '; ls -A /usr/lib/chromium-update 2>&1 | wc -l', 'Chromium ' + base_up)
    # One that doesn't start here (a library missing): refused
    serve_index([fake_chromium('999.0.0.2-1~test1', works=False)])
    check('a Chromium update that does not start is refused', 'my-pkg install chromium 2>&1 | tail -2',
          'does not start')
    check('... the image\'s Chromium still runs', as_user('chromium --version'), 'Chromium ' + base_up)
    # A good one
    serve_index([fake_chromium('999.0.0.3-1~test1')])
    check('the Software app is told', 'my-pkg chromium --refresh >/dev/null; my-pkg list --porcelain | grep "^@chromium"',
          '@chromium_update=999.0.0.3')
    check('a Chromium update installs', 'my-pkg install chromium 2>&1 | tail -2', 'is ready')
    check('... and runs', as_user('chromium --version'), 'Chromium 999.0.0.3')
    check('... closed (1.8.0): .my-guard root:my-guard 0710, a file nobody may start at its place',
          'ls -ld /usr/lib/chromium-update/current/.my-guard | awk \'{ print $1, $3, $4 }\'; '
          'head -c 17 /usr/lib/chromium-update/current/chromium.bin', 'drwx--x--- root my-guard')
    check('... started directly by a user: Permission denied', as_user(DIRECT) + ' 2>&1 | grep -c "Permission denied"',
          '2')
    check('... in my-sandbox (its open file in the sandbox)',
          as_user('my-sandbox chromium --version 2>&1'), 'Chromium 999.0.0.3')
    check('... not offered any more', 'my-pkg chromium; echo RC=$?', 'RC=0')
    check('... made for another system it is not used (after a system update)',
          'cp /etc/my-distro/version /tmp/v; echo 9.9.9 > /etc/my-distro/version; ' + as_user('chromium --version') +
          '; cp /tmp/v /etc/my-distro/version', 'Chromium ' + base_up)
    # Killed while installing the next one: Chromium still starts (the one
    # before or the new one, never half), and installing again works
    serve_index([fake_chromium('999.0.0.4-1~test1')])
    vm.run('my-pkg install chromium >/tmp/kill.log 2>&1 & p=$!; sleep 1; kill -9 $p; sleep 1', 60)
    out = check('killed while installing: Chromium still starts', as_user('chromium --version'), 'Chromium 999.0.0.')
    check('... installing again works', 'my-pkg install chromium 2>&1 | tail -2; ' + as_user('chromium --version'),
          'Chromium 999.0.0.4')
    check('... one Chromium before is kept, nothing half-done left',
          'ls -A /usr/lib/chromium-update | tr "\\n" " "', '999.0.0.4-1_test1 current')
    check('... both closed', 'for f in /usr/lib/chromium-update/*/chromium.bin; do head -c 17 $f; done; echo; ' +
          as_user(DIRECT) + ' 2>&1 | grep -c "Permission denied"', '# my-guard closed# my-guard closed')
    check('"Update all" leaves it (the newest)', 'my-pkg upgrade 2>&1 | tail -1', 'up to date')
    check('remove: the image\'s Chromium again', 'my-pkg remove chromium 2>&1 | tail -1; ' + as_user('chromium --version') +
          '; ls /usr/lib/chromium-update 2>&1', 'Chromium ' + base_up)
    check('... nothing of it left',
          'echo N=$(ls /usr/lib/chromium-update /var/lib/my-pkg/chromium.list 2>&1 | grep -c "No such")', 'N=2')

    # 1.8.0: the taskbar's Chromium notice and the automatic update. The panel
    # only reads ~/.cache/my-distro/chromium, which "my-pkg chromium --notify"
    # writes (my-update watch runs it on its schedule); the automatic update is
    # "my-pkg chromium-auto", run by root's crontab when the setting is on.
    # The GUI itself (taskbar button, Software app box) is not driven here.
    status = '~/.cache/my-distro/chromium'
    serve_index([fake_chromium(base)])           # the list offers nothing newer
    check('no update: the setting is off by default', 'my-pkg list --porcelain | grep "^@chromium_auto"',
          '@chromium_auto=0')
    check('no update: the panel is told nothing',
          as_user('my-pkg chromium --refresh --notify; echo RC=$?; echo SIZE=$(wc -c < %s)' % status), 'RC=0')
    check('... the status file is empty', as_user('echo SIZE=$(wc -c < %s)' % status), 'SIZE=0')
    check('the setting needs root: a normal user can not turn it on', as_user('my-pkg auto-chromium on'), 'needs root')
    check('turn the automatic update on (root)', 'my-pkg auto-chromium on', 'automatically now')
    check('... it is in pkg.conf, the Software app sees it',
          'grep "^auto_chromium" /etc/my-distro/pkg.conf; my-pkg list --porcelain | grep "^@chromium_auto"',
          '@chromium_auto=1')
    check('... and root\'s crontab runs it (every few hours, and after a start)',
          'grep -c "my-pkg chromium-auto" /etc/cron/crontabs/root', '2')
    check('no update: the automatic update installs nothing',
          'my-pkg chromium-auto; echo RC=$?; ls /usr/lib/chromium-update 2>&1; ls /var/lib/my-pkg/chromium-auto 2>&1',
          'RC=0')
    check('... nothing was installed, nothing noted',
          'echo N=$(ls /usr/lib/chromium-update /var/lib/my-pkg/chromium-auto 2>&1 | grep -c "No such")', 'N=2')
    check('... the image\'s Chromium still runs', as_user('chromium --version'), 'Chromium ' + base_up)
    serve_index([fake_chromium('999.0.0.5-1~test1')])
    check('an update: the panel is told (exit code 10, "available = VERSION")',
          as_user('my-pkg chromium --refresh --notify; echo RC=$?; cat %s' % status),
          'available = 999.0.0.5-1~test1')
    check('... exit code 10', as_user('my-pkg chromium --notify; echo RC=$?'), 'RC=10')
    check('... nothing installed by that (a user can not)', as_user('chromium --version'), 'Chromium ' + base_up)
    check('automatic update on: it installs the update (as root, from the crontab\'s command)',
          'my-pkg chromium-auto; echo RC=$?; cat /var/lib/my-pkg/chromium-auto', 'RC=0')
    check('... Chromium runs the new version', as_user('chromium --version'), 'Chromium 999.0.0.5')
    check('... noted for the user\'s notice ("restart Chromium")',
          'cat /var/lib/my-pkg/chromium-auto', '999.0.0.5-1~test1')
    check('... the user is told once, the update is not offered any more',
          as_user('my-pkg chromium --notify; echo RC=$?; cat ~/.cache/my-distro/chromium-seen; '
                  'echo SIZE=$(wc -c < %s)' % status), 'SIZE=0')
    check('... (seen, RC=0)', as_user('cat ~/.cache/my-distro/chromium-seen; my-pkg chromium --notify; echo RC=$?'),
          '999.0.0.5-1~test1')
    # Off again: a newer one is not installed
    check('turn it off: cron lines gone, setting no', 'my-pkg auto-chromium off; grep -c "my-pkg chromium-auto" '
          '/etc/cron/crontabs/root; my-pkg list --porcelain | grep "^@chromium_auto"', '@chromium_auto=0')
    serve_index([fake_chromium('999.0.0.6-1~test1')])
    check('off: the automatic update does nothing', 'my-pkg chromium-auto; echo RC=$?; ' + as_user('chromium --version'),
          'Chromium 999.0.0.5')
    vm.run('my-pkg remove chromium >/dev/null 2>&1; rm -f /var/lib/my-pkg/chromium-auto', 120)
    serve_index()                                # the release's list again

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

    # 1.12.0: a Qt program, Pixeltool (qt5tools; Qt 5 is the package qt5base,
    # with the xcb-util libraries). It installs, is guarded like the other
    # Start menu programs, finds all its libraries and Qt's plugins, and
    # starts on X11 (xcb) with the image's fonts, in a my-run sandbox. Then
    # the screen reader's Qt part (1.11.0; tested only on the host until now):
    # Pixeltool, started in its sandbox before the reader, is started again
    # by the reader with Qt's accessibility on, is on the accessibility bus,
    # and the reader reads it (its menu: Menu key, Down).
    check('install qt5tools (Pixeltool) with Qt 5', 'my-pkg install qt5tools 2>&1 | tail -3; '
          'ls /var/lib/my-pkg/qt5base.list /var/lib/my-pkg/qt5tools.list && echo QT''OK', 'QTOK', timeout=1200)
    check('... in the Start menu', 'grep -i pixeltool /var/lib/my-pkg/menu', 'pixeltool')
    check('... guarded like the other Start menu programs (my-guard)',
          'sed -n 2p /usr/bin/pixeltool; ls /usr/bin/.my-guard/pixeltool', '/usr/bin/.my-guard/pixeltool')
    check('... my-guard lists it as a program that talks to the accessibility bus (Qt)',
          'echo N=$(grep -c "^/usr/bin/pixeltool$" /var/lib/my-guard/accessible)', 'N=1')
    check('Pixeltool and all of Qt\'s plugins find their libraries (the image\'s and the packages\')',
          'for f in /usr/bin/.my-guard/pixeltool $(find /usr/lib/qt/plugins -name "*.so"); do '
          '/lib64/ld-linux-x86-64.so.2 --list $f 2>&1 | grep "not found" | sed "s|^|$f: |"; done; '
          'echo XCB=$(ls /usr/lib/qt/plugins/platforms/ | grep -c libqxcb.so) '
          'MISSING=$(for f in /usr/bin/.my-guard/pixeltool $(find /usr/lib/qt/plugins -name "*.so"); do '
          '/lib64/ld-linux-x86-64.so.2 --list $f 2>&1; done | grep -c "not found")', 'XCB=1 MISSING=0')
    # 1.14.0: a Qt 6 program next to it, the D-Bus Viewer (qdbusviewer from
    # qt6tools; Qt 6 is the package qt6base, made in a second round of make
    # packages). Both Qt versions installed at once: no file of one package
    # is another's (my-pkg would refuse), each finds its own plugins. Then the
    # reader's Qt 6 part, as for Pixeltool (in the desktop session below).
    check('install qt6tools (D-Bus Viewer) with Qt 6, Qt 5 and Pixeltool still there',
          'my-pkg install qt6tools 2>&1 | tail -3; ls /var/lib/my-pkg/qt6base.list /var/lib/my-pkg/qt6tools.list '
          '/var/lib/my-pkg/qt5tools.list /usr/bin/pixeltool && echo QT6''OK', 'QT6OK', timeout=1200)
    check('... in the Start menu', 'grep -i qdbusviewer /var/lib/my-pkg/menu', 'qdbusviewer')
    check('... guarded like the other Start menu programs (my-guard)',
          'sed -n 2p /usr/bin/qdbusviewer; ls /usr/bin/.my-guard/qdbusviewer', '/usr/bin/.my-guard/qdbusviewer')
    check('... my-guard lists it as a program that talks to the accessibility bus (Qt 6)',
          'echo N=$(grep -c "^/usr/bin/qdbusviewer$" /var/lib/my-guard/accessible)', 'N=1')
    check('the D-Bus Viewer and all of Qt 6\'s plugins find their libraries; Qt 5\'s plugins are apart',
          'for f in /usr/bin/.my-guard/qdbusviewer $(find /usr/lib/qt6/plugins -name "*.so"); do '
          '/lib64/ld-linux-x86-64.so.2 --list $f 2>&1 | grep "not found" | sed "s|^|$f: |"; done; '
          'echo XCB6=$(ls /usr/lib/qt6/plugins/platforms/ | grep -c libqxcb.so) '
          'XCB5=$(ls /usr/lib/qt/plugins/platforms/ | grep -c libqxcb.so) '
          'MISSING=$(for f in /usr/bin/.my-guard/qdbusviewer $(find /usr/lib/qt6/plugins -name "*.so"); do '
          '/lib64/ld-linux-x86-64.so.2 --list $f 2>&1; done | grep -c "not found") '
          'QT5IN6=$(/lib64/ld-linux-x86-64.so.2 --list /usr/bin/.my-guard/qdbusviewer | grep -c libQt5)',
          'XCB6=1 XCB5=1 MISSING=0 QT5IN6=0')
    # The live system boots into the setup app and then the login screen:
    # log dominic in on the desktop (as t_live.py does), wait for openbox
    def openbox_runs():
        return re.search(r'OPENBOX=[1-9]', vm.run('echo OPENBOX=$(pidof openbox | wc -w)', 30)) is not None
    if not openbox_runs():
        vm.run('echo skipped > /etc/my-distro/setup-done; killall my-setup; true', 60)
        time.sleep(20)
        vm.keys('shift-tab'); time.sleep(3)        # to the user name (dominic is filled in)
        vm.keys('tab'); time.sleep(3)              # back to the password
        vm.type('dominic\n')
        for _ in range(30):
            time.sleep(10)
            if openbox_runs():
                break
        time.sleep(30)
        vm.shot('/tmp/pkg-desktop.png')
    if not openbox_runs():
        results.append(('a desktop session for the Pixeltool checks (dominic logged in, openbox)', False))
        print('FAIL a desktop session for the Pixeltool checks (dominic logged in, openbox)', flush=True)
    else:
        def x_user(cmd):
            """a command in dominic's desktop session (its D-Bus, X), as in t_live.py"""
            return ("su dominic -c 'export DISPLAY=:0 XDG_RUNTIME_DIR=/run/user/1000; "
                    "export $(tr \"\\0\" \"\\n\" < /proc/$(pidof openbox | cut -d\" \" -f1)/environ | "
                    "grep DBUS_SESSION_BUS_ADDRESS); " + cmd + "'")
        PERMS = '/var/lib/my-distro/permissions/dominic'
        def procs(text):
            return ('P=; for d in /proc/[0-9]*; do case "$(tr "\\0" " " < $d/cmdline 2>/dev/null)" in '
                    '*"%s"*) P="$P ${d#/proc/}";; esac; done; ' % text)
        def mark():
            m = re.search(r'MARK=(\d+)', vm.run('echo MARK=$(wc -l < /tmp/reader.log)', 30))
            return m.group(1) if m else '0'
        # Small Python helpers (the image has no xprop, no PyGObject): the
        # windows on the screen (WM_CLASS and title), and the programs on
        # the accessibility bus with their windows (libatspi through ctypes)
        X_WINDOWS = '''import ctypes as C
x = C.CDLL("libX11.so.6")
x.XOpenDisplay.restype = C.c_void_p
x.XDefaultRootWindow.argtypes = [C.c_void_p]; x.XDefaultRootWindow.restype = C.c_ulong
x.XInternAtom.argtypes = [C.c_void_p, C.c_char_p, C.c_int]; x.XInternAtom.restype = C.c_ulong
x.XGetWindowProperty.argtypes = [C.c_void_p, C.c_ulong, C.c_ulong, C.c_long, C.c_long, C.c_int, C.c_ulong,
    C.POINTER(C.c_ulong), C.POINTER(C.c_int), C.POINTER(C.c_ulong), C.POINTER(C.c_ulong), C.POINTER(C.c_void_p)]
d = x.XOpenDisplay(None)
def prop(w, name):
    t, f, n, a, p = C.c_ulong(), C.c_int(), C.c_ulong(), C.c_ulong(), C.c_void_p()
    x.XGetWindowProperty(d, w, x.XInternAtom(d, name, 0), 0, 4096, 0, 0, C.byref(t), C.byref(f), C.byref(n), C.byref(a), C.byref(p))
    if not p.value: return b""
    size = {8: 1, 16: 2, 32: C.sizeof(C.c_long)}[f.value]
    return C.string_at(p.value, n.value * size)
ws = prop(x.XDefaultRootWindow(d), b"_NET_CLIENT_LIST")
for i in range(0, len(ws), C.sizeof(C.c_long)):
    w = C.c_ulong.from_buffer_copy(ws[i:i + C.sizeof(C.c_long)]).value
    print("WINDOW", prop(w, b"WM_CLASS").replace(b"\\0", b" ").decode(errors="replace").strip(), "|",
          (prop(w, b"_NET_WM_NAME") or prop(w, b"WM_NAME")).decode(errors="replace"))
'''
        ATSPI_APPS = '''import ctypes as C
a = C.CDLL("libatspi.so.0")
for f in ("atspi_get_desktop", "atspi_accessible_get_child_at_index"): getattr(a, f).restype = C.c_void_p
for f in ("atspi_accessible_get_name", "atspi_accessible_get_role_name"): getattr(a, f).restype = C.c_char_p
a.atspi_accessible_get_child_count.argtypes = [C.c_void_p, C.c_void_p]
a.atspi_accessible_get_child_at_index.argtypes = [C.c_void_p, C.c_int, C.c_void_p]
a.atspi_accessible_get_name.argtypes = a.atspi_accessible_get_role_name.argtypes = [C.c_void_p, C.c_void_p]
a.atspi_init()
desk = a.atspi_get_desktop(0)
for i in range(a.atspi_accessible_get_child_count(desk, None)):
    app = a.atspi_accessible_get_child_at_index(desk, i, None)
    if not app: continue
    kids = []
    for j in range(max(0, a.atspi_accessible_get_child_count(app, None))):
        k = a.atspi_accessible_get_child_at_index(app, j, None)
        if k: kids.append("%s (%s)" % ((a.atspi_accessible_get_name(k, None) or b"").decode(),
                                       (a.atspi_accessible_get_role_name(k, None) or b"").decode()))
    print("APP", (a.atspi_accessible_get_name(app, None) or b"").decode(), "|", "; ".join(kids))
'''
        # ... and one that brings the window of WM_CLASS ARGV[1] to the front
        # (_NET_ACTIVE_WINDOW to the window manager, as the taskbar does): the
        # terminal opened at login has the keyboard otherwise
        X_ACTIVATE = '''import ctypes as C, sys
x = C.CDLL("libX11.so.6")
x.XOpenDisplay.restype = C.c_void_p
x.XDefaultRootWindow.argtypes = [C.c_void_p]; x.XDefaultRootWindow.restype = C.c_ulong
x.XInternAtom.argtypes = [C.c_void_p, C.c_char_p, C.c_int]; x.XInternAtom.restype = C.c_ulong
x.XGetWindowProperty.argtypes = [C.c_void_p, C.c_ulong, C.c_ulong, C.c_long, C.c_long, C.c_int, C.c_ulong,
    C.POINTER(C.c_ulong), C.POINTER(C.c_int), C.POINTER(C.c_ulong), C.POINTER(C.c_ulong), C.POINTER(C.c_void_p)]
class Msg(C.Structure):
    _fields_ = [("type", C.c_int), ("serial", C.c_ulong), ("send_event", C.c_int), ("display", C.c_void_p),
                ("window", C.c_ulong), ("message_type", C.c_ulong), ("format", C.c_int), ("data", C.c_long * 5),
                ("pad", C.c_long * 12)]
x.XSendEvent.argtypes = [C.c_void_p, C.c_ulong, C.c_int, C.c_long, C.c_void_p]
x.XFlush.argtypes = [C.c_void_p]
d = x.XOpenDisplay(None)
root = x.XDefaultRootWindow(d)
def prop(w, name):
    t, f, n, a, p = C.c_ulong(), C.c_int(), C.c_ulong(), C.c_ulong(), C.c_void_p()
    x.XGetWindowProperty(d, w, x.XInternAtom(d, name, 0), 0, 4096, 0, 0, C.byref(t), C.byref(f), C.byref(n), C.byref(a), C.byref(p))
    if not p.value: return b""
    return C.string_at(p.value, n.value * {8: 1, 16: 2, 32: C.sizeof(C.c_long)}[f.value])
ws = prop(root, b"_NET_CLIENT_LIST")
for i in range(0, len(ws), C.sizeof(C.c_long)):
    w = C.c_ulong.from_buffer_copy(ws[i:i + C.sizeof(C.c_long)]).value
    if sys.argv[1].encode() in prop(w, b"WM_CLASS").lower():
        m = Msg(type=33, send_event=1, display=d, window=w, message_type=x.XInternAtom(d, b"_NET_ACTIVE_WINDOW", 0), format=32)
        m.data[0] = 2                                    # (from a pager: the taskbar)
        x.XSendEvent(d, root, 0, (1 << 19) | (1 << 20), C.byref(m))   # SubstructureRedirect | SubstructureNotify
        x.XFlush(d)
        print("ACTIVATED", w)
        if sys.argv[2:] == ["rclick"]:                   # and a right click in its middle (XTEST)
            import time
            time.sleep(2)
            t = C.CDLL("libXtst.so.6")
            g = [C.c_int() for _ in range(2)] + [C.c_uint() for _ in range(4)]
            rw = C.c_ulong()
            x.XGetGeometry.argtypes = [C.c_void_p, C.c_ulong, C.POINTER(C.c_ulong)] + [C.c_void_p] * 6
            x.XGetGeometry(d, w, C.byref(rw), *[C.byref(v) for v in g])
            ox, oy, ch = C.c_int(), C.c_int(), C.c_ulong()
            x.XTranslateCoordinates.argtypes = [C.c_void_p, C.c_ulong, C.c_ulong, C.c_int, C.c_int,
                                                C.c_void_p, C.c_void_p, C.c_void_p]
            x.XTranslateCoordinates(d, w, root, 0, 0, C.byref(ox), C.byref(oy), C.byref(ch))
            cx, cy = ox.value + g[2].value // 2, oy.value + g[3].value // 2
            t.XTestFakeMotionEvent.argtypes = [C.c_void_p, C.c_int, C.c_int, C.c_int, C.c_ulong]
            t.XTestFakeButtonEvent.argtypes = [C.c_void_p, C.c_uint, C.c_int, C.c_ulong]
            t.XTestFakeMotionEvent(d, -1, cx, cy, 0); x.XFlush(d); time.sleep(0.5)
            t.XTestFakeButtonEvent(d, 3, 1, 0); x.XFlush(d); time.sleep(0.2)
            t.XTestFakeButtonEvent(d, 3, 0, 0); x.XFlush(d)
            print("RCLICKED", cx, cy)
        break
'''
        for fname, code in (('x-windows.py', X_WINDOWS), ('atspi-apps.py', ATSPI_APPS), ('x-activate.py', X_ACTIVATE)):
            b64 = base64.b64encode(code.encode()).decode()
            vm.run('rm -f /tmp/helper.b64', 30)
            for i in range(0, len(b64), 600):
                vm.run('printf %s ' + b64[i:i + 600] + ' >> /tmp/helper.b64', 30)
            vm.run('base64 -d /tmp/helper.b64 > /tmp/%s; chmod 644 /tmp/%s; rm -f /tmp/helper.b64' % (fname, fname), 30)
        # Pixeltool in a permissions sandbox (a line for it; started through
        # its guard, like the Start menu does), the reader not running yet
        vm.run(x_user('my-reader --stop; { grep -v "^#" %s 2>/dev/null; '
                      'echo "pixeltool camera=no microphone=yes home=read"; } | my-perms tighten; my-run --sync' % PERMS), 60)
        # (1.19.0: without the sandboxes' bus filter, as before it: with it
        # nothing has to be restarted, which tests/t_live.py checks)
        vm.run('mv /usr/bin/xdg-dbus-proxy /usr/bin/xdg-dbus-proxy.away', 30)
        vm.run(x_user('(my-run /usr/bin/pixeltool >/tmp/pixeltool.log 2>&1 &)'), 30)
        time.sleep(30)
        vm.run('mv /usr/bin/xdg-dbus-proxy.away /usr/bin/xdg-dbus-proxy', 30)
        vm.shot('/tmp/pkg-pixeltool.png')
        PIX_BOX = (procs('MY_RUN_SANDBOX permissions') +
                   'for p in $P; do tr "\\0" " " < /proc/$p/cmdline; echo; done | grep /usr/bin/pixeltool | head -1')
        PIX = ('for d in /proc/[0-9]*; do case "$(tr "\\0" " " < $d/cmdline 2>/dev/null)" in '
               '"/usr/bin/pixeltool"*) B=${d#/proc/};; esac; done; echo B=$B; ')
        OWN = '[ -n "$B" ] && [ "$(readlink /proc/$B/ns/mnt)" != "$(readlink /proc/1/ns/mnt)" ] && echo OWN-MOUNTS'
        check('Pixeltool runs in a permissions sandbox (through its guard)', PIX + OWN, 'OWN-MOUNTS')
        check('... made without the reader', 'echo N=$(' + PIX_BOX + ' | grep -c MY_READER_RUNS)', 'N=0')
        check('... its window is on the screen (Qt\'s xcb platform; WM_CLASS pixeltool)',
              x_user('python3 /tmp/x-windows.py') + ' | grep -i pixeltool', 'WINDOW pixeltool')
        check('... no complaints about the platform plugin, fonts or the display',
              # (the image's fontconfig warns about a CJK font's file; not counted)
              'cat /tmp/pixeltool.log; echo N=$(grep -c -i -e "qt.qpa.plugin" -e "platform plugin" -e "cannot find font" '
              '-e "fontconfig error" -e "cannot connect" -e "could not connect" /tmp/pixeltool.log)', 'N=0')
        # The reader, switched on now, starts it again (its sandbox with the
        # accessibility bus, Qt's accessibility switched on)
        vm.run('rm -f /tmp/reader.log', 30)
        vm.run(x_user('MY_READER_LOG=/tmp/reader.log my-reader --toggle'), 60)
        time.sleep(40)
        vm.shot('/tmp/pkg-pixeltool-reader.png')
        check('the reader switched on later starts Pixeltool again, its sandbox with the accessibility bus',
              PIX_BOX, 'MY_READER_RUNS 1')
        check('... with Qt\'s accessibility switched on (QT_LINUX_ACCESSIBILITY_ALWAYS_ON)',
              PIX_BOX, 'QT_LINUX_ACCESSIBILITY_ALWAYS_ON 1')
        check('... back in a sandbox of its own', PIX + OWN, 'OWN-MOUNTS')
        check('... and says so', 'cat /tmp/reader.log', 'Restarting pixeltool for the screen reader')
        check('Pixeltool (Qt\'s AT-SPI bridge) is on the accessibility bus, with its window',
              # (its window is a plain QWidget: role "filler", not "frame")
              x_user('python3 /tmp/atspi-apps.py') + ' | grep -i pixel', 'APP PixelTool | PixelTool')
        # Pixeltool to the front (the terminal opened at login has the
        # keyboard) and a right click on it opens its menu (it takes every
        # key itself, the Menu key too); its first line, "Qt Pixel Zooming
        # Tool", is disabled, so Down goes to "White grid", a QMenu focus
        # event the reader says
        check('Pixeltool comes to the front', 'echo $(' + x_user('python3 /tmp/x-activate.py pixeltool') + ')',
              'ACTIVATED')
        time.sleep(4)
        m = mark()
        check('... a right click opens its menu', 'echo $(' + x_user('python3 /tmp/x-activate.py pixeltool rclick') + ')',
              'RCLICKED')
        time.sleep(4); vm.keys('down'); time.sleep(5)
        vm.shot('/tmp/pkg-pixeltool-menu.png')
        check('the reader reads the restarted Qt program: Down in its menu reads the item',
              'tail -n +%d /tmp/reader.log' % (int(m) + 1), 'White grid')
        vm.keys('esc'); time.sleep(2)
        vm.run(procs('/usr/bin/pixeltool') + '[ -n "$P" ] && kill $P; sleep 2; ' +
               x_user('my-reader --stop; { echo dominic; grep -v "^#" %s 2>/dev/null | grep -v "^pixeltool "; } | '
                      'my-perms set; my-run --sync' % PERMS), 60)

        # 1.14.0: the same for Qt 6, with the D-Bus Viewer (Qt 5 and
        # Pixeltool are still installed): in a permissions sandbox before
        # the reader, then started again by the reader and read
        vm.run(x_user('my-reader --stop; { grep -v "^#" %s 2>/dev/null; '
                      'echo "qdbusviewer camera=no microphone=yes home=read"; } | my-perms tighten; my-run --sync' % PERMS), 60)
        vm.run('mv /usr/bin/xdg-dbus-proxy /usr/bin/xdg-dbus-proxy.away', 30)
        vm.run(x_user('(my-run /usr/bin/qdbusviewer >/tmp/qdbusviewer.log 2>&1 &)'), 30)
        time.sleep(30)
        vm.run('mv /usr/bin/xdg-dbus-proxy.away /usr/bin/xdg-dbus-proxy', 30)
        vm.shot('/tmp/pkg-qdbusviewer.png')
        DBV_BOX = (procs('MY_RUN_SANDBOX permissions') +
                   'for p in $P; do tr "\\0" " " < /proc/$p/cmdline; echo; done | grep /usr/bin/qdbusviewer | head -1')
        DBV = ('for d in /proc/[0-9]*; do case "$(tr "\\0" " " < $d/cmdline 2>/dev/null)" in '
               '"/usr/bin/qdbusviewer"*) B=${d#/proc/};; esac; done; echo B=$B; ')
        check('the D-Bus Viewer (Qt 6) runs in a permissions sandbox (through its guard)', DBV + OWN, 'OWN-MOUNTS')
        check('... made without the reader', 'echo N=$(' + DBV_BOX + ' | grep -c MY_READER_RUNS)', 'N=0')
        check('... its window is on the screen (Qt 6\'s xcb platform; WM_CLASS qdbusviewer)',
              x_user('python3 /tmp/x-windows.py') + ' | grep -i qdbusviewer', 'WINDOW qdbusviewer')
        check('... no complaints about the platform plugin, fonts or the display',
              'cat /tmp/qdbusviewer.log; echo N=$(grep -c -i -e "qt.qpa.plugin" -e "platform plugin" -e "cannot find font" '
              '-e "fontconfig error" -e "connect to display" /tmp/qdbusviewer.log)', 'N=0')
        vm.run('rm -f /tmp/reader.log', 30)
        vm.run(x_user('MY_READER_LOG=/tmp/reader.log my-reader --toggle'), 60)
        time.sleep(40)
        vm.shot('/tmp/pkg-qdbusviewer-reader.png')
        check('the reader switched on later starts the D-Bus Viewer again, its sandbox with the accessibility bus',
              DBV_BOX, 'MY_READER_RUNS 1')
        check('... with Qt\'s accessibility switched on (QT_LINUX_ACCESSIBILITY_ALWAYS_ON)',
              DBV_BOX, 'QT_LINUX_ACCESSIBILITY_ALWAYS_ON 1')
        check('... back in a sandbox of its own', DBV + OWN, 'OWN-MOUNTS')
        check('... and says so', 'cat /tmp/reader.log', 'Restarting qdbusviewer for the screen reader')
        check('the D-Bus Viewer (Qt 6\'s AT-SPI bridge) is on the accessibility bus, with its window',
              # (the application's name is QDBusViewer; its QMainWindow is a "frame")
              x_user('python3 /tmp/atspi-apps.py') + ' | grep "^APP QDBusViewer |" | sed "s/^/FOUND /"; '
              'echo N=$(' + x_user('python3 /tmp/atspi-apps.py') + ' | grep "^APP QDBusViewer |" | grep -c "(frame)")',
              'N=1')
        # To the front, then its Help menu from the keyboard (Alt+H; its
        # first item "About" is selected), Down to "About Qt": a QMenu focus
        # event the reader says
        check('the D-Bus Viewer comes to the front', 'echo $(' + x_user('python3 /tmp/x-activate.py qdbusviewer') + ')',
              'ACTIVATED')
        time.sleep(4)
        m = mark()
        # (Alt held 400 ms: with QEMU's 100 ms, Alt and H let go at once,
        # Qt 6 closed the menu again at once; a click or a longer Alt keeps
        # it open: seen in the VM)
        vm.keys('alt-h 400'); time.sleep(4); vm.keys('down'); time.sleep(5)
        vm.shot('/tmp/pkg-qdbusviewer-menu.png')
        check('the reader reads the restarted Qt 6 program: Down in its Help menu reads the item',
              'tail -n +%d /tmp/reader.log' % (int(m) + 1), 'About Qt')
        vm.keys('esc'); time.sleep(1); vm.keys('esc'); time.sleep(2)
        vm.run(procs('/usr/bin/qdbusviewer') + '[ -n "$P" ] && kill $P; sleep 2; ' +
               x_user('my-reader --stop; { echo dominic; grep -v "^#" %s 2>/dev/null | grep -v "^qdbusviewer "; } | '
                      'my-perms set; my-run --sync' % PERMS) + '; rm -f /tmp/x-windows.py /tmp/atspi-apps.py /tmp/x-activate.py', 60)
    check('remove qt6tools: the D-Bus Viewer and Qt 6 go; Pixeltool, Qt 5 and the xcb-util libraries stay',
          'my-pkg remove qt6tools 2>&1 | tail -3; '
          'echo GONE=$(ls /usr/bin/qdbusviewer /usr/lib/qt6 2>&1 | grep -c "No such") '
          'STAY=$(ls /usr/bin/pixeltool /usr/lib/qt/plugins/platforms/libqxcb.so /var/lib/my-pkg/xcb-util-wm.list '
          '2>/dev/null | wc -l)', 'GONE=2 STAY=3')
    check('remove qt5tools: Pixeltool and Qt (nothing needs it any more) go', 'my-pkg remove qt5tools 2>&1 | tail -3; '
          'ls /usr/bin/pixeltool /usr/lib/qt 2>&1 | grep -c "No such" | sed "s/^/GONE=/"', 'GONE=2')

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
    # Samba lets a guest list its shares even with "map to guest = never"
    # (anonymous IPC$), so the address lists them at once, without a login,
    # and the window stays open for a click; then a guest-readable share is
    # added and the same address lists it too. (A refused login, rc=2, is
    # list-shares' check above.)
    if vm.run('pidof openbox || echo NOOPENBOX', 30).split('\n', 1)[-1].strip().startswith('NOOPENBOX'):
        print('SKIP my-share smb://SERVER (no desktop session in this VM)', flush=True)
    else:
        def my_share(addr):
            vm.run('rm -f /tmp/share-dump', 30)
            vm.run("su dominic -c 'export DISPLAY=:0 MY_SHARE_DUMP=/tmp/share-dump; "
                   "(my-share " + addr + " >/dev/null 2>&1 &)'; sleep 20", 60)
            out = vm.run('cat /tmp/share-dump; for d in /proc/[0-9]*; do case "$(tr "\\0" " " < $d/cmdline '
                         '2>/dev/null)" in *"my-share smb"*) echo WINDOW=OPEN; break;; esac; done', 30)
            vm.run('killall my-share; true', 30)
            return out
        out = my_share('smb://127.0.0.1')
        results.append(('my-share smb://SERVER lists the shares at once as a guest, window stays open',
                        'rc=0' in out and 'Public' in out and 'WINDOW=OPEN' in out))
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
