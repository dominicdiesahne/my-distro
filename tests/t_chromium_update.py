"""The Chromium update (1.7.0) without a VM: runs on the build machine
(WSL or Linux) in a few seconds, with fake Chromiums (small shell scripts)
in a temporary folder; nothing is downloaded, the real system is not touched.

    python3 tests/t_chromium_update.py

- Debian's version order (mydistro.deb_compare; against dpkg if it is there)
- the image's starter /usr/lib/chromium/chromium (chromium-launcher): the
  update only when "current" is complete and made for this system
- make-packages.py chromium: fake .deb files and image -> pkg-chromium-*.tar.xz
  in the package list (in place of an older one; the old signature goes)
- my-pkg: install next to the image's Chromium, switch, keep one before,
  refuse a broken or strange package and leave everything as it was, go back
  (remove), after a system update: again for the new system, or removed
- (1.8.0) chromium.bin closed: the starter takes the open files my-guard-exec
  hands over (MY_GUARD_ALSO), my-guard closes what /usr/bin/chromium names
  (my-guard ROOT on a test tree), my-pkg closes an update before switching
The VM tests (tests/t_pkg.py, t_live.py) do it on the real system, with a
normal user (here the test owns every file: modes are checked instead)."""
import hashlib, importlib.machinery, importlib.util, io, json, os, shutil, subprocess, sys, tarfile
import tempfile, time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DESKTOP = os.path.join(ROOT, 'desktop')
sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(DESKTOP, 'overlay', 'usr', 'lib', 'my-distro'))
import mydistro  # noqa: E402

results = []


def check(name, ok, detail=''):
    results.append((name, bool(ok)))
    print(('PASS ' if ok else 'FAIL ') + name + (('\n    ' + str(detail)[-600:]) if detail and not ok else ''),
          flush=True)


T = tempfile.mkdtemp(prefix='t-chromium-')

# --- Debian versions ---------------------------------------------------------------------
PAIRS = [('156.0.8078.114-1~deb13u1', '156.0.8078.114-1~deb13u2', -1),
         ('156.0.8078.114-1~deb13u1', '156.0.8078.114-1', -1),
         ('157.0.1.2-1~deb13u1', '156.0.8078.114-1~deb13u1', 1),
         ('156.0.8078.114-1~deb13u1', '156.0.8078.114-1~deb13u1', 0),
         ('1:1.0-1', '2.0-1', 1), ('1.0~rc1-1', '1.0-1', -1), ('1.0a-1', '1.0-1', 1),
         ('1.0+dfsg-1', '1.0-1', 1), ('1.10-1', '1.9-1', 1), ('1.0-1', '1.0', 1),
         ('1.002-1', '1.2-1', 0), ('3.110-1+deb13u5', '3.110-1+deb13u10', -1)]
for a, b, want in PAIRS:
    got = mydistro.deb_compare(a, b)
    ok = got == want
    if ok and shutil.which('dpkg'):
        op = {-1: 'lt', 0: 'eq', 1: 'gt'}[want]
        ok = subprocess.run(['dpkg', '--compare-versions', a, op, b]).returncode == 0
    check('deb_compare(%s, %s) = %d' % (a, b, want), ok, got)

# --- The starter -------------------------------------------------------------------------
L = os.path.join(T, 'launcher')
os.makedirs(L + '/base')
os.makedirs(L + '/upd/v1')
with open(os.path.join(DESKTOP, 'package', 'my-chromium', 'chromium-launcher')) as f:
    text = f.read()
text = (text.replace('/usr/lib/chromium-update', L + '/upd')
        .replace('/usr/lib/chromium/chromium.bin', L + '/base/chromium.bin')
        .replace('/etc/my-distro/version', L + '/version'))
with open(L + '/chromium', 'w') as f:
    f.write(text)
for d, word in ((L + '/base', 'BASE'), (L + '/upd/v1', 'UPDATE')):
    with open(d + '/chromium.bin', 'w') as f:
        f.write('#!/bin/sh\necho %s "$@"\n' % word)
    os.chmod(d + '/chromium.bin', 0o755)
with open(L + '/version', 'w') as f:
    f.write('1.7.0\n')
# BusyBox ash has exec -a (the image's /bin/sh), dash doesn't: bash for the test
SH = shutil.which('busybox') and ['busybox', 'sh'] or ['bash']


def start():
    return subprocess.run(SH + [L + '/chromium', '--version'], stdout=subprocess.PIPE,
                          stderr=subprocess.STDOUT, text=True).stdout.strip()


