"""Install next to another system (1.4.0, 1.5.0, 1.6.0).
python3 t_dualboot.py ISO [SHOTDIR] [SCENARIO]

SCENARIO (default uefi-free):
  uefi-free  (1.4.0) UEFI (OVMF, Secure Boot off), a 16 GB GPT disk that
             looks like a Windows PC's: a 100 MB EFI partition with
             EFI/Microsoft/Boot/bootmgfw.efi, Microsoft's reserved
             partition, an NTFS "C:" with a file on it, and 12 GB free (as
             after Shrink Volume). Installed next to it in the free space.
  bios-ntfs  (1.5.0) BIOS (SeaBIOS), a 16 GB MBR disk whose whole space is
             one NTFS partition (active, with bootmgr: Windows), its files
             spread so that some have to move. my-install makes it 9 GB
             smaller (ntfsresize) and installs after it; GRUB in the disk's
             first sector, its menu starts Windows (chainloader +1).
  uefi-ext4  (1.5.0) UEFI, a 16 GB GPT disk with an EFI partition (another
             Linux's EFI/otherlinux/shimx64.efi) and an ext4 partition (its
             /boot/grub/grub.cfg) over the rest. my-install makes the ext4
             one up to 9 GB smaller (resize2fs) and installs after it.
  bios-logical-crypt  (1.6.0) BIOS, a 20 GB MBR disk: Windows' NTFS (primary,
             active), an extended partition over the rest with another
             Linux's ext4 in a logical partition. my-install makes the ext4
             one smaller and installs encrypted after it: two new logical
             partitions, a FAT boot partition (type ea) and the LUKS one; at
             the start GRUB asks for nothing, the initramfs for the
             passphrase. Its menu starts Windows and the other Linux.
  uefi-btrfs (1.6.0) UEFI, like uefi-ext4 with btrfs (the system in a
             subvolume "root", like Fedora): btrfs filesystem resize.
  bios-four-primary  (1.8.0) BIOS, a 20 GB MBR disk with four primary
             partitions and no extended one: a 100 MB NTFS "System Reserved"
             (active, bootmgr), Windows' NTFS, an NTFS data partition, then
             (after a 1 MiB gap) another Linux's ext4 over the rest, whose
             grub.cfg names it by PARTUUID (DISKID-04) and (1.9.0) whose
             fstab and grub.cfg name it /dev/sda4 and (hd0,msdos4); (1.14.0)
             so do its initramfs-tools resume file and a systemd-boot entry;
             (1.15.0) it can run programs here (the live system's BusyBox)
             and has a fake update-initramfs, which my-install runs in a
             chroot of it at the end: its initramfs is made new, the old one
             kept as .my-distro-bak, its update-grub is not run.
             my-install makes the ext4 one smaller; it becomes logical
             partition 5 (same start, its data where it was) in a new
             extended partition 4 that starts in the gap, my-distro gets
             logical partition 6; the PARTUUIDs in its files become
             DISKID-05, the device names /dev/sda5 and (hd0,msdos5).
             Its menu starts Windows and the other Linux.
  bios-four-primary-crypt  (1.8.0) the same, encrypted: logical 6 (boot)
             and 7 (LUKS); (1.15.0) the other Linux's fake update-initramfs
             fails (exit 3): its old initramfs is put back, the end says why
             and to run update-initramfs there.
  bios-four-primary-refuse  (1.8.0) four primary partitions without a gap
             before the last one (12 GB free after it): my-install says it
             can't (no room for the extended partition's boot record), the
             test cancels, the disk is as before.

Each: runs my-install on the serial line, checks that the other system's
partitions stay where they were (made smaller only where asked) and its
files the same, then starts the disk alone (same firmware memory): my-distro
logs in, its boot menu has the other system.

The live system has no shell on the serial line: the test logs in on the
console (like t_secureboot.py) and starts one there.
Runs inside WSL; needs OVMF (Kali/Debian package ovmf)."""
import sys, time, os, subprocess, re
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from vm import VM

ISO = os.path.abspath(sys.argv[1])
SHOTS = sys.argv[2] if len(sys.argv) > 2 else '/tmp/vm-dualboot'
SCEN = sys.argv[3] if len(sys.argv) > 3 else 'uefi-free'
assert SCEN in ('uefi-free', 'bios-ntfs', 'uefi-ext4', 'bios-logical-crypt', 'uefi-btrfs',
                'bios-four-primary', 'bios-four-primary-crypt', 'bios-four-primary-refuse'), SCEN
os.makedirs(SHOTS, exist_ok=True)
DISK = '/tmp/vm-dualboot-disk.img'
VARS = '/tmp/vm-dualboot-vars.fd'
UEFI = SCEN.startswith('uefi')
CRYPT = SCEN.endswith('-crypt')
FOUR = SCEN.startswith('bios-four-primary')      # 1.8.0: four primary partitions
DISKID = '5eed0004'                              # (its MBR disk ID: PARTUUIDs DISKID-NN)
PASS = 'dual boot pass 1'
results = []

def check(name, cmd, want, timeout=300):
    out = vm.run(cmd, timeout)
    body = VM.body(out)
    ok = want in body if isinstance(want, str) else want(body)
    results.append((name, ok))
    print(('PASS ' if ok else 'FAIL ') + name + '\n    ' + body.strip()[-700:].replace('\n', '\n    '), flush=True)
    return body

def summary():
    print('\n== SUMMARY dualboot ' + SCEN)
    for n, ok in results:
        print(('PASS ' if ok else 'FAIL ') + n)

if os.path.exists(DISK):
    os.remove(DISK)
subprocess.run(['truncate', '-s', '20G' if SCEN == 'bios-logical-crypt' or (FOUR and not SCEN.endswith('-refuse')) else '16G',
                DISK], check=True)
if UEFI:
    subprocess.run(['cp', '/usr/share/OVMF/OVMF_VARS_4M.fd', VARS], check=True)
    fw = ['-machine', 'q35', '-drive', 'if=pflash,format=raw,unit=0,readonly=on,file=/usr/share/OVMF/OVMF_CODE_4M.fd',
          '-drive', 'if=pflash,format=raw,unit=1,file=' + VARS]
