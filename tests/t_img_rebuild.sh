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
# (1.19.0) A pretend Linux on a RAID1 and one in LVM in LUKS on a RAID1 (two
# loop disks): looked at without a byte written to the disks, changed, their
# initramfs made again, the arrays stopped; a disk missing: not touched.
# LUKS volumes with their key on a USB stick (a third loop device: not there
# at first, plugged in, mounted already), on a device itself, with Debian's
# passdev and decrypt_keyctl, any other keyscript refused; a key from a TPM
# (a stand-in for luks-token, which t_luks_token.sh tests).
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
LOOP3=""
cleanup() {
	grep -o " $W[^ ]*" /proc/mounts | sort -r | while read -r m; do umount -l "$m"; done
	if [ -n "$LOOP2" ]; then
		lvm vgchange -an pvg >/dev/null 2>&1
		for c in cryptlvm varcrypt t-lvm t-var my-install-fix $(dmsetup ls 2>/dev/null | awk '$1 ~ /^(luks-|my-install-check)/ { print $1 }'); do
			[ -e "/dev/mapper/$c" ] && cryptsetup close "$c"
		done
		losetup -d "$LOOP2"
	fi
	if [ -n "$LOOP3" ]; then
		lvm vgchange -an mvg >/dev/null 2>&1
		for c in t3-a t3-b ca cb my-install-fix $(dmsetup ls 2>/dev/null | awk '$1 ~ /^(luks-|my-install-check)/ { print $1 }'); do
			[ -e "/dev/mapper/$c" ] && cryptsetup close "$c"
		done
		losetup -d "$LOOP3"
	fi
	if [ -e "$W/disk4.img" ]; then
		lvm vgchange -an rvg >/dev/null 2>&1
		for c in rcrypt t4-l $(dmsetup ls 2>/dev/null | awk '$1 ~ /^(luks-|my-install-check)/ { print $1 }'); do
			[ -e "/dev/mapper/$c" ] && cryptsetup close "$c"
		done
		stop4
		for i in disk4 disk5 stick fat; do
			for l in $(losetup -j "$W/$i.img" | cut -d: -f1); do losetup -d "$l"; done
		done
	fi
	for l in $(losetup -j "$W/md1.img" | cut -d: -f1) $(losetup -j "$W/md2.img" | cut -d: -f1); do losetup -d "$l"; done
	[ -n "$LOOP" ] && losetup -d "$LOOP"
	rm -rf "$W"
}
stop4() {   # the arrays of this test's disks, whatever still runs
	for m in /sys/block/md*; do
		[ -e "$m/md" ] || continue
		for h in "$m"/slaves/*; do
			case "$(cat "/sys/class/block/$(basename "$h" | sed 's/p[0-9]*$//')/loop/backing_file" 2>/dev/null)" in
			"$W"/*) "$MDBIN/mdadm" --stop "/dev/${m##*/}" >/dev/null 2>&1; break ;;
			esac
		done
	done
}
trap cleanup EXIT

# my-install's functions, as they are (img_rebuild is a subshell function)
# (1.16.0: and the ones for LUKS and LVM volumes; their files and mount
# points in $W)
for f in conv_devprefix img_inroot img_elfok img_tool img_fstab img_dev img_same img_cryptname img_tokens img_files \
	img_watchdirs vol_label vol_human vol_pass vol_pass_set vol_luks_open vol_vg_on vol_vg_off vol_lvdev vol_open vol_close \
	conv_hasname conv_hdn conv_rewrite conv_what conv_scan conv_apply conv_isimg conv_imgnote dos_partuuid \
	conv_scan_dev conv_fix img_rebuild_all img_note \
	bak_name conv_rootdev conv_pre_crypt conv_pre_luks conv_pre_lvm conv_pre_onedisk conv_files vol_key vol_haskey \
	vol_key_set vol_vgluks vol_luksdev conv_keys conv_key_read conv_luks_tokens conv_ask_luks conv_unlock_known \
	conv_scan_vgs conv_check_lvm_vg conv_check_others \
	conv_pre_md md_list md_conf md_canon md_running md_dev md_desc md_start md_can md_all md_why md_off vol_base img_mddev \
	conv_key_try conv_key_bytes conv_key_dev conv_keywait conv_keywait_try conv_keyctl conv_tpm conv_fido conv_token_try; do
	sed -n "/^$f() {/,/^}/p" "$INSTALLER" >>"$W/funcs.sh"
	grep -q "^$f() {" "$W/funcs.sh" || { echo "FAIL my-install has no function $f"; exit 1; }
done
sed -n '/^img_rebuild() (/,/^)/p' "$INSTALLER" >>"$W/funcs.sh"
grep -q "^img_rebuild() (" "$W/funcs.sh" || { echo "FAIL my-install has no img_rebuild"; exit 1; }
grep -E '^(CONV_NAMERE|CONV_GRUBCFGS)=' "$INSTALLER" >>"$W/funcs.sh"
sed -i -e "s#/tmp/my-install-#$W/my-install-#g" -e "s#/mnt/conv-check#$W/conv-check#g" -e "s#/mnt/conv-key#$W/conv-key#g" "$W/funcs.sh"
. "$W/funcs.sh"
LOG=$W/log
: >"$LOG"
IMG_M=$W/other-root
IMG_TIMEOUT=8
VOL_MDS=""; MD_DEV=""; MD_WHY=""; LUKS_TOKEN=$W/none; CONV_LOCKED=""; CONV_OPENED=""; CONV_KEYCTL=""
VOL_VGS=""; VOL_DEV=""; VOL_VGMAP=""; VOL_XCRYPTS=""; NAME=""; CONV_ONEDISK=0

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
	case "$f" in *.my-distro-bak|*.my-distro-bak.*) continue ;; esac
	echo "rebuilt $r" >"$f"
