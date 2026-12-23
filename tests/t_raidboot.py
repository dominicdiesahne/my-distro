"""Install next to a Linux on a software RAID (1.19.0), with encrypted volumes
whose keys are in the TPM chip and on a USB stick.
python3 t_raidboot.py [IMAGES] [SHOTDIR] [TPMDIR]

IMAGES: the folder with bzImage and rootfs.cpio.gz (default: the build's).
TPMDIR: a folder with swtpm, systemd-cryptenroll, tpm2-tss (with its swtpm
TCTI) unpacked (dpkg -x), if they are not installed; without them the TPM
part is left out ("SKIP").

BIOS (SeaBIOS), a 16 GB MBR disk with four primary partitions and free space
after them: Windows' "System Reserved" (active, bootmgr), a LUKS volume that
the software TPM (swtpm) opens (enrolled here by the real
systemd-cryptenroll, without PCRs), a LUKS volume whose key file is on a
USB stick, and half of a RAID1 (the other half: a second disk) with a
pretend Linux on /dev/md0. my-install makes the RAID's partition a logical
one, vda5. Checks: nothing is asked for the TPM's volume, the stick is asked
for and plugged in then; the files in all three that name vda4 changed; the
initramfs of the Linux on the RAID made again, the RAID stopped, both
halves alike; then the disk started: GRUB's menu finds the other Linux's
menu on the RAID, and that starts my-distro. And that PCRs 0, 1, 3 and 7 are
the same in both starts (luks-token: keys bound to those come out here too),
4 is not. (Not PCR 2, the option ROMs: QEMU's -kernel, the first start, is one.)
Runs inside WSL, one VM at a time."""
import sys, time, os, re, subprocess, shutil
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from vm import VM

IMAGES = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else os.path.expanduser('~/my-distro-build-hw/desktop-out/images')
SHOTS = sys.argv[2] if len(sys.argv) > 2 else '/tmp/vm-raidboot'
TPMDIR = os.path.abspath(sys.argv[3]) if len(sys.argv) > 3 else ''
W = '/tmp/vm-raidboot-files'
shutil.rmtree(W, ignore_errors=True)
os.makedirs(W + '/tpm')
os.makedirs(SHOTS, exist_ok=True)
DISKID = '5eed0019'
results = []


def record(name, ok, detail=''):
    results.append((name, bool(ok)))
    print(('PASS ' if ok else 'FAIL ') + name + ('\n    ' + detail.strip()[-900:].replace('\n', '\n    ') if detail else ''), flush=True)


def check(name, cmd, want, timeout=300):
    body = VM.body(vm.run(cmd, timeout)).replace('\r', '')
    record(name, want in body if isinstance(want, str) else want(body), body)
    return body


def login():
    vm.expect(r'login: ', 2400)
    vm.send('root\n'); vm.expect('Password: ', 60); vm.send('root\n'); vm.expect(r'# ', 120)
    vm.send('stty cols 200; export PS1="# "\n'); vm.expect(r'# ', 30)


# --- the software TPM, a LUKS volume it opens ------------------------------------
env = dict(os.environ)
if TPMDIR:
    lib = TPMDIR + '/usr/lib/x86_64-linux-gnu'
    env['PATH'] = TPMDIR + '/usr/bin:' + env['PATH']
    env['LD_LIBRARY_PATH'] = ':'.join((lib, lib + '/swtpm', lib + '/systemd'))
env['PATH'] += ':/usr/sbin:/sbin'
TPM = all(shutil.which(c, path=env['PATH']) for c in ('swtpm', 'systemd-cryptenroll'))


def swtpm(*args):
    return subprocess.Popen(['swtpm', 'socket', '--tpm2', '--tpmstate', 'dir=' + W + '/tpm'] + list(args), env=env)