check('starter: no update -> the image\'s Chromium', start() == 'BASE --version', start())
os.symlink('v1', L + '/upd/current')
check('starter: an update without my-system -> the image\'s', start() == 'BASE --version', start())
with open(L + '/upd/v1/my-system', 'w') as f:
    f.write('1.7.0\n')
check('starter: update made for this system -> the update', start() == 'UPDATE --version', start())
with open(L + '/version', 'w') as f:
    f.write('1.8.0\n')
check('starter: after a system update -> the image\'s', start() == 'BASE --version', start())
with open(L + '/version', 'w') as f:
    f.write('1.7.0')                                      # (no newline at the end)
check('starter: version file without a newline', start() == 'UPDATE --version', start())
os.remove(L + '/upd/current')
os.symlink('gone', L + '/upd/current')
check('starter: "current" leads nowhere -> the image\'s', start() == 'BASE --version', start())

# 1.8.0: chromium.bin closed by my-guard (in .my-guard, a file nobody may
# start at its place); my-guard-exec hands the closed ones over as open files
# (MY_GUARD_ALSO="PATH=N ...", only a path, O_PATH). The test owns all
# files, so it can't see "Permission denied" (the VM tests and the root
# check of the report do); it checks the starter's choices and the modes.
CLOSED = b'# my-guard closed: chromium.bin is in the folder .my-guard here.\n'
with open(L + '/guard', 'w') as f:                        # stands for /usr/bin/chromium
    f.write('#!/bin/sh\n# my-run guard: test\necho "VIA-GUARD AGAIN=$MY_CHROMIUM_AGAIN $*"\n')
os.chmod(L + '/guard', 0o755)
with open(L + '/chromium', 'w') as f:
    f.write(text.replace('/usr/bin/chromium', L + '/guard'))
os.makedirs(L + '/upd/v2')
for d, word in ((L + '/base', 'BASE-CLOSED'), (L + '/upd/v1', 'UPDATE1-CLOSED'), (L + '/upd/v2', 'UPDATE2-CLOSED')):
    os.makedirs(d + '/.my-guard', exist_ok=True)
    with open(d + '/.my-guard/chromium.bin', 'w') as f:
        f.write('#!/bin/sh\necho %s "$0" "$@" "ALSO=${MY_GUARD_ALSO-unset}"\n' % word)
    os.chmod(d + '/.my-guard/chromium.bin', 0o755)
    with open(d + '/chromium.bin', 'wb') as f:
        f.write(CLOSED)
    os.chmod(d + '/chromium.bin', 0o644)
    os.chmod(d + '/.my-guard', 0o710)
for v in ('v1', 'v2'):
    with open(L + '/upd/%s/my-system' % v, 'w') as f:
        f.write('1.7.0\n')
os.remove(L + '/upd/current')
os.symlink('v1', L + '/upd/current')


def start_guarded(also=True, env=None, current_after=None):
    """The starter as my-guard-exec starts it: the closed programs open"""
    fds, words = [], []
    if also:
        for path in (L + '/base/chromium.bin', L + '/upd/current/chromium.bin'):
            real = os.path.join(os.path.dirname(os.path.realpath(path)), '.my-guard', 'chromium.bin')
            try:
                fd = os.open(real, os.O_PATH)
            except OSError:
                continue
            fds.append(fd)
            words.append('%s=%d' % (path, fd))
    if current_after:                                    # switched after it was opened
        os.remove(L + '/upd/current')
        os.symlink(current_after, L + '/upd/current')
    e = {k: v for k, v in os.environ.items() if k not in ('MY_GUARD_ALSO', 'MY_CHROMIUM_AGAIN')}
    if also is not None:
        e['MY_GUARD_ALSO'] = ' '.join(words)
    e.update(env or {})
    try:
        return subprocess.run(SH + [L + '/chromium', '--version'], stdout=subprocess.PIPE, pass_fds=fds,
                              stderr=subprocess.STDOUT, text=True, env=e).stdout.strip()
    finally:
        for fd in fds:
            os.close(fd)


# (a script's $0 is the file the kernel hands its interpreter: here the open
# file; a program like Chromium keeps the starter's name, exec -a)
out = start_guarded()
check('closed: through the guard the update starts from its open file',
      out.startswith('UPDATE1-CLOSED /proc/self/fd/') and ' --version ' in out, out)
check('... MY_GUARD_ALSO is not passed on to Chromium', out.endswith('ALSO=unset'), out)
with open(L + '/upd/v1/my-system', 'w') as f:
    f.write('1.6.0\n')
out = start_guarded()
check('closed: an update for another system -> the image\'s, from its open file',
      out.startswith('BASE-CLOSED /proc/self/fd/') and ' --version ' in out, out)