done
/usr/sbin/update-grub
{ echo x >/boot/efi/written; } 2>/dev/null && echo rw >/var/log/esp || echo ro >/var/log/esp
for d in /dev/mapper/*; do echo "$d"; done >/var/log/fake-mapper
for d in /dev/md[0-9]* /dev/md/*; do echo "$d"; done >/var/log/fake-md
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

echo "== a second time (1.17.0): the first installation's copies stay, this one's unchanged ones are dropped"
rc=$(run); out=$(look)
echo "$out" | grep -q -x "BAK=old RESUME=/dev/sda4" && echo "$out" | grep -q -x "NBAK=2" &&
	ok "unchanged initramfs: the oldest copy stays, no new one" || bad "second run: $out"
echo "== (1.17.0) a third time with a change: the oldest copy stays, this one's is .my-distro-bak.2"
setmode 'mount "${P}6" "$W/b"; echo "between" >"$W/b/initrd.img-6.1.0-pretend"; umount "$W/b"'
rc=$(run); out=$(look)
mount -o ro "${P}6" "$W/b"
[ "$rc" = 0 ] && [ "$(cat "$W/b/initrd.img-6.1.0-pretend.my-distro-bak")" = "old RESUME=/dev/sda4" ] &&
	[ "$(cat "$W/b/initrd.img-6.1.0-pretend.my-distro-bak.2")" = between ] &&
	ok "... the oldest kept, the copy of this run numbered" || bad "numbered copy (rc $rc): $(ls "$W/b")"
umount "$W/b"
grep -q "initrd.img-6.1.0-pretend (this copy: /boot/initrd.img-6.1.0-pretend.my-distro-bak.2, the older one stays)" "$W/my-install-convert.rebuilt" &&
	ok "... the end's list says so" || bad "... the end's list: $(cat "$W/my-install-convert.rebuilt")"
setmode 'mount "${P}6" "$W/b"; rm -f "$W/b/"*.my-distro-bak.*; umount "$W/b"'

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

echo "== (1.17.0) its /usr is on the network (NFS): it says so"
setmode 'cp "$W/fstab.keep" "$W/m/etc/fstab"; echo "srv:/export/usr /usr nfs defaults 0 0" >>"$W/m/etc/fstab"'
rc=$(run)
grep -q "fail: its /usr (srv:/export/usr) is on the network (nfs): my-install gives that system no network here" "$W/my-install-convert.rebuilt" &&
	ok "it says so" || bad "network /usr: $(cat "$W/my-install-convert.rebuilt")"
setmode 'cp "$W/fstab.keep" "$W/m/etc/fstab"'

# --- (1.17.0) its /usr on a software RAID1 (two other loop devices) -------------
MDBIN=""
for d in ${MDADM_DIR:-} /usr/sbin /sbin; do [ -x "$d/mdadm" ] && { MDBIN=$d; break; }; done
if [ -z "$MDBIN" ] || [ ! -e /proc/mdstat ]; then
	echo "SKIP the software RAID part: needs mdadm (MDADM_DIR=dir with it) and the md driver"
else
	MD1=$(losetup -f --show "$(truncate -s 64M "$W/md1.img"; echo "$W/md1.img")")
	MD2=$(losetup -f --show "$(truncate -s 64M "$W/md2.img"; echo "$W/md2.img")")
	"$MDBIN/mdadm" --create /dev/md/e-imgtest --run --quiet --metadata=1.2 --level=1 --raid-devices=2 "$MD1" "$MD2" 2>/dev/null &&
		mkfs.ext4 -q -F /dev/md/e-imgtest && mkdir -p "$W/u" && mount /dev/md/e-imgtest "$W/u" && mount "${P}5" "$W/m" &&
		cp -a "$W/m/usr/." "$W/u/" && umount "$W/u" ||
		{ echo "FAIL making the RAID"; exit 1; }
	USRUUID=$(blkid -p -s UUID -o value /dev/md/e-imgtest)
	MDUUID=$("$MDBIN/mdadm" --detail --scan | sed -n 's/.*UUID=\([0-9a-f:]*\).*/\1/p' | head -n 1)
	mkdir -p "$W/m/etc/mdadm"
	echo "ARRAY /dev/md/0 metadata=1.2 UUID=$MDUUID" >"$W/m/etc/mdadm/mdadm.conf"
	echo "UUID=$USRUUID /usr ext4 defaults 0 2" >>"$W/m/etc/fstab"
	umount "$W/m"
	"$MDBIN/mdadm" --stop /dev/md/e-imgtest >/dev/null 2>&1
	rm -f /dev/md/e-imgtest   # (where no udev takes the link away)
	mdleft() { grep -c '^md' /proc/mdstat; }
	echo "== (1.17.0) its /usr on a RAID1 named in its mdadm.conf: put together (all its disks there), stopped again"
	PATH_KEEP=$PATH; PATH=$MDBIN:$PATH
	rc=$(run)
	[ "$rc" = 0 ] && grep -q "^${P}5 ok " "$W/my-install-convert.rebuilt" &&
		grep -q "^+ mdadm --assemble /dev/md/e-imgtest --uuid=$MDUUID (all 2 disks there)" "$LOG" &&
		ok "made again with its /usr from the RAID" || bad "RAID /usr (rc $rc): $(cat "$W/my-install-convert.rebuilt"); $(grep -i md "$LOG" | tail -5)"
	[ "$(mdleft)" = 0 ] && [ "$(left)" = 0 ] && ok "... the RAID stopped, nothing left mounted" || bad "... left: $(cat /proc/mdstat) $(left)"
	echo "== (1.17.0) one of its disks missing: not put together, it says why"
	losetup -d "$MD2"
	rc=$(run)
	grep -q "fail: its /usr (UUID=$USRUUID) was not found (it may be on a software RAID: not all disks of its software RAID $MDUUID are here, so it is not put together)" \
		"$W/my-install-convert.rebuilt" && ok "it says so" || bad "degraded: $(cat "$W/my-install-convert.rebuilt")"
	[ "$(mdleft)" = 0 ] && ok "... nothing started" || { bad "... started: $(cat /proc/mdstat)"; "$MDBIN/mdadm" --stop --scan; }
	MD2=$(losetup -f --show "$W/md2.img")
	PATH=$PATH_KEEP
	if ! command -v mdadm >/dev/null; then
		echo "== (1.17.0) no mdadm here: it says so"
		rc=$(run)
		grep -q "it may be on a software RAID: this live system can't put a software RAID (mdadm) together" "$W/my-install-convert.rebuilt" &&
			ok "it says so" || bad "no mdadm: $(cat "$W/my-install-convert.rebuilt")"
	fi
	losetup -d "$MD1" "$MD2"
	setmode 'cp "$W/fstab.keep" "$W/m/etc/fstab"; rm -rf "$W/m/etc/mdadm"'
fi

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

echo "== (1.17.0) copies of its initramfs on its EFI partition (kernelstub, sdbootutil): the new one copied there"
setmode 'echo "ID=pretendos" >"$W/m/etc/os-release"; printf "#!/bin/sh\necho ran >/KERNELSTUB-RAN\n" >"$W/m/usr/bin/kernelstub"
	chmod 755 "$W/m/usr/bin/kernelstub"; mount "${P}6" "$W/b"; rm -f "$W/b/"*.my-distro-bak*; echo "old RESUME=/dev/sda4" >"$W/b/initrd.img-6.1.0-pretend"
	cat "$W/b/initrd.img-6.1.0-pretend" >"$W/pre"; umount "$W/b"'
mount "${P}1" "$W/e" && rm -rf "$W/e/"* && mkdir -p "$W/e/EFI/Pop_OS-1234" "$W/e/pretendos/6.1.0" &&
	cp "$W/pre" "$W/e/EFI/Pop_OS-1234/initrd.img" && echo "made by sdbootutil" >"$W/e/pretendos/6.1.0/initrd-abc" && umount "$W/e"
