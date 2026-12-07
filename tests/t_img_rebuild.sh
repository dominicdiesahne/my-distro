#!/bin/bash
# (1.15.0) my-install's img_rebuild: the other Linux's initramfs made again in a
# chroot of it, on a loop disk with a pretend Linux, without a VM:
#   sudo bash tests/t_img_rebuild.sh
# Needs root (loop devices, mount, chroot), sfdisk, mkfs.ext4, mkfs.fat,
# losetup -P, blkid, timeout. The pretend Linux gets this computer's /bin/sh
# (with its libraries) and fake tools that only use the shell's builtins:
# update-initramfs writes the initramfs files new and tries what a hook
# should not be able to do (update-grub, a write to the EFI partition, a
# program left running). Checks: made again, copies kept (mode 600), its
# update-grub not run, the EFI partition read-only, nothing left mounted or
# running; and the fallbacks (tool fails, hangs, missing; foreign programs;
# encrypted root; / elsewhere), each with the old initramfs in place.
set -u
[ "$(id -u)" = 0 ] || { echo "needs root: sudo bash $0"; exit 2; }
HERE=$(cd "$(dirname "$0")" && pwd)
INSTALLER=$HERE/../desktop/overlay/usr/sbin/my-install
W=$(mktemp -d)
LOOP=""
FAILS=0
ok() { echo "PASS $1"; }
bad() { echo "FAIL $1"; FAILS=$((FAILS + 1)); }
cleanup() {
	grep -o " $W[^ ]*" /proc/mounts | sort -r | while read -r m; do umount -l "$m"; done
	[ -n "$LOOP" ] && losetup -d "$LOOP"
	rm -rf "$W"
}
trap cleanup EXIT

# my-install's functions, as they are (img_rebuild is a subshell function)
for f in conv_devprefix img_inroot img_elfok img_tool img_fstab img_dev; do
	sed -n "/^$f() {/,/^}/p" "$INSTALLER" >>"$W/funcs.sh"
	grep -q "^$f() {" "$W/funcs.sh" || { echo "FAIL my-install has no function $f"; exit 1; }
done
sed -n '/^img_rebuild() (/,/^)/p' "$INSTALLER" | sed "s#/tmp/my-install-#$W/my-install-#g" >>"$W/funcs.sh"
grep -q "^img_rebuild() (" "$W/funcs.sh" || { echo "FAIL my-install has no img_rebuild"; exit 1; }
. "$W/funcs.sh"
LOG=$W/log
: >"$LOG"
IMG_M=$W/other-root
IMG_TIMEOUT=8

# a disk: 1 the EFI partition, 2 extended, 5 the other Linux's /, 6 its /boot
truncate -s 160M "$W/disk.img"
sfdisk -q "$W/disk.img" <<EOF >/dev/null
label: dos
start=2048, size=32MiB, type=ef
start=67584, type=5
start=69632, size=64MiB, type=83
start=202752, type=83
EOF
LOOP=$(losetup -f --show -P "$W/disk.img") || { echo "FAIL losetup"; exit 1; }
P=${LOOP}p
for _ in 1 2 3 4 5; do [ -b "${P}6" ] && break; sleep 1; done
mkfs.fat -F 32 -n ESP "${P}1" >/dev/null && mkfs.ext4 -q -F -L otherroot "${P}5" && mkfs.ext4 -q -F -L otherboot "${P}6" ||
	{ echo "FAIL mkfs"; exit 1; }
ESPUUID=$(blkid -p -s UUID -o value "${P}1")

# the pretend Linux: its fstab names / by its own name for the disk (sda)
mkdir -p "$W/m" && mount "${P}5" "$W/m" || { echo "FAIL mount"; exit 1; }
R=$W/m
mkdir -p "$R/usr/bin" "$R/usr/sbin" "$R/etc/initramfs-tools/conf.d" "$R/boot" "$R/proc" "$R/sys" "$R/dev" \
	"$R/run" "$R/tmp" "$R/var/log" "$R/root"
ln -s usr/bin "$R/bin"; ln -s usr/sbin "$R/sbin"
# its /bin/sh: this computer's, with the libraries it needs (ld.so lists them)
SH=$(readlink -f /bin/sh)
cp "$SH" "$R/usr/bin/sh"
for l in $(LD_TRACE_LOADED_OBJECTS=1 "$SH" 2>/dev/null | awk '{ for (i = 1; i <= NF; i++) if ($i ~ /^\//) print $i }'); do
	mkdir -p "$R$(dirname "$l")"; cp -L "$l" "$R$l"