out = start_guarded(current_after='v2')
check('closed: "current" switched after it was opened: the folder of the open file decides (v1: not for 1.7.0)',
      out.startswith('BASE-CLOSED'), out)
os.remove(L + '/upd/current')
os.symlink('v1', L + '/upd/current')
with open(L + '/upd/v1/my-system', 'w') as f:
    f.write('1.7.0\n')
out = start_guarded(current_after='v2')
check('... (v1 for this system: v1, the one that was opened)', out.startswith('UPDATE1-CLOSED'), out)
out = start_guarded(also=False)
check('closed: through the guard, but nothing could be opened -> Permission denied, no loop',
      'Permission denied' in out and 'VIA-GUARD' not in out, out)
out = start_guarded(also=None)
check('closed: started not through the guard (no MY_GUARD_ALSO) -> through the guard',
      out.startswith('VIA-GUARD AGAIN=1 --version'), out)
out = start_guarded(also=None, env={'MY_CHROMIUM_AGAIN': '1'})
check('... but only once (no loop)', 'Permission denied' in out and 'VIA-GUARD' not in out, out)
fd = os.open(L + '/base/chromium.bin', os.O_RDONLY)            # (the closed file, as a user could open it)
e = dict(os.environ, MY_GUARD_ALSO='%s=%d' % (L + '/base/chromium.bin', fd))
r = subprocess.run(SH + [L + '/chromium', '--version'], stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                   text=True, env=e, pass_fds=[fd])
os.close(fd)
check('closed: a MY_GUARD_ALSO made up from outside starts only what it names (the closed file: refused)',
      'BASE' not in r.stdout and r.returncode != 0, r.stdout)

# my-guard itself (usr/sbin/my-guard ROOT, as post-build.sh runs it): it
# guards /usr/bin/chromium and closes what its "# my-guard-also:" line names
G = T + '/guardroot'
for d in ('etc/my-panel', 'usr/bin', 'usr/lib/chromium', 'usr/lib/chromium-update/v9', 'usr/libexec', 'var/lib'):
    os.makedirs(os.path.join(G, d))
with open(G + '/etc/my-panel/menu', 'w') as f:
    f.write('Web browser|chromium|web-browser\n')
import grp  # noqa: E402
MYGROUP = grp.getgrgid(os.getgid()).gr_name
with open(G + '/etc/group', 'w') as f:
    f.write('my-guard:x:%d:\n' % os.getgid())
shutil.copy(os.path.join(DESKTOP, 'package', 'my-chromium', 'chromium'), G + '/usr/bin/chromium')
for p in ('usr/lib/chromium/chromium.bin', 'usr/lib/chromium-update/v9/chromium.bin'):
    with open(os.path.join(G, p), 'wb') as f:
        f.write(b'\x7fELF fake browser')
    os.chmod(os.path.join(G, p), 0o755)
with open(G + '/usr/lib/chromium/resources.pak', 'w') as f:
    f.write('pak')
os.symlink('v9', G + '/usr/lib/chromium-update/current')
MY_GUARD = os.path.join(DESKTOP, 'overlay', 'usr', 'sbin', 'my-guard')


def run_guard():
    return subprocess.run(['sh', MY_GUARD, G], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)


r = run_guard()
mode = lambda p: oct(os.lstat(os.path.join(G, p)).st_mode & 0o7777)  # noqa: E731
first = lambda p: open(os.path.join(G, p), 'rb').read(17)  # noqa: E731
check('my-guard runs', r.returncode == 0, r.stdout)
check('my-guard: /usr/bin/chromium guarded, the starter in .my-guard',
      'my-run guard' in open(G + '/usr/bin/chromium').read() and
      '# my-guard-also:' in open(G + '/usr/bin/.my-guard/chromium').read())
check('my-guard: the image\'s chromium.bin closed: .my-guard 0710, the program 0755, its place 0644',
      mode('usr/lib/chromium/.my-guard') == '0o710' and mode('usr/lib/chromium/.my-guard/chromium.bin') == '0o755' and
      mode('usr/lib/chromium/chromium.bin') == '0o644' and first('usr/lib/chromium/chromium.bin') == b'# my-guard closed'
      and first('usr/lib/chromium/.my-guard/chromium.bin').startswith(b'\x7fELF'),
      [mode('usr/lib/chromium/.my-guard'), mode('usr/lib/chromium/chromium.bin')])
check('... its other files stay where they are', os.path.isfile(G + '/usr/lib/chromium/resources.pak'))
check('my-guard: the update\'s closed too (through the *)',
      first('usr/lib/chromium-update/v9/chromium.bin') == b'# my-guard closed' and
      mode('usr/lib/chromium-update/v9/.my-guard/chromium.bin') == '0o755')
