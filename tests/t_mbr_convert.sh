#!/bin/bash
# The MBR layout logic of my-install (1.6.0, 1.8.0, 1.9.0) on sparse image files,
# without a VM and without root: bash tests/t_mbr_convert.sh
# Takes my-install's own functions (dos_place, dos_convert, ...) out of the
# script and runs them on disks made with sfdisk: where my-distro's
# partitions go, a primary partition that becomes logical (1.8.0) with its
# data where it was, and the cases that are refused (nothing written); the
# other Linux's files that name it (PARTUUID, 1.9.0: device names).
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
         dos_convert_write conv_hasname conv_devprefix conv_hdn conv_rewrite conv_what conv_scan \
         conv_apply conv_isimg conv_imgnote shrunk_start img_inroot img_elfok img_tool img_fstab img_dev img_note \
         bak_name conv_rootdev conv_pre_crypt conv_pre_luks conv_pre_lvm conv_pre_onedisk conv_files \
         conv_pre_md md_conf vol_base md_dev img_mddev md_canon md_list md_running; do
	sed -n "/^$f() {/,/^}/p" "$INSTALLER" >>"$W/funcs.sh"
	grep -q "^$f() {" "$W/funcs.sh" || { echo "FAIL my-install has no function $f"; exit 1; }
done
# (1.17.0: and its patterns)
grep -E '^(CONV_NAMERE|CONV_GRUBCFGS)=' "$INSTALLER" >>"$W/funcs.sh"
die() { echo "DIE: $*"; exit 1; }
# (is_windows_part looks at the partition device, which an image file
# doesn't have: blkid finds nothing there, so it says no; the Windows case
# is set in its cache CONV_WIN)
. "$W/funcs.sh"
# dos_convert_write keeps its script in /tmp/my-install-convert.sfdisk: here in $W
eval "$(declare -f dos_convert_write | sed "s#/tmp/my-install-convert.sfdisk#$W/convert.sfdisk#g")"
# (and conv_apply its new file in /tmp/my-install-convert.new)
eval "$(declare -f conv_apply | sed "s#/tmp/my-install-convert.new#$W/convert.new#g")"
# (1.15.0: and img_note its lists in /tmp/my-install-convert.*)
eval "$(declare -f img_note | sed "s#/tmp/my-install-convert\.#$W/convert.#g")"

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
# (DUMP: the last disk, ID 1234abcd)
CONV_N=4
CONV_UUIDS=""
CONV_ONEDISK=0
R=$W/root
mkdir -p "$R/etc/default" "$R/boot/grub"
# scan N FS: conv_scan for the Linux in $R on partition N, its lines joined by ";"
scan() { conv_scan "$R" "$1" "$2" 1234abcd-04 /boot/grub/grub.cfg "" | tr '\n' ';'; }
PU='PARTUUID 1234abcd-04 -> 1234abcd-05'
cat >"$R/etc/fstab" <<'EOF'
# /dev/sda4 was the old root
PARTUUID=1234ABCD-04  /     ext4  defaults  0 1
UUID=1111-2222        /boot/efi vfat defaults 0 2
EOF
printf 'linux /vmlinuz root=UUID=abc ro\n' >"$R/boot/grub/grub.cfg"
expect "an upper-case PARTUUID in fstab" "$(scan 4 ext4)" "fix 4 ext4 partuuid - - /etc/fstab $PU;"
printf 'linux /vmlinuz root=PARTUUID=1234abcd-04 ro\n' >"$R/boot/grub/grub.cfg"
printf '/dev/sdb40 /data ext4 defaults 0 2\n/dev/nvme0n1p4 /home ext4 defaults 0 2\n' >"$R/etc/crypttab"
expect "the PARTUUID in grub.cfg, a device name in crypttab (not sdb40, not in a comment; / by PARTUUID: not shown to be this disk)" \
	"$(scan 4 ext4)" "fix 4 ext4 partuuid - - /etc/fstab $PU;name 4 ext4 /etc/crypttab;fix 4 ext4 partuuid - - /boot/grub/grub.cfg $PU;"
printf '/dev/sdb40 /data ext4 defaults 0 2\n' >"$R/etc/crypttab"
printf '# /dev/sda4\nUUID=x / ext4 defaults 0 1\n' >"$R/etc/fstab"
printf 'linux /vmlinuz root=UUID=abc ro\n' >"$R/boot/grub/grub.cfg"
expect "nothing by UUID" "$(scan 4 ext4)" ""
rm -f "$R/etc/crypttab"