rc=$(run)
mount -o ro "${P}1" "$W/e"
[ "$rc" = 0 ] && [ "$(cat "$W/e/EFI/Pop_OS-1234/initrd.img")" = "rebuilt RESUME=/dev/sda5" ] &&
	cmp -s "$W/pre" "$W/e/EFI/Pop_OS-1234/initrd.img.my-distro-bak" &&
	ok "the copy on the EFI partition is the new one, the old one kept" || bad "EFI copy (rc $rc): $(cat "$W/e/EFI/Pop_OS-1234/initrd.img"); $(cat "$W/my-install-convert.rebuilt")"
[ "$(cat "$W/e/pretendos/6.1.0/initrd-abc")" = "made by sdbootutil" ] &&
	grep -q "^${P}5 stale: /boot/efi/pretendos/6.1.0/initrd-abc" "$W/my-install-convert.rebuilt" &&
	ok "... one that is no copy stays and is named" || bad "... the stale one: $(cat "$W/my-install-convert.rebuilt")"
umount "$W/e"
: >"$W/my-install-convert.initramfs"
img_note >"$W/out"
grep -q "Not changed on the EFI partition of the other system on ${P}5" "$W/out" && ok "... the end's note says so" || bad "... the note: $(cat "$W/out")"
mount "${P}5" "$W/m"; [ -e "$W/m/KERNELSTUB-RAN" ] && bad "... its kernelstub did not run" || ok "... its kernelstub did not run"
rm -f "$W/m/KERNELSTUB-RAN" "$W/m/usr/bin/kernelstub" "$W/m/etc/os-release"; umount "$W/m"
[ "$(left)" = 0 ] && ok "... nothing left mounted or running" || bad "... left over: $(left)"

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
	nopass() { for v in $(set | sed -n 's/^\(OTHER_\(PASS\|KEY\)_[A-Za-z0-9]*\)=.*/\1/p'); do unset "$v"; done; }   # (1.17.0: and key files)

	echo "== (1.16.0) conv_check_others: the passphrase asked for (a wrong one first), its crypttab found in LVM in LUKS;"
	echo "   (1.17.0) its /var's LUKS volume opened with the key file named in its crypttab, not asked for"
	P=$Q
	DUMP=$(sfdisk -d "$LOOP2")
	CONV_N=2
	nopass
	# (not in a pipe: the passphrase it keeps has to stay in this shell)
	printf 'wrong one\n%s\n' "$PASS2" >"$W/answers"
	conv_check_others <"$W/answers" >"$W/out" 2>&1
	sed 's/^/    /' "$W/out"
	grep -q "${Q}2 is encrypted (LUKS)" "$W/out" && grep -q "That passphrase does not open ${Q}2" "$W/out" &&
		ok "it asks, says when the passphrase does not open it" || bad "the passphrase question: $(cat "$W/out")"
	grep -q "(${Q}3 opens with the key file /etc/keys/var.key of the system on ${Q}2 (encrypted, LVM pvg/root)" "$W/out" &&
		! grep -q "${Q}3 is encrypted" "$W/out" &&
		ok "... ${Q}3 opened with the key file from its crypttab, no question for it" || bad "... the key file: $(cat "$W/out")"
	grep -q "^fix 2:luks:pvg/root ext4 partuuid - - /etc/crypttab PARTUUID 5eed0002-02 -> 5eed0002-05" "$W/my-install-convert.refs" &&
		ok "... its crypttab (in LV pvg/root in the LUKS volume) names the partition by PARTUUID" ||
		bad "... refs: $(cat "$W/my-install-convert.refs")"
	[ "$(left2)" = " 0" ] || [ "$(left2)" = "0" ] && ok "... closed again" || bad "... left open: $(left2)"
	printf '\n' | conv_ask_luks 3 >"$W/out" 2>&1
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

	echo "== (1.17.0) device names in it: its crypttab opens cryptlvm from /dev/sda2, its LVM backup says pvg is on cryptlvm"
	inside2 'sed -i "/^cryptlvm /d" "$R2/etc/crypttab"; echo "cryptlvm /dev/sda2 none luks,discard" >>"$R2/etc/crypttab"; echo pretend2 >"$R2/etc/hostname"
		mkdir -p "$R2/etc/lvm/backup"; lvm vgcfgbackup -q -f "$R2/etc/lvm/backup/pvg" pvg >/dev/null 2>&1
		sed -i -e "s#device = \"[^\"]*\"#device = \"/dev/mapper/cryptlvm\"#" -e "s#^creation_host = \"[^\"]*\"#creation_host = \"pretend2\"#" "$R2/etc/lvm/backup/pvg"'
	CONV_N=2; nopass
	printf '%s\n' "$PASS2" >"$W/answers"
	conv_check_others <"$W/answers" >"$W/out" 2>&1
	grep -q "^fix 2:luks:pvg/root ext4 - /dev/sda - /etc/crypttab /dev/sda2 -> /dev/sda5" "$W/my-install-convert.refs" &&
		ok "crypttab's /dev/sda2 is changed (shown to be this disk)" || bad "LVM device names: $(cat "$W/my-install-convert.refs")"
	inside2 'sed -i "s#^creation_host = \"pretend2\"#creation_host = \"elsewhere\"#" "$R2/etc/lvm/backup/pvg"'
	nopass; conv_check_others <"$W/answers" >"$W/out" 2>&1
	grep -q "^name 2:luks:pvg/root ext4 /etc/crypttab" "$W/my-install-convert.refs" && ! grep -q "^fix " "$W/my-install-convert.refs" &&
		ok "... not when the LVM backup was written elsewhere (another host): only warned" || bad "... other host: $(cat "$W/my-install-convert.refs")"
	[ "$(left2)" = " 0" ] || [ "$(left2)" = "0" ] && ok "... closed again" || bad "... left open: $(left2)"

	echo "== (1.17.0) its /var's key file on its /boot (a partition of its own)"
	inside2 'mkdir -p "$R2/boot/keys"; mv "$R2/etc/keys/var.key" "$R2/boot/keys/var.key"
		sed -i "s#/etc/keys/var.key#/boot/keys/var.key#" "$R2/etc/crypttab"'
	nopass; conv_check_others <"$W/answers" >"$W/out" 2>&1
	grep -q "(${Q}3 opens with the key file /boot/keys/var.key of the system on ${Q}2" "$W/out" && ! grep -q "${Q}3 is encrypted" "$W/out" &&
		ok "found there, ${Q}3 opened with it" || bad "key on /boot: $(cat "$W/out"); $(grep -i key "$LOG" | tail -3)"
	echo "== (1.17.0) its key file given by rd.luks.key=UUID=FILE:DEVICE on its kernel command line"
	inside2 'sed -i "s#^varcrypt .*#varcrypt UUID=$VARLUKS none luks#" "$R2/etc/crypttab"; mkdir -p "$R2/etc/kernel"
		echo "root=/dev/mapper/pvg-root rd.luks.key=$VARLUKS=/keys/var.key:UUID=$BOOTUUID quiet" >"$R2/etc/kernel/cmdline"'
	nopass; conv_check_others <"$W/answers" >"$W/out" 2>&1
	grep -q "(${Q}3 opens with the key file /keys/var.key:UUID=$BOOTUUID of the system" "$W/out" &&
		ok "${Q}3 opened with it" || bad "rd.luks.key: $(cat "$W/out")"
	[ "$(left2)" = " 0" ] || [ "$(left2)" = "0" ] && ok "... closed again" || bad "... left open: $(left2)"

	# --- (1.17.0) a third disk: a volume group over two LUKS volumes; TPM-only volumes
	truncate -s 200M "$W/disk3.img"
	sfdisk -q "$W/disk3.img" <<EOF >/dev/null
