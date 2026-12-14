#!/bin/bash
# (1.16.0) my-install's btrfs over several disks: which partition can be made
# smaller (find_shrinkable, btrfs_min) and making it smaller (btrfs_shrink),
# on loop devices, without a VM:
#   sudo bash tests/t_btrfs_multi.sh
# Needs root (loop devices, mount), sfdisk, mkfs.btrfs and btrfs (btrfs-progs),
# losetup -P, blkid. Disk A (a GPT image, its partition 1) and other loop
# devices as the other disks. Checks: RAID1 over A1 and B is offered with a
# minimum from A1's share and gets smaller (only A1's device, the files the
# same, btrfs check clean); with B missing it is not offered; a RAID1 whose
# other disk has no unallocated room is refused, and says why; data "single"
# over two disks is offered and gets smaller. (1.17.0) RAID5 and RAID6 are
# offered and get smaller; refused with errors in btrfs' device stats, and a
# RAID6 whose other disks have no room; the missing disk's message says what
# to do.
set -u
[ "$(id -u)" = 0 ] || { echo "needs root: sudo bash $0"; exit 2; }
HERE=$(cd "$(dirname "$0")" && pwd)
INSTALLER=$HERE/../desktop/overlay/usr/sbin/my-install
W=$(mktemp -d)
FAILS=0
ok() { echo "PASS $1"; }
bad() { echo "FAIL $1"; FAILS=$((FAILS + 1)); }
cleanup() {
	grep -o " $W[^ ]*" /proc/mounts | sort -r | while read -r m; do umount -l "$m"; done
	for f in "$W"/*.img; do
		for l in $(losetup -j "$f" 2>/dev/null | cut -d: -f1); do losetup -d "$l"; done
	done
	btrfs device scan --forget >/dev/null 2>&1
	rm -rf "$W"
}
trap cleanup EXIT

# my-install's functions, as they are (their mount points and files in $W)
for f in run partfield shrunk_start btrfs_min btrfs_shrink find_shrinkable; do
	sed -n "/^$f() {/,/^}/p" "$INSTALLER" >>"$W/funcs.sh"
	grep -q "^$f() {" "$W/funcs.sh" || { echo "FAIL my-install has no function $f"; exit 1; }
done
sed -i -e "s#/tmp/my-install-#$W/my-install-#g" -e "s#/mnt/shrink#$W/mnt-shrink#g" "$W/funcs.sh"
. "$W/funcs.sh"
die() { echo "DIE: $*"; exit 1; }
LOG=$W/log
: >"$LOG"
BESIDE_MIN_MB=1024             # (small disks here; my-install wants 8 GB)
SECTOR=512
ALIGN=2048
LABEL=gpt

# (the kernel here may be older than btrfs-progs' defaults)
MKOPT=""
mkfs.btrfs -O list-all 2>&1 | grep -q block-group-tree && MKOPT="-O ^block-group-tree"
mkbtrfs() { btrfs device scan --forget >/dev/null 2>&1; mkfs.btrfs -q -f -K $MKOPT "$@" >/dev/null; }
newloop() {   # newloop NAME SIZE: a loop device over a new image file
	truncate -s "$2" "$W/$1.img"
	losetup -f --show -P "$W/$1.img" || { echo "FAIL losetup" >&2; exit 1; }
}

# (partitioned as a file, then the loop device: no partition table re-read)
truncate -s 8G "$W/a.img"
sfdisk -q "$W/a.img" <<EOF >/dev/null
label: gpt
start=2048, type=0FC63DAF-8483-4772-8E79-3D69D8477DE4
EOF
A=$(losetup -f --show -P "$W/a.img") || { echo "FAIL losetup"; exit 1; }
P=${A}p
for _ in 1 2 3 4 5; do [ -b "${P}1" ] && break; sleep 1; done
DISK=$A
DUMP=$(sfdisk -d "$A")
B=$(newloop b 4G)
mkdir -p "$W/m"

fill() {   # fill MB: a file of that many MB on the btrfs on A1; prints its checksum
	mount -t btrfs "${P}1" "$W/m" || return 1
	head -c "$(($1 * 1048576))" /dev/urandom >"$W/m/file"
	sync -f "$W/m/file"   # (this filesystem only: a global sync can hang on another device)
	sha256sum "$W/m/file" | cut -c1-16
	umount "$W/m"
}
sum() { mount -t btrfs -o ro "${P}1" "$W/m" && sha256sum "$W/m/file" | cut -c1-16; umount "$W/m"; }
offer() {   # find_shrinkable: CANDS and what it said
	CANDS=""
	find_shrinkable >"$W/out" 2>&1
	sed 's/^/    /' "$W/out"
	[ -n "$CANDS" ] && echo "    CANDS: $CANDS"
}

echo "== RAID1 over A1 and B: offered, A1 made smaller"
mkbtrfs -d raid1 -m raid1 "${P}1" "$B" || { echo "FAIL mkfs.btrfs"; exit 1; }
btrfs device scan >/dev/null 2>&1
s1=$(fill 300)
offer
set -- $(printf '%s' "$CANDS" | head -n 1)
[ "${1:-}" = 1 ] && [ "${2:-}" = btrfs ] && ok "A1 is offered" || bad "A1 is offered: $(cat "$W/out")"
size_mb=$(( $(partfield 1 size) / ALIGN ))
can=${3:-0}
# (the minimum: what A1's share uses, about 300 MB and its metadata, and 1 GB;
# then 10% and at least 2 GB of room)
[ "$can" -ge $((size_mb - 300 - 1024 - 2048 - 1024 - 300)) ] && [ "$can" -le $((size_mb - 1024 - 2048)) ] &&
	ok "... up to $can MB of $size_mb MB (the minimum from A1's share)" || bad "... up to $can MB of $size_mb MB"
new=$(( (size_mb - 2048) * 1048576 ))
( btrfs_shrink "${P}1" "$new" ) >"$W/out" 2>&1 && ok "btrfs_shrink made it $((size_mb - 2048)) MB" ||
	bad "btrfs_shrink: $(cat "$W/out"); $(tail -5 "$LOG")"
show=$(btrfs filesystem show --raw "${P}1" 2>&1)
echo "$show" | sed 's/^/    /'
[ "$(echo "$show" | awk -v a="${P}1" '$1 == "devid" && $NF == a { print $4 }')" = "$new" ] &&
	ok "... A1's device is that size" || bad "... A1's device size"
[ "$(echo "$show" | awk -v b="$B" '$1 == "devid" && $NF == b { print $4 }')" = 4294967296 ] &&
	ok "... B's is as it was" || bad "... B's size"
[ "$(sum)" = "$s1" ] && ok "... the file is the same" || bad "... the file"
btrfs check --readonly "${P}1" >"$W/check" 2>&1 && ok "... btrfs check is clean" || bad "... btrfs check: $(tail -3 "$W/check")"

echo "== B missing: not offered"
losetup -d "$B"
btrfs device scan --forget >/dev/null 2>&1
offer
[ -z "$CANDS" ] && grep -q "some of its disks are not here" "$W/out" && grep -q "btrfs device remove missing" "$W/out" &&
	ok "it says so and what to do, A1 is not offered" ||
	bad "missing: $(cat "$W/out")"
B=$(losetup -f --show "$W/b.img")

echo "== (1.17.0) RAID5 over A1, B, C: offered, A1 made smaller"
C=$(newloop c 4G)
mkbtrfs -d raid5 -m raid1 "${P}1" "$B" "$C" || { echo "FAIL mkfs.btrfs raid5"; exit 1; }
btrfs device scan >/dev/null 2>&1
s1=$(fill 300)
offer
set -- $(printf '%s' "$CANDS" | head -n 1)
[ "${1:-}" = 1 ] && ok "A1 is offered" || bad "RAID5 offered: $(cat "$W/out")"
( btrfs_shrink "${P}1" "$new" ) >"$W/out" 2>&1 && ok "btrfs_shrink made it smaller" ||
	bad "btrfs_shrink RAID5: $(cat "$W/out"); $(tail -5 "$LOG")"
[ "$(btrfs filesystem show --raw "${P}1" 2>&1 | awk -v a="${P}1" '$1 == "devid" && $NF == a { print $4 }')" = "$new" ] &&
	ok "... A1's device is that size" || bad "... A1's device size (RAID5)"
[ "$(sum)" = "$s1" ] && ok "... the file is the same" || bad "... the file (RAID5)"
btrfs check --readonly "${P}1" >"$W/check" 2>&1 && ok "... btrfs check is clean" || bad "... btrfs check: $(tail -3 "$W/check")"

echo "== (1.17.0) the same with errors in btrfs' device stats: refused, it says why"
btrfs() {   # (the real btrfs, but device stats as after a read error on B)
	command btrfs "$@"; _r=$?
	[ "${1:-} ${2:-}" = "device stats" ] && echo "[$B].read_io_errs    3"
	return $_r
}
offer
unset -f btrfs
[ -z "$CANDS" ] && grep -q "btrfs has recorded errors on its disks (\[$B\].read_io_errs)" "$W/out" && grep -q "btrfs scrub start" "$W/out" &&
	ok "it says why" || bad "RAID5 with errors: $(cat "$W/out")"

echo "== (1.17.0) RAID6 over A1, B, C, E: offered, A1 made smaller"
E=$(newloop e 4G)
mkbtrfs -d raid6 -m raid1c3 "${P}1" "$B" "$C" "$E" || { echo "FAIL mkfs.btrfs raid6"; exit 1; }
btrfs device scan >/dev/null 2>&1
s1=$(fill 300)
offer
set -- $(printf '%s' "$CANDS" | head -n 1)
[ "${1:-}" = 1 ] && ok "A1 is offered" || bad "RAID6 offered: $(cat "$W/out")"
( btrfs_shrink "${P}1" "$new" ) >"$W/out" 2>&1 && ok "btrfs_shrink made it smaller" ||
	bad "btrfs_shrink RAID6: $(cat "$W/out"); $(tail -5 "$LOG")"
[ "$(sum)" = "$s1" ] && ok "... the file is the same" || bad "... the file (RAID6)"
btrfs check --readonly "${P}1" >"$W/check" 2>&1 && ok "... btrfs check is clean" || bad "... btrfs check: $(tail -3 "$W/check")"

echo "== (1.17.0) RAID6 whose other disks have no unallocated room: refused"
F1=$(newloop f1 1300M); F2=$(newloop f2 1300M)
mkbtrfs -d raid6 -m raid1c3 "${P}1" "$C" "$F1" "$F2" || { echo "FAIL mkfs.btrfs raid6"; exit 1; }
btrfs device scan >/dev/null 2>&1
fill 1500 >/dev/null
offer
grep -q "needs 2 other disk(s) with 1 GB of unallocated room" "$W/out" && [ -z "$CANDS" ] &&
	ok "it says why" || { bad "RAID6, no room: $(cat "$W/out")"; tail -40 "$LOG"; }

echo "== RAID1 whose other disk has no unallocated room: refused"
D=$(newloop d 1300M)
mkbtrfs -d raid1 -m raid1 "${P}1" "$D" || { echo "FAIL mkfs.btrfs"; exit 1; }
btrfs device scan >/dev/null 2>&1
fill 700 >/dev/null
offer
[ -z "$CANDS" ] && grep -q "needs 1 other disk(s) with 1 GB of unallocated room for the copies, it has 0" "$W/out" &&
	ok "it says why" || { bad "RAID1, no room: $(cat "$W/out")"; tail -40 "$LOG"; }

echo "== data single, metadata RAID1 over A1 and B: offered, A1 made smaller"
mkbtrfs -d single -m raid1 "${P}1" "$B" || { echo "FAIL mkfs.btrfs"; exit 1; }
btrfs device scan >/dev/null 2>&1
s1=$(fill 300)
offer
set -- $(printf '%s' "$CANDS" | head -n 1)
[ "${1:-}" = 1 ] && ok "A1 is offered" || bad "single: $(cat "$W/out")"
( btrfs_shrink "${P}1" "$new" ) >"$W/out" 2>&1 && ok "btrfs_shrink made it smaller" ||
	bad "btrfs_shrink: $(cat "$W/out"); $(tail -5 "$LOG")"
[ "$(sum)" = "$s1" ] && ok "... the file is the same" || bad "... the file"
btrfs check --readonly "${P}1" >"$W/check" 2>&1 && ok "... btrfs check is clean" || bad "... btrfs check: $(tail -3 "$W/check")"

echo
if [ "$FAILS" = 0 ]; then echo "== all passed"; else echo "== $FAILS failed; the end of the log:"; tail -40 "$LOG"; fi
[ "$FAILS" = 0 ]