def tpm_args():
    """QEMU's arguments for the TPM (swtpm ends with each VM)"""
    if not TPM:
        return []
    swtpm('--ctrl', 'type=unixio,path=%s/tpm.sock' % W, '--terminate')
    for _ in range(50):
        if os.path.exists(W + '/tpm.sock'):
            break
        time.sleep(0.1)
    return ['-chardev', 'socket,id=chrtpm,path=%s/tpm.sock' % W, '-tpmdev', 'emulator,id=tpm0,chardev=chrtpm',
            '-device', 'tpm-tis,tpmdev=tpm0']


subprocess.run(['truncate', '-s', '40M', W + '/tpmvol.img'], check=True)
if TPM:
    p = swtpm('--server', 'type=tcp,port=23219,bindaddr=127.0.0.1', '--ctrl', 'type=tcp,port=23220,bindaddr=127.0.0.1',
              '--flags', 'not-need-init,startup-clear')
    time.sleep(2)
    try:
        with open(os.open(W + '/pass', os.O_WRONLY | os.O_CREAT, 0o600), 'w') as f:
            f.write('tpm volume')
        subprocess.run(['cryptsetup', 'luksFormat', '--type', 'luks2', '--pbkdf', 'pbkdf2', '--pbkdf-force-iterations', '1000',
                        '--batch-mode', W + '/tpmvol.img', W + '/pass'], check=True, env=env)
        subprocess.run(['systemd-cryptenroll', '--unlock-key-file=' + W + '/pass', '--tpm2-device=swtpm:host=127.0.0.1,port=23219',
                        '--tpm2-pcrs=', W + '/tpmvol.img'], check=True, env=env)
    finally:
        p.terminate(); p.wait()
else:
    print('SKIP the TPM part: needs swtpm and systemd-cryptenroll (TPMDIR)', flush=True)
for name, size in (('disk', '16G'), ('disk2', '3G'), ('stick', '64M')):
    subprocess.run(['truncate', '-s', size, '%s/%s.img' % (W, name)], check=True)
base = ['-m', '3072', '-smp', '4', '-vga', 'std', '-nic', 'user,model=e1000', '-device', 'qemu-xhci,id=xhci']
base += ['-drive', 'file=%s/disk.img,if=virtio,format=raw' % W, '-drive', 'file=%s/disk2.img,if=virtio,format=raw' % W]


def plug():
    vm.monitor('drive_add 0 if=none,id=stick,file=%s/stick.img,format=raw' % W)
    vm.monitor('device_add usb-storage,bus=xhci.0,drive=stick,id=stick')


vm = VM('raidboot', base + tpm_args() + ['-drive', 'file=%s/tpmvol.img,if=virtio,format=raw' % W,
        '-kernel', IMAGES + '/bzImage', '-initrd', IMAGES + '/rootfs.cpio.gz',
        '-append', 'rdinit=/sbin/my-init initramfs_options=size=90% console=tty1 console=ttyS0,115200'])
