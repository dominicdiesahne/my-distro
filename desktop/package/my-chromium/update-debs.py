#!/usr/bin/env python3
"""Pick the Debian 13 (trixie) packages for my-chromium: Chromium and the
libraries it needs that my-distro's image doesn't have, recursively.

    desktop/package/my-chromium/update-debs.py [TARGET] [SNAPSHOT] [OUTDIR]

TARGET is a built image's target folder (default
~/my-distro-build/desktop-out/target; build without my-chromium's libraries
first, or with them: its own deps folder is ignored), or (1.7.0) an image's
root filesystem as a .tar.xz, like a release's my-distro-update.tar.xz.
SNAPSHOT is a snapshot.debian.org time like 20261128T000000Z (default, or
"": now). It writes debs.mk (the download list) and my-chromium.hash into
OUTDIR (default: next to itself). With an OUTDIR it also keeps the checked
.deb files there, in debs/ (make chromium-update packs them). Needs
dpkg-deb, dpkg and readelf.

Debian removes old versions from its mirrors after every security update,
so the downloads come from snapshot.debian.org, which keeps every file."""
import gzip, hashlib, lzma, os, re, shutil, subprocess, sys, tarfile, tempfile, time, urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
TARGET = sys.argv[1] if len(sys.argv) > 1 else os.path.expanduser('~/my-distro-build/desktop-out/target')
SNAP = sys.argv[2] if len(sys.argv) > 2 and sys.argv[2] else time.strftime('%Y%m%dT000000Z', time.gmtime())
OUT = os.path.abspath(sys.argv[3]) if len(sys.argv) > 3 else HERE
ARCHIVES = {   # archive -> suite whose binary-amd64 Packages we read
    'debian-security': 'trixie-security',
    'debian': 'trixie',
}
CHROMIUM = ['chromium', 'chromium-common', 'chromium-l10n']


def fetch(url):
    with urllib.request.urlopen(url, timeout=300) as r:
        return r.read()


def packages(text):
    out = {}
    for block in text.split('\n\n'):
        f = dict(re.findall(r'^([A-Za-z0-9-]+): (.*)$', block, re.M))
        if 'Package' in f:
            out[f['Package']] = f
    return out


def newer(a, b):
    return subprocess.run(['dpkg', '--compare-versions', a, 'gt', b]).returncode == 0


pk = {}   # package -> (fields, archive)
for archive, suite in ARCHIVES.items():
    base = 'https://snapshot.debian.org/archive/%s/%s' % (archive, SNAP)
    for arch in ('amd64', 'all'):
        text = lzma.decompress(fetch('%s/dists/%s/main/binary-%s/Packages.xz' % (base, suite, arch))).decode()
        for p, f in packages(text).items():
            if p not in pk or newer(f['Version'], pk[p][0]['Version']):
                pk[p] = (f, archive)

owner = {}   # library file name -> package
contents = gzip.decompress(fetch('https://snapshot.debian.org/archive/debian/%s/dists/trixie/main/Contents-amd64.gz'
                                 % SNAP)).decode('utf-8', 'replace')
sub = {}     # ... in a subfolder (libpulsecommon in pulseaudio/): only if no package has it directly
for line in contents.splitlines():
    m = re.match(r'usr/lib/x86_64-linux-gnu/(\S+/)?(lib[^/\s]+\.so[^/\s]*)\s+(\S+)', line)
    if m:
        (sub if m.group(1) else owner).setdefault(m.group(2), m.group(3).split(',')[0].split('/')[-1])
for so, p in sub.items():
    owner.setdefault(so, p)


IMAGE = None     # the files of an image given as .tar.xz
if os.path.isfile(TARGET):
    with tarfile.open(TARGET) as t:
        IMAGE = set(os.path.normpath(n).lstrip('/') for n in t.getnames())


def have(so):
    dirs = ('lib', 'usr/lib', 'lib64', 'usr/lib64')
    if IMAGE is not None:
        return any(d + '/' + so in IMAGE for d in dirs)
    return any(os.path.exists(os.path.join(TARGET, d, so)) for d in dirs)


def needed(path):
    out = subprocess.run(['readelf', '-d', path], capture_output=True, text=True).stdout
    return re.findall(r'\(NEEDED\).*\[(.*)\]', out)


work = tempfile.mkdtemp(prefix='my-chromium-')
chosen = {}


def add(p):
    f, archive = pk[p]
    url = 'https://snapshot.debian.org/archive/%s/%s/%s' % (archive, SNAP, f['Filename'])
    deb = os.path.join(work, os.path.basename(f['Filename']))
    data = fetch(url)
    if hashlib.sha256(data).hexdigest() != f['SHA256']:
        sys.exit('wrong checksum: ' + url)
    open(deb, 'wb').write(data)
    subprocess.run(['dpkg-deb', '-x', deb, os.path.join(work, 'x')], check=True)
    if OUT != HERE:
        os.makedirs(os.path.join(OUT, 'debs'), exist_ok=True)
        shutil.copyfile(deb, os.path.join(OUT, 'debs', os.path.basename(deb)))
    chosen[p] = (url, f['SHA256'], f['Version'])
    print('  ', p, f['Version'], file=sys.stderr)


for p in CHROMIUM:
    add(p)
while True:   # until nothing is missing
    x = os.path.join(work, 'x')
    provided, elfs = set(), []
    for root, _, files in os.walk(x):
        for fn in files:
            path = os.path.join(root, fn)
            if '.so' in fn or fn in ('chromium', 'chrome_crashpad_handler'):
                provided.add(fn)
                if open(path, 'rb').read(4) == b'\x7fELF':
                    elfs.append(path)
    new = set()
    for e in elfs:
        for n in needed(e):
            if have(n) or n in provided:
                continue
            p = owner.get(n)
            if not p or p not in pk:
                sys.exit('no Debian package has ' + n)
            if p not in chosen:
                new.add(p)
    if not new:
        break
    for p in sorted(new):
        add(p)

libs = sorted(p for p in chosen if p not in CHROMIUM)
os.makedirs(OUT, exist_ok=True)
with open(os.path.join(OUT, 'debs.mk'), 'w') as o:
    o.write('# Written by update-debs.py (snapshot %s): Chromium and the libraries it needs\n'
            '# that the image doesn\'t have, from Debian 13. Don\'t edit by hand.\n' % SNAP)
    o.write('MY_CHROMIUM_DEB_VERSION = %s\n' % chosen['chromium'][2])
    o.write('MY_CHROMIUM_DEB_URLS = \\\n')
    for p in CHROMIUM + libs:
        o.write('\t%s \\\n' % chosen[p][0])
    o.write('\n')
with open(os.path.join(OUT, 'my-chromium.hash'), 'w') as o:
    o.write('# From Debian\'s Packages index (written by update-debs.py)\n')
    for p in CHROMIUM + libs:
        o.write('sha256  %s  %s\n' % (chosen[p][1], os.path.basename(chosen[p][0])))
print('%d packages, Chromium %s; wrote debs.mk and my-chromium.hash in %s'
      % (len(chosen), chosen['chromium'][2], OUT), file=sys.stderr)