closed = open(G + '/var/lib/my-guard/closed').read().split()
check('my-guard: the list of closed programs (paths on the system)',
      closed == ['/usr/lib/chromium/chromium.bin', '/usr/lib/chromium-update/v9/chromium.bin'], closed)
r = run_guard()
check('my-guard again: nothing changes', r.returncode == 0 and
      first('usr/lib/chromium/.my-guard/chromium.bin').startswith(b'\x7fELF') and
      open(G + '/var/lib/my-guard/closed').read().split() == closed, r.stdout)
with open(G + '/usr/lib/chromium/chromium.bin', 'wb') as f:          # an update put a new one there
    f.write(b'\x7fELF newer browser')
os.chmod(G + '/usr/lib/chromium/chromium.bin', 0o755)
run_guard()
check('my-guard: a new chromium.bin at its place is closed again (the new one)',
      open(G + '/usr/lib/chromium/.my-guard/chromium.bin', 'rb').read() == b'\x7fELF newer browser' and
      first('usr/lib/chromium/chromium.bin') == b'# my-guard closed')
shutil.rmtree(G + '/usr/lib/chromium-update')
run_guard()
check('my-guard: the update removed: off the list',
      open(G + '/var/lib/my-guard/closed').read().split() == ['/usr/lib/chromium/chromium.bin'])
with open(G + '/usr/bin/.my-guard/chromium') as f:
    starter = f.read()
with open(G + '/usr/bin/.my-guard/chromium', 'w') as f:
    f.write(starter.replace('# my-guard-also:', '# (no longer)'))
run_guard()
check('my-guard: no guarded script names it any more: back at its place, as it was',
      open(G + '/usr/lib/chromium/chromium.bin', 'rb').read() == b'\x7fELF newer browser' and
      mode('usr/lib/chromium/chromium.bin') == '0o755' and not os.path.exists(G + '/usr/lib/chromium/.my-guard'))

# --- make-packages.py chromium -----------------------------------------------------------


def ar_archive(path, members):
    """A .deb: an ar archive of (name, bytes)"""
    with open(path, 'wb') as f:
        f.write(b'!<arch>\n')
        for name, data in members:
            f.write(('%-16s%-12d%-6d%-6d%-8s%-10d`\n' % (name, 0, 0, 0, '100644', len(data))).encode())
            f.write(data)
            if len(data) % 2:
                f.write(b'\n')


def tar_xz(entries):
    """bytes of a .tar.xz of (path, content or None for a folder or ('link', target))"""
    buf = io.BytesIO()
    with tarfile.open(fileobj=buf, mode='w:xz') as t:
        for path, data in entries:
            ti = tarfile.TarInfo(path)
            ti.mtime = int(time.time())
            if data is None:
                ti.type, ti.mode = tarfile.DIRTYPE, 0o755
                t.addfile(ti)
            elif isinstance(data, tuple):
                ti.type, ti.linkname = tarfile.SYMTYPE, data[1]
                t.addfile(ti)
            else:
                ti.size, ti.mode = len(data), 0o755 if data.startswith(b'#!') else 0o644
                t.addfile(ti, io.BytesIO(data))
    return buf.getvalue()


def fake_chromium(version, works=True):
    """The script that plays Chromium: "--version" like the real one"""
    up = version.split('-')[0]
    return ('#!/bin/sh\n%s\n' % ('echo "Chromium %s built on Debian GNU/Linux 13 (trixie)"' % up
                                 if works else 'echo "error while loading shared libraries" >&2; exit 127')).encode()


def make_debs(work, version, works=True):
    os.makedirs(work + '/debs', exist_ok=True)
    debs = {
        'chromium_%s_amd64.deb' % version: [
            ('usr/lib/chromium', None), ('usr/lib/chromium/chromium', fake_chromium(version, works)),
            ('usr/lib/chromium/chrome_crashpad_handler', b'#!/bin/sh\n'),
            ('usr/lib/chromium/libVkLayer_khronos_validation.so', b'dev'),
            ('usr/lib/chromium/libEGL.so', b'egl')],
        'chromium-common_%s_amd64.deb' % version: [
            ('usr/lib/chromium/resources.pak', b'pak'), ('usr/lib/chromium/locales', None),
            ('usr/share/doc/chromium/copyright', b'BSD')],
        'chromium-l10n_%s_all.deb' % version: [
            ('usr/lib/chromium/locales/%s.pak' % l, l.encode())
            for l in ('en-US', 'de', 'es', 'es-419', 'fr', 'it', 'pl', 'ro', 'tr', 'ja')],
        'libfoo1_1.2.3-1_amd64.deb': [
            ('usr/lib/x86_64-linux-gnu/libfoo.so.1.2.3', b'\x7fELF fake'),
            ('usr/lib/x86_64-linux-gnu/libfoo.so.1', ('link', 'libfoo.so.1.2.3'))],
    }
    urls, sums = [], []
    for fn, entries in debs.items():
        path = work + '/debs/' + fn
        ar_archive(path, [('debian-binary', b'2.0\n'), ('control.tar.xz', tar_xz([])),
                          ('data.tar.xz', tar_xz(entries))])
        urls.append('https://snapshot.debian.org/archive/debian/20261205T000000Z/pool/main/x/x/' + fn)
        sums.append('sha256  %s  %s\n' % (hashlib.sha256(open(path, 'rb').read()).hexdigest(), fn))
    with open(work + '/debs.mk', 'w') as f:
        f.write('# test\nMY_CHROMIUM_DEB_VERSION = %s\nMY_CHROMIUM_DEB_URLS = \\\n' % version)
        f.writelines('\t%s \\\n' % u for u in urls)
        f.write('\n')
    with open(work + '/my-chromium.hash', 'w') as f:
        f.writelines(sums)


