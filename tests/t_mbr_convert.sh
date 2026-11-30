#!/bin/bash
# The MBR layout logic of my-install (1.6.0, 1.8.0) on sparse image files,
# without a VM and without root: bash tests/t_mbr_convert.sh
# Takes my-install's own functions (dos_place, dos_convert, ...) out of the
# script and runs them on disks made with sfdisk: where my-distro's
# partitions go, a primary partition that becomes logical (1.8.0) with its
# data where it was, and the cases that are refused (nothing written).
# Needs sfdisk (util-linux) and mkfs.ext4, blkid (e2fsprogs, util-linux).
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
INSTALLER=$HERE/../desktop/overlay/usr/sbin/my-install
W=$(mktemp -d)
trap 'rm -rf "$W"' EXIT
LOG=$W/log
: >"$LOG"
FAILS=0
ok() { echo "PASS $1"; }
bad() { echo "FAIL $1"; FAILS=$((FAILS + 1)); }
expect() { if [ "$2" = "$3" ]; then ok "$1"; else bad "$1 (got '$2', want '$3')"; fi; }

# my-install's functions, as they are
for f in partfield dos_ext dos_place prim_list is_windows_part dos_convert dos_partuuid \
         dos_convert_write conv_scan shrunk_start; do
	sed -n "/^$f() {/,/^}/p" "$INSTALLER" >>"$W/funcs.sh"
	grep -q "^$f() {" "$W/funcs.sh" || { echo "FAIL my-install has no function $f"; exit 1; }
done
die() { echo "DIE: $*"; exit 1; }
# (is_windows_part looks at the partition device, which an image file
# doesn't have: blkid finds nothing there, so it says no; the Windows case
# is set in its cache CONV_WIN)
. "$W/funcs.sh"
# dos_convert_write keeps its script in /tmp/my-install-convert.sfdisk: here in $W
eval "$(declare -f dos_convert_write | sed "s#/tmp/my-install-convert.sfdisk#$W/convert.sfdisk#g")"

SECTOR=512
ALIGN=2048
MIB=2048

# newdisk SIZE SCRIPT: a new image, P/DISK/DUMP set; ext4 with a file
# pattern in partition $3 (if given) so its data can be compared
newdisk() {
	DISK=$W/disk.img
	P=$DISK
	rm -f "$DISK"
	truncate -s "$1" "$DISK"
	printf '%s\n' "$2" | sfdisk -q --no-reread "$DISK" >>"$LOG" 2>&1 || { echo "FAIL could not make the test disk"; exit 1; }
	DUMP=$(sfdisk -d "$DISK" 2>/dev/null)
	CONV_WIN=""
	NEED=1
	dos_ext
}
# region N: sha256 of partition N's sectors (by the current table)
region() {
	_s=$(partfield "$1" start); _z=$(partfield "$1" size)
	dd if="$DISK" bs=512 skip="$_s" count="$_z" 2>/dev/null | sha256sum | cut -c1-16
}
# the free space with the most sectors: "START SECTORS"
free_space() { sfdisk -F "$DISK" 2>/dev/null | awk '$1 ~ /^[0-9]+$/ && $3 ~ /^[0-9]+$/ { print $1, $3 }' | sort -k2 -n | tail -n 1; }
line() { sfdisk -d "$DISK" | grep "^$P$1 : " | tr -d ' ' | sed "s#^$P$1:##"; }

HDR='label: dos
label-id: 0x1234abcd'