echo "== (1.9.0) device names: the other system's own / is /dev/sda4, the only disk"
cat >"$R/etc/fstab" <<'EOF'
# /dev/sda4 was the old root
/dev/sda4   /         ext4  defaults  0 1
/dev/sda1   /boot/efi vfat  defaults  0 2
/dev/sda44  /data     ext4  defaults  0 2
EOF
cat >"$R/boot/grub/grub.cfg" <<'EOF'
set root='hd0,msdos4'
menuentry Other { linux /boot/vmlinuz root=/dev/sda4 resume=/dev/sda40 ro }
menuentry Old { set root=(hd0,4); linux /boot/vmlinuz root=/dev/sda4 }
menuentry Windows { set root=(hd0,1); chainloader +1 }
menuentry Data { ls (hd0,44) (hd0,msdos41) /dev/sda14 }
EOF
printf 'GRUB_CMDLINE_LINUX="resume=/dev/sda4"\n' >"$R/etc/default/grub"
CONV_ONEDISK=1
expect "fstab, /etc/default/grub and grub.cfg get /dev/sda5, grub.cfg hd0,5 and hd0,msdos5" "$(scan 4 ext4)" \
"fix 4 ext4 - /dev/sda - /etc/fstab /dev/sda4 -> /dev/sda5;\
fix 4 ext4 - /dev/sda - /etc/default/grub /dev/sda4 -> /dev/sda5;\
fix 4 ext4 - /dev/sda 0 /boot/grub/grub.cfg /dev/sda4 -> /dev/sda5, hd0,msdos4 -> hd0,msdos5, hd0,4 -> hd0,5;"
cp -p "$R/etc/fstab" "$W/fstab.orig"; cp -p "$R/boot/grub/grub.cfg" "$W/grub.cfg.orig"
conv_apply "$R/etc/fstab" - /dev/sda - && conv_apply "$R/etc/default/grub" - /dev/sda - &&
	conv_apply "$R/boot/grub/grub.cfg" - /dev/sda 0 || bad "conv_apply"
expect "fstab: / is /dev/sda5, /dev/sda1 and /dev/sda44 and the comment as they were" "$(cat "$R/etc/fstab")" \
"# /dev/sda4 was the old root
/dev/sda5   /         ext4  defaults  0 1
/dev/sda1   /boot/efi vfat  defaults  0 2
/dev/sda44  /data     ext4  defaults  0 2"
expect "grub.cfg: sda5, hd0,msdos5, (hd0,5); sda40, hd0,1, hd0,44, hd0,msdos41, sda14 as they were" "$(cat "$R/boot/grub/grub.cfg")" \
"set root='hd0,msdos5'
menuentry Other { linux /boot/vmlinuz root=/dev/sda5 resume=/dev/sda40 ro }
menuentry Old { set root=(hd0,5); linux /boot/vmlinuz root=/dev/sda5 }
menuentry Windows { set root=(hd0,1); chainloader +1 }
menuentry Data { ls (hd0,44) (hd0,msdos41) /dev/sda14 }"
expect "/etc/default/grub: resume=/dev/sda5" "$(cat "$R/etc/default/grub")" 'GRUB_CMDLINE_LINUX="resume=/dev/sda5"'
cmp -s "$W/fstab.orig" "$R/etc/fstab.before-my-install" && cmp -s "$W/grub.cfg.orig" "$R/boot/grub/grub.cfg.before-my-install" &&
	ok "... the old files are kept as FILE.before-my-install" || bad "... the old files are kept as FILE.before-my-install"
expect "... afterwards nothing names partition 4 any more" "$(scan 4 ext4)" ""

echo "== (1.17.0) a second change of the same file: the first copy stays, this one is numbered"
printf '/dev/sda4 / ext4 defaults 0 1\n' >"$R/etc/fstab"
conv_apply "$R/etc/fstab" - /dev/sda - || bad "conv_apply"
expect "... the oldest copy (.before-my-install) is as it was" "$(cat "$R/etc/fstab.before-my-install")" "$(cat "$W/fstab.orig")"
expect "... this one's copy is .before-my-install.2" "$(cat "$R/etc/fstab.before-my-install.2")" "/dev/sda4 / ext4 defaults 0 1"
conv_apply "$R/etc/fstab" - /dev/sda - && [ -e "$R/etc/fstab.before-my-install.3" ] && ok "... the next one is .3" || bad "... the next one is .3"
rm -f "$R/etc/fstab".before-my-install*

echo "== (1.9.0) PARTUUID and a device name in one file: one copy, the original"
printf '/dev/sda4 / ext4 defaults 0 1\nPARTUUID=1234abcd-04 /mnt ext4 noauto 0 0\n' >"$R/etc/fstab"
rm -f "$R/etc/default/grub"; printf 'linux /vmlinuz root=UUID=abc ro\n' >"$R/boot/grub/grub.cfg"
cp "$R/etc/fstab" "$W/fstab.orig"
expect "one line for both" "$(scan 4 ext4)" "fix 4 ext4 partuuid /dev/sda - /etc/fstab $PU, /dev/sda4 -> /dev/sda5;"
conv_apply "$R/etc/fstab" partuuid /dev/sda - || bad "conv_apply"
expect "... both changed" "$(cat "$R/etc/fstab")" "/dev/sda5 / ext4 defaults 0 1
PARTUUID=1234abcd-05 /mnt ext4 noauto 0 0"
cmp -s "$W/fstab.orig" "$R/etc/fstab.before-my-install" && ok "... the copy is the original" || bad "... the copy is the original"