else:
    fw = []                                      # SeaBIOS
fw += ['-m', '3072', '-smp', '2', '-vga', 'std', '-nic', 'user,model=e1000',
       '-drive', 'file=%s,if=virtio,format=raw' % DISK]

# --- 1. the live system, a shell on the serial line ----------------------------
vm = VM('dualboot', fw + ['-cdrom', ISO, '-boot', 'd'])
time.sleep(240)                                  # the boot menu, the kernel, the desktop's login screen
vm.shot(SHOTS + '/01-live.png')
up = False
for i in range(5):
    # (each time: with SeaBIOS the desktop can still be starting at 240 s,
    # and X takes the screen back from the text console)
    vm.keys('ctrl-alt-f1'); time.sleep(5)
    for _ in range(2):
        vm.keys('ctrl-u'); time.sleep(0.5)
        vm.keys('ctrl-d'); time.sleep(5)
    vm.type('root\n'); time.sleep(5); vm.type('root\n'); time.sleep(8)
    vm.console_us()
    # a root shell on the serial line, with it as its terminal (my-install
    # reads from /dev/tty)
    vm.type("setsid sh -c 'exec sh -i <>/dev/ttyS0 >&0 2>&1' &\n"); time.sleep(5)
    vm.send('\necho SERIAL-SHELL-$((40+2))\n')
    try:
        vm.expect('SERIAL-SHELL-42', 60)
        up = True
        break
    except TimeoutError:
        vm.shot(SHOTS + '/02-login-%d.png' % i)
        time.sleep(10)
if not up:
    results.append(('a shell on the serial line', False))
    summary(); vm.quit(); sys.exit(1)
vm.send('stty -echo cols 200; export PS1="# "\n'); time.sleep(2)
if UEFI:
    check('live system started with UEFI', 'ls -d /sys/firmware/efi && echo UE""FI', 'UEFI')
else:
    check('live system started with BIOS', '[ -d /sys/firmware/efi ] || echo BI""OS', 'BIOS')

# --- 2. the other system's disk ----------------------------------------------------
# (a 64 MB random block, repeated: big files fast without KVM)
vm.run('head -c 67108864 /dev/urandom > /tmp/blk', 300)
if SCEN == 'uefi-free':
    vm.run('sfdisk /dev/vda <<EOF\nlabel: gpt\n'
           'size=100MiB, type=C12A7328-F81F-11D2-BA4B-00A0C93EC93B, name="EFI system partition"\n'
           'size=16MiB, type=E3C9E316-0B5C-4DB8-817D-F92DF00215AE, name="Microsoft reserved partition"\n'
           'size=3GiB, type=EBD0A0A2-B9E5-4433-87C0-68B6B72699C7, name="Basic data partition"\nEOF\n'
           'sleep 3; mkfs.fat -F 32 -n SYSTEM /dev/vda1; mkntfs -Q -L Windows /dev/vda3', 300)
    vm.run('mkdir -p /mnt/e /mnt/w; mount /dev/vda1 /mnt/e; mkdir -p /mnt/e/EFI/Microsoft/Boot /mnt/e/EFI/BOOT; '
           'head -c 1500000 /dev/urandom > /mnt/e/EFI/Microsoft/Boot/bootmgfw.efi; '
           'cp /mnt/e/EFI/Microsoft/Boot/bootmgfw.efi /mnt/e/EFI/BOOT/BOOTX64.EFI; '
           'mount -t ntfs3 /dev/vda3 /mnt/w; mkdir -p /mnt/w/Users/anna; head -c 5000000 /dev/urandom > /mnt/w/Users/anna/photo.jpg; '
           'sync; umount /mnt/w /mnt/e', 300)
    OTHER, FILES, FSMOUNT = '/dev/vda3', 'Users/anna/photo.jpg', 'mount -t ntfs3 -o ro /dev/vda3 /mnt/w'
elif SCEN == 'bios-ntfs':
    # Windows on an MBR disk: one active NTFS partition over the whole disk;
    # six 1.5 GB files, the first four deleted again, so the last two lie
    # behind where the partition will end (ntfsresize has to move them)
    vm.run('sfdisk /dev/vda <<EOF\nlabel: dos\nstart=2048, type=7, bootable\nEOF\n'
           'sleep 3; mkntfs -Q -L Windows /dev/vda1', 300)
    vm.run('mkdir -p /mnt/w; mount -t ntfs3 /dev/vda1 /mnt/w; echo bootmgr > /mnt/w/bootmgr; '
           'mkdir -p /mnt/w/Users/anna; head -c 5000000 /dev/urandom > /mnt/w/Users/anna/photo.jpg; '
           'for i in 1 2 3 4 5 6; do for j in $(seq 24); do cat /tmp/blk; done > /mnt/w/fill$i.bin; done; '
           'rm /mnt/w/fill1.bin /mnt/w/fill2.bin /mnt/w/fill3.bin /mnt/w/fill4.bin; sync; umount /mnt/w', 1800)
    OTHER, FILES, FSMOUNT = '/dev/vda1', 'Users/anna/photo.jpg fill5.bin fill6.bin', 'mount -t ntfs3 -o ro /dev/vda1 /mnt/w'
elif SCEN == 'bios-logical-crypt':
    # an older PC: Windows (primary, active), an extended partition with
    # another Linux in a logical partition over the rest of the disk
    vm.run('sfdisk /dev/vda <<EOF\nlabel: dos\nstart=2048, size=2GiB, type=7, bootable\n'
           'start=4196352, type=5\nstart=4198400, type=83\nEOF\n'
           'sleep 3; mkntfs -Q -L Windows /dev/vda1; mkfs.ext4 -q -F -L otherlinux /dev/vda5', 300)
    vm.run('mkdir -p /mnt/w; mount -t ntfs3 /dev/vda1 /mnt/w; echo bootmgr > /mnt/w/bootmgr; umount /mnt/w; '
           'mount /dev/vda5 /mnt/w; mkdir -p /mnt/w/boot/grub /mnt/w/etc /mnt/w/home/anna; '
           'echo "set timeout=3" > /mnt/w/boot/grub/grub.cfg; echo PRETTY_NAME=\\"Other Linux 12\\" > /mnt/w/etc/os-release; '
           'head -c 5000000 /dev/urandom > /mnt/w/home/anna/photo.jpg; '
           'for i in 1 2 3 4; do for j in $(seq 24); do cat /tmp/blk; done > /mnt/w/fill$i.bin; done; '
           'rm /mnt/w/fill1.bin /mnt/w/fill2.bin; sync; umount /mnt/w', 1800)
    OTHER, FILES, FSMOUNT = '/dev/vda5', 'home/anna/photo.jpg fill3.bin fill4.bin', 'mount -o ro /dev/vda5 /mnt/w'