echo "== four primary partitions, a gap before the last one, free space after it"
# 1: 100 MiB "system reserved" (active), 2: Windows, 3: data ending 2 sectors
# before 4 (a 1-sector gap), 4: ext4, 64 MiB, then free
L4=$((300 * MIB))
newdisk 1G "$HDR
start=$MIB, size=$((100 * MIB)), type=7, bootable
start=$((101 * MIB)), size=$((100 * MIB)), type=7
start=$((201 * MIB)), size=$((99 * MIB - 2)), type=c
start=$L4, size=$((64 * MIB)), type=83"
mkfs.ext4 -q -F -L otherlinux -E offset=$((L4 * 512)) "$DISK" 64M >>"$LOG" 2>&1
head -c 440 /dev/urandom >"$W/code"; dd if="$W/code" of="$DISK" bs=440 count=1 conv=notrunc 2>/dev/null
dd if=/dev/urandom of="$DISK" bs=512 seek=$((L4 + 20000)) count=4000 conv=notrunc 2>/dev/null
sum4=$(region 4)
uuid4=$(blkid -p -s UUID -o value -O $((L4 * 512)) "$DISK")
before=$(sfdisk -d "$DISK")
set -- $(free_space); FS=$1; FN=$2
dos_place "$FS"
expect "PLACE is convert" "$PLACE" convert
expect "... partition 4 becomes logical" "$CONV_N" 4
expect "... the extended partition starts in the 1-sector gap" "$CONV_EXT" $((L4 - 1))
expect "... PARTUUID now" "$(dos_partuuid 4)" 1234abcd-04
expect "... PARTUUID afterwards" "$(dos_partuuid 5)" 1234abcd-05
NEED=2; dos_place "$FS"
expect "encrypted (two new partitions): convert too" "$PLACE" convert
NEED=1
re=$((FS + FN - 1))
( dos_convert_write "$re" ) >>"$LOG" 2>&1 || bad "dos_convert_write"
expect "partition 4: extended, from the gap to the end of the free space" "$(line 4)" \
	"start=$((L4 - 1)),size=$((re + 2 - L4)),type=5"
expect "partition 5: where 4 was, same size and type" "$(line 5)" "start=$L4,size=$((64 * MIB)),type=83"
for n in 1 2 3; do
	expect "partition $n as before" "$(line $n)" "$(printf '%s\n' "$before" | grep "^$P$n : " | tr -d ' ' | sed "s#^$P$n:##")"
done
expect "the disk's ID stays" "$(sfdisk -d "$DISK" | sed -n 's/^label-id: //p')" 0x1234abcd
cmp -s <(head -c 440 "$DISK") "$W/code" && ok "the boot code stays" || bad "the boot code stays"
DUMP=$(sfdisk -d "$DISK")
expect "partition 5's data is the same" "$(region 5)" "$sum4"
expect "... its ext4 is still there (UUID)" "$(blkid -p -s UUID -o value -O $((L4 * 512)) "$DISK")" "$uuid4"
# my-distro's partition after it, as my-install appends it (1 MiB after the
# free space's start, its EBR in front)
dos_ext
expect "dos_ext finds the new extended partition" "$EXT_N $EXT_START" "4 $((L4 - 1))"
dos_place "$FS"
expect "the free space is in it now: logical" "$PLACE" logical
start=$(( (FS + ALIGN - 1) / ALIGN * ALIGN + ALIGN )); end=$(( (re + 1) / ALIGN * ALIGN ))
printf 'start=%s, size=%s, type=83\n' "$start" $((end - start)) | sfdisk -q --no-reread --append "$DISK" >>"$LOG" 2>&1 ||
	bad "my-distro's logical partition"
expect "my-distro's partition is number 6" "$(line 6)" "start=$start,size=$((end - start)),type=83"
DUMP=$(sfdisk -d "$DISK")
expect "... partition 5 is still the same" "$(region 5)" "$sum4"
if command -v e2fsck >/dev/null; then
	dd if="$DISK" of="$W/p5" bs=1M skip=300 count=64 2>/dev/null
	e2fsck -f -n "$W/p5" >>"$LOG" 2>&1 && ok "... its ext4 checks clean" || bad "... its ext4 checks clean"
fi

echo "== a 1 MiB-aligned extended partition when the gap allows"
newdisk 1G "$HDR
start=$MIB, size=$((100 * MIB)), type=7, bootable
start=$((101 * MIB)), size=$((100 * MIB)), type=7
start=$((201 * MIB)), size=$((98 * MIB)), type=c
start=$((300 * MIB)), size=$((64 * MIB)), type=83"
set -- $(free_space)
# (the largest free space is the one after 4)
dos_place "$1"
expect "PLACE is convert" "$PLACE" convert
expect "... the extended partition starts 1 MiB before it" "$CONV_EXT" $((299 * MIB))