label: dos
label-id: 0x5eed0003
start=2048, size=56MiB, type=83
start=116736, size=56MiB, type=83
start=231424, size=20MiB, type=83
start=272384, size=20MiB, type=83
EOF
	LOOP3=$(losetup -f --show -P "$W/disk3.img") || { echo "FAIL losetup"; exit 1; }
	D=${LOOP3}p
	for _ in 1 2 3 4 5; do [ -b "${D}4" ] && break; sleep 1; done
	PA="pass of a"; PB="pass of b"
	lf() { printf '%s' "$1" | cryptsetup luksFormat --type luks2 --pbkdf pbkdf2 --pbkdf-force-iterations 1000 --batch-mode --key-file=- "$2"; }
	lf "$PA" "${D}1" && lf "$PB" "${D}2" && lf "tpm only" "${D}3" && lf "pass of d" "${D}4" &&
		printf 'other key' >"$W/k2" && printf '%s' "pass of d" | cryptsetup luksAddKey --pbkdf pbkdf2 --pbkdf-force-iterations 1000 \
			--key-file=- "${D}4" "$W/k2" &&
		echo '{"type":"systemd-tpm2","keyslots":["0"],"tpm2-pcrs":[7]}' | cryptsetup token import --json-file - "${D}3" &&
		echo '{"type":"systemd-tpm2","keyslots":["1"],"tpm2-pcrs":[7]}' | cryptsetup token import --json-file - "${D}4" &&
		printf '%s' "$PA" | cryptsetup open --key-file=- "${D}1" t3-a && printf '%s' "$PB" | cryptsetup open --key-file=- "${D}2" t3-b &&
		lvm pvcreate -q /dev/mapper/t3-a /dev/mapper/t3-b >/dev/null && lvm vgcreate -q mvg /dev/mapper/t3-a /dev/mapper/t3-b >/dev/null &&
		lvm lvcreate -q -y -Zn -Wn -l 100%FREE -n root mvg >/dev/null && dmsetup mknodes && mkfs.ext4 -q -F /dev/mapper/mvg-root ||
		{ echo "FAIL making disk 3"; exit 1; }
	[ "$(lvm lvs --noheadings -o devices mvg/root | tr ',' '\n' | grep -c t3-)" = 2 ] && ok "(its root LV is on both LUKS volumes)" || bad "(the LV is not spread)"
	R3=$W/m3; mkdir -p "$R3" && mount /dev/mapper/mvg-root "$R3" || { echo "FAIL mount"; exit 1; }
	mkdir -p "$R3/usr/bin" "$R3/usr/sbin" "$R3/etc/initramfs-tools/conf.d" "$R3/boot" "$R3/proc" "$R3/sys" "$R3/dev" "$R3/run" "$R3/tmp" "$R3/var/log"
	ln -s usr/bin "$R3/bin"; ln -s usr/sbin "$R3/sbin"
	cp "$SH" "$R3/usr/bin/sh"
	for l in $(LD_TRACE_LOADED_OBJECTS=1 "$SH" 2>/dev/null | awk '{ for (i = 1; i <= NF; i++) if ($i ~ /^\//) print $i }'); do
		mkdir -p "$R3$(dirname "$l")"; cp -L "$l" "$R3$l"
	done
	cp "$W/fake-update-initramfs" "$R3/usr/sbin/update-initramfs"; chmod 755 "$R3/usr/sbin/update-initramfs"
	echo ok >"$R3/etc/fake-mode"; echo RESUME=PARTUUID=5eed0003-02 >"$R3/etc/initramfs-tools/conf.d/resume"
	echo "/dev/mapper/mvg-root / ext4 defaults 0 1" >"$R3/etc/fstab"
	printf 'ca PARTUUID=5eed0003-01 none luks\ncb UUID=%s none luks\n' "$(cryptsetup luksUUID "${D}2")" >"$R3/etc/crypttab"
	echo "old initrd" >"$R3/boot/initrd.img-6.1.0-pretend"
	umount "$R3"; lvm vgchange -q -an mvg >/dev/null; cryptsetup close t3-a; cryptsetup close t3-b
	left3() { dmsetup ls 2>/dev/null | awk '$1 ~ /^(ca|cb|luks-|mvg-|my-install-)/ { print $1 }' | tr '\n' ' '; grep -c " $W/conv-check\| $IMG_M" /proc/mounts; }

	echo "== (1.17.0) a volume group over two LUKS volumes: both opened, looked at once; TPM-only volume explained"
	P=$D; DUMP=$(sfdisk -d "$LOOP3"); CONV_N=2; nopass
	printf '%s\n%s\n\n' "$PA" "$PB" >"$W/answers"
	conv_check_others <"$W/answers" >"$W/out" 2>&1
	sed 's/^/    /' "$W/out"
	grep -q "^fix 1:luks:mvg/root ext4 partuuid - - /etc/initramfs-tools/conf.d/resume PARTUUID 5eed0003-02 -> 5eed0003-05" "$W/my-install-convert.refs" &&
		ok "its resume file found in the volume group over ${D}1 and ${D}2" || bad "VG over two: $(cat "$W/my-install-convert.refs")"
	grep -q "${D}3 is encrypted (LUKS) and opens only with a TPM chip" "$W/out" && ! grep -q "passphrase for ${D}3" "$W/out" &&
		ok "${D}3 (TPM only): explained, not asked for" || bad "TPM only: $(cat "$W/out")"
	grep -q "Its system opens it with a TPM chip, which gave no key here; it has a" "$W/out" &&
		grep -q "Skipped: ${D}4 is not looked at" "$W/out" &&
		ok "${D}4 (TPM and a passphrase): asked for its passphrase" || bad "TPM and passphrase: $(cat "$W/out")"
	[ "$(left3)" = " 0" ] || [ "$(left3)" = "0" ] && ok "... all closed again" || bad "... left open: $(left3)"
	echo "== (1.17.0) conv_fix and img_rebuild_all in it: both LUKS volumes opened, under their crypttab names"
	CONV_FIX=$(grep '^fix ' "$W/my-install-convert.refs")
	# (CONV_N stays 2: the volume is named by partition 1, which keeps its number)
	conv_fix >"$W/out" 2>&1
	grep -q "^${D}1:luks:mvg/root: /etc/initramfs-tools/conf.d/resume$" "$W/my-install-convert.initramfs" && ok "conv_fix changed it" ||
		bad "conv_fix: $(cat "$W/out")"
	: >"$LOG"
	img_rebuild_all >"$W/out" 2>&1
	grep -q "^${D}1:luks:mvg/root ok update-initramfs" "$W/my-install-convert.rebuilt" && ok "its initramfs was made again" ||
		bad "VG over two, rebuild: $(cat "$W/my-install-convert.rebuilt"); $(tail -15 "$LOG")"
	grep -q "^+ dmsetup rename luks-.* cb" "$LOG" && grep -q "^+ dmsetup rename luks-.* ca" "$LOG" &&
		ok "... both got their crypttab names" || bad "... the renames: $(grep rename "$LOG")"
	printf '%s' "$PA" | cryptsetup open --key-file=- "${D}1" t3-a && printf '%s' "$PB" | cryptsetup open --key-file=- "${D}2" t3-b &&
		lvm vgchange -q -ay mvg >/dev/null && dmsetup mknodes && mount /dev/mapper/mvg-root "$R3"
	out="MAPPER=$(tr '\n' ' ' <"$R3/var/log/fake-mapper" 2>/dev/null) CT=$(grep -c PARTUUID=5eed0003-05 "$R3/etc/initramfs-tools/conf.d/resume")"
	umount "$R3"; lvm vgchange -q -an mvg >/dev/null; cryptsetup close t3-a; cryptsetup close t3-b
	echo "$out" | grep -q "/dev/mapper/ca " && echo "$out" | grep -q "/dev/mapper/cb " && echo "$out" | grep -q "CT=1" &&
		ok "... its tool saw ca and cb; its resume file has the new PARTUUID" || bad "... $out"
	[ "$(left3)" = " 0" ] || [ "$(left3)" = "0" ] && ok "... nothing left open" || bad "... left open: $(left3)"

	echo "== (1.19.0) the key from the TPM chip (a stand-in for luks-token)"
	cat >"$W/token" <<'EOF'