elif FOUR:
    # four primary partitions, no extended one: Windows' "System Reserved"
    # (active, bootmgr), Windows (C:), a data partition, another Linux last.
    # (sizes: the data partition ends 1 MiB before the Linux one starts, as
    # partitions aligned to 1 MiB often do; -refuse: no gap, and the Linux
    # one 1 GB with 12 GB free after it)
    # (1.9.0) The other Linux was set up on a PC with a SATA disk: its fstab
    # mounts / from /dev/sda4 (not vda4, as my-distro sees it here), and an
    # old menu entry has (hd0,msdos4) and root=/dev/sda4; this VM has no
    # other disk, so GRUB's hd0 is this one. Its menu also uses the PARTUUID.
    if SCEN.endswith('-refuse'):
        table = ('start=4401152, size=1GiB, type=7\n'
                 'start=6498304, size=1GiB, type=83\n')
    else:
        table = ('start=4401152, size=1023MiB, type=7\n'
                 'start=6498304, type=83\n')
    vm.run('sfdisk /dev/vda <<EOF\nlabel: dos\nlabel-id: 0x%s\nstart=2048, size=100MiB, type=7, bootable\n'
           'start=206848, size=2GiB, type=7\n%sEOF\n'
           'sleep 3; mkntfs -Q -L SystemReserved /dev/vda1; mkntfs -Q -L Windows /dev/vda2; mkntfs -Q -L Data /dev/vda3; '
           'mkfs.ext4 -q -F -L otherlinux /dev/vda4' % (DISKID, table), 300)
    vm.run('mkdir -p /mnt/w; mount -t ntfs3 /dev/vda1 /mnt/w; echo bootmgr > /mnt/w/bootmgr; umount /mnt/w; '
           'mount -t ntfs3 /dev/vda2 /mnt/w; mkdir -p /mnt/w/Windows/System32; umount /mnt/w; '
           'mount /dev/vda4 /mnt/w; mkdir -p /mnt/w/boot/grub /mnt/w/etc /mnt/w/home/anna '
           '/mnt/w/etc/initramfs-tools/conf.d /mnt/w/boot/loader/entries; '
           'printf "set timeout=3\\nmenuentry Other { linux /boot/vmlinuz root=PARTUUID=%s-04 ro }\\n'
           'menuentry Other-old { set root=(hd0,msdos4); linux /boot/vmlinuz root=/dev/sda4 ro }\\n" > /mnt/w/boot/grub/grub.cfg; '
           'printf "/dev/sda4 / ext4 defaults 0 1\\n/dev/sda1 /mnt/sysres ntfs ro,noauto 0 0\\n" > /mnt/w/etc/fstab; '
           # (1.14.0) its resume settings name the swap partition vda4 / sda4 too
           'echo RESUME=/dev/sda4 > /mnt/w/etc/initramfs-tools/conf.d/resume; '
           'printf "title X\\noptions root=UUID=abc resume=/dev/sda4 rw\\n" > /mnt/w/boot/loader/entries/x.conf; '
           'echo PRETTY_NAME=\\"Other Linux 12\\" > /mnt/w/etc/os-release; '
           'head -c 5000000 /dev/urandom > /mnt/w/home/anna/photo.jpg; sync; umount /mnt/w' % DISKID, 300)
    # (1.15.0) its programs run here: the live system's BusyBox as its /bin/sh
    # (with the libraries ld.so lists), an initramfs in /boot, a fake
    # update-initramfs that writes it new from its resume setting and calls
    # update-grub (which must not run: it would leave a mark), and ends with
    # 0, or (-crypt) with 3 after writing it: the old one has to come back
    fake = ('#!/bin/sh\\necho "args: $*" >/var/log/fake-update-initramfs\\n'
            'read -r r </etc/initramfs-tools/conf.d/resume\\n'
            'for f in /boot/initrd.img-*; do case $f in *.my-distro-bak) continue ;; esac; echo "rebuilt $r" >"$f"; done\\n'
            '/usr/sbin/update-grub\\nexit %d\\n' % (3 if CRYPT else 0))
    vm.run("mount /dev/vda4 /mnt/w; mkdir -p /mnt/w/usr/bin /mnt/w/usr/sbin /mnt/w/proc /mnt/w/sys /mnt/w/dev /mnt/w/run "
           "/mnt/w/tmp /mnt/w/var/log; ln -s usr/bin /mnt/w/bin; ln -s usr/sbin /mnt/w/sbin; "
           "cp /bin/busybox /mnt/w/usr/bin/; ln -s busybox /mnt/w/usr/bin/sh; "
           "for l in $(LD_TRACE_LOADED_OBJECTS=1 /bin/busybox | awk '{ for (i = 1; i <= NF; i++) if ($i ~ /^\\//) print $i }'); do "
           "mkdir -p /mnt/w$(dirname $l); cp -L $l /mnt/w$l; done; "
           "printf '%s' > /mnt/w/usr/sbin/update-initramfs; "
           "printf '#!/bin/sh\\necho ran >/UPDATE-GRUB-RAN\\n' > /mnt/w/usr/sbin/update-grub; "
           "chmod 755 /mnt/w/usr/sbin/update-initramfs /mnt/w/usr/sbin/update-grub; "
           "echo 'old RESUME=/dev/sda4' > /mnt/w/boot/initrd.img-6.1.0-pretend; "
           "ls -l /mnt/w/usr/bin /mnt/w/lib* /mnt/w/usr/sbin; sync; umount /mnt/w" % fake, 300)
    if SCEN.endswith('-refuse'):
        FILES = 'home/anna/photo.jpg'
    else:
        vm.run('mount /dev/vda4 /mnt/w; for i in 1 2 3 4; do for j in $(seq 24); do cat /tmp/blk; done > /mnt/w/fill$i.bin; done; '
               'rm /mnt/w/fill1.bin /mnt/w/fill2.bin; sync; umount /mnt/w', 1800)
        FILES = 'home/anna/photo.jpg fill3.bin fill4.bin'
    OTHER, FSMOUNT = '/dev/vda4', 'mount -o ro /dev/vda4 /mnt/w'