done
cat >"$R/etc/fstab" <<EOF
/dev/sda5 / ext4 errors=remount-ro 0 1
LABEL=otherboot /boot ext4 defaults 0 2
UUID=$ESPUUID /boot/efi vfat umask=0077 0 1
EOF
echo RESUME=/dev/sda5 >"$R/etc/initramfs-tools/conf.d/resume"
cat >"$R/usr/sbin/update-grub" <<'EOF'
#!/bin/sh
echo ran >/UPDATE-GRUB-RAN
EOF
chmod 755 "$R/usr/sbin/update-grub"
# MODE: ok, fail, hang
cat >"$R/usr/sbin/update-initramfs" <<'EOF'
#!/bin/sh
echo "args: $*" >/var/log/fake-update-initramfs
read -r mode </etc/fake-mode
read -r r </etc/initramfs-tools/conf.d/resume
for f in /boot/initrd.img-*; do
	case "$f" in *.my-distro-bak) continue ;; esac
	echo "rebuilt $r" >"$f"
done
/usr/sbin/update-grub
{ echo x >/boot/efi/written; } 2>/dev/null && echo rw >/var/log/esp || echo ro >/var/log/esp
case "$mode" in
fail) exit 3 ;;
hang) while :; do :; done ;;
esac
# a program left running (a hook's daemon): killed before the unmount
( while :; do :; done ) &
exit 0
EOF
chmod 755 "$R/usr/sbin/update-initramfs"
echo ok >"$R/etc/fake-mode"
mkdir -p "$W/b" && mount "${P}6" "$W/b"
mkdir -p "$W/b/efi"
echo "old RESUME=/dev/sda4" >"$W/b/initrd.img-6.1.0-pretend"
echo "old RESUME=/dev/sda4" >"$W/b/initrd.img-6.1.0-other"
umount "$W/b"
umount "$R"

look() {   # what is on the pretend disk afterwards: VAR=value lines
	# (its root read-write: the fake tool's records are removed afterwards)
	mount "${P}5" "$W/m" && mount -o ro "${P}6" "$W/b" || { echo MOUNTFAIL=1; return; }
	echo "INITRD=$(cat "$W/b/initrd.img-6.1.0-pretend")"
	echo "BAK=$(cat "$W/b/initrd.img-6.1.0-pretend.my-distro-bak" 2>/dev/null)"
	echo "BAKMODE=$(ls -l "$W/b/initrd.img-6.1.0-pretend.my-distro-bak" 2>/dev/null | cut -c1-10)"
	echo "NBAK=$(ls "$W/b" | grep -c my-distro-bak)"
	echo "ARGS=$(cat "$W/m/var/log/fake-update-initramfs" 2>/dev/null)"
	echo "ESP=$(cat "$W/m/var/log/esp" 2>/dev/null)"
	[ -e "$W/m/UPDATE-GRUB-RAN" ] && echo "GRUB=ran"
	rm -f "$W/m/var/log/fake-update-initramfs" "$W/m/var/log/esp" 2>/dev/null
	umount "$W/b" "$W/m"
}
setmode() { mount "${P}5" "$W/m" && { eval "$1"; } ; umount "$W/m"; }
left() {   # mounts and programs left over
	grep -c " $IMG_M" /proc/mounts
	for p in /proc/[0-9]*; do case "$(readlink "$p/root" 2>/dev/null)" in "$IMG_M"*) echo "RUNNING ${p#/proc/}" ;; esac; done
}
run() { : >"$W/my-install-convert.rebuilt"; img_rebuild "${P}5" "" </dev/null >"$W/out" 2>&1; echo $?; }

echo "== made again: update-initramfs -u -k all in the chroot"
rc=$(run); out=$(look)
echo "$out" | sed 's/^/    /'
[ "$rc" = 0 ] && grep -q "^${P}5 ok update-initramfs -u -k all: /boot/initrd.img-6.1.0-" "$W/my-install-convert.rebuilt" &&
	ok "it says made again (both files)" || bad "made again (rc $rc): $(cat "$W/my-install-convert.rebuilt")"
echo "$out" | grep -q -x "INITRD=rebuilt RESUME=/dev/sda5" && ok "... the initramfs is the new one" || bad "... the initramfs is the new one"
echo "$out" | grep -q -x "BAK=old RESUME=/dev/sda4" && echo "$out" | grep -q -x "BAKMODE=-rw-------" && echo "$out" | grep -q -x "NBAK=2" &&
	ok "... the old ones kept as FILE.my-distro-bak, mode 600" || bad "... the old ones kept"
echo "$out" | grep -q -x "ARGS=args: -u -k all" && ok "... called with -u -k all" || bad "... called with -u -k all"
echo "$out" | grep -q "GRUB=ran" && bad "... its update-grub did not run" || ok "... its update-grub did not run"
grep -q "my-install: update-grub is not run here" "$LOG" && ok "... (the stub said so in the log)" || bad "... the stub's message in the log"
echo "$out" | grep -q -x "ESP=ro" && ok "... its EFI partition was read-only" || bad "... its EFI partition was read-only"
[ "$(left)" = 0 ] && ok "... nothing left mounted or running" || bad "... left over: $(left)"
grep -q "^+ chroot $IMG_M update-initramfs -u -k all" "$LOG" && ok "... the log has the run" || bad "... the log has the run"

