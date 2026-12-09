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
# (1.16.0) An initramfs kept only on the EFI partition (kernel-install's
# MACHINE-ID/VERSION/initrd, a unified kernel image in EFI/Linux): the EFI
# partition read-write for the run, those files (and the boot entry) copied
# first, another system's image left alone, bootctl switched off; when its
# tool fails, the old files back and the new ones taken away. And a second
# loop disk with a pretend Linux in LVM in LUKS (its / and /usr logical
# volumes, /boot plain, /var in a second LUKS volume opened with a key file
# from its crypttab): conv_check_luks asks for the passphrase (a wrong one
# first) and finds its crypttab, conv_fix changes it in there, img_rebuild
# opens it under its crypttab name and makes the initramfs again; no
# passphrase, or no crypttab entry for it with update-initramfs: not
# touched; nothing left open. That part needs cryptsetup and lvm (lvm2).
set -u
[ "$(id -u)" = 0 ] || { echo "needs root: sudo bash $0"; exit 2; }
HERE=$(cd "$(dirname "$0")" && pwd)
INSTALLER=$HERE/../desktop/overlay/usr/sbin/my-install
W=$(mktemp -d)
LOOP=""
FAILS=0
ok() { echo "PASS $1"; }
bad() { echo "FAIL $1"; FAILS=$((FAILS + 1)); }
LOOP2=""
cleanup() {
	grep -o " $W[^ ]*" /proc/mounts | sort -r | while read -r m; do umount -l "$m"; done
	if [ -n "$LOOP2" ]; then
		lvm vgchange -an pvg >/dev/null 2>&1
		for c in cryptlvm varcrypt t-lvm t-var my-install-check my-install-fix $(dmsetup ls 2>/dev/null | awk '$1 ~ /^luks-/ { print $1 }'); do
			[ -e "/dev/mapper/$c" ] && cryptsetup close "$c"
		done
		losetup -d "$LOOP2"
	fi
	[ -n "$LOOP" ] && losetup -d "$LOOP"
	rm -rf "$W"
}
trap cleanup EXIT

# my-install's functions, as they are (img_rebuild is a subshell function)
# (1.16.0: and the ones for LUKS and LVM volumes; their files and mount
# points in $W)
for f in conv_devprefix img_inroot img_elfok img_tool img_fstab img_dev img_same img_cryptname img_tokens img_files \
	img_watchdirs vol_label vol_human vol_pass vol_pass_set vol_luks_open vol_vg_on vol_vg_off vol_lvdev vol_open vol_close \
	conv_hasname conv_hdn conv_rewrite conv_what conv_scan conv_apply conv_isimg conv_imgnote dos_partuuid \
	conv_scan_dev conv_check_lvm conv_check_luks conv_fix img_rebuild_all img_note; do
	sed -n "/^$f() {/,/^}/p" "$INSTALLER" >>"$W/funcs.sh"
	grep -q "^$f() {" "$W/funcs.sh" || { echo "FAIL my-install has no function $f"; exit 1; }
done
sed -n '/^img_rebuild() (/,/^)/p' "$INSTALLER" >>"$W/funcs.sh"
grep -q "^img_rebuild() (" "$W/funcs.sh" || { echo "FAIL my-install has no img_rebuild"; exit 1; }
sed -i -e "s#/tmp/my-install-#$W/my-install-#g" -e "s#/mnt/conv-check#$W/conv-check#g" "$W/funcs.sh"
. "$W/funcs.sh"
LOG=$W/log
: >"$LOG"
IMG_M=$W/other-root
IMG_TIMEOUT=8
VOL_VGS=""; VOL_DEV=""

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
# MODE: ok, fail, hang; (1.16.0) esp, espfail: its initramfs, unified kernel
# image and boot entry on the EFI partition (kernel-install, dracut --uefi),
# a new kernel's image and entry added, bootctl update
cat >"$W/fake-update-initramfs" <<'EOF'
#!/bin/sh
echo "args: $*" >/var/log/fake-update-initramfs
read -r mode </etc/fake-mode
read -r r </etc/initramfs-tools/conf.d/resume
for f in /boot/initrd.img-*; do
	[ -f "$f" ] || continue
	case "$f" in *.my-distro-bak) continue ;; esac
	echo "rebuilt $r" >"$f"