echo "== (1.9.0) ambiguous names stay, with the warning"
printf 'menuentry Other { set root=(hd0,4); linux /boot/vmlinuz root=/dev/sda4 ro }\n' >"$R/boot/grub/grub.cfg"
CONV_ONEDISK=0
printf 'UUID=abc / ext4 defaults 0 1\n/dev/sda4 /home ext4 defaults 0 2\n' >"$R/etc/fstab"
expect "/ by UUID, more than one disk: nothing changed, both warned" "$(scan 4 ext4)" "name 4 ext4 /etc/fstab;name 4 ext4 /boot/grub/grub.cfg;"
printf '/dev/sda3 / ext4 defaults 0 1\n/dev/sda4 /home ext4 defaults 0 2\n' >"$R/etc/fstab"
expect "/ is /dev/sda3 but the files are on partition 4: not this disk shown" "$(scan 4 ext4)" "name 4 ext4 /etc/fstab;name 4 ext4 /boot/grub/grub.cfg;"
printf '/dev/sda4 / btrfs defaults 0 1\n' >"$R/etc/fstab"
expect "/ is /dev/sda4 but btrfs, the partition ext4: not shown" "$(scan 4 ext4)" "name 4 ext4 /etc/fstab;name 4 ext4 /boot/grub/grub.cfg;"
printf '/dev/sda4 / ext4 defaults 0 1\n/dev/sdb4 / ext4 defaults 0 1\n' >"$R/etc/fstab"
expect "two entries for /: not shown" "$(scan 4 ext4)" "name 4 ext4 /etc/fstab;name 4 ext4 /boot/grub/grub.cfg;"
CONV_ONEDISK=1
printf 'UUID=abc / ext4 defaults 0 1\n' >"$R/etc/fstab"
printf 'menuentry A { set root=(hd0,4) }\nmenuentry B { set root=(hd1,1) }\n' >"$R/boot/grub/grub.cfg"
expect "one disk, but the menu names hd1 too: hd0 not shown" "$(scan 4 ext4)" "name 4 ext4 /boot/grub/grub.cfg;"
CONV_ONEDISK=0

echo "== (1.17.0) one disk: the files of a system whose / is by UUID name only the first disk"
NAME=sda
CONV_ONEDISK=1
printf 'UUID=abc / ext4 defaults 0 1\n/dev/sda4 none swap sw 0 0\n' >"$R/etc/fstab"
printf 'linux /vmlinuz root=UUID=abc resume=/dev/sda4 ro\n' >"$R/boot/grub/grub.cfg"
expect "fstab and grub.cfg get /dev/sda5" "$(scan 4 ext4)" \
	"fix 4 ext4 - /dev/sda - /etc/fstab /dev/sda4 -> /dev/sda5;fix 4 ext4 - /dev/sda - /boot/grub/grub.cfg /dev/sda4 -> /dev/sda5;"
NAME=vda
expect "... also when my-distro calls it vda" "$(conv_devprefix "$R" 4 ext4 /boot/grub/grub.cfg)" /dev/sda
printf 'UUID=abc / ext4 defaults 0 1\n/dev/sda4 none swap sw 0 0\n/dev/sdb1 /backup ext4 noauto 0 0\n' >"$R/etc/fstab"
expect "... not when its files name a second disk too (sdb)" "$(scan 4 ext4)" "name 4 ext4 /etc/fstab;name 4 ext4 /boot/grub/grub.cfg;"
printf 'UUID=abc / ext4 defaults 0 1\n/dev/sdb4 none swap sw 0 0\n' >"$R/etc/fstab"
printf 'linux /vmlinuz root=UUID=abc ro\n' >"$R/boot/grub/grub.cfg"
expect "... not /dev/sdb (not the first disk's name)" "$(scan 4 ext4)" "name 4 ext4 /etc/fstab;"
NAME=nvme0n1
printf 'UUID=abc / ext4 defaults 0 1\n/dev/sda4 none swap sw 0 0\n' >"$R/etc/fstab"
expect "... not /dev/sda on an NVMe disk" "$(scan 4 ext4)" "name 4 ext4 /etc/fstab;"
printf 'UUID=abc / ext4 defaults 0 1\n/dev/nvme0n1p4 none swap sw 0 0\n' >"$R/etc/fstab"
expect "... /dev/nvme0n1p4 on an NVMe disk" "$(scan 4 ext4)" "fix 4 ext4 - /dev/nvme0n1p - /etc/fstab /dev/nvme0n1p4 -> /dev/nvme0n1p5;"
CONV_ONEDISK=0
expect "... more than one disk: not" "$(scan 4 ext4)" "name 4 ext4 /etc/fstab;"
NAME=sda