IMG = T + '/my-distro-update.tar.xz'
with open(IMG, 'wb') as f:
    f.write(tar_xz([('./etc', None), ('./etc/my-distro', None), ('./etc/my-distro/version', b'1.7.0\n'),
                    ('./usr/lib/chromium/my-version', b'156.0.8078.114-1~deb13u1\n')]))
DEST = T + '/packages'
os.makedirs(DEST)
with open(DEST + '/my-pkg-index.json', 'w') as f:
    json.dump({'format': 1, 'system': '1.7.0', 'made': 'x', 'packages': [
        {'name': 'vim', 'version': '9.1', 'file': 'pkg-vim-9.1.tar.xz', 'sha256': '0', 'size': 1,
         'installed_size': 1, 'dependencies': [], 'category': 'Programming', 'menu': []},
        {'name': 'chromium', 'kind': 'chromium', 'version': '156.1-1', 'file': 'pkg-chromium-156.1-1.tar.xz',
         'sha256': '0', 'size': 1, 'installed_size': 1, 'dependencies': [], 'menu': []}]}, f)
for n in ('my-pkg-index.json.sig', 'pkg-chromium-156.1-1.tar.xz', 'pkg-vim-9.1.tar.xz'):
    open(DEST + '/' + n, 'w').close()


def make_packages(*args):
    return subprocess.run([sys.executable, os.path.join(DESKTOP, 'make-packages.py'), 'chromium'] + list(args),
                          stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)


W = T + '/work'
NEW = '157.0.1.2-1~deb13u1'
make_debs(W, NEW)
r = make_packages(IMG, W, DEST, 'true')
check('make-packages chromium runs', r.returncode == 0, r.stdout)
idx = json.load(open(DEST + '/my-pkg-index.json'))
ch = [p for p in idx['packages'] if p['name'] == 'chromium']
check('... the list has one Chromium update, the new one, kind "chromium"',
      len(ch) == 1 and ch[0]['version'] == NEW and ch[0]['kind'] == 'chromium', ch)
check('... the other packages stay', any(p['name'] == 'vim' for p in idx['packages']))
check('... the old Chromium package and the old signature are gone',
      not os.path.exists(DEST + '/pkg-chromium-156.1-1.tar.xz') and not os.path.exists(DEST + '/my-pkg-index.json.sig')
      and os.path.exists(DEST + '/pkg-vim-9.1.tar.xz'))
PKG = DEST + '/' + ch[0]['file']
check('... its SHA-256 sum and size are right', ch and hashlib.sha256(open(PKG, 'rb').read()).hexdigest() ==
      ch[0]['sha256'] and os.path.getsize(PKG) == ch[0]['size'])
TOP = 'usr/lib/chromium-update/157.0.1.2-1_deb13u1'
with tarfile.open(PKG) as t:
    names = {os.path.normpath(m.name): m for m in t.getmembers()}
check('... everything is in ' + TOP, all(n == TOP or n.startswith(TOP + '/') for n in names), sorted(names))
check('... chromium.bin, my-version, deps/ with the library and its link',
      TOP + '/chromium.bin' in names and TOP + '/my-version' in names and
      names.get(TOP + '/deps/libfoo.so.1') is not None and names[TOP + '/deps/libfoo.so.1'].issym(),
      sorted(names))
check('... only our languages, no Vulkan layer, no "chromium" left',
      TOP + '/locales/de.pak' in names and TOP + '/locales/ja.pak' not in names and
      not any('VkLayer' in n for n in names) and TOP + '/chromium' not in names)