done
/usr/sbin/update-grub
{ echo x >/boot/efi/written; } 2>/dev/null && echo rw >/var/log/esp || echo ro >/var/log/esp
for d in /dev/mapper/*; do echo "$d"; done >/var/log/fake-mapper
case "$mode" in
esp*)
	read -r mid </etc/machine-id
	for f in /boot/efi/$mid/*/initrd /boot/efi/EFI/Linux/$mid-*.efi; do
		[ -f "$f" ] && echo "rebuilt $r" >"$f"
	done
	for f in /boot/efi/loader/entries/$mid-*.conf; do
		[ -f "$f" ] && echo "options root=/dev/sda5 rebuilt" >"$f"
	done
	echo "new uki" >"/boot/efi/EFI/Linux/$mid-6.2.0-new.efi"
	echo "new entry" >"/boot/efi/loader/entries/$mid-6.2.0-new.conf"
	bootctl update
	;;
esac
case "$mode" in
fail|espfail) exit 3 ;;
hang) while :; do :; done ;;
esac
# a program left running (a hook's daemon): killed before the unmount
( while :; do :; done ) &
exit 0
EOF
cp "$W/fake-update-initramfs" "$R/usr/sbin/update-initramfs"
chmod 755 "$R/usr/sbin/update-initramfs"
printf '#!/bin/sh\necho ran >/BOOTCTL-RAN\n' >"$R/usr/bin/bootctl"
chmod 755 "$R/usr/bin/bootctl"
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

# --- (1.16.0) its initramfs only on its EFI partition -----------------------------
MID=0123456789abcdef0123456789abcdef
mkdir -p "$W/e" "$W/keep"
espfiles() {   # the EFI partition as before the run: kernel-install's and a UKI, another system's UKI
	mount "${P}1" "$W/e" || return 1
	rm -rf "$W/e/"*
	mkdir -p "$W/e/$MID/6.1.0-pretend" "$W/e/loader/entries" "$W/e/EFI/Linux" "$W/e/EFI/Microsoft/Boot"
	echo "old initrd" >"$W/e/$MID/6.1.0-pretend/initrd"
	echo "kernel" >"$W/e/$MID/6.1.0-pretend/linux"
	echo "options root=/dev/sda5 old" >"$W/e/loader/entries/$MID-6.1.0-pretend.conf"
	echo "old uki" >"$W/e/EFI/Linux/$MID-6.1.0-pretend.efi"
	echo "foreign uki" >"$W/e/EFI/Linux/otheros-5.0.efi"
	echo "windows" >"$W/e/EFI/Microsoft/Boot/bootmgfw.efi"
	umount "$W/e"
}
look_esp() {
	mount -o ro "${P}1" "$W/e" || { echo MOUNTFAIL=1; return; }
	echo "INITRD=$(cat "$W/e/$MID/6.1.0-pretend/initrd")"
	echo "INITRDBAK=$(cat "$W/e/$MID/6.1.0-pretend/initrd.my-distro-bak" 2>/dev/null)"
	echo "UKI=$(cat "$W/e/EFI/Linux/$MID-6.1.0-pretend.efi")"
	echo "UKIBAK=$(cat "$W/e/EFI/Linux/$MID-6.1.0-pretend.efi.my-distro-bak" 2>/dev/null)"
	echo "ENTRY=$(cat "$W/e/loader/entries/$MID-6.1.0-pretend.conf")"
	echo "ENTRYBAK=$(cat "$W/e/loader/entries/$MID-6.1.0-pretend.conf.my-distro-bak" 2>/dev/null)"
	echo "NEWUKI=$(cat "$W/e/EFI/Linux/$MID-6.2.0-new.efi" 2>/dev/null)"
	echo "NEWENTRY=$(cat "$W/e/loader/entries/$MID-6.2.0-new.conf" 2>/dev/null)"
	echo "FOREIGN=$(cat "$W/e/EFI/Linux/otheros-5.0.efi")"
	echo "NBAK=$(find "$W/e" -name '*.my-distro-bak' | wc -l)"
	echo "LINUXBAK=$([ -e "$W/e/$MID/6.1.0-pretend/linux.my-distro-bak" ] && echo yes || echo no)"
	umount "$W/e"
	mount "${P}5" "$W/m" || return
	echo "ESPW=$(cat "$W/m/var/log/esp" 2>/dev/null)"
	[ -e "$W/m/BOOTCTL-RAN" ] && echo "BOOTCTL=ran"
	rm -f "$W/m/var/log/esp" "$W/m/BOOTCTL-RAN"
	umount "$W/m"
}
echo "== (1.16.0) its initramfs and unified kernel image only on its EFI partition"
setmode 'cp "$W/fstab.keep" "$W/m/etc/fstab"; echo esp >"$W/m/etc/fake-mode"; echo "$MID" >"$W/m/etc/machine-id"
	mount "${P}6" "$W/b"; mv "$W/b/"initrd.img-* "$W/keep/"; umount "$W/b"'