echo "== (1.17.0) an encrypted system: its crypttab opens its / from /dev/sdb4"
printf '/dev/mapper/croot / ext4 defaults 0 1\n/dev/mapper/cswap none swap sw 0 0\n' >"$R/etc/fstab"
printf 'croot /dev/sdb4 none luks\ncswap /dev/sdb3 /dev/urandom swap\n' >"$R/etc/crypttab"
expect "the LUKS volume on 4: sdb is this disk; crypttab gets /dev/sdb5" "$(scan 4:luks ext4)" \
	"fix 4:luks ext4 - /dev/sdb - /etc/crypttab /dev/sdb4 -> /dev/sdb5;"
expect "... not when the volume is on partition 3" "$(conv_devprefix "$R" 3:luks ext4 "")" -
printf '/dev/mapper/croot / btrfs defaults 0 1\n' >"$R/etc/fstab"
expect "... not when its / is another filesystem type" "$(conv_devprefix "$R" 4:luks ext4 "")" -
printf 'UUID=abc / ext4 defaults 0 1\n' >"$R/etc/fstab"
expect "... not when its / is by UUID" "$(conv_devprefix "$R" 4:luks ext4 "")" -
printf '/dev/mapper/croot / ext4 defaults 0 1\n' >"$R/etc/fstab"
printf 'croot /dev/sdb4 none luks\ncroot /dev/sdc4 none luks\n' >"$R/etc/crypttab"
expect "... not when its crypttab names it twice" "$(conv_devprefix "$R" 4:luks ext4 "")" -
printf 'croot UUID=1234 none luks\n' >"$R/etc/crypttab"
expect "... not when its crypttab opens it by UUID" "$(conv_devprefix "$R" 4:luks ext4 "")" -
printf '/dev/sda4 / ext4 defaults 0 1\n' >"$R/etc/fstab"
expect "... a plain name for / on a LUKS volume: not" "$(conv_devprefix "$R" 4:luks ext4 "")" -
expect "... an LVM one without its LVM backup: not" "$(conv_devprefix "$R" 4:luks:vg/root ext4 "")" -
rm -f "$R/etc/crypttab"

echo "== (1.9.0) another Linux on partition 2 that calls this disk sdb"
cat >"$R/etc/fstab" <<'EOF'
/dev/sdb2  /          ext4  defaults  0 1
/dev/sdb4  /home      ext4  defaults  0 2
/dev/sda4  /mnt/stick ext4  noauto    0 0
EOF
printf 'linux /vmlinuz root=/dev/sdb2 ro\n' >"$R/boot/grub/grub.cfg"
expect "its /dev/sdb4 is changed, /dev/sda4 (another disk) stays and is warned" "$(scan 2 ext4)" \
	"fix 2 ext4 - /dev/sdb - /etc/fstab /dev/sdb4 -> /dev/sdb5;name 2 ext4 /etc/fstab;"
conv_apply "$R/etc/fstab" - /dev/sdb - || bad "conv_apply"
expect "... fstab" "$(awk '{ print $1 }' "$R/etc/fstab" | tr '\n' ' ')" "/dev/sdb2 /dev/sdb5 /dev/sda4 "

echo "== (1.9.0) NVMe names"
printf '/dev/nvme0n1p4 / ext4 defaults 0 1\n' >"$R/etc/fstab"
printf 'home /dev/nvme0n1p41 none luks\ndata /dev/nvme0n1p4 none luks\nold /dev/nvme10n1p4 none luks\n' >"$R/etc/crypttab"
rm -f "$R/boot/grub/grub.cfg"
expect "p4 changed, p41 not; nvme10n1p4 (another disk) warned" "$(scan 4 ext4)" \
	"fix 4 ext4 - /dev/nvme0n1p - /etc/fstab /dev/nvme0n1p4 -> /dev/nvme0n1p5;\
fix 4 ext4 - /dev/nvme0n1p - /etc/crypttab /dev/nvme0n1p4 -> /dev/nvme0n1p5;name 4 ext4 /etc/crypttab;"
conv_apply "$R/etc/crypttab" - /dev/nvme0n1p - || bad "conv_apply"
expect "... crypttab" "$(awk '{ print $2 }' "$R/etc/crypttab" | tr '\n' ' ')" "/dev/nvme0n1p41 /dev/nvme0n1p5 /dev/nvme10n1p4 "
rm -f "$R/etc/crypttab"