elif SCEN == 'uefi-btrfs':
    # another Linux like Fedora: its EFI files, btrfs over the rest with the
    # system in the subvolume "root"
    vm.run('sfdisk /dev/vda <<EOF\nlabel: gpt\n'
           'size=100MiB, type=C12A7328-F81F-11D2-BA4B-00A0C93EC93B\n'
           'type=0FC63DAF-8483-4772-8E79-3D69D8477DE4, name="otherlinux"\nEOF\n'
           'sleep 3; mkfs.fat -F 32 /dev/vda1; mkfs.btrfs -q -f -L otherlinux /dev/vda2', 300)
    vm.run('mkdir -p /mnt/e /mnt/w; mount /dev/vda1 /mnt/e; mkdir -p /mnt/e/EFI/otherlinux; '
           'head -c 900000 /dev/urandom > /mnt/e/EFI/otherlinux/shimx64.efi; umount /mnt/e; '
           'mount /dev/vda2 /mnt/w; btrfs subvolume create /mnt/w/root; umount /mnt/w; '
           'mount -o subvol=root /dev/vda2 /mnt/w; mkdir -p /mnt/w/boot/grub2 /mnt/w/etc /mnt/w/home/anna; '
           'echo PRETTY_NAME=\\"Other Linux 12\\" > /mnt/w/etc/os-release; '
           'head -c 5000000 /dev/urandom > /mnt/w/home/anna/photo.jpg; '
           'for i in 1 2 3 4 5 6; do for j in $(seq 24); do cat /tmp/blk; done > /mnt/w/fill$i.bin; done; '
           'rm /mnt/w/fill1.bin /mnt/w/fill2.bin /mnt/w/fill3.bin /mnt/w/fill4.bin; sync; umount /mnt/w', 1800)
    OTHER, FILES, FSMOUNT = '/dev/vda2', 'home/anna/photo.jpg fill5.bin fill6.bin', 'mount -o ro,subvol=root /dev/vda2 /mnt/w'
else:
    # another Linux, UEFI: its EFI files and an ext4 partition over the rest
    vm.run('sfdisk /dev/vda <<EOF\nlabel: gpt\n'
           'size=100MiB, type=C12A7328-F81F-11D2-BA4B-00A0C93EC93B\n'
           'type=0FC63DAF-8483-4772-8E79-3D69D8477DE4, name="otherlinux"\nEOF\n'
           'sleep 3; mkfs.fat -F 32 /dev/vda1; mkfs.ext4 -q -F -L otherlinux /dev/vda2', 300)
    vm.run('mkdir -p /mnt/e /mnt/w; mount /dev/vda1 /mnt/e; mkdir -p /mnt/e/EFI/otherlinux; '
           'head -c 900000 /dev/urandom > /mnt/e/EFI/otherlinux/shimx64.efi; umount /mnt/e; '
           'mount /dev/vda2 /mnt/w; mkdir -p /mnt/w/boot/grub /mnt/w/etc /mnt/w/home/anna; '
           'echo "set timeout=3" > /mnt/w/boot/grub/grub.cfg; echo PRETTY_NAME=\\"Other Linux 12\\" > /mnt/w/etc/os-release; '
           'head -c 5000000 /dev/urandom > /mnt/w/home/anna/photo.jpg; '
           'for i in 1 2 3 4 5 6; do for j in $(seq 24); do cat /tmp/blk; done > /mnt/w/fill$i.bin; done; '
           'rm /mnt/w/fill1.bin /mnt/w/fill2.bin /mnt/w/fill3.bin /mnt/w/fill4.bin; sync; umount /mnt/w', 1800)
    OTHER, FILES, FSMOUNT = '/dev/vda2', 'home/anna/photo.jpg fill5.bin fill6.bin', 'mount -o ro /dev/vda2 /mnt/w'

before = check('the other system\'s disk', 'sfdisk -d /dev/vda | grep "^/dev"; echo SUMS; '
               '%s && (cd /mnt/w && sha256sum %s | cut -c1-16); umount /mnt/w' % (FSMOUNT, FILES), 'SUMS', 1200)
sums = re.findall(r'\b[0-9a-f]{16}\b', before.split('SUMS')[-1])
parts = re.findall(r'(/dev/vda\d+) : start=\s*(\d+), size=\s*(\d+)', before, re.M)
print('partitions before', parts, 'sums', sums, flush=True)

# --- 3. my-install, next to it ------------------------------------------------------
vm.send('/usr/sbin/my-install\n')
vm.expect(r'Number \(1-\d\): ', 300); vm.send('1\n')
out = vm.expect(r'Which\? Number \(1-\d\): |Type 1 to continue: ', 1200)
print(out[-2500:], flush=True)
if SCEN == 'bios-four-primary-refuse':
    # (1.8.0) no sector free before the last partition: not next to it, it
    # says why and offers only to erase; cancelled, the disk is as before
    results.append(('the installer says why it can\'t (no room for the boot record)',
                    'no free sector in front of it' in out and 'Type 1 to continue: ' in out))
    vm.send('no\n')
    out = vm.expect(r'Cancelled, nothing was changed\.', 60)
    results.append(('cancelled', True))
    vm.send('\n'); time.sleep(3)
    after = check('the disk is as before', 'sfdisk -d /dev/vda | grep "^/dev"; echo SUMS; '
                  '%s && (cd /mnt/w && sha256sum %s | cut -c1-16); umount /mnt/w' % (FSMOUNT, FILES), 'SUMS', 600)
    parts2 = re.findall(r'(/dev/vda\d+) : start=\s*(\d+), size=\s*(\d+)', after, re.M)
    results.append(('... the same partitions, the same files',
                    parts2 == parts and re.findall(r'\b[0-9a-f]{16}\b', after.split('SUMS')[-1]) == sums and len(sums) == 1))
    check('... the ext4 checks clean', 'e2fsck -f -n /dev/vda4 >/tmp/fsck.log 2>&1; echo RC=$?', 'RC=0')
    vm.send('poweroff -f\n'); time.sleep(10)
    vm.quit(); summary()
    sys.exit(0 if all(ok for _, ok in results) else 1)