try:
    login()
    vm.run('dmesg -n 1', 30)      # (no kernel messages in the middle of the installer's lines)
    # --- the disks -------------------------------------------------------------------
    plug()
    vm.run('for i in $(seq 30); do [ -b /dev/sda ] && break; sleep 1; done; mkfs.fat -n STICK /dev/sda; mkdir -p /mnt/w /mnt/s; '
           'mount /dev/sda /mnt/s; mkdir /mnt/s/keys; head -c 64 /dev/urandom >/mnt/s/keys/data.key; cp /mnt/s/keys/data.key /tmp/k; '
           'sync; umount /mnt/s', 120)
    vm.monitor('device_del stick'); time.sleep(5)
    vm.run('sfdisk /dev/vda <<EOF\nlabel: dos\nlabel-id: 0x%s\nstart=2048, size=100MiB, type=7, bootable\n'
           'start=206848, size=40MiB, type=83\nstart=288768, size=64MiB, type=83\nstart=421888, size=2GiB, type=fd\nEOF\n'
           'printf "label: dos\\nstart=2048, size=2GiB, type=fd\\n" | sfdisk /dev/vdb; sleep 3; mkntfs -Q -L SystemReserved /dev/vda1; '
           'mount -t ntfs3 /dev/vda1 /mnt/w; echo bootmgr > /mnt/w/bootmgr; umount /mnt/w' % DISKID, 300)
    fast = '--type luks2 --pbkdf pbkdf2 --pbkdf-force-iterations 1000 --batch-mode'
    if TPM:
        vm.run('dd if=/dev/vdc of=/dev/vda2 bs=1M; sync; printf "tpm volume" | cryptsetup open --key-file=- /dev/vda2 t', 120)
    else:
        vm.run('printf "tpm volume" | cryptsetup luksFormat %s --key-file=- /dev/vda2; '
               'printf "tpm volume" | cryptsetup open --key-file=- /dev/vda2 t' % fast, 120)
    vm.run('cryptsetup luksFormat %s /dev/vda3 /tmp/k; cryptsetup open --key-file /tmp/k /dev/vda3 d; '
           'for v in t d; do mkfs.ext4 -q /dev/mapper/$v; mount /dev/mapper/$v /mnt/w; mkdir /mnt/w/etc; '
           'echo "PARTUUID=%s-04 /mnt/other auto noauto 0 0" >/mnt/w/etc/fstab; umount /mnt/w; cryptsetup close $v; done; rm /tmp/k'
           % (fast, DISKID), 120)
    vm.run('mdadm --create /dev/md0 --run --level=1 --raid-devices=2 --homehost=pretend --name=0 /dev/vda4 /dev/vdb1; '
           'mkfs.ext4 -q -L otherlinux /dev/md0; mount /dev/md0 /mnt/w; cd /mnt/w; mkdir -p boot/grub etc/initramfs-tools/conf.d etc/mdadm '
           'usr/bin usr/sbin proc sys dev run tmp var/log home/anna; ln -s usr/bin bin; ln -s usr/sbin sbin; cp /bin/busybox usr/bin/; '
           'ln -s busybox usr/bin/sh; '
           "for l in $(LD_TRACE_LOADED_OBJECTS=1 /bin/busybox | awk '{ for (i = 1; i <= NF; i++) if ($i ~ /^\\//) print $i }'); do "
           'mkdir -p /mnt/w$(dirname $l); cp -L $l /mnt/w$l; done; cd /; echo "old initrd" >/mnt/w/boot/initrd.img-6.1.0-pretend; '
           'head -c 5000000 /dev/urandom >/mnt/w/home/anna/photo.jpg; sha256sum /mnt/w/home/anna/photo.jpg | cut -c1-16 >/tmp/sum', 300)
    vm.run('echo "/dev/md0 / ext4 defaults 0 1" >/mnt/w/etc/fstab; echo RESUME=PARTUUID=%s-04 >/mnt/w/etc/initramfs-tools/conf.d/resume; '
           'echo "ARRAY /dev/md/0 metadata=1.2 UUID=$(mdadm --detail --export /dev/md0 | sed -n s/^MD_UUID=//p) name=pretend:0" >/mnt/w/etc/mdadm/mdadm.conf; '
           'echo PRETTY_NAME=\\"Other Linux 12\\" >/mnt/w/etc/os-release; '
           'echo "data UUID=$(cryptsetup luksUUID /dev/vda3) /keys/data.key:LABEL=STICK luks" >/mnt/w/etc/crypttab' % DISKID, 60)
    fake = ('#!/bin/sh\\nread -r r </etc/initramfs-tools/conf.d/resume\\nfor f in /boot/initrd.img-*; do case $f in *.my-distro-bak) continue ;; esac; '
            'echo "rebuilt $r" >"$f"; done\\necho /dev/md* >/var/log/fake-md\\n')
    vm.run("printf '%s' >/mnt/w/usr/sbin/update-initramfs; chmod 755 /mnt/w/usr/sbin/update-initramfs" % fake, 60)
    # its GRUB menu: says on the serial line that it is there, then starts
    # my-distro (its partition will be vda6), so one start checks both
    vm.run("cat >/mnt/w/boot/grub/grub.cfg <<'EOF'\n"
           'serial --unit=0 --speed=115200\nterminal_output serial console\necho "OTHER-LINUX-MENU root=PARTUUID=%s-04 on ($root)"\nsleep 3\n'
           'set timeout=2\nmenuentry "x" {\n\tinsmod part_msdos\n\tinsmod ext2\n\tsearch --no-floppy --label --set=root my-distro\n'
           '\tlinux /boot/bzImage root=PARTUUID=%s-06 rootfstype=ext4 rootwait rw init=/sbin/my-init console=tty1 console=ttyS0,115200\n}\nEOF\n'
           'mdadm --wait /dev/md0; sync; umount /mnt/w; mdadm --stop /dev/md0; echo' % (DISKID, DISKID), 900)
    check('the disks are made, the RAID is stopped', 'cat /proc/mdstat; sfdisk -d /dev/vda | grep ^/dev; blkid /dev/vda4 /dev/vdb1',
          lambda b: b.count('linux_raid_member') == 2 and 'active' not in b and b.count('type=') == 4)
    pcr1 = check('(this start\'s PCRs)', 'for i in 0 1 2 3 4 5 7; do echo "PCR$i=$(cat /sys/class/tpm/tpm0/pcr-sha256/$i 2>/dev/null)"; done', 'PCR7=')

    # --- my-install, next to it ------------------------------------------------------
    vm.send('/usr/sbin/my-install\n')
    vm.expect(r'Number \(1-\d\): ', 300); vm.send('1\n')
    out = vm.expect(r'Which\? Number \(1-\d\): |Type 1 to continue: ', 600)
    record('the installer offers "next to it"', 'in its free space' in out, out)
    vm.send('2\n')
    vm.expect(r'Type yes or no \[no\]: ', 60); vm.send('no\n')
    out, asked, plugged = '', 0, False
    while True:
        o = vm.expect(r'Type yes to continue: |Its passphrase for [^\n]*: |Again \(Enter: skip it\): |Plug it in and press Enter[^\n]*: ', 300)
        out += o
        if o.endswith('continue: '):
            break
        if 'Plug it in' in o.split('\n')[-1]:
            if plugged:
                vm.send('no\n')
            else:
                plug(); plugged = True; time.sleep(8); vm.send('\n')
        else:
            asked += 1
            vm.send('\n' if 'Again' in o.split('\n')[-1] or '/dev/vda3' in o.split('\n')[-1] else 'tpm volume\n')
    print(out[-3500:], flush=True)
    record('it looks at the Linux on the RAID', '/dev/vda4 (RAID) (ext4): /etc/initramfs-tools/conf.d/resume (PARTUUID %s-04 -> %s-05)' % (DISKID, DISKID) in out)
    if TPM:
        record('the TPM chip gives the key of /dev/vda2, no passphrase is asked for',
               'It opens with that key.' in out and asked == 0 and '/dev/vda2 (encrypted) (ext4): /etc/fstab' in out)
    record('/dev/vda3: the USB stick is asked for, plugged in, its key file opens it',
           plugged and '(/dev/vda3 opens with the key on LABEL=STICK' in out and '/dev/vda3 (encrypted) (ext4): /etc/fstab' in out)
    vm.send('yes\n')
    out = vm.expect(r'(Press Enter to close this window\.)', 3000)
    print(out[-3000:], flush=True)
    record('install finished', 'Done. my-distro is installed' in out)
    record('the boot menu got the Linux on the RAID', 'Boot menu: Other Linux 12 (/dev/vda5, RAID) (/boot/grub/grub.cfg)' in out)
    record('its initramfs was made again', '/dev/vda5 (RAID) was made again' in out and 'could not be made again' not in out)
    vm.send('\n'); time.sleep(3)
    print(vm.run('grep -n -i "mdadm\\|md[0-9]\\|token" /tmp/my-install.log | tail -40', 60), flush=True)
    check('nothing is left: no RAID, volume or mount', 'cat /proc/mdstat; dmsetup ls; grep -c "other-root\\|conv-\\|/mnt/other" /proc/mounts',
          lambda b: 'active' not in b and 'No devices' in b and re.search(r'^0\s*$', b, re.M))
    check('the RAID: vda5 and vdb1, clean, both halves alike',
          'mdadm --assemble /dev/md0 /dev/vda5 /dev/vdb1; mdadm --detail /dev/md0 | grep -E "State :|/dev/vd"; echo check >/sys/block/md0/md/sync_action; '
          'mdadm --wait /dev/md0; echo MISMATCH=$(cat /sys/block/md0/md/mismatch_cnt)',
          lambda b: '/dev/vda5' in b and '/dev/vdb1' in b and 'degraded' not in b and 'MISMATCH=0' in b, 900)
    check('... its files: the photo as it was, the new PARTUUID, the new initramfs, its tool saw /dev/md0',
          'e2fsck -f -n /dev/md0 >/dev/null 2>&1; echo FSCK=$?; mount -o ro /dev/md0 /mnt/w; [ "$(sha256sum /mnt/w/home/anna/photo.jpg | cut -c1-16)" = "$(cat /tmp/sum)" ] && echo PHOTO-""OK; '
          'cat /mnt/w/boot/initrd.img-6.1.0-pretend /mnt/w/var/log/fake-md; grep -c %s-05 /mnt/w/boot/grub/grub.cfg; umount /mnt/w; mdadm --stop /dev/md0' % DISKID,
          lambda b: 'FSCK=0' in b and 'PHOTO-OK' in b and 'rebuilt RESUME=PARTUUID=%s-05' % DISKID in b and '/dev/md0' in b)
    # (the other Linux first in the menu, test only)
    vm.run('mount /dev/vda6 /mnt/w; sed -i \'s#^set default=.*#set default="Other Linux 12 (/dev/vda5, RAID)"#\' /mnt/w/boot/grub/grub.cfg; '
           'grep -A12 "Other Linux" /mnt/w/boot/grub/grub.cfg; umount /mnt/w; sync', 60)
    vm.send('poweroff -f\n'); time.sleep(8)