echo "== (1.9.0) GRUB's disk from grub-mkconfig's search lines (UUIDs of this disk)"
U4=0b5e1d3a-1111-2222-3333-444455556666
CONV_UUIDS="1 ABCD-1234
4 $U4"
printf 'UUID=%s / ext4 defaults 0 1\n' "$U4" >"$R/etc/fstab"
cat >"$R/boot/grub/grub.cfg" <<EOF
menuentry Other {
	set root='hd1,msdos4'
	search --no-floppy --fs-uuid --set=root --hint-bios=hd1,msdos4 --hint-baremetal=ahci1,msdos4 $U4
	linux /boot/vmlinuz root=UUID=$U4 ro
}
menuentry Stick { set root=(hd10,4) }
menuentry Data { ls (hd1,41) }
EOF
expect "hd1 is this disk: hd1,msdos4 changed; hd10,4 (another disk) warned" "$(scan 4 ext4)" \
	"fix 4 ext4 - - 1 /boot/grub/grub.cfg hd1,msdos4 -> hd1,msdos5;name 4 ext4 /boot/grub/grub.cfg;"
conv_apply "$R/boot/grub/grub.cfg" - - 1 || bad "conv_apply"
expect "... grub.cfg" "$(grep -o -E '\(?hd[0-9]+,(msdos)?[0-9]+' "$R/boot/grub/grub.cfg" | tr '\n' ' ')" \
	"hd1,msdos5 hd1,msdos5 (hd10,4 (hd1,41 "
cat >"$R/boot/grub/grub.cfg" <<EOF
search --no-floppy --fs-uuid --set=root --hint-bios=hd1,msdos4 $U4
search --no-floppy --fs-uuid --set=root --hint-bios=hd0,msdos1 ABCD-1234
EOF
expect "two GRUB disks for this one: not shown" "$(scan 4 ext4)" "name 4 ext4 /boot/grub/grub.cfg;"
CONV_UUIDS=""

echo "== (1.14.0) resume settings elsewhere: initramfs-tools, uswsusp, dracut, kernel/cmdline, systemd-boot, openSUSE"
R=$W/root2
rm -rf "$R"
mkdir -p "$R/etc/initramfs-tools/conf.d" "$R/etc/dracut.conf.d" "$R/etc/kernel" "$R/etc/sysconfig" "$R/boot/loader/entries"
CONV_N=4; CONV_UUIDS=""; CONV_ONEDISK=0
printf '/dev/sda4 / ext4 defaults 0 1\n' >"$R/etc/fstab"
printf '# RESUME=/dev/sda4\nRESUME=/dev/sda4\n' >"$R/etc/initramfs-tools/conf.d/resume"
printf 'resume device = /dev/sda4\nresume offset = 4\n' >"$R/etc/uswsusp.conf"
printf 'add_dracutmodules+=" resume "\nkernel_cmdline="resume=/dev/sda4 quiet"\n' >"$R/etc/dracut.conf.d/50-resume.conf"
printf 'root=/dev/sda2 resume=/dev/sda4 quiet\n' >"$R/etc/kernel/cmdline"
printf 'title X\nlinux /vmlinuz\noptions root=UUID=abc resume=/dev/sda4 rw\n' >"$R/boot/loader/entries/x.conf"
printf 'DEFAULT_APPEND="root=/dev/sda2 resume=/dev/sda4"\n' >"$R/etc/sysconfig/bootloader"
expect "all seven files are found, device name changed (sda is this disk: / is /dev/sda4)" \
	"$(conv_scan "$R" 4 ext4 1234abcd-04 "" "" | awk '{ print $7 }' | tr '\n' ' ')" \
	"/etc/fstab /etc/initramfs-tools/conf.d/resume /etc/uswsusp.conf /etc/kernel/cmdline /etc/sysconfig/bootloader /boot/loader/entries/x.conf /etc/dracut.conf.d/50-resume.conf "
for f in /etc/fstab /etc/initramfs-tools/conf.d/resume /etc/uswsusp.conf /etc/dracut.conf.d/50-resume.conf /etc/kernel/cmdline \
         /etc/sysconfig/bootloader /boot/loader/entries/x.conf; do
	conv_apply "$R$f" - /dev/sda - || bad "conv_apply $f"