if SCEN == 'uefi-free':
    ok = 'Which? Number (1-2)' in out and 'in its free space' in out
    results.append(('the installer offers "next to it" (12 GB free)', ok))
else:
    ok = 'Which? Number (1-2)' in out and ('Make %s' % OTHER) in out
    results.append(('the installer offers to make %s smaller' % OTHER, ok))
if not ok:
    vm.send('no\n'); summary(); vm.quit(); sys.exit(1)
vm.send('2\n')
if SCEN != 'uefi-free':
    # (9 GB, or the most it offers: resize2fs' minimum of an ext4 is
    # higher than ntfsresize's of the same files)
    out = vm.expect(r'How much room for my-distro, in GB \(8-\d+\) \[\d+\]: ', 60)
    GIVE = min(9, int(re.findall(r'\(8-(\d+)\)', out)[-1]))
    vm.send('%d\n' % GIVE)
    print('giving', GIVE, 'GB', flush=True)
vm.expect(r'Type yes or no \[no\]: ', 60)
if CRYPT:
    vm.send('yes\n')
    vm.expect('Passphrase: ', 60); vm.send(PASS + '\n')
    vm.expect('Passphrase again: ', 60); vm.send(PASS + '\n')
else:
    vm.send('no\n')
out = vm.expect('Type yes to continue: ', 120)
print(out[-1200:], flush=True)
if FOUR:
    # (1.8.0) the plan: vda4 becomes logical vda5, its PARTUUID changes, the
    # other Linux's files that use it are listed, the backup warning
    results.append(('the confirmation says /dev/vda4 becomes the logical /dev/vda5, BACK UP',
                    '/dev/vda4 becomes a logical' in out and 'called /dev/vda5' in out and 'BACK UP' in out))
    results.append(('... and lists the files with its PARTUUID (fstab, grub.cfg)',
                    '%s-04 becomes' % DISKID in out and '/dev/vda4 (ext4): /etc/fstab' in out
                    and '/dev/vda4 (ext4): /boot/grub/grub.cfg' in out))
    # (1.9.0) and the device names that system uses for it (/dev/sda4: its
    # own / in its fstab; hd0: the only disk), no warning
    results.append(('... with the device names it gets: /dev/sda4 -> /dev/sda5, hd0,msdos4 -> hd0,msdos5',
                    '/etc/fstab (/dev/sda4 -> /dev/sda5)' in out
                    and '/dev/sda4 -> /dev/sda5, hd0,msdos4 -> hd0,msdos5)' in out
                    and 'WARNING: these files name' not in out))
vm.send('yes\n')
out = vm.expect(r'(Press Enter to close this window\.)', 5400)
print(out[-2500:], flush=True)
results.append(('install finished', 'Done. my-distro is installed' in out))
results.append(('the boot menu got the other system',
                ('Boot menu: otherlinux' in out) if SCEN in ('uefi-ext4', 'uefi-btrfs') else ('Boot menu: Windows' in out)))
if SCEN == 'bios-logical-crypt':
    results.append(('... and the other Linux (its own GRUB menu)', 'Boot menu: Other Linux 12' in out))
if FOUR:
    # (the converted partition by its new number)
    results.append(('... and the other Linux, as /dev/vda5', 'Boot menu: Other Linux 12 (/dev/vda5)' in out))
    results.append(('... its files got the new PARTUUID', '/boot/grub/grub.cfg uses the new PARTUUID %s-05' % DISKID in out))
    results.append(('... (1.9.0) and the new number in its device names',
                    '/etc/fstab uses the new number: /dev/sda4 -> /dev/sda5' in out
                    and '/boot/grub/grub.cfg uses the new number: /dev/sda4 -> /dev/sda5, hd0,msdos4 -> hd0,msdos5' in out))
    results.append(('... and the end lists the changed files',
                    '/dev/vda4 is /dev/vda5 now. Changed for that' in out and '/dev/vda5: /etc/fstab (/dev/sda4 -> /dev/sda5)' in out))
    # (1.14.0) the other Linux's resume settings, and the note about its initramfs
    results.append(('... (1.14.0) its resume settings changed, and the end says to run update-initramfs there',
                    '/dev/vda5: /etc/initramfs-tools/conf.d/resume (/dev/sda4 -> /dev/sda5)' in out
                    and '/dev/vda5: /boot/loader/entries/x.conf (/dev/sda4 -> /dev/sda5)' in out
                    and "update-initramfs -u" in out and "start-up image" in out))
    # (1.15.0) its initramfs made again in a chroot of it, or (-crypt: its tool
    # fails) the note why and what to run there
    if CRYPT:
        results.append(('... (1.15.0) its tool failed: the end says why, and to run update-initramfs there',
                        'could not be made again here' in out and 'did not work (exit code 3)' in out
                        and "'update-initramfs -u'" in out and '  /dev/vda5: /etc/initramfs-tools/conf.d/resume' in out))
    else:
        results.append(('... (1.15.0) the end says its initramfs was made again in it (update-initramfs -u -k all)',
                        'start-up image (initramfs) of the other system on /dev/vda5 was made again' in out
                        and '(update-initramfs -u -k all)' in out
                        and 'FILE.my-distro-bak: /boot/initrd.img-6.1.0-pretend' in out
                        and 'could not be made again' not in out))