import os, sys
want = os.path.join(os.path.dirname(os.path.realpath(__file__)), 'token-mode')
mode = open(want).read().strip()
if mode == 'no':
    print('its TPM chip gives the key only when that system itself starts (bound to PCR 4)', file=sys.stderr); sys.exit(1)
if '--pin' not in sys.argv:
    if mode == 'pin':
        sys.exit(4)
elif sys.stdin.readline() != 'my pin\n':
    print('its TPM chip did not take that PIN', file=sys.stderr); sys.exit(1)
sys.stdout.write('tpm only')
EOF
	LUKS_TOKEN=$W/token
	CONV_KEYCTL=""
	nopass; echo yes >"$W/token-mode"
	conv_ask_luks 3 </dev/null >"$W/out" 2>&1 && [ "$(vol_pass "${D}3")" = "tpm only" ] && grep -q "It opens with that key" "$W/out" &&
		! grep -q "passphrase for" "$W/out" && ok "${D}3 opens with the TPM's key, nothing asked" || bad "TPM key: $(cat "$W/out")"
	nopass; echo pin >"$W/token-mode"
	printf 'my pin\n' >"$W/answers"
	conv_ask_luks 3 <"$W/answers" >"$W/out" 2>&1 && [ "$(vol_pass "${D}3")" = "tpm only" ] && grep -q "It wants the PIN" "$W/out" &&
		ok "... with its PIN" || bad "TPM PIN: $(cat "$W/out")"
	nopass; printf 'wrong\npass of d\n' >"$W/answers"
	conv_ask_luks 4 <"$W/answers" >"$W/out" 2>&1 && [ "$(vol_pass "${D}4")" = "pass of d" ] && grep -q "No key: its TPM chip did not take that PIN" "$W/out" &&
		ok "... a wrong PIN: said, then its passphrase asked for" || bad "wrong PIN: $(cat "$W/out")"
	nopass; echo no >"$W/token-mode"
	conv_ask_luks 3 </dev/null >"$W/out" 2>&1; rc=$?
	[ "$rc" = 1 ] && grep -q "No key: its TPM chip gives the key only when that system itself starts (bound to PCR 4)" "$W/out" &&
		grep -q "opens only with a TPM chip" "$W/out" && ok "... bound to its own start, no passphrase: said" || bad "PCR (rc $rc): $(cat "$W/out")"
	echo "== (1.19.0) the key from a FIDO2 security key (the same stand-in)"
	cryptsetup token remove --token-id 0 "${D}4"
	echo '{"type":"systemd-fido2","keyslots":["1"]}' | cryptsetup token import --json-file - "${D}4" || bad "(the token)"
	cat >"$W/token" <<'EOF'
import sys
if sys.argv[2:] != ['--fido2']:
    sys.exit('not asked for the security key')
sys.stdout.write('other key')
EOF
	nopass; echo >"$W/answers"
	conv_ask_luks 4 <"$W/answers" >"$W/out" 2>&1 && [ "$(vol_pass "${D}4")" = "other key" ] && grep -q "Plug the key in" "$W/out" &&
		! grep -q "passphrase for" "$W/out" && ok "${D}4: asked to plug it in, opens with its key" || bad "FIDO2: $(cat "$W/out")"
	nopass; printf 'no\npass of d\n' >"$W/answers"
	conv_ask_luks 4 <"$W/answers" >"$W/out" 2>&1 && [ "$(vol_pass "${D}4")" = "pass of d" ] && grep -q "it has a" "$W/out" &&
		ok "... not at hand (no): its passphrase asked for" || bad "FIDO2, no: $(cat "$W/out")"
	LUKS_TOKEN=$W/none
	losetup -d "$LOOP3"; LOOP3=""
	P=${LOOP}p
fi

# --- (1.19.0) a Linux on software RAID, keys on a USB stick and by Debian's keyscripts ---
if [ -z "$MDBIN" ] || [ ! -e /proc/mdstat ] || ! command -v cryptsetup >/dev/null || ! command -v lvm >/dev/null; then
	echo "SKIP the Linux on a software RAID: needs mdadm (MDADM_DIR=dir with it), the md driver, cryptsetup, lvm"