done
expect "initramfs-tools: RESUME=/dev/sda5, the comment stays" "$(cat "$R/etc/initramfs-tools/conf.d/resume")" "# RESUME=/dev/sda4
RESUME=/dev/sda5"
expect "uswsusp: resume device = /dev/sda5" "$(head -n 1 "$R/etc/uswsusp.conf")" "resume device = /dev/sda5"
expect "dracut: kernel_cmdline resume=/dev/sda5" "$(grep kernel_cmdline "$R/etc/dracut.conf.d/50-resume.conf")" 'kernel_cmdline="resume=/dev/sda5 quiet"'
expect "/etc/kernel/cmdline: resume=/dev/sda5, root=/dev/sda2 stays" "$(cat "$R/etc/kernel/cmdline")" "root=/dev/sda2 resume=/dev/sda5 quiet"
expect "systemd-boot entry: options resume=/dev/sda5" "$(grep ^options "$R/boot/loader/entries/x.conf")" "options root=UUID=abc resume=/dev/sda5 rw"
expect "openSUSE bootloader file" "$(cat "$R/etc/sysconfig/bootloader")" 'DEFAULT_APPEND="root=/dev/sda2 resume=/dev/sda5"'
expect "... afterwards nothing names partition 4 any more" "$(conv_scan "$R" 4 ext4 1234abcd-04 "" "" | tr '\n' ';')" ""
# the same on a Linux whose / is by UUID (names not shown to be this disk's): nothing changed, warned
printf 'UUID=abc / ext4 defaults 0 1\n' >"$R/etc/fstab"
printf 'RESUME=/dev/sda4\n' >"$R/etc/initramfs-tools/conf.d/resume"
printf 'resume device = /dev/sda4\n' >"$R/etc/uswsusp.conf"
printf 'kernel_cmdline="resume=/dev/sda4"\n' >"$R/etc/dracut.conf.d/50-resume.conf"
printf 'resume=/dev/sda4\n' >"$R/etc/kernel/cmdline"
printf 'options resume=/dev/sda4\n' >"$R/boot/loader/entries/x.conf"
printf 'DEFAULT_APPEND="resume=/dev/sda4"\n' >"$R/etc/sysconfig/bootloader"
expect "/ by UUID: no resume file is changed, each is warned" \
	"$(conv_scan "$R" 4 ext4 1234abcd-04 "" "" | awk '{ print $1 }' | sort | uniq -c | tr -s ' ' | tr '\n' ';')" " 6 name;"
# UUID / PARTUUID forms need no change
printf '/dev/sda4 / ext4 defaults 0 1\n' >"$R/etc/fstab"
printf 'RESUME=UUID=1111-2222\n' >"$R/etc/initramfs-tools/conf.d/resume"
printf 'resume device = /dev/disk/by-uuid/1111-2222\n' >"$R/etc/uswsusp.conf"
printf 'kernel_cmdline="resume=UUID=1111-2222"\n' >"$R/etc/dracut.conf.d/50-resume.conf"
printf 'resume=PARTUUID=5555-02\n' >"$R/etc/kernel/cmdline"
printf 'options resume=UUID=1111-2222\n' >"$R/boot/loader/entries/x.conf"
printf 'DEFAULT_APPEND="resume=/dev/sda44"\n' >"$R/etc/sysconfig/bootloader"
expect "resume by UUID, PARTUUID, by-uuid path, /dev/sda44: left alone (only fstab is changed)" \
	"$(conv_scan "$R" 4 ext4 1234abcd-04 "" "" | awk '{ print $7 }' | tr '\n' ' ')" "/etc/fstab "
# the note: for initramfs-tools, dracut and uswsusp files only
for f in /etc/initramfs-tools/conf.d/resume /etc/uswsusp.conf /etc/dracut.conf /etc/dracut.conf.d/x.conf /@/etc/initramfs-tools/conf.d/resume \
         /etc/crypttab /@/etc/crypttab /etc/mdadm/mdadm.conf /etc/mdadm.conf; do
	conv_isimg "$f" && ok "conv_isimg $f" || bad "conv_isimg $f"
done
for f in /etc/fstab /etc/default/grub /etc/kernel/cmdline /boot/loader/entries/x.conf /etc/sysconfig/bootloader /boot/grub/grub.cfg; do
	conv_isimg "$f" && bad "conv_isimg $f (not an initramfs setting)" || ok "conv_isimg $f is not"
done
: >"$W/img.list"
expect "no note when no such file changed" "$(conv_imgnote "$W/img.list")" ""
printf '/dev/vda5: /etc/initramfs-tools/conf.d/resume\n' >"$W/img.list"
expect "the note says update-initramfs, dracut -f, and lists the file (3 lines)" \
	"$(conv_imgnote "$W/img.list" | grep -c -e 'update-initramfs -u' -e 'dracut -f' -e '  /dev/vda5: /etc/initramfs-tools/conf.d/resume')" 3
expect "(1.15.0) ... and why it could not be made again here" \
	"$(conv_imgnote "$W/img.list" '/dev/vda5: it has no /bin/sh' | grep -c -e 'could not be made again here' -e '^  /dev/vda5: it has no /bin/sh$')" 2
CONV_N=4