check('... owned by root', all(m.uid == 0 and m.gid == 0 for m in names.values()))

W2 = T + '/work-old'
make_debs(W2, '156.0.8078.114-1~deb13u1')
r = make_packages(IMG, W2, DEST, 'true')
check('make-packages refuses a Chromium that is not newer than the image\'s',
      r.returncode != 0 and 'not newer' in r.stdout, r.stdout)
W3 = T + '/work-bad'
make_debs(W3, '158.0.1.1-1~deb13u1')
with open(W3 + '/debs/libfoo1_1.2.3-1_amd64.deb', 'ab') as f:
    f.write(b'changed')
r = make_packages(IMG, W3, DEST, 'true')
check('make-packages refuses a .deb with the wrong sum (offline: the download fails too)',
      r.returncode != 0, r.stdout)

# --- my-pkg ----------------------------------------------------------------------------------
loader = importlib.machinery.SourceFileLoader('mypkg', os.path.join(DESKTOP, 'overlay', 'usr', 'bin', 'my-pkg'))
spec = importlib.util.spec_from_loader('mypkg', loader)
mp = importlib.util.module_from_spec(spec)
loader.exec_module(mp)
R = T + '/root'
mp.CHROMIUM_UPDATES = R + '/usr/lib/chromium-update'
mp.CHROMIUM_BASE = R + '/usr/lib/chromium/my-version'
mp.DB = R + '/var/lib/my-pkg'
mp.MENU = mp.DB + '/menu'
os.makedirs(mp.DB)
os.makedirs(R + '/usr/lib/chromium')
with open(mp.CHROMIUM_BASE, 'w') as f:
    f.write('156.0.8078.114-1~deb13u1\n')
SYSTEM = ['1.7.0']
mp.installed_version = lambda: SYSTEM[0]
mp.base_files = lambda: set()
mp.need_root = lambda *a: True
mp.is_live = lambda: False
mp.GUARD_GROUP = MYGROUP                     # (1.8.0: the closing, with a group of ours)


def index(*pkgs, system=None):
    """A package list as my-pkg has it after parse_index"""
    return {'format': 1, 'system': system or SYSTEM[0], 'packages': list(pkgs),
            'by_name': {p['name']: p for p in pkgs}}


def entry(version, path):
    return {'name': 'chromium', 'kind': 'chromium', 'version': version, 'title': 'Chromium update',
            'category': 'Internet', 'file': os.path.basename(path), 'size': os.path.getsize(path),
            'installed_size': 1, 'sha256': hashlib.sha256(open(path, 'rb').read()).hexdigest(),
            'dependencies': [], 'menu': []}


def chromium_pkg(version, works=True, extra=()):
    """A Chromium update package as make-packages.py makes it"""
    top = 'usr/lib/chromium-update/' + mp.safe(version)
    path = T + '/pkg-chromium-%s.tar.xz' % mp.safe(version)
    with open(path, 'wb') as f:
        f.write(tar_xz([(top, None), (top + '/chromium.bin', fake_chromium(version, works)),
                        (top + '/my-version', (version + '\n').encode()), (top + '/deps', None),
                        (top + '/deps/libfoo.so.1', ('link', 'libfoo.so.1.2.3')),
                        (top + '/deps/libfoo.so.1.2.3', b'x')] + list(extra)))
    return path


def current():
    link = mp.CHROMIUM_UPDATES + '/current'
    return os.readlink(link) if os.path.islink(link) else None


def failed(fn, *a):
    try:
        fn(*a)
    except mp.Failed as e:
        return str(e)
    return ''


check('my-pkg: nothing installed -> the image\'s Chromium runs', mp.chromium_running() == '156.0.8078.114-1~deb13u1')
idx157 = index(entry(NEW, PKG))
check('... a newer one in the list is offered', (mp.chromium_offer(idx157) or {}).get('version') == NEW)
check('... not for another system', mp.chromium_offer(index(entry(NEW, PKG), system='1.6.0')) is None)
check('... an older one is not offered',
      mp.chromium_offer(index(entry('155.0.1.1-1', chromium_pkg('155.0.1.1-1')))) is None)
check('... "upgrade" plans it, "install" plans it',
      [p['name'] for p, a in mp.plan(['chromium'], idx157, mp.installed(), asked=False)] == ['chromium'])

mp.install_chromium(idx157['by_name']['chromium'], PKG, set(), 1, 1)
check('install: "current" is the new one', current() == '157.0.1.2-1_deb13u1', current())
check('... the starter would run it (my-system says 1.7.0)', mp.chromium_current() and
      open(mp.CHROMIUM_UPDATES + '/157.0.1.2-1_deb13u1/my-system').read() == '1.7.0\n')