vm.send('\n'); time.sleep(3)
print(vm.run('tail -30 /tmp/my-install.log', 60), flush=True)
if 'Done. my-distro is installed' not in out:
    # (where it went wrong: the log's first error, mounts, the kernel's messages)
    print(vm.run(r'grep -n -m1 -B15 -A3 "No such\|rror\|failed" /tmp/my-install.log; '
                 'grep target /proc/mounts; ls -la /mnt; free -m; dmesg | tail -25', 60), flush=True)
# (1.8.0, four primary: the other system's partition is the logical vda5 now)
OTHER2 = '/dev/vda5' if FOUR else OTHER
FSMOUNT2 = FSMOUNT.replace(OTHER, OTHER2)
after = check('the partitions after', 'sfdisk -d /dev/vda | grep "^/dev"; echo SUMS; '
              '%s && (cd /mnt/w && sha256sum %s | cut -c1-16); umount /mnt/w' % (FSMOUNT2, FILES), 'SUMS', 1200)
sums2 = re.findall(r'\b[0-9a-f]{16}\b', after.split('SUMS')[-1])
parts2 = re.findall(r'(/dev/vda\d+) : start=\s*(\d+), size=\s*(\d+)', after, re.M)
print('partitions after', parts2, 'sums', sums2, flush=True)
before_d = {p: (int(s), int(z)) for p, s, z in parts}
after_d = {p: (int(s), int(z)) for p, s, z in parts2}
# my-distro's new partitions, by number
newp = sorted((p for p in after_d if p not in before_d and p != OTHER2), key=lambda p: int(p[8:]))
if SCEN == 'uefi-free':
    ok = all(after_d.get(p) == v for p, v in before_d.items()) and len(after_d) == len(before_d) + 1
    results.append(('the other system\'s partitions are as before, one more for my-distro', ok))
else:
    s0, z0 = before_d[OTHER]
    s1, z1 = after_d.get(OTHER2, (0, 0))
    # (9 GB, rounded to whole MiB: up to 1 MiB more)
    shrunk = s1 == s0 and GIVE * 2097152 <= z0 - z1 < GIVE * 2097152 + 2048
    others = all(after_d.get(p) == v for p, v in before_d.items() if p != OTHER)
    new = [p for p in after_d if p not in before_d and p != OTHER2]
    results.append(('%s starts where %s did and is %d GB smaller' % (OTHER2, OTHER, GIVE), shrunk))
    results.append(('... the other partitions are as before, my-distro after it',
                    others and bool(new) and all(after_d[p][0] >= s1 + z1 for p in new)))
    if FOUR:
        # vda4: the new extended partition, from the gap before vda5 (after
        # vda3) over vda5 and my-distro's logical partitions 6 (and 7)
        es, ez = after_d.get('/dev/vda4', (0, 0))
        v3 = before_d['/dev/vda3']
        results.append(('/dev/vda4 is an extended partition from the gap before %s, %s inside it' % (OTHER2, ' '.join(new)),
                        re.search(r'^/dev/vda4 : .*type=5\b', after, re.M) is not None and
                        v3[0] + v3[1] <= es < s0 and
                        all(es < after_d[p][0] and after_d[p][0] + after_d[p][1] <= es + ez for p in [OTHER2] + new)))
        results.append(('my-distro\'s logical partitions: %s' % ' '.join(new),
                        sorted(new) == (['/dev/vda6', '/dev/vda7'] if CRYPT else ['/dev/vda6'])))
    if SCEN == 'bios-logical-crypt':
        ext = before_d['/dev/vda2']
        results.append(('two new logical partitions inside the extended one (%s)' % ' '.join(new),
                        len(new) == 2 and all(int(p[8:]) >= 5 and ext[0] <= after_d[p][0] and
                                              after_d[p][0] + after_d[p][1] <= ext[0] + ext[1] for p in new)))
results.append(('... the other system\'s files are the same (%s)' % FILES, sums2 == sums and len(sums) >= 1))
print('before', sums, 'after', sums2, flush=True)

if SCEN == 'bios-ntfs':
    # (ntfsresize marks the volume for Windows' chkdsk at its next start,
    # which --info refuses without --force)
    check('... and NTFS opens cleanly (ntfsresize --info --force)',
          'ntfsresize --info --force --no-progress-bar /dev/vda1 2>&1 | tail -4', 'You might resize')
    check('... marked for Windows\' disk check at its next start', 'ntfsresize --info --no-progress-bar /dev/vda1 2>&1 | tail -4',
          'scheduled for check')
    results.append(('the installer said so', 'Windows checks its disk once' in out))
    check('the old first MiB is kept on the new system', 'mkdir -p /mnt/r; mount /dev/vda2 /mnt/r; '
          'ls -l /mnt/r/var/lib/my-install/; umount /mnt/r', 'first-mib-before.bin')
    check('GRUB is in the disk\'s first sector now', 'dd if=/dev/vda bs=512 count=1 2>/dev/null | strings | head -5', 'GRUB')
elif SCEN == 'uefi-ext4':
    check('... and the ext4 checks clean', 'e2fsck -f -n /dev/vda2 >/tmp/fsck.log 2>&1; echo RC=$?; tail -3 /tmp/fsck.log', 'RC=0')
elif SCEN == 'uefi-btrfs':
    check('... and the btrfs checks clean', 'btrfs check --readonly /dev/vda2 >/tmp/bc.log 2>&1; echo RC=$?; grep -o "no error found" /tmp/bc.log', 'RC=0')
elif SCEN == 'bios-logical-crypt':
    boot, root = sorted(new, key=lambda p: int(p[8:]))
    check('... and the ext4 checks clean', 'e2fsck -f -n /dev/vda5 >/tmp/fsck.log 2>&1; echo RC=$?; tail -3 /tmp/fsck.log', 'RC=0')
    check('the boot partition: type ea, FAT', 'sfdisk -d /dev/vda | grep "^%s "; blkid -p -s TYPE -o value %s' % (boot, boot),
          'vfat')
    check('the system partition is encrypted (LUKS)', 'cryptsetup isLuks %s && echo LU""KS' % root, 'LUKS')
    check('the old first MiB is kept on the new system', 'printf %%s "%s" | cryptsetup open --key-file=- %s t; '
          'mkdir -p /mnt/r; mount /dev/mapper/t /mnt/r; ls -l /mnt/r/var/lib/my-install/; umount /mnt/r; cryptsetup close t'
          % (PASS, root), 'first-mib-before.bin')
    check('GRUB is in the disk\'s first sector now', 'dd if=/dev/vda bs=512 count=1 2>/dev/null | strings | head -5', 'GRUB')