echo "== (1.15.0) the other Linux's initramfs: paths in its root, its programs, its tool, its fstab"
R=$W/root3
rm -rf "$R"
mkdir -p "$R/usr/bin" "$R/usr/sbin" "$R/etc" "$R/boot"
ln -s usr/bin "$R/bin"
ln -s /usr/sbin "$R/sbin"                  # absolute: must stay in $R
printf 'x\n' >"$R/usr/bin/dash"
ln -s dash "$R/usr/bin/sh"
printf 'x\n' >"$R/usr/sbin/update-grub2"
ln -s /usr/sbin/update-grub2 "$R/usr/sbin/update-grub"
ln -s /etc/passwd "$R/etc/pw"
ln -s loop2 "$R/etc/loop1"; ln -s loop1 "$R/etc/loop2"
expect "img_inroot /bin/sh: bin -> usr/bin, sh -> dash" "$(img_inroot "$R" /bin/sh)" /usr/bin/dash
expect "img_inroot /sbin/update-grub: absolute links stay in the root" "$(img_inroot "$R" /sbin/update-grub)" /usr/sbin/update-grub2
expect "img_inroot /etc/pw -> /etc/passwd: in the root, not this system's" "$(img_inroot "$R" /etc/pw)" /etc/passwd
expect "img_inroot /bin/../etc: .. after the link, as the kernel does" "$(img_inroot "$R" /bin/../etc)" /usr/etc
expect "img_inroot of a missing file: its path" "$(img_inroot "$R" /usr/sbin/nothing)" /usr/sbin/nothing
img_inroot "$R" /etc/loop1 >/dev/null && bad "img_inroot: a loop of links fails" || ok "img_inroot: a loop of links fails"
expect "img_inroot with no root (this system's /)" "$(img_inroot "" /)" /
# ELF headers: this computer's own /bin/sh; a script; an ARM64 program (machine 0xb7); 32-bit x86
img_elfok "$(img_inroot "" /bin/sh)" && ok "img_elfok: this system's /bin/sh" || bad "img_elfok: this system's /bin/sh"
img_elfok "$R/usr/bin/dash" && bad "img_elfok: a text file is not a program" || ok "img_elfok: a text file is not a program"
printf '\177ELF\002\001\001\000\000\000\000\000\000\000\000\000\002\000\267\000' >"$W/arm64"
img_elfok "$W/arm64" && bad "img_elfok: ARM64 is not for this processor" || ok "img_elfok: ARM64 is not for this processor"
printf '\177ELF\001\001\001\000\000\000\000\000\000\000\000\000\002\000\003\000' >"$W/i386"
img_elfok "$W/i386" && bad "img_elfok: 32-bit x86 is not" || ok "img_elfok: 32-bit x86 is not"
printf '\177ELF\002\001\001\000\000\000\000\000\000\000\000\000\003\000\076\000' >"$W/x8664"
img_elfok "$W/x8664" && ok "img_elfok: an x86-64 header" || bad "img_elfok: an x86-64 header"
img_tool "$R" >/dev/null && bad "img_tool: none" || ok "img_tool: none"
printf '#!/bin/sh\n' >"$R/usr/bin/dracut"
img_tool "$R" >/dev/null && bad "img_tool: dracut not executable: none" || ok "img_tool: dracut not executable: none"
chmod 755 "$R/usr/bin/dracut"
expect "img_tool: dracut (Fedora, openSUSE)" "$(img_tool "$R")" "dracut -f --regenerate-all"
printf '#!/bin/sh\n' >"$R/usr/bin/mkinitcpio"; chmod 755 "$R/usr/bin/mkinitcpio"
expect "img_tool: mkinitcpio before dracut (Arch)" "$(img_tool "$R")" "mkinitcpio -P"
printf '#!/bin/sh\n' >"$R/usr/sbin/update-initramfs"; chmod 755 "$R/usr/sbin/update-initramfs"
expect "img_tool: update-initramfs first (Debian, Ubuntu), also through /sbin -> /usr/sbin" "$(img_tool "$R")" "update-initramfs -u -k all"
cat >"$R/etc/fstab" <<'EOF'
# / was on /dev/sda4
/dev/sda5 / ext4 errors=remount-ro 0 1
UUID=1111-2222 /boot/efi vfat umask=0077 0 1
LABEL=boot /boot ext4
/dev/sda6 /home ext4 defaults 0 2
/dev/sda7 /home ext4 defaults 0 2
EOF
expect "img_fstab /" "$(img_fstab "$R/etc/fstab" /)" "/dev/sda5 ext4 errors=remount-ro"
expect "img_fstab /boot/efi" "$(img_fstab "$R/etc/fstab" /boot/efi)" "UUID=1111-2222 vfat umask=0077"
expect "img_fstab /boot: no options, defaults" "$(img_fstab "$R/etc/fstab" /boot)" "LABEL=boot ext4 defaults"
expect "img_fstab /home twice: many" "$(img_fstab "$R/etc/fstab" /home)" many
expect "img_fstab /usr: none" "$(img_fstab "$R/etc/fstab" /usr)" ""
# img_dev: the other system's device name with the number, on this disk ($P)
P_SAVED=$P
if [ -b /dev/loop0 ]; then
	P=/dev/loop
	expect "img_dev /dev/sda0 (that system's name for this disk is /dev/sda): /dev/loop0" "$(img_dev /dev/sda0 /dev/sda)" /dev/loop0