echo "== a second time: the copies are of what it replaces now"
rc=$(run); out=$(look)
echo "$out" | grep -q -x "BAK=rebuilt RESUME=/dev/sda5" || echo "$out" | grep -q -x "NBAK=0" &&
	ok "unchanged initramfs: the copy is dropped or is the current one" || bad "second run: $out"

echo "== the tool fails (exit 3): the old initramfs is put back"
setmode 'echo fail >"$W/m/etc/fake-mode"; mount "${P}6" "$W/b"; echo "old RESUME=/dev/sda4" >"$W/b/initrd.img-6.1.0-pretend"; rm -f "$W/b/"*.my-distro-bak; umount "$W/b"'
rc=$(run); out=$(look)
[ "$rc" != 0 ] && grep -q "fail: update-initramfs -u -k all did not work (exit code 3)" "$W/my-install-convert.rebuilt" &&
	ok "it says why" || bad "fails: $(cat "$W/my-install-convert.rebuilt")"
echo "$out" | grep -q -x "INITRD=old RESUME=/dev/sda4" && echo "$out" | grep -q -x "NBAK=0" &&
	ok "... the old one is back, no copies" || bad "... the old one is back: $out"
[ "$(left)" = 0 ] && ok "... nothing left mounted or running" || bad "... left over: $(left)"

echo "== the tool hangs: killed after IMG_TIMEOUT, the old initramfs put back"
setmode 'echo hang >"$W/m/etc/fake-mode"'
rc=$(run); out=$(look)
[ "$rc" != 0 ] && grep -q "fail: update-initramfs -u -k all did not work (exit code 137)" "$W/my-install-convert.rebuilt" &&
	ok "it says why (killed)" || bad "hangs: $(cat "$W/my-install-convert.rebuilt")"
echo "$out" | grep -q -x "INITRD=old RESUME=/dev/sda4" && ok "... the old one is back" || bad "... the old one is back: $out"
[ "$(left)" = 0 ] && ok "... nothing left mounted or running" || bad "... left over: $(left)"

echo "== no tool"
setmode 'mv "$W/m/usr/sbin/update-initramfs" "$W/m/usr/sbin/update-initramfs.off"'
rc=$(run)
grep -q "fail: it has no update-initramfs, mkinitcpio or dracut" "$W/my-install-convert.rebuilt" && ok "it says so" ||
	bad "no tool: $(cat "$W/my-install-convert.rebuilt")"
[ "$(left)" = 0 ] && ok "... nothing left mounted" || bad "... left over: $(left)"
setmode 'mv "$W/m/usr/sbin/update-initramfs.off" "$W/m/usr/sbin/update-initramfs"; echo ok >"$W/m/etc/fake-mode"'

echo "== its programs are for another processor (ARM64)"
setmode 'mv "$W/m/usr/bin/sh" "$W/m/usr/bin/sh.x"; printf "\177ELF\002\001\001\000\000\000\000\000\000\000\000\000\002\000\267\000" >"$W/m/usr/bin/sh"'
rc=$(run)
grep -q "fail: its programs are not for this kind of processor" "$W/my-install-convert.rebuilt" && ok "it says so" ||
	bad "ARM64: $(cat "$W/my-install-convert.rebuilt")"
setmode 'mv -f "$W/m/usr/bin/sh.x" "$W/m/usr/bin/sh"'

echo "== its / is encrypted (/dev/mapper/...): not touched"
setmode 'cp "$W/m/etc/fstab" "$W/fstab.keep"; sed -i "s#^/dev/sda5 #/dev/mapper/root #" "$W/m/etc/fstab"'
rc=$(run); out=$(look)
grep -q "fail: its / (/dev/mapper/root) is not ${P}5" "$W/my-install-convert.rebuilt" && echo "$out" | grep -q -x "ARGS=" &&
	ok "it says so, the tool did not run" || bad "encrypted: $(cat "$W/my-install-convert.rebuilt")"
echo "== its / by another number (a copy of a system's files)"
setmode 'sed -i "s#^/dev/mapper/root #/dev/sda7 #" "$W/m/etc/fstab"'
rc=$(run)
grep -q "fail: its / (/dev/sda7) is not ${P}5" "$W/my-install-convert.rebuilt" && ok "it says so" ||
	bad "elsewhere: $(cat "$W/my-install-convert.rebuilt")"
echo "== its /boot is not found"
setmode 'cp "$W/fstab.keep" "$W/m/etc/fstab"; sed -i "s#^LABEL=otherboot #LABEL=nosuchboot #" "$W/m/etc/fstab"'
rc=$(run)
grep -q "fail: its /boot (LABEL=nosuchboot) was not found" "$W/my-install-convert.rebuilt" && ok "it says so" ||
	bad "no /boot: $(cat "$W/my-install-convert.rebuilt")"
[ "$(left)" = 0 ] && ok "... nothing left mounted" || bad "... left over: $(left)"

echo
if [ "$FAILS" = 0 ]; then echo "== all passed"; else echo "== $FAILS failed; the end of the log:"; tail -40 "$LOG"; fi
[ "$FAILS" = 0 ]