elif FOUR:
    check('... and the ext4 (now /dev/vda5) checks clean',
          'e2fsck -f -n /dev/vda5 >/tmp/fsck.log 2>&1; echo RC=$?; tail -3 /tmp/fsck.log', 'RC=0')
    check('... its PARTUUID is %s-05 now' % DISKID, 'blkid -p -s PART_ENTRY_UUID -o value /dev/vda5', '%s-05' % DISKID)
    # (1.9.0: and its device names /dev/sda4, hd0,msdos4 the new number;
    # /dev/sda1 stays)
    check('... its fstab and grub.cfg use it, the old ones are kept',
          'mount -o ro /dev/vda5 /mnt/w; cat /mnt/w/etc/fstab /mnt/w/boot/grub/grub.cfg; '
          'grep -c -e %s-04 -e /dev/sda4 -e hd0,msdos4 /mnt/w/etc/fstab.before-my-install /mnt/w/boot/grub/grub.cfg.before-my-install; '
          'grep -q -e %s-04 -e /dev/sda4 -e msdos4 /mnt/w/etc/fstab /mnt/w/boot/grub/grub.cfg || echo NO-OLD""-NAMES; umount /mnt/w'
          % (DISKID, DISKID),
          lambda b: b.count('PARTUUID=%s-05' % DISKID) == 1 and 'NO-OLD-NAMES' in b
          and '/dev/sda5 / ext4' in b and '/dev/sda1 /mnt/sysres' in b
          and 'set root=(hd0,msdos5); linux /boot/vmlinuz root=/dev/sda5 ro' in b
          and 'fstab.before-my-install:1' in b and 'grub.cfg.before-my-install:2' in b)
    # (1.14.0) and its resume settings, the note about its initramfs in the log
    check('... its initramfs-tools resume and systemd-boot entry use it, the old ones are kept',
          'mount -o ro /dev/vda5 /mnt/w; cat /mnt/w/etc/initramfs-tools/conf.d/resume /mnt/w/boot/loader/entries/x.conf; '
          'echo; echo OLDKEPT=$(grep -c /dev/sda4 /mnt/w/etc/initramfs-tools/conf.d/resume.before-my-install); '
          'grep -q /dev/sda4 /mnt/w/etc/initramfs-tools/conf.d/resume /mnt/w/boot/loader/entries/x.conf || echo NO-OLD""-NAMES; umount /mnt/w',
          lambda b: 'RESUME=/dev/sda5' in b and 'options root=UUID=abc resume=/dev/sda5 rw' in b
          and 'NO-OLD-NAMES' in b and 'OLDKEPT=1' in b)
    # (grep -c of one file prints the bare count: labelled, as the prompt
    # can stand before the first line; 1.15.0: the file its initramfs
    # embeds, the run in the chroot, the update-grub stub's message)
    check('... the log has what its initramfs embeds, the chroot run, update-grub switched off',
          'echo LOGN=$(grep -c -e "its initramfs embeds (made again at the end): /dev/vda5: /etc/initramfs-tools/conf.d/resume" '
          '-e "+ chroot /mnt/other-root update-initramfs -u -k all" -e "my-install: update-grub is not run here" /tmp/my-install.log)',
          lambda b: any(int(n) >= 3 for n in re.findall(r'LOGN=(\d+)', b)))
    # (1.15.0) in it: the new initramfs and the old one's copy (mode 600), or
    # (-crypt) the old one put back and no copy; its update-grub never ran
    check('... (1.15.0) its initramfs: %s; its update-grub did not run' %
          ('the old one put back, no copy left' if CRYPT else 'made again, the old one kept as .my-distro-bak'),
          'mount -o ro /dev/vda5 /mnt/w; echo INITRD=$(cat /mnt/w/boot/initrd.img-6.1.0-pretend); '
          'echo BAK=$(cat /mnt/w/boot/initrd.img-6.1.0-pretend.my-distro-bak 2>/dev/null); '
          'echo BAKMODE=$(ls -l /mnt/w/boot/initrd.img-6.1.0-pretend.my-distro-bak 2>/dev/null | cut -c1-10); '
          'echo ARGS=$(cat /mnt/w/var/log/fake-update-initramfs); '
          '[ -e /mnt/w/UPDATE-GRUB-RAN ] && echo GRUB-""RAN; umount /mnt/w',
          lambda b: 'ARGS=args: -u -k all' in b and 'GRUB-RAN' not in b and
          (('INITRD=old RESUME=/dev/sda4' in b and re.search(r'^BAK=\s*$', b, re.M) is not None) if CRYPT else
           ('INITRD=rebuilt RESUME=/dev/sda5' in b and 'BAK=old RESUME=/dev/sda4' in b and 'BAKMODE=-rw-------' in b)))
    check('... nothing of it is left mounted', 'echo MOUNTS=$(grep -c other-root /proc/mounts)', 'MOUNTS=0')
    check('the Windows partitions are still primary, vda1 still active',
          'sfdisk -d /dev/vda | grep "^/dev/vda[123] "', lambda b: b.count('type=7') == 3 and 'bootable' in b)
    if CRYPT:
        boot, root = newp
        check('the boot partition: type ea, FAT', 'sfdisk -d /dev/vda | grep "^%s "; blkid -p -s TYPE -o value %s' % (boot, boot),
              'vfat')
        check('the system partition is encrypted (LUKS)', 'cryptsetup isLuks %s && echo LU""KS' % root, 'LUKS')
        mnt = 'printf %%s "%s" | cryptsetup open --key-file=- %s t; mkdir -p /mnt/r; mount /dev/mapper/t /mnt/r' % (PASS, root)
        umnt = 'umount /mnt/r; cryptsetup close t'
    else:
        mnt, umnt = 'mkdir -p /mnt/r; mount %s /mnt/r' % newp[-1], 'umount /mnt/r'
    check('the old first MiB and the old partition table are kept on the new system',
          '%s; ls -l /mnt/r/var/lib/my-install/; grep "^/dev/vda4 " /mnt/r/var/lib/my-install/partitions-before.sfdisk; %s'
          % (mnt, umnt), lambda b: 'first-mib-before.bin' in b and re.search(r'/dev/vda4 : .*type=83', b) is not None)
    check('GRUB is in the disk\'s first sector now', 'dd if=/dev/vda bs=512 count=1 2>/dev/null | strings | head -5', 'GRUB')