else
	PATH_KEEP=$PATH; PATH=$MDBIN:$PATH
	# disk4 (ours) and disk5: 1 and 2 are a RAID1 each: /dev/md0, a Linux with
	# its /boot; the other one LVM in LUKS. disk4: 3 LUKS (key on the stick),
	# 5 LUKS (key: the stick's own bytes), 6 LUKS (passdev), 7 and 8 LUKS
	# (decrypt_keyctl), 9 LUKS (another keyscript)
	truncate -s 400M "$W/disk4.img"; truncate -s 200M "$W/disk5.img"
	{
		printf 'label: dos\nlabel-id: 0x5eed0005\nstart=2048, size=64MiB, type=fd\nstart=133120, size=96MiB, type=fd\n'
		printf 'start=329728, size=18MiB, type=83\nstart=366592, type=5\n'
		for i in 0 1 2 3 4; do echo "start=$((368640 + i * 40960)), size=18MiB, type=83"; done
	} | sfdisk -q "$W/disk4.img" >/dev/null
	printf 'label: dos\nlabel-id: 0x5eed0006\nstart=2048, size=96MiB, type=fd\nstart=198656, size=64MiB, type=fd\n' |
		sfdisk -q "$W/disk5.img" >/dev/null
	A4=$(losetup -f --show -P "$W/disk4.img") && A5=$(losetup -f --show -P "$W/disk5.img") || { echo "FAIL losetup"; exit 1; }
	P=${A4}p
	for _ in 1 2 3 4 5; do [ -b "${P}9" ] && [ -b "${A5}p2" ] && break; sleep 1; done
	PR="pass of raid"; PK="one for both"
	head -c 96 /dev/urandom >"$W/stick.key"; head -c 4096 /dev/urandom >"$W/raw.key"; printf 'passdev key' >"$W/pd.key"
	lf4() { cryptsetup luksFormat --type luks2 --luks2-metadata-size 16k --luks2-keyslots-size 256k --pbkdf pbkdf2 --pbkdf-force-iterations 1000 \
		--batch-mode --key-file="$1" "$2"; }
	printf '%s' "$PR" >"$W/pr"; printf '%s' "$PK" >"$W/pk"; printf 'gpg one' >"$W/pg"
	"$MDBIN/mdadm" --create /dev/md0 --run --quiet --assume-clean --metadata=1.2 --homehost=pretend --name=0 --level=1 --raid-devices=2 "${P}1" "${A5}p2" 2>/dev/null &&
		"$MDBIN/mdadm" --create /dev/md/crypt --run --quiet --assume-clean --metadata=1.0 --homehost=pretend --name=crypt --level=1 --raid-devices=2 "${P}2" "${A5}p1" 2>/dev/null &&
		mkfs.ext4 -q -F -E lazy_itable_init=0,lazy_journal_init=0 /dev/md0 && lf4 "$W/pr" /dev/md/crypt &&
		cryptsetup open --key-file="$W/pr" /dev/md/crypt t4-l && lvm pvcreate -q /dev/mapper/t4-l >/dev/null &&
		lvm vgcreate -q rvg /dev/mapper/t4-l >/dev/null && lvm lvcreate -q -y -Zn -Wn -l 100%FREE -n root rvg >/dev/null && dmsetup mknodes &&
		mkfs.ext4 -q -F -E lazy_itable_init=0,lazy_journal_init=0 /dev/mapper/rvg-root &&
		lf4 "$W/stick.key" "${P}3" && lf4 "$W/raw.key" "${P}5" && lf4 "$W/pd.key" "${P}6" && lf4 "$W/pk" "${P}7" && lf4 "$W/pk" "${P}8" && lf4 "$W/pg" "${P}9" ||
		{ echo "FAIL making the RAID disks"; exit 1; }
	MU0=$("$MDBIN/mdadm" --detail --export /dev/md0 | sed -n 's/^MD_UUID=//p'); MU1=$("$MDBIN/mdadm" --detail --export /dev/md/crypt | sed -n 's/^MD_UUID=//p')
	R4=$W/m4; mkdir -p "$R4"
	mkroot() {   # a pretend Linux in $R4
		mkdir -p "$R4/usr/bin" "$R4/usr/sbin" "$R4/etc/initramfs-tools/conf.d" "$R4/etc/mdadm" "$R4/boot" "$R4/proc" "$R4/sys" "$R4/dev" "$R4/run" "$R4/tmp" "$R4/var/log"
		ln -s usr/bin "$R4/bin"; ln -s usr/sbin "$R4/sbin"
		cp "$SH" "$R4/usr/bin/sh"
		for l in $(LD_TRACE_LOADED_OBJECTS=1 "$SH" 2>/dev/null | awk '{ for (i = 1; i <= NF; i++) if ($i ~ /^\//) print $i }'); do
			mkdir -p "$R4$(dirname "$l")"; cp -L "$l" "$R4$l"
		done
		cp "$W/fake-update-initramfs" "$R4/usr/sbin/update-initramfs"; chmod 755 "$R4/usr/sbin/update-initramfs"
		echo ok >"$R4/etc/fake-mode"; echo "old initrd" >"$R4/boot/initrd.img-6.1.0-pretend"
		echo RESUME=PARTUUID=5eed0005-02 >"$R4/etc/initramfs-tools/conf.d/resume"
		printf 'HOMEHOST <system>\nARRAY /dev/md/0 metadata=1.2 UUID=%s\n   devices=/dev/sda1,/dev/sdb2\nARRAY /dev/md/crypt UUID=%s devices=/dev/sda2,/dev/sdb1\n' "$MU0" "$MU1" \
			>"$R4/etc/mdadm/mdadm.conf"
	}
	mount /dev/md0 "$R4" && mkroot
	echo "/dev/md0 / ext4 defaults 0 1" >"$R4/etc/fstab"
	cat >"$R4/etc/crypttab" <<EOF