check('... it is the Chromium that runs now, so it is no longer offered',
      mp.chromium_running() == NEW and mp.chromium_offer(idx157) is None)
check('... "install chromium" again does nothing', mp.plan(['chromium'], idx157, mp.installed()) == [])
inst = mp.installed()
check('... written down: kind chromium, its version, for 1.7.0',
      inst.get('chromium', {}).get('kind') == 'chromium' and inst['chromium']['version'] == NEW and
      inst['chromium']['system'] == '1.7.0', inst)
files, dirs = mp.read_list('chromium')
check('... its list has its files and "current"', mp.CHROMIUM_UPDATES + '/current' in files and
      mp.CHROMIUM_UPDATES + '/157.0.1.2-1_deb13u1/chromium.bin' in files, files)
check('... no leftovers (.new, .old, current.new)',
      sorted(os.listdir(mp.CHROMIUM_UPDATES)) == ['157.0.1.2-1_deb13u1', 'current'], os.listdir(mp.CHROMIUM_UPDATES))
V157 = mp.CHROMIUM_UPDATES + '/157.0.1.2-1_deb13u1'
st_dir, st_prog = os.stat(V157 + '/.my-guard'), os.stat(V157 + '/.my-guard/chromium.bin')
check('... closed (1.8.0): chromium.bin in .my-guard (0710, the group my-guard), the program 0755',
      oct(st_dir.st_mode & 0o7777) == '0o710' and st_dir.st_gid == os.getgid() and
      oct(st_prog.st_mode & 0o7777) == '0o755' and b'Chromium 157' in open(V157 + '/.my-guard/chromium.bin', 'rb').read(),
      (oct(st_dir.st_mode), oct(st_prog.st_mode)))
check('... at its place a file nobody may start (0644, my-guard\'s mark)',
      oct(os.stat(V157 + '/chromium.bin').st_mode & 0o7777) == '0o644' and
      open(V157 + '/chromium.bin', 'rb').read().startswith(b'# my-guard closed: chromium.bin is in the folder .my-guard'))
check('... in its list', V157 + '/.my-guard/chromium.bin' in files, files)

V158, V159 = '158.0.1.1-1~deb13u1', '159.0.2.2-1~deb13u1'
p158, p159 = chromium_pkg(V158), chromium_pkg(V159)
mp.install_chromium(entry(V158, p158), p158, set(), 1, 1)
check('a second update: switched, the one before stays (it may still run)',
      current() == mp.safe(V158) and os.path.isdir(mp.CHROMIUM_UPDATES + '/157.0.1.2-1_deb13u1'))
mp.install_chromium(entry(V159, p159), p159, set(), 1, 1)
check('a third: the oldest goes',
      sorted(os.listdir(mp.CHROMIUM_UPDATES)) == sorted([mp.safe(V158), mp.safe(V159), 'current']),
      os.listdir(mp.CHROMIUM_UPDATES))
mp.install_chromium(entry(V159, p159), p159, set(), 1, 1)
check('the same version again: still there and used', current() == mp.safe(V159) and mp.chromium_current())
os.remove(mp.CHROMIUM_UPDATES + '/current')
check('"current" gone (broken by hand): "install chromium" repairs it',
      [p['version'] for p, a in mp.plan(['chromium'], index(entry(V159, p159)), mp.installed())] == [V159])
mp.install_chromium(entry(V159, p159), p159, set(), 1, 1)

before_list = open(mp.DB + '/chromium.list').read()
before_dir = sorted(os.listdir(mp.CHROMIUM_UPDATES))
V160 = '160.0.1.1-1~deb13u1'
pbroken = chromium_pkg(V160, works=False)
msg = failed(mp.install_chromium, entry(V160, pbroken), pbroken, set(), 1, 1)
check('a Chromium that does not start is refused', 'does not start' in msg, msg)
check('... and everything stays as it was (link, folders, list)',
      current() == mp.safe(V159) and sorted(os.listdir(mp.CHROMIUM_UPDATES)) == before_dir and
      open(mp.DB + '/chromium.list').read() == before_list, os.listdir(mp.CHROMIUM_UPDATES))
pother = T + '/other.tar.xz'
with open(pother, 'wb') as f:
    f.write(tar_xz([('usr/lib/chromium-update/' + mp.safe(V160) + '/chromium.bin', fake_chromium('161.0.0.1-1'))]))