if SCEN == 'uefi-free':
    check('... its start files are untouched, my-distro\'s are in EFI/my-distro',
          'mount /dev/vda1 /mnt/e; cmp /mnt/e/EFI/Microsoft/Boot/bootmgfw.efi /mnt/e/EFI/BOOT/BOOTX64.EFI && echo WINDOWS-INTACT; '
          'ls /mnt/e/EFI/my-distro | tr "\\n" " "; umount /mnt/e', 'WINDOWS-INTACT')
elif SCEN in ('uefi-ext4', 'uefi-btrfs'):
    check('... its start files are there, my-distro\'s are in EFI/my-distro',
          'mount /dev/vda1 /mnt/e; ls -l /mnt/e/EFI/otherlinux/shimx64.efi; ls /mnt/e/EFI/my-distro | tr "\\n" " "; umount /mnt/e',
          'BOOTX64.EFI')
if UEFI:
    check('a firmware boot entry for my-distro', 'efibootmgr', 'my-distro')
# (the installed system's console on the serial line too, test only)
cfg = '/mnt/r/grub/grub.cfg' if CRYPT else '/mnt/r/boot/grub/grub.cfg'
vm.run('mkdir -p /mnt/r; mount %s /mnt/r; '
       "sed -i 's/console=tty1 quiet/console=tty1 console=ttyS0,115200/' %s; "
       'grep -B1 -A7 \'menuentry "Windows"\\|menuentry "Other\\|menuentry "otherlinux\' %s; '
       'umount /mnt/r; sync' % (newp[0] if CRYPT else newp[-1], cfg, cfg), 120)
vm.send('poweroff -f\n'); time.sleep(10)
vm.quit()

# --- 4. the disk alone, the same firmware memory --------------------------------
vm = VM('dualboot-disk', fw)
try:
    if CRYPT:
        vm.expect('Enter passphrase for', 2400)
        results.append(('the initramfs asks for the passphrase', True))
        vm.send(PASS + '\n')
    vm.expect(r'login: ', 2400)
    vm.send('root\n'); vm.expect('Password: ', 60); vm.send('root\n'); vm.expect(r'# ', 120)
    vm.send('stty cols 200; export PS1="# "\n'); vm.expect(r'# ', 30)
    results.append(('the installed my-distro starts', True))
    if UEFI:
        check('it started through its own firmware entry', 'efibootmgr | grep -E "BootCurrent|my-distro"; '
              'cur=$(efibootmgr | sed -n "s/BootCurrent: //p"); efibootmgr | grep "^Boot$cur"', 'my-distro')
        check('my-secureboot finds its files in EFI/my-distro', 'my-secureboot status', 'installation = shim')
    else:
        check('it started with BIOS, from its own partition', '[ -d /sys/firmware/efi ] || echo BI""OS; '
              'grep -o "root=PARTUUID=[^ ]*" /proc/cmdline', 'BIOS')
    if CRYPT:
        check('... from the encrypted one', 'mount | grep " / "', '/dev/mapper/')
    if SCEN == 'uefi-free':
        check('its boot menu also starts Windows', '/usr/lib/my-distro/esp-mount >/dev/null; '
              'grep -A7 \'menuentry "Windows"\' /boot/grub/grub.cfg', 'chainloader /EFI/Microsoft/Boot/bootmgfw.efi')
    elif SCEN == 'bios-ntfs':
        check('its boot menu also starts Windows (from its partition)',
              'grep -A7 \'menuentry "Windows"\' /boot/grub/grub.cfg', 'chainloader +1')
    elif SCEN == 'bios-logical-crypt':
        # (the menu is on the boot partition; esp-mount finds it by its ID)
        check('its boot menu also starts Windows (from its partition)',
              'd=$(/usr/lib/my-distro/esp-mount); grep -A7 \'menuentry "Windows"\' $d/grub/grub.cfg', 'chainloader +1')
        check('... and the other Linux (its GRUB menu)',
              'd=$(/usr/lib/my-distro/esp-mount); grep -A7 \'menuentry "Other Linux 12\' $d/grub/grub.cfg',
              'configfile /boot/grub/grub.cfg')
    elif FOUR:
        g = '$(/usr/lib/my-distro/esp-mount)/grub/grub.cfg' if CRYPT else '/boot/grub/grub.cfg'
        check('its boot menu also starts Windows (from its partition)',
              'grep -A7 \'menuentry "Windows"\' %s' % g, 'chainloader +1')
        check('... and the other Linux, now /dev/vda5 (its GRUB menu)',
              'grep -A7 \'menuentry "Other Linux 12 (/dev/vda5)"\' %s' % g, 'configfile /boot/grub/grub.cfg')
        check('the other Linux\'s partition is the logical vda5 here too', 'cat /proc/partitions; blkid -p -s LABEL -o value /dev/vda5',
              'otherlinux')
    else:
        check('its boot menu also starts the other Linux', 'grep -A7 \'menuentry "otherlinux"\' /boot/grub/grub.cfg',
              'chainloader /EFI/otherlinux/shimx64.efi')
except TimeoutError as e:
    print('no login:', str(e)[-800:], flush=True)
    vm.shot(SHOTS + '/09-disk-boot.png')
    results.append(('the installed my-distro starts', False))
vm.quit()
summary()