echo "== the last one is made smaller first (shrunk_start)"
newdisk 1G "$HDR
start=$MIB, size=$((100 * MIB)), type=7, bootable
start=$((101 * MIB)), size=$((100 * MIB)), type=7
start=$((201 * MIB)), size=$((98 * MIB)), type=c
start=$((300 * MIB)), type=83"
set -- $(free_space)
expect "no free space after it yet (only the 1 MiB gap before it)" "$1 $2" "$((299 * MIB)) $MIB"
s=$(shrunk_start 4 200)
dos_place "$s"
expect "PLACE is convert for the space it leaves" "$PLACE" convert
expect "... partition 4" "$CONV_N" 4

echo "== refused: no gap before the last one"
newdisk 1G "$HDR
start=$MIB, size=$((100 * MIB)), type=7, bootable
start=$((101 * MIB)), size=$((100 * MIB)), type=7
start=$((201 * MIB)), size=$((99 * MIB)), type=c
start=$((300 * MIB)), size=$((64 * MIB)), type=83"
before=$(sfdisk -d "$DISK")
set -- $(free_space)
dos_place "$1"
expect "PLACE is empty" "$PLACE" ""
case "$PLACE_WHY" in *"no free sector in front of it"*) ok "... it says why: $PLACE_WHY" ;; *) bad "... why: $PLACE_WHY" ;; esac
expect "... nothing written" "$(sfdisk -d "$DISK")" "$before"

echo "== refused: the last one is the active (boot) partition"
newdisk 1G "$HDR
start=$MIB, size=$((100 * MIB)), type=83
start=$((101 * MIB)), size=$((100 * MIB)), type=83
start=$((201 * MIB)), size=$((98 * MIB)), type=c
start=$((300 * MIB)), size=$((64 * MIB)), type=7, bootable"
set -- $(free_space)
dos_place "$1"
expect "PLACE is empty" "$PLACE" ""
case "$PLACE_WHY" in *"active (boot) partition"*) ok "... it says why: $PLACE_WHY" ;; *) bad "... why: $PLACE_WHY" ;; esac

echo "== refused: the last one has Windows"
newdisk 1G "$HDR
start=$MIB, size=$((100 * MIB)), type=83
start=$((101 * MIB)), size=$((100 * MIB)), type=83
start=$((201 * MIB)), size=$((98 * MIB)), type=c
start=$((300 * MIB)), size=$((64 * MIB)), type=7"
CONV_WIN="4 yes"
set -- $(free_space)
dos_place "$1"
expect "PLACE is empty" "$PLACE" ""
case "$PLACE_WHY" in *"Windows"*) ok "... it says why: $PLACE_WHY" ;; *) bad "... why: $PLACE_WHY" ;; esac
CONV_WIN="4 no"
dos_place "$1"
expect "... but an NTFS data partition becomes logical" "$PLACE" convert

echo "== refused: a Windows recovery partition last"
newdisk 1G "$HDR
start=$MIB, size=$((100 * MIB)), type=7
start=$((101 * MIB)), size=$((100 * MIB)), type=7
start=$((201 * MIB)), size=$((98 * MIB)), type=c
start=$((300 * MIB)), size=$((64 * MIB)), type=27"
set -- $(free_space)
dos_place "$1"
expect "PLACE is empty" "$PLACE" ""

echo "== refused: the free space is not after the last partition"
newdisk 1G "$HDR
start=$MIB, size=$((100 * MIB)), type=7
start=$((101 * MIB)), size=$((100 * MIB)), type=7
start=$((600 * MIB)), size=$((100 * MIB)), type=c
start=$((701 * MIB)), type=83"
set -- $(free_space)
dos_place "$1"
expect "PLACE is empty" "$PLACE" ""
case "$PLACE_WHY" in *"isn't after the last partition"*) ok "... it says why: $PLACE_WHY" ;; *) bad "... why: $PLACE_WHY" ;; esac