except TimeoutError as e:
    vm.shot(SHOTS + '/01-timeout.png')
    record('no time-out', False, str(e)[-1500:])
finally:
    vm.quit()

if not dict(results).get('install finished'):
    print('\n== SUMMARY raidboot: not installed')
    sys.exit(1)

# --- the disks alone ---------------------------------------------------------------------
vm = VM('raidboot-disk', base + tpm_args())
try:
    out = vm.expect(r'OTHER-LINUX-MENU[^\n]*', 600)
    record('GRUB finds the other Linux\'s menu on the RAID, with the new PARTUUID', 'PARTUUID=%s-05 on (md' % DISKID in out, out[-200:])
    login()
    record('... and the installed my-distro starts', True)
    pcr2 = check('(this start\'s PCRs)', 'for i in 0 1 2 3 4 5 7; do echo "PCR$i=$(cat /sys/class/tpm/tpm0/pcr-sha256/$i 2>/dev/null)"; done', 'PCR7=')
    if TPM:
        a, b = (dict(re.findall(r'PCR(\d)=([0-9A-F]{64})', x)) for x in (pcr1, pcr2))
        record('PCRs 0, 1, 3 and 7 are the same however it starts with BIOS, 4 is not',
               len(a) == len(b) == 7 and all(a[i] == b[i] for i in '0137') and a['4'] != b['4'])
except TimeoutError as e:
    vm.shot(SHOTS + '/02-disk-boot.png')
    record('the disk starts', False, str(e)[-800:])
finally:
    vm.quit()

print('\n== SUMMARY raidboot')
for n, ok in results:
    print(('PASS ' if ok else 'FAIL ') + n)
sys.exit(0 if all(ok for _, ok in results) else 1)