espfiles
rc=$(run); out=$(look_esp)
echo "$out" | sed 's/^/    /'
[ "$rc" = 0 ] && grep -q "^${P}5 ok update-initramfs -u -k all:.* /boot/efi/$MID/6.1.0-pretend/initrd" "$W/my-install-convert.rebuilt" &&
	grep -q "^${P}5 ok .* /boot/efi/EFI/Linux/$MID-6.1.0-pretend.efi" "$W/my-install-convert.rebuilt" &&
	ok "it says made again (the initrd and the unified kernel image on the EFI partition)" ||
	bad "EFI partition (rc $rc): $(cat "$W/my-install-convert.rebuilt")"
echo "$out" | grep -q -x "ESPW=rw" && grep -q "^+ mount -o remount,rw $IMG_M/boot/efi" "$LOG" &&
	ok "... its EFI partition was read-write for the run" || bad "... its EFI partition was read-write"
echo "$out" | grep -q -x "INITRD=rebuilt RESUME=/dev/sda5" && echo "$out" | grep -q -x "UKI=rebuilt RESUME=/dev/sda5" &&
	ok "... the initrd and the image are the new ones" || bad "... the new ones"
echo "$out" | grep -q -x "INITRDBAK=old initrd" && echo "$out" | grep -q -x "UKIBAK=old uki" &&
	echo "$out" | grep -q -x "ENTRYBAK=options root=/dev/sda5 old" && echo "$out" | grep -q -x "NBAK=3" &&
	echo "$out" | grep -q -x "LINUXBAK=no" &&
	ok "... the old ones and the old boot entry kept as .my-distro-bak (not the unchanged kernel)" || bad "... the copies"
echo "$out" | grep -q -x "FOREIGN=foreign uki" && ok "... another system's image left alone" || bad "... another system's image"
echo "$out" | grep -q -x "NEWUKI=new uki" && ok "... the new kernel's image it added stays" || bad "... the new image stays"
echo "$out" | grep -q "BOOTCTL=ran" && bad "... its bootctl did not run" || ok "... its bootctl did not run"
[ "$(left)" = 0 ] && ok "... nothing left mounted or running" || bad "... left over: $(left)"

echo "== (1.16.0) the same, its tool fails: the old files back, the new ones taken away"
setmode 'echo espfail >"$W/m/etc/fake-mode"'
espfiles
rc=$(run); out=$(look_esp)
[ "$rc" != 0 ] && grep -q "fail: update-initramfs -u -k all did not work (exit code 3)" "$W/my-install-convert.rebuilt" &&
	ok "it says why" || bad "EFI partition, fails: $(cat "$W/my-install-convert.rebuilt")"
echo "$out" | grep -q -x "INITRD=old initrd" && echo "$out" | grep -q -x "UKI=old uki" &&
	echo "$out" | grep -q -x "ENTRY=options root=/dev/sda5 old" && echo "$out" | grep -q -x "NBAK=0" &&
	ok "... the old initrd, image and boot entry are back, no copies" || bad "... the old ones back: $out"
echo "$out" | grep -q -x "NEWUKI=" && echo "$out" | grep -q -x "NEWENTRY=" &&
	ok "... the image and entry it added are taken away" || bad "... the new ones taken away: $out"
[ "$(left)" = 0 ] && ok "... nothing left mounted or running" || bad "... left over: $(left)"
setmode 'echo ok >"$W/m/etc/fake-mode"; mount "${P}6" "$W/b"; mv "$W/keep/"* "$W/b/"; umount "$W/b"'