onstick UUID=$(cryptsetup luksUUID "${P}3") /keys/stick.key:LABEL=MYSTICK luks
rawkey UUID=$(cryptsetup luksUUID "${P}5") /dev/disk/by-partuuid/5eed0007-02 luks,keyfile-size=4096
debian UUID=$(cryptsetup luksUUID "${P}6") LABEL=MYSTICK:/pd.key:5 luks,keyscript=/lib/cryptsetup/scripts/passdev
both1 UUID=$(cryptsetup luksUUID "${P}7") mykeys luks,keyscript=decrypt_keyctl
both2 UUID=$(cryptsetup luksUUID "${P}8") mykeys luks,keyscript=decrypt_keyctl
gpg UUID=$(cryptsetup luksUUID "${P}9") /etc/k.gpg luks,keyscript=/usr/local/sbin/evil
swap UUID=$(cryptsetup luksUUID "${P}9") /dev/urandom swap
EOF
	umount "$R4"
	mount /dev/mapper/rvg-root "$R4" && mkroot
	echo "/dev/mapper/rvg-root / ext4 defaults 0 1" >"$R4/etc/fstab"
	echo "rcrypt UUID=$(cryptsetup luksUUID /dev/md/crypt) none luks" >"$R4/etc/crypttab"
	umount "$R4"; lvm vgchange -q -an rvg >/dev/null; cryptsetup close t4-l
	"$MDBIN/mdadm" --stop /dev/md0 >/dev/null 2>&1; "$MDBIN/mdadm" --stop /dev/md/crypt >/dev/null 2>&1; rm -f /dev/md/crypt
	# the stick: 1 vfat with key files, 2 raw key bytes
	truncate -s 24M "$W/stick.img"
	printf 'label: dos\nlabel-id: 0x5eed0007\nstart=2048, size=20MiB, type=c\nstart=43008, size=1MiB, type=da\n' | sfdisk -q "$W/stick.img" >/dev/null
	ST=$(losetup -f --show -P "$W/stick.img"); for _ in 1 2 3 4 5; do [ -b "${ST}p2" ] && break; sleep 1; done
	mkfs.fat -n MYSTICK "${ST}p1" >/dev/null && mount "${ST}p1" "$W/e" && mkdir "$W/e/keys" && cp "$W/stick.key" "$W/e/keys/" && cp "$W/pd.key" "$W/e/" &&
		umount "$W/e" && dd if="$W/raw.key" of="${ST}p2" conv=notrunc 2>/dev/null && sync && losetup -d "$ST" || { echo "FAIL making the stick"; exit 1; }
	mkdir -p /dev/disk/by-partuuid 2>/dev/null
	parts4() { cat "${P}1" "${P}2" "${A5}p1" "${A5}p2" | sha256sum | cut -c1-16; }
	left4() { dmsetup ls 2>/dev/null | awk '$1 ~ /^(rcrypt|luks-|rvg-|my-install-)/ { print $1 }' | tr '\n' ' '; grep -c " $W/conv-check\| $W/conv-key\| $IMG_M" /proc/mounts; grep -c '^md' /proc/mdstat; }
	none4() { [ "$(left4 | tr -d ' \n')" = 00 ]; }
	SRO=$(cat /sys/module/md_mod/parameters/start_ro)
	NAME=""; CONV_ONEDISK=0; DUMP=$(sfdisk -d "$A4"); CONV_N=2; VOL_VGMAP=""
	sync; before=$(parts4)

	echo "== (1.19.0) a Linux on a RAID1 (md0) and one in LVM in LUKS on another: looked at; the USB stick asked for and plugged in"
	nopass
	: >"$LOG"
	# (the passphrase of 2:md; 3: the stick not there, then plugged in; the one of 7; none for 9)
	: >"$W/out"
	said() { for _ in $(seq 180); do grep -q "$1" "$W/out" && return; sleep 1; done; }
	conv_check_others < <(printf '%s\n' "$PR"; said "Plug it in"; echo; said "It is not found"
		losetup -f -P "$W/stick.img"; sleep 1; printf '\n%s\n\n' "$PK") >"$W/out" 2>&1
	sed 's/^/    /' "$W/out"
	grep -q "^fix 1:md ext4 partuuid - - /etc/initramfs-tools/conf.d/resume PARTUUID 5eed0005-02 -> 5eed0005-05" "$W/my-install-convert.refs" &&
		ok "the Linux on md0: its resume file found" || bad "RAID root: $(cat "$W/my-install-convert.refs")"
	grep -q "^fix 1:md ext4 - /dev/sda - /etc/mdadm/mdadm.conf /dev/sda2 -> /dev/sda5" "$W/my-install-convert.refs" &&
		ok "... its mdadm.conf names /dev/sda2, shown to be this disk by its own devices= (sda1 and sdb2)" ||
		bad "RAID device names: $(cat "$W/my-install-convert.refs")"
	grep -q "^fix 2:md:luks:rvg/root ext4 partuuid - - /etc/initramfs-tools/conf.d/resume" "$W/my-install-convert.refs" &&
		grep -q "Its passphrase for ${P}2 (RAID)" "$W/out" && ok "the one in LVM in LUKS on the RAID too, after its passphrase" || bad "LUKS on RAID: $(cat "$W/my-install-convert.refs")"
	grep -q "(LABEL=MYSTICK), such as a USB stick, which is not plugged in" "$W/out" && grep -q "It is not found" "$W/out" &&
		grep -q "(${P}3 opens with the key on LABEL=MYSTICK; my-install uses it.)" "$W/out" && ok "${P}3: the stick asked for, not found, then plugged in: opens" || bad "the stick: $(cat "$W/out")"
	grep -q "(${P}6 opens with the key on LABEL=MYSTICK; my-install uses it.)" "$W/out" && [ "$(grep -c "Plug it in" "$W/out")" = 2 ] && ok "${P}6: Debian's passdev, the file on the stick" || bad "passdev"
	[ "$(grep -c "Its passphrase for" "$W/out")" = 3 ] && grep -q "(${P}8 opens with the passphrase of ${P}7, as in its system.)" "$W/out" &&
		ok "${P}7 and ${P}8 (decrypt_keyctl): asked once" || bad "decrypt_keyctl"
	grep -q "opens an encrypted volume with a program of its own" "$W/out" && grep -q "(keyscript=/usr/local/sbin/evil)" "$W/out" &&
		grep -q "Skipped: ${P}9" "$W/out" && ok "${P}9: another keyscript: said, not run, its passphrase asked for" || bad "keyscript"
	none4 && ok "... all closed, the arrays stopped" || bad "... left: $(left4)"
	sync; [ "$(parts4)" = "$before" ] && ok "... not a byte changed on the disks of both arrays" || bad "... the RAID disks changed by looking"
	[ "$(cat /sys/module/md_mod/parameters/start_ro)" = "$SRO" ] && ok "... start_ro as before" || bad "... start_ro"

	echo "== (1.19.0) the stick is there and mounted already; the key that is a device's own bytes"
	mount "$(blkid -c /dev/null -o device -t LABEL=MYSTICK)" "$W/e"
	RAWP=$(blkid -c /dev/null -o device -t PARTUUID=5eed0007-02)
	PWANT=$(blkid -p -s PART_ENTRY_UUID -o value "$RAWP"); echo "    ($RAWP: $PWANT)"
	nopass; FIXED=$(grep '^fix ' "$W/my-install-convert.refs")
	printf '%s\n%s\n\n' "$PR" "$PK" >"$W/answers"
	conv_check_others <"$W/answers" >"$W/out" 2>&1
	grep -q "(${P}3 opens with the key file /keys/stick.key:LABEL=MYSTICK of the system on ${P}1 (RAID); my-install uses it.)" "$W/out" &&
		! grep -q "not plugged in" "$W/out" && ok "${P}3 opened with it where it is mounted, nothing asked" || bad "mounted stick: $(cat "$W/out")"
	grep -q " $W/e " /proc/mounts && ok "... still mounted there" || bad "... the stick was unmounted"
	grep -q "(${P}5 opens with the key file /dev/disk/by-partuuid/5eed0007-02 of the system" "$W/out" && ok "${P}5 opened with the bytes of the stick's second partition" ||
		bad "raw key: $(cat "$W/out")"
	echo "== (1.19.0) a link on the stick that leads out of it"
	SP1=$(blkid -c /dev/null -o device -t LABEL=MYSTICK); umount "$W/e"
	for _ in 1 2 3 4 5; do mkfs.ext4 -q -F -L MYSTICK "$SP1" && break; sleep 1; done
	mount "$SP1" "$W/e" && mkdir "$W/e/keys" && ln -s "$W/stick.key" "$W/e/keys/stick.key" && ln -s "$W" "$W/e/out" && cp "$W/stick.key" "$W/e/real" &&
		ln -s real "$W/e/inside" && umount "$W/e" || bad "(making the stick with links)"
	# a whole stick with mkfs.fat's pretend partition table: DEV and DEVp1 are the same filesystem
	truncate -s 64M "$W/fat.img"; mkfs.fat --mbr=y -n FATSTICK "$W/fat.img" >/dev/null && FL=$(losetup -f -P --show "$W/fat.img") && sleep 1 &&
		mount "$FL" "$W/e" && cp "$W/stick.key" "$W/e/k" || bad "(making the FAT stick)"
	[ -b "${FL}p1" ] || bad "(no ${FL}p1)"
	conv_key_dev "${FL}p1" /k - 0 "" >"$W/key"; rc=$?
	umount "$W/e"; losetup -d "$FL"
	[ "$rc" = 0 ] && [ -s "$W/key" ] && ok "a FAT stick mounted as a whole, asked for as its partition 1: read" || bad "the FAT stick (rc $rc)"
	conv_key_dev "$SP1" /inside - 0 "" >"$W/key" && [ -s "$W/key" ] && ok "a link to a file on it is followed" || bad "a link on the stick"
	conv_key_dev "$SP1" /keys/stick.key - 0 "" >"$W/key" && bad "a link out of the stick was followed" || ok "not followed (a file link)"
	conv_key_dev "$SP1" /out/stick.key - 0 "" >"$W/key" && bad "a link out of the stick was followed" || ok "not followed (a directory link)"
	losetup -d "${SP1%p1}"

	echo "== (1.19.0) conv_fix and img_rebuild_all on the RAIDs: changed and made again, both disks alike, stopped"
	md_all; vol_pass_set "$(vol_base 2:md)" "$PR"; md_off
	: >"$LOG"
	# (the partitions keep their numbers here: 2:md would become 5:md)
	CONV_FIX=$(echo "$FIXED" | grep '^fix 1:md'); CONV_N=2
	conv_fix >"$W/out" 2>&1; sed 's/^/    /' "$W/out"
	mv "$W/my-install-convert.initramfs" "$W/list1"
	CONV_FIX=$(echo "$FIXED" | grep '^fix 2:md'); CONV_N=99
	conv_fix >"$W/out" 2>&1; sed 's/^/    /' "$W/out"
	cat "$W/list1" >>"$W/my-install-convert.initramfs"
	grep -q "^${P}1:md: /etc/mdadm/mdadm.conf$" "$W/my-install-convert.initramfs" && grep -q "^${P}2:md:luks:rvg/root: /etc/initramfs" "$W/my-install-convert.initramfs" &&
		grep -q "^${P}2 (RAID, encrypted, LVM rvg/root): /etc/initramfs-tools" "$W/my-install-convert.changed" && ok "conv_fix changed them in there" || bad "conv_fix: $(cat "$W/my-install-convert.initramfs" "$W/my-install-convert.changed")"
	none4 && ok "... all closed, the arrays stopped" || bad "... left: $(left4)"
	img_rebuild_all >"$W/out" 2>&1; img_note | vol_human >>"$W/out"; sed 's/^/    /' "$W/out"
	grep -q "^${P}1:md ok update-initramfs" "$W/my-install-convert.rebuilt" && ok "the initramfs of the Linux on md0 (its fstab: /dev/md0) made again" || bad "rebuild 1:md: $(cat "$W/my-install-convert.rebuilt"); $(tail -20 "$LOG")"
	grep -q "^${P}2:md:luks:rvg/root ok update-initramfs" "$W/my-install-convert.rebuilt" && ok "... and of the one in LVM in LUKS" || bad "rebuild 2:md: $(cat "$W/my-install-convert.rebuilt"); $(tail -20 "$LOG")"
	grep -q "the other system on ${P}1 (RAID) was made again" "$W/out" && ok "... the end's note names it" || bad "... the note"
	none4 && ok "... all closed, the arrays stopped" || bad "... left: $(left4)"
	md_all; sleep 1
	mount -o ro,noload /dev/md0 "$R4"
	grep -q "^/dev/md0$" "$R4/var/log/fake-md" && [ "$(cat "$R4/boot/initrd.img-6.1.0-pretend")" = "rebuilt RESUME=PARTUUID=5eed0005-05" ] &&
		grep -q "devices=/dev/sda1,/dev/sdb2" "$R4/etc/mdadm/mdadm.conf" && ok "... its tool saw /dev/md0; the new initramfs" || bad "... inside md0: $(cat "$R4/var/log/fake-md" "$R4/boot/initrd.img-6.1.0-pretend")"
	umount "$R4"
	st=$("$MDBIN/mdadm" --detail /dev/md0 | sed -n 's/^ *State : //p')
	echo check >/sys/block/md0/md/sync_action 2>/dev/null; for _ in $(seq 60); do [ "$(cat /sys/block/md0/md/sync_action)" = idle ] && break; sleep 1; done
	mm=$(cat /sys/block/md0/md/mismatch_cnt); md_off
	echo "    (state: $st, mismatches: $mm)"
	case "$st" in clean*|active*) case "$st" in *degraded*) false ;; *) [ "$mm" = 0 ] ;; esac ;; *) false ;; esac && ok "... both disks have the same data" || bad "... the array: $st, mismatches $mm"

	echo "== (1.19.0) a disk of the RAIDs missing: not put together, it says so, nothing changes"
	losetup -d "$A5"; CONV_N=2; nopass; sync; before=$(cat "${P}1" "${P}2" | sha256sum)
	printf '\n\n\n\n\n\n' >"$W/answers"
	conv_check_others <"$W/answers" >"$W/out" 2>&1
	grep -q "(${P}1 is part of a software RAID (RAID1 of 2 disks, \"pretend:0\") that is not looked at:" "$W/out" &&
		grep -q "not all disks of its software RAID $MU0 are here" "$W/out" && ok "it says so" || bad "missing disk: $(cat "$W/out")"
	[ ! -s "$W/my-install-convert.refs" ] && none4 && [ "$(cat "${P}1" "${P}2" | sha256sum)" = "$before" ] &&
		ok "... nothing started or written" || bad "... $(left4)"
	: >"$W/my-install-convert.rebuilt"; img_rebuild "${P}1:md" "" </dev/null >"$W/out" 2>&1
	grep -q "fail: not all disks of its software RAID $MU0" "$W/my-install-convert.rebuilt" && ok "... its initramfs: not made again, says why" || bad "... $(cat "$W/my-install-convert.rebuilt")"
	losetup -d "$A4"
	PATH=$PATH_KEEP
	P=${LOOP}p
fi

echo
if [ "$FAILS" = 0 ]; then echo "== all passed"; else echo "== $FAILS failed; the end of the log:"; tail -40 "$LOG"; fi
[ "$FAILS" = 0 ]