echo "== the last partition by position is in slot 2"
newdisk 1G "$HDR
${P}1 : start=$MIB, size=$((100 * MIB)), type=7, bootable
${P}2 : start=$((300 * MIB)), size=$((64 * MIB)), type=83
${P}3 : start=$((101 * MIB)), size=$((100 * MIB)), type=7
${P}4 : start=$((201 * MIB)), size=$((98 * MIB)), type=c"
before=$(sfdisk -d "$DISK")
set -- $(free_space); FS=$1; re=$(($1 + $2 - 1))
dos_place "$FS"
expect "PLACE is convert, partition 2" "$PLACE $CONV_N" "convert 2"
( dos_convert_write "$re" ) >>"$LOG" 2>&1 || bad "dos_convert_write"
expect "partition 2: extended" "$(line 2)" "start=$((299 * MIB)),size=$((re + 1 - 299 * MIB)),type=5"
expect "partition 5: where 2 was" "$(line 5)" "start=$((300 * MIB)),size=$((64 * MIB)),type=83"
for n in 1 3 4; do
	expect "partition $n as before" "$(line $n)" "$(printf '%s\n' "$before" | grep "^$P$n : " | tr -d ' ' | sed "s#^$P$n:##")"
done

echo "== the cases from before 1.8.0 are unchanged"
newdisk 1G "$HDR
start=$MIB, size=$((100 * MIB)), type=7, bootable
start=$((101 * MIB)), size=$((100 * MIB)), type=7"
set -- $(free_space)
dos_place "$1"; expect "two primary: primary" "$PLACE" primary
NEED=2; dos_place "$1"; expect "... encrypted: primary" "$PLACE" primary
newdisk 1G "$HDR
start=$MIB, size=$((100 * MIB)), type=7
start=$((101 * MIB)), size=$((100 * MIB)), type=7
start=$((201 * MIB)), size=$((100 * MIB)), type=7"
set -- $(free_space)
NEED=2; dos_place "$1"; expect "three primary, encrypted: newext" "$PLACE" newext
newdisk 1G "$HDR
start=$MIB, size=$((100 * MIB)), type=7
start=$((101 * MIB)), type=5
start=$((102 * MIB)), size=$((100 * MIB)), type=83"
set -- $(free_space)
dos_place "$1"; expect "free space in the extended partition: logical" "$PLACE" logical
newdisk 1G "$HDR
start=$MIB, size=$((100 * MIB)), type=7
start=$((101 * MIB)), size=$((100 * MIB)), type=7
start=$((201 * MIB)), size=$((100 * MIB)), type=7
start=$((301 * MIB)), size=$((100 * MIB)), type=5
start=$((302 * MIB)), size=$((50 * MIB)), type=83"
set -- $(free_space)
dos_place "$1"; expect "full, the extended partition ends before the free space: grow" "$PLACE" grow

echo "== conv_scan: files that name partition 4 by its number"
CONV_N=4
R=$W/root
mkdir -p "$R/etc" "$R/boot/grub"
cat >"$R/etc/fstab" <<'EOF'
# /dev/sda4 was the old root
PARTUUID=1234ABCD-04  /     ext4  defaults  0 1
UUID=1111-2222        /boot/efi vfat defaults 0 2
EOF
printf 'linux /vmlinuz root=UUID=abc ro\n' >"$R/boot/grub/grub.cfg"
expect "an upper-case PARTUUID in fstab" "$(conv_scan "$R" 1234abcd-04 /boot/grub/grub.cfg | tr '\n' ' ')" "partuuid /etc/fstab "
printf 'linux /vmlinuz root=PARTUUID=1234abcd-04 ro\n' >"$R/boot/grub/grub.cfg"
printf '/dev/sdb40 /data ext4 defaults 0 2\n/dev/nvme0n1p4 /home ext4 defaults 0 2\n' >"$R/etc/crypttab"
expect "the PARTUUID in grub.cfg, a device name in crypttab (not sdb40, not in a comment)" \
	"$(conv_scan "$R" 1234abcd-04 /boot/grub/grub.cfg | tr '\n' ' ')" "partuuid /etc/fstab name /etc/crypttab partuuid /boot/grub/grub.cfg "
printf '/dev/sdb40 /data ext4 defaults 0 2\n' >"$R/etc/crypttab"
printf '# /dev/sda4\nUUID=x / ext4 defaults 0 1\n' >"$R/etc/fstab"
printf 'linux /vmlinuz root=UUID=abc ro\n' >"$R/boot/grub/grub.cfg"
expect "nothing by UUID" "$(conv_scan "$R" 1234abcd-04 /boot/grub/grub.cfg)" ""

echo
if [ "$FAILS" = 0 ]; then echo "== all passed"; else echo "== $FAILS failed; the end of sfdisk's output:"; tail -40 "$LOG"; fi
[ "$FAILS" = 0 ]