# --- (1.16.0) a pretend Linux in LVM in LUKS ---------------------------------------
if ! command -v cryptsetup >/dev/null || ! command -v lvm >/dev/null; then
	echo "SKIP the encrypted and LVM part: needs cryptsetup and lvm (packages cryptsetup-bin, lvm2)"
else
	# a second disk: 1 its /boot, 2 LUKS2 with LVM (pvg: root, usr), 3 LUKS1
	# for its /var (key file)
	truncate -s 220M "$W/disk2.img"
	sfdisk -q "$W/disk2.img" <<EOF >/dev/null
label: dos
label-id: 0x5eed0002
start=2048, size=64MiB, type=83
start=133120, size=112MiB, type=83
start=362496, size=24MiB, type=83
EOF
	LOOP2=$(losetup -f --show -P "$W/disk2.img") || { echo "FAIL losetup"; exit 1; }
	Q=${LOOP2}p
	for _ in 1 2 3 4 5; do [ -b "${Q}3" ] && break; sleep 1; done
	PASS2="pretend pass 2"
	head -c 64 /dev/urandom >"$W/var.key"
	mkfs.ext4 -q -F -L lboot "${Q}1" &&
		printf '%s' "$PASS2" | cryptsetup luksFormat --type luks2 --pbkdf pbkdf2 --pbkdf-force-iterations 1000 \
			--batch-mode --key-file=- "${Q}2" &&
		cryptsetup luksFormat --type luks1 --pbkdf-force-iterations 1000 --batch-mode "${Q}3" "$W/var.key" &&
		printf '%s' "$PASS2" | cryptsetup open --key-file=- "${Q}2" t-lvm &&
		cryptsetup open --key-file="$W/var.key" "${Q}3" t-var &&
		lvm pvcreate -q /dev/mapper/t-lvm >/dev/null && lvm vgcreate -q pvg /dev/mapper/t-lvm >/dev/null &&
		lvm lvcreate -q -y -Zn -Wn -L 40M -n root pvg >/dev/null && lvm lvcreate -q -y -Zn -Wn -L 40M -n usr pvg >/dev/null && dmsetup mknodes &&
		mkfs.ext4 -q -F /dev/mapper/pvg-root && mkfs.ext4 -q -F /dev/mapper/pvg-usr && mkfs.ext4 -q -F /dev/mapper/t-var ||
		{ echo "FAIL making the LUKS and LVM disk"; exit 1; }
	BOOTUUID=$(blkid -p -s UUID -o value "${Q}1")
	VARLUKS=$(cryptsetup luksUUID "${Q}3")
	R2=$W/m2
	mkdir -p "$R2" && mount /dev/mapper/pvg-root "$R2" && mkdir -p "$R2/usr" "$R2/var" "$R2/boot" &&
		mount /dev/mapper/pvg-usr "$R2/usr" && mount /dev/mapper/t-var "$R2/var" && mount "${Q}1" "$R2/boot" ||
		{ echo "FAIL mount"; exit 1; }
	mkdir -p "$R2/usr/bin" "$R2/usr/sbin" "$R2/etc/initramfs-tools/conf.d" "$R2/etc/keys" "$R2/proc" "$R2/sys" \
		"$R2/dev" "$R2/run" "$R2/tmp" "$R2/var/log" "$R2/root"
	ln -s usr/bin "$R2/bin"; ln -s usr/sbin "$R2/sbin"
	cp "$SH" "$R2/usr/bin/sh"
	for l in $(LD_TRACE_LOADED_OBJECTS=1 "$SH" 2>/dev/null | awk '{ for (i = 1; i <= NF; i++) if ($i ~ /^\//) print $i }'); do
		mkdir -p "$R2$(dirname "$l")"; cp -L "$l" "$R2$l"
	done
	cp "$W/fake-update-initramfs" "$R2/usr/sbin/update-initramfs"; chmod 755 "$R2/usr/sbin/update-initramfs"
	echo ok >"$R2/etc/fake-mode"
	echo RESUME=/dev/mapper/pvg-swap >"$R2/etc/initramfs-tools/conf.d/resume"
	(umask 077; cp "$W/var.key" "$R2/etc/keys/var.key")
	cat >"$R2/etc/fstab" <<EOF