msg = failed(mp.install_chromium, entry(V160, pother), pother, set(), 1, 1)
check('a Chromium that says another version is refused', 'does not start' in msg and current() == mp.safe(V159), msg)
for bad, why in (([('usr/bin/evil', b'#!/bin/sh\n')], 'a file outside its folder'),
                 ([('usr/lib/chromium-update/' + mp.safe(V160) + '/x', ('link', '/etc/shadow'))], 'a link out'),
                 ([('usr/lib/chromium-update/' + mp.safe(V160) + '/x', ('link', '../../../../etc'))], 'a link up'),
                 ([('usr/lib/chromium-update/' + mp.safe(V160) + '/.my-guard/chromium.bin', b'#!/bin/sh\n')],
                  'a .my-guard folder of its own')):
    pbad = chromium_pkg(V160, extra=bad)
    msg = failed(mp.install_chromium, entry(V160, pbad), pbad, set(), 1, 1)
    check('a package with %s is refused before anything is unpacked' % why,
          'may not have' in msg and sorted(os.listdir(mp.CHROMIUM_UPDATES)) == before_dir, msg)
pnone = T + '/none.tar.xz'
with open(pnone, 'wb') as f:
    f.write(tar_xz([('usr/lib/chromium-update/' + mp.safe(V160) + '/readme', b'x')]))
msg = failed(mp.install_chromium, entry(V160, pnone), pnone, set(), 1, 1)
check('a package without chromium.bin is refused', 'missing' in msg, msg)
msg = failed(mp.install_chromium, entry(V160, p159), p159, set(), 1, 1)
check('a package whose folder is not its version is refused', 'may not have' in msg, msg)
os.makedirs(mp.CHROMIUM_UPDATES + '/.new/usr/lib', exist_ok=True)          # a broken try before
p160 = chromium_pkg(V160)
mp.install_chromium(entry(V160, p160), p160, set(), 1, 1)
check('after an interrupted try (.new left over) the next install works and cleans up',
      current() == mp.safe(V160) and '.new' not in os.listdir(mp.CHROMIUM_UPDATES))

out = io.StringIO()
sys.stdout, real = out, sys.stdout
try:
    mp.list_porcelain(index(entry('161.0.0.1-1~deb13u1', p160)), mp.installed())
finally:
    sys.stdout = real
check('list --porcelain: @chromium, @chromium_running, @chromium_update',
      '@chromium=156.0.8078.114-1~deb13u1\n' in out.getvalue() and
      '@chromium_running=%s\n' % V160 in out.getvalue() and
      '@chromium_update=161.0.0.1-1~deb13u1\n' in out.getvalue(), out.getvalue())

# A system update: the update was made for 1.7.0, the new image is 1.8.0
SYSTEM[0] = '1.8.0'
check('after a system update the starter takes the image\'s Chromium', mp.chromium_current() is None and
      mp.chromium_running() == '156.0.8078.114-1~deb13u1')
with open(mp.CHROMIUM_BASE, 'w') as f:
    f.write('160.0.1.1-1~deb13u1\n')                  # the new image has Chromium 160
served = {}
mp.refresh = lambda quiet=False: served['idx']
mp.server_url = lambda: 'file://'
mp.download = lambda url, path, quiet=False: shutil.copyfile(os.path.join(T, os.path.basename(url)), path)
served['idx'] = index(entry(V160, p160))
rc = mp.cmd_after_update([])
check('after-update: the new image\'s Chromium is as new -> the update is removed',
      rc == 0 and current() is None and not os.path.exists(mp.CHROMIUM_UPDATES) and
      'chromium' not in mp.installed(), (rc, current()))
mp.install_chromium(entry(V160, p160), p160, set(), 1, 1)    # (installed under 1.8.0 here)
SYSTEM[0] = '1.9.0'
V161 = '161.0.0.1-1~deb13u1'
p161 = chromium_pkg(V161)
served['idx'] = index(entry(V161, p161))
rc = mp.cmd_after_update([])
check('after-update: a newer one for the new system -> installed for it',
      rc == 0 and current() == mp.safe(V161) and mp.chromium_current() and
      mp.installed()['chromium']['system'] == '1.9.0', (rc, current()))
rc = mp.cmd_after_update(['--check'])
check('... then nothing more to do', rc == 0, rc)

mp.remove_one('chromium', set())
check('remove: back to the image\'s Chromium, nothing left',
      current() is None and not os.path.exists(mp.CHROMIUM_UPDATES) and 'chromium' not in mp.installed() and
      not os.path.exists(mp.DB + '/chromium.list') and mp.chromium_running() == '160.0.1.1-1~deb13u1')

shutil.rmtree(T, ignore_errors=True)
print('\n== SUMMARY chromium update (host)')
for n, ok in results:
    print(('PASS ' if ok else 'FAIL ') + n)
print('%d/%d passed' % (sum(ok for n, ok in results), len(results)))
sys.exit(0 if all(ok for n, ok in results) else 1)