else
	echo "(skipped: img_dev's device name case needs a /dev/loop0)"
fi
P=/dev/nothere
for s in "/dev/sda5 -" "/dev/sdb5 /dev/sda" "/dev/sda5x /dev/sda" "/dev/mapper/root /dev/sda" "/dev/sda /dev/sda" \
         "UUID=a\\x20b -" "LABEL= -" "tmpfs -" "LABEL=no-such-label-at-all-$$ -"; do
	img_dev ${s% *} ${s##* } >/dev/null && bad "img_dev ${s% *} (prefix ${s##* }) is not found" || ok "img_dev ${s% *} (prefix ${s##* }) is not found"
done
# the end's note: made again, and what to do for the others
printf '/dev/vda5: /etc/initramfs-tools/conf.d/resume\n/dev/vda7: /@/etc/dracut.conf\n' >"$W/convert.initramfs"
printf '/dev/vda5 ok update-initramfs -u -k all: /boot/initrd.img-6.1.0-9-amd64 /boot/initrd.img-6.1.0-10-amd64\n/dev/vda7 fail: it has no /bin/sh\n' \
	>"$W/convert.rebuilt"
NOTE=$(img_note)
printf '%s\n' "$NOTE" | grep -q -F 'The start-up image (initramfs) of the other system on /dev/vda5 was made again' &&
	printf '%s\n' "$NOTE" | grep -q -F '(update-initramfs -u -k all)' &&
	printf '%s\n' "$NOTE" | grep -q -F 'FILE.my-distro-bak: /boot/initrd.img-6.1.0-9-amd64 /boot/initrd.img-6.1.0-10-amd64' &&
	ok "img_note: vda5's was made again, with the tool and the files" || bad "img_note: vda5's was made again ($NOTE)"
printf '%s\n' "$NOTE" | grep -q -x -F '  /dev/vda7: it has no /bin/sh' && printf '%s\n' "$NOTE" | grep -q -x -F '  /dev/vda7: /@/etc/dracut.conf' &&
	! printf '%s\n' "$NOTE" | grep -q -x -F '  /dev/vda5: /etc/initramfs-tools/conf.d/resume' &&
	ok "img_note: vda7's not, why, and only its file in the note" || bad "img_note: vda7's not ($NOTE)"
: >"$W/convert.rebuilt"
expect "img_note: nothing tried (rebuilt list empty): the note for both (2 files)" \
	"$(img_note | grep -c -x -e '  /dev/vda5: /etc/initramfs-tools/conf.d/resume' -e '  /dev/vda7: /@/etc/dracut.conf')" 2
P=$P_SAVED

echo "== (1.9.0) conv_rewrite's edges"
expect "at the line's start and end, twice" "$(printf 'hd0,4,hd0,4 /dev/sda4\n/dev/sda4/dev/sda4\n' | conv_rewrite /dev/sda 0 | tr '\n' ' ')" \
	"hd0,5,hd0,5 /dev/sda5 /dev/sda5/dev/sda5 "
expect "not hd0,40, xhd0,4, /dev/sda45, /dev/sdaa4 (another disk)" \
	"$(printf 'hd0,40 xhd0,4 /dev/sda45 /dev/sdaa4\n' | conv_rewrite /dev/sda 0)" "hd0,40 xhd0,4 /dev/sda45 /dev/sdaa4"
printf '/dev/sdaa4 /x ext4 defaults 0 0\n' | conv_hasname && ok "... /dev/sdaa4 is still found (warned)" || bad "... /dev/sdaa4 is still found (warned)"
expect "comments stay" "$(printf '  # /dev/sda4 (hd0,4)\n' | conv_rewrite /dev/sda 0)" "  # /dev/sda4 (hd0,4)"
CONV_N=2
expect "partition 2 (the last by position in slot 2): /dev/sda2 -> /dev/sda5" "$(printf '/dev/sda2 /dev/sda4 hd0,msdos2\n' | conv_rewrite /dev/sda 0)" \
	"/dev/sda5 /dev/sda4 hd0,msdos5"
CONV_N=4

echo
if [ "$FAILS" = 0 ]; then echo "== all passed"; else echo "== $FAILS failed; the end of sfdisk's output:"; tail -40 "$LOG"; fi
[ "$FAILS" = 0 ]