/dev/mapper/pvg-root / ext4 errors=remount-ro 0 1
/dev/pvg/usr /usr ext4 defaults 0 2
UUID=$BOOTUUID /boot ext4 defaults 0 2
/dev/mapper/varcrypt /var ext4 defaults 0 2
EOF
	cat >"$R2/etc/crypttab" <<EOF
cryptlvm PARTUUID=5eed0002-02 none luks,discard
varcrypt UUID=$VARLUKS /etc/keys/var.key luks
EOF
	echo "old initrd" >"$R2/boot/initrd.img-6.1.0-pretend"
	umount "$R2/boot" "$R2/var" "$R2/usr" "$R2"
	cryptsetup close t-var; lvm vgchange -q -an pvg >/dev/null; cryptsetup close t-lvm

	inside2() {   # inside2 'COMMANDS': with its volumes open and mounted at $R2 (root, /var, /boot)
		printf '%s' "$PASS2" | cryptsetup open --key-file=- "${Q}2" t-lvm && lvm vgchange -q -ay pvg >/dev/null && dmsetup mknodes &&
			cryptsetup open --key-file="$W/var.key" "${Q}3" t-var &&
			mount /dev/mapper/pvg-root "$R2" && mount /dev/mapper/t-var "$R2/var" && mount "${Q}1" "$R2/boot" &&
			{ eval "$1"; }
		umount "$R2/boot" "$R2/var" "$R2" 2>/dev/null
		cryptsetup close t-var 2>/dev/null; lvm vgchange -q -an pvg >/dev/null 2>&1; cryptsetup close t-lvm 2>/dev/null
	}
	left2() {   # what is left open of it
		dmsetup ls 2>/dev/null | awk '$1 ~ /^(cryptlvm|varcrypt|luks-|pvg-|my-install-)/ { print $1 }' | tr '\n' ' '
		grep -c " $W/conv-check\| $IMG_M" /proc/mounts
	}
	nopass() { for v in $(set | sed -n 's/^\(OTHER_PASS_[A-Za-z0-9]*\)=.*/\1/p'); do unset "$v"; done; }

	echo "== (1.16.0) conv_check_luks: the passphrase asked for (a wrong one first), its crypttab found in LVM in LUKS"
	P=$Q
	DUMP=$(sfdisk -d "$LOOP2")
	CONV_N=2; CONV_UUIDS=""; CONV_ONEDISK=0
	_old=$(dos_partuuid 2)
	mkdir -p "$W/conv-check"
	: >"$W/my-install-convert.refs"
	nopass
	# (not in a pipe: the passphrase it keeps has to stay in this shell)
	printf 'wrong one\n%s\n' "$PASS2" >"$W/answers"
	conv_check_luks 2 <"$W/answers" >"$W/out" 2>&1
	sed 's/^/    /' "$W/out"
	grep -q "${Q}2 is encrypted (LUKS)" "$W/out" && grep -q "That passphrase does not open ${Q}2" "$W/out" &&
		ok "it asks, says when the passphrase does not open it" || bad "the passphrase question: $(cat "$W/out")"
	grep -q "^fix 2:luks:pvg/root ext4 partuuid - - /etc/crypttab PARTUUID 5eed0002-02 -> 5eed0002-05" "$W/my-install-convert.refs" &&
		ok "... its crypttab (in LV pvg/root in the LUKS volume) names the partition by PARTUUID" ||
		bad "... refs: $(cat "$W/my-install-convert.refs")"
	[ "$(left2)" = " 0" ] || [ "$(left2)" = "0" ] && ok "... closed again" || bad "... left open: $(left2)"
	printf '\n' | conv_check_luks 3 >"$W/out" 2>&1
	grep -q "Skipped: ${Q}3 is not looked at" "$W/out" && ok "Enter skips a LUKS volume" || bad "skip: $(cat "$W/out")"

	echo "== (1.16.0) conv_fix in it, then img_rebuild_all: opened under its crypttab name, /var with its key file"
	CONV_FIX=$(grep '^fix ' "$W/my-install-convert.refs")
	CONV_N=99    # (the partition keeps its number here; the change itself is t_mbr_convert's)
	conv_fix >"$W/out" 2>&1
	sed 's/^/    /' "$W/out"
	grep -q "^${Q}2:luks:pvg/root: /etc/crypttab$" "$W/my-install-convert.initramfs" &&
		grep -q "^${Q}2 (encrypted, LVM pvg/root): /etc/crypttab" "$W/my-install-convert.changed" &&
		ok "conv_fix changed it in there and lists it for img_rebuild" ||
		bad "conv_fix: $(cat "$W/my-install-convert.initramfs" "$W/my-install-convert.changed")"
	: >"$LOG"
	img_rebuild_all >"$W/out" 2>&1
	img_note | vol_human >>"$W/out"
	sed 's/^/    /' "$W/out"
	grep -q "^${Q}2:luks:pvg/root ok update-initramfs -u -k all: /boot/initrd.img-6.1.0-pretend" "$W/my-install-convert.rebuilt" &&
		ok "its initramfs was made again" || bad "LUKS+LVM: $(cat "$W/my-install-convert.rebuilt")"
	grep -q "the other system on ${Q}2 (encrypted, LVM pvg/root) was made again" "$W/out" &&
		ok "... the end's note names it" || bad "... the note"
	grep -q "^+ dmsetup rename luks-.* cryptlvm" "$LOG" && ok "... its LUKS volume got its crypttab name" || bad "... the rename"
	out=$(inside2 'echo "INITRD=$(cat "$R2/boot/initrd.img-6.1.0-pretend")"; echo "MAPPER=$(tr "\n" " " <"$R2/var/log/fake-mapper")"
		echo "BAK=$(cat "$R2/boot/initrd.img-6.1.0-pretend.my-distro-bak" 2>/dev/null)"; rm -f "$R2/var/log/fake-mapper"')
	echo "$out" | sed 's/^/    /'
	echo "$out" | grep -q -x "INITRD=rebuilt RESUME=/dev/mapper/pvg-swap" && echo "$out" | grep -q -x "BAK=old initrd" &&
		ok "... the new initramfs, the old one kept" || bad "... the initramfs: $out"
	echo "$out" | grep -q "MAPPER=.*/dev/mapper/cryptlvm " && echo "$out" | grep -q "MAPPER=.*/dev/mapper/varcrypt " &&
		ok "... its tool saw cryptlvm and varcrypt (its /var, opened with the key file, held its log)" || bad "... the names: $out"
	[ "$(left2)" = " 0" ] || [ "$(left2)" = "0" ] && ok "... nothing left open or mounted" || bad "... left open: $(left2)"

	run2() { : >"$W/my-install-convert.rebuilt"; img_rebuild "${Q}2:luks:pvg/root" "" </dev/null >"$W/out" 2>&1; echo $?; }
	echo "== (1.16.0) no passphrase for it: not touched"
	nopass
	rc=$(run2)
	[ "$rc" != 0 ] && grep -q "fail: its encrypted volume could not be opened" "$W/my-install-convert.rebuilt" &&
		ok "it says so" || bad "no passphrase: $(cat "$W/my-install-convert.rebuilt")"
	[ "$(left2)" = " 0" ] || [ "$(left2)" = "0" ] && ok "... nothing left open" || bad "... left open: $(left2)"

	echo "== (1.16.0) its crypttab does not name it, update-initramfs: not touched"
	vol_pass_set "${Q}2" "$PASS2"
	inside2 'sed -i "/^cryptlvm /d" "$R2/etc/crypttab"; echo old >"$R2/boot/initrd.img-6.1.0-pretend"; rm -f "$R2/boot/"*.my-distro-bak'
	rc=$(run2)
	[ "$rc" != 0 ] && grep -q "fail: its crypttab does not name its encrypted volume ${Q}2" "$W/my-install-convert.rebuilt" &&
		ok "it says so" || bad "no crypttab entry: $(cat "$W/my-install-convert.rebuilt")"
	out=$(inside2 'echo "INITRD=$(cat "$R2/boot/initrd.img-6.1.0-pretend")"')
	echo "$out" | grep -q -x "INITRD=old" && ok "... the initramfs as it was" || bad "... the initramfs: $out"
	[ "$(left2)" = " 0" ] || [ "$(left2)" = "0" ] && ok "... nothing left open" || bad "... left open: $(left2)"
	P=${LOOP}p
fi

echo
if [ "$FAILS" = 0 ]; then echo "== all passed"; else echo "== $FAILS failed; the end of the log:"; tail -40 "$LOG"; fi
[ "$FAILS" = 0 ]
