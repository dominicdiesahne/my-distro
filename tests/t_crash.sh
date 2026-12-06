#!/bin/bash
# The crash report script (/usr/lib/my-distro/crash) without a VM and
# without root: bash tests/t_crash.sh
# 1.9.0: a crashed process its user may not read (dump mode 2) gets a
# report too: a guarded program (its file in a .my-guard folder) under its
# own name, with a backtrace without function arguments; any other one
# (set-user-ID and the like) without a backtrace, its core dump not even
# written. A normal crash (mode 1, or no mode: the core_pattern of 1.8.0)
# is reported as before. The script runs on a copy with its folder in a
# temporary one; gdb, logger and in-session are stand-ins that write down
# how they were called (gdb has a core dump to read only when it is called).
# Runs as the files' owner: whether root owns the .my-guard folder ([ -O ])
# and the modes the kernel gives are only checked on the live system
# (tests/t_live.py).
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
CRASH=$HERE/../desktop/overlay/usr/lib/my-distro/crash
W=$(mktemp -d)
PIDS=""
trap 'for p in $PIDS; do kill $p 2>/dev/null; done; rm -rf "$W"' EXIT
FAILS=0
ok() { echo "PASS $1"; }
bad() { echo "FAIL $1"; FAILS=$((FAILS + 1)); }
has() { if grep -q -- "$3" "$2"; then ok "$1"; else bad "$1 (no '$3' in $2)"; fi; }
hasnt() { if grep -q -- "$3" "$2"; then bad "$1 ('$3' in $2)"; else ok "$1"; fi; }

# The stand-ins and the copy of the script (its folder, PATH and the
# notification helper changed, nothing else)
mkdir -p "$W/stub" "$W/crash"
cat >"$W/stub/gdb" <<EOF
#!/bin/sh
echo "\$*" >>"$W/gdb.calls"
for a; do last=\$a; done
[ -s "\$last" ] && echo "core-was-there" >>"$W/gdb.calls"
case "\$*" in
*"bt full"*) echo "#0  0x0000000000401136 in crash_here (secret=0x1234, n=7) at prog.c:3"
	echo "        local_key = 99887766" ;;
*) echo "#0  0x0000000000401136 in crash_here (...) at prog.c:3" ;;
esac
EOF
printf '#!/bin/sh\nfree=$(cat %s/df.free 2>/dev/null || echo 5000)\necho "Filesystem 1M-blocks Used Available Use%% Mounted on"\necho "x 9999 1 $free 1%% /"\n' "$W" >"$W/stub/df"
printf '#!/bin/sh\necho "$*" >>%s/logger.calls\n' "$W" >"$W/stub/logger"
printf '#!/bin/sh\necho "$*" >>%s/notify.calls\n' "$W" >"$W/stub/in-session"
chmod 755 "$W/stub/"*
sed -e "s#^D=/var/crash\$#D=$W/crash#" \
    -e "s#^PATH=/usr/sbin:/usr/bin:/sbin:/bin\$#PATH=$W/stub:/usr/sbin:/usr/bin:/sbin:/bin#" \
    -e "s#/usr/lib/my-distro/in-session#$W/stub/in-session#" "$CRASH" >"$W/crash.sh"
for want in "D=$W/crash" "PATH=$W/stub:" "$W/stub/in-session"; do
	grep -q "$want" "$W/crash.sh" || { echo "FAIL the crash script has no line to change for $want"; exit 1; }
done

# Running processes the reports are about: a "guarded program" (a copy of
# sleep in bin/.my-guard), the same next to it (not guarded), and a
# set-user-ID copy in .my-guard (never counted as guarded)
mkdir -p "$W/bin/.my-guard"
SLEEP=$(command -v sleep)
cp "$SLEEP" "$W/bin/.my-guard/prog"
cp "$SLEEP" "$W/bin/plain"
cp "$SLEEP" "$W/bin/.my-guard/suid"
chmod 711 "$W/bin/.my-guard/prog"
chmod 710 "$W/bin/.my-guard"
chmod 4755 "$W/bin/.my-guard/suid"
"$W/bin/.my-guard/prog" 300 & PG=$!
"$W/bin/plain" 300 & PP=$!
"$W/bin/.my-guard/suid" 300 & PS=$!
PIDS="$PG $PP $PS"
sleep 0.5
UID_=$(id -u)

# report CASE PID NAME [MODE]: one crash (SIGSEGV), with a pretend core dump
report() {
	rm -f "$W/crash/crashes.log" "$W/gdb.calls" "$W/notify.calls"
	[ "${KEEPROOT:-0}" = 1 ] || rm -rf "$W/crash/root"
	head -c 4096 /dev/zero | sh "${SCRIPT:-$W/crash.sh}" "$2" "$UID_" 11 1700000000 "$3" ${4:+"$4"}
	sleep 0.3                                   # (the notification is started in the background)
	cp "$W/crash/crashes.log" "$W/$1.log" 2>/dev/null || : >"$W/$1.log"
	cp "$W/gdb.calls" "$W/$1.gdb" 2>/dev/null || : >"$W/$1.gdb"
	cp "$W/notify.calls" "$W/$1.notify" 2>/dev/null || : >"$W/$1.notify"
	if ls "$W/crash" | grep -q '^core\.'; then bad "$1: a core file was left in the crash folder"; else ok "$1: no core file left"; fi
}

# A guarded program: named after its file (the kernel's name is the fd
# number it was started from), the guard's path, a backtrace without
# function arguments
report guarded "$PG" 3 2
has   "guarded: the report is under the program's name" "$W/guarded.log" "=== .*  prog crashed  1700000000"
has   "guarded: it says it was started through its guard" "$W/guarded.log" "^guarded: started through $W/bin/prog "
has   "guarded: the program line is its file in .my-guard" "$W/guarded.log" "^program: $W/bin/.my-guard/prog\$"
has   "guarded: gdb read the core dump" "$W/guarded.gdb" "core-was-there"
has   "guarded: gdb leaves out function arguments" "$W/guarded.gdb" "set print frame-arguments none"
has   "guarded: the backtrace is in the report" "$W/guarded.log" "^#0  .* in crash_here"
has   "guarded: the notification names it" "$W/guarded.notify" "prog crashed"

# Mode 2, but not in a .my-guard folder: no backtrace, gdb not even started
report closed "$PP" plain 2
has   "closed: a report" "$W/closed.log" "plain crashed"
has   "closed: it says why there is no backtrace" "$W/closed.log" "^closed: "
hasnt "closed: no backtrace" "$W/closed.log" "^backtrace (gdb):"
hasnt "closed: gdb gave the user's report no arguments setting (only the root report)" "$W/closed.gdb" "frame-arguments \(none\|scalars\)"
hasnt "closed: gdb never showed the user arguments" "$W/closed.log" "secret="
has   "closed: the notification" "$W/closed.notify" "plain crashed"

# Mode 2 in .my-guard, but set-user-ID: not a guarded program
report suid "$PS" suid 2
has   "suid in .my-guard: treated as closed" "$W/suid.log" "^closed: "
hasnt "suid in .my-guard: no backtrace for the user" "$W/suid.log" "^backtrace (gdb):"

# Mode 1 (normal) and no mode (1.8.0's core_pattern): as before
report normal "$PP" plain 1
hasnt "normal: no guarded/closed line" "$W/normal.log" "^\(guarded\|closed\):"
has   "normal: gdb with its default arguments (scalars)" "$W/normal.gdb" "set print frame-arguments scalars"
has   "normal: the backtrace" "$W/normal.log" "^backtrace (gdb):"
report nomode "$PG" 3
hasnt "no mode: a normal report (no guarded/closed line)" "$W/nomode.log" "^\(guarded\|closed\):"
has   "no mode: the kernel's name stays" "$W/nomode.log" "  3 crashed  "
has   "no mode: the backtrace" "$W/nomode.log" "^backtrace (gdb):"

# Mode 2, the program in .my-guard replaced while it ran (an update: a copy
# renamed over it): the process's file is "... (deleted)". It is still the
# guarded program: the report has a backtrace, gdb reads the old file through
# /proc/PID/exe, and the report says it was replaced
cp "$SLEEP" "$W/bin/.my-guard/prog.new"
chmod 711 "$W/bin/.my-guard/prog.new"
mv "$W/bin/.my-guard/prog.new" "$W/bin/.my-guard/prog"
case $(readlink "/proc/$PG/exe") in *"(deleted)") ok "(the guarded process's file is now deleted)" ;; *) bad "the process's file isn't deleted" ;; esac
report replaced "$PG" 3 2
hasnt "replaced while running: not closed" "$W/replaced.log" "^closed: "
has   "replaced while running: guarded, under its name" "$W/replaced.log" "^guarded: started through $W/bin/prog "
has   "replaced while running: the program line has no '(deleted)'" "$W/replaced.log" "^program: $W/bin/.my-guard/prog\$"
has   "replaced while running: the report says it was replaced" "$W/replaced.log" "^replaced: "
has   "replaced while running: gdb reads the old file through /proc/PID/exe" "$W/replaced.gdb" "/proc/$PG/exe "
has   "replaced while running: gdb read the core dump" "$W/replaced.gdb" "core-was-there"
has   "replaced while running: no function arguments" "$W/replaced.gdb" "set print frame-arguments none"
has   "replaced while running: the backtrace" "$W/replaced.log" "^#0  .* in crash_here"
# an unchanged guarded program says nothing about a replacement
hasnt "not replaced: no replaced line" "$W/guarded.log" "^replaced: "

# Replaced while running but not a guarded program: a set-user-ID one in
# .my-guard, one outside .my-guard (mode 2): closed, gdb not started
rm -f "$W/bin/.my-guard/suid" "$W/bin/plain"
case $(readlink "/proc/$PS/exe") in *"(deleted)") ok "(the set-user-ID process's file is deleted)" ;; *) bad "the set-user-ID file isn't deleted" ;; esac
report suidgone "$PS" suid 2
has   "replaced set-user-ID in .my-guard: still closed" "$W/suidgone.log" "^closed: "
hasnt "replaced set-user-ID: no backtrace for the user" "$W/suidgone.log" "^backtrace (gdb):"
report plaingone "$PP" plain 2
has   "replaced program outside .my-guard (mode 2): closed" "$W/plaingone.log" "^closed: "
hasnt "replaced outside .my-guard: no backtrace for the user" "$W/plaingone.log" "^backtrace (gdb):"
# A normal (mode 1) program replaced while it ran: gdb gets the old file too
report normalgone "$PP" plain 1
has   "replaced normal program: gdb reads the old file" "$W/normalgone.gdb" "/proc/$PP/exe "
has   "replaced normal program: the report says so" "$W/normalgone.log" "^replaced: "

# ---- 1.14.0: root keeps the core dump and a full report ----
R=$W/crash/root
mode_of() { ls -ld "$1" | cut -c 1-10; }
lastdir() { ls -1d "$R"/[0-9]* 2>/dev/null | tail -1; }
"$W/bin/.my-guard/prog" 300 & PG2=$!
PIDS="$PIDS $PG2"
sleep 0.3
report fullg "$PG2" 3 2
D1=$(lastdir)
if [ -n "$D1" ]; then ok "root: a folder for the crash in crash/root"; else bad "root: no folder for the crash"; fi
case $(mode_of "$R") in drwx------) ok "root: the folder is 0700" ;; *) bad "root: the folder is not 0700 ($(mode_of "$R"))" ;; esac
case $(mode_of "$D1") in drwx------) ok "root: the crash's folder is 0700" ;; *) bad "root: the crash's folder is not 0700" ;; esac
CORE=$(ls -1 "$D1"/core* 2>/dev/null | head -1)
if [ -n "$CORE" ]; then ok "root: a core file is kept ($(basename "$CORE"))"; else bad "root: no core file kept"; fi
case $(mode_of "$CORE") in -rw-------) ok "root: the core file is 0600" ;; *) bad "root: the core file is not 0600 ($(mode_of "$CORE"))" ;; esac
case $(mode_of "$D1/report.txt") in -rw-------) ok "root: report.txt is 0600" ;; *) bad "root: report.txt is not 0600" ;; esac
has   "root: the full report has the arguments (bt full)" "$D1/report.txt" "crash_here (secret=0x1234, n=7)"
has   "root: the full report has local variables" "$D1/report.txt" "local_key = 99887766"
has   "root: the full report says where the core is" "$D1/report.txt" "^core: .*$D1/core"
has   "root: gdb was asked for all arguments" "$W/fullg.gdb" "set print frame-arguments all"
has   "root: ... with bt full" "$W/fullg.gdb" "bt full"
hasnt "user report: no arguments" "$W/fullg.log" "secret="
hasnt "user report: no local variables" "$W/fullg.log" "local_key"
has   "user report: the backtrace still has none (gdb setting none)" "$W/fullg.gdb" "set print frame-arguments none"
has   "user report: points to the core's folder" "$W/fullg.log" "^core: .*kept for administrators only.*$D1"
has   "user report: says an administrator can open it" "$W/fullg.log" "sudo gdb PROGRAM CORE"
if command -v gzip >/dev/null; then
	case $CORE in *.gz|*.xz) ok "root: the core file is compressed" ;; *) bad "root: the core file is not compressed" ;; esac
fi

# A normal crash keeps nothing in the root folder, and says nothing about a core
report normal2 "$PP" plain 1
if [ -z "$(lastdir)" ]; then ok "normal crash: nothing kept in the root folder"; else bad "normal crash: something kept"; fi
hasnt "normal crash: no core line in the report" "$W/normal2.log" "^core: "

# Closed (the set-user-ID one, replaced): a core and a full report for root,
# no backtrace for the user
report closedroot "$PS" suid 2
D2=$(lastdir)
if [ -n "$D2" ] && ls "$D2"/core* >/dev/null 2>&1; then ok "closed: root keeps the core dump"; else bad "closed: no core dump kept"; fi
has   "closed: root's report has the full backtrace" "$D2/report.txt" "local_key = 99887766"
hasnt "closed: the user's report has no backtrace" "$W/closedroot.log" "^backtrace (gdb):"
has   "closed: the user's report points to the core" "$W/closedroot.log" "^core: .*$D2"

# A guarded program replaced by an update: the old file through /proc/PID/exe
# for both reports; the root report says it was replaced
report replroot "$PG" 3 2
D3=$(lastdir)
has   "replaced: root's report says replaced" "$D3/report.txt" "^replaced: "
has   "replaced: root's report has bt full from the old file" "$D3/report.txt" "local_key = 99887766"
has   "replaced: gdb read /proc/PID/exe for the full report" "$W/replroot.gdb" "bt full.*/proc/$PG/exe "
hasnt "replaced: the user's report has no arguments" "$W/replroot.log" "secret="

# No free disk space: no core, no folder, the report says why, the rest works
echo 500 >"$W/df.free"
report nospace "$PG2" 3 2
if [ -z "$(lastdir)" ]; then ok "disk space: no folder with less than 1 GB free"; else bad "disk space: a folder was made"; fi
has   "disk space: the report says why" "$W/nospace.log" "^core: *not kept (too little free disk space)"
has   "disk space: the report is still written" "$W/nospace.log" "prog crashed"
rm -f "$W/df.free"

# A link in place of the root folder is refused (nothing written through it)
rm -rf "$R"
mkdir -p "$W/elsewhere"
ln -s "$W/elsewhere" "$R"
KEEPROOT=1 report symroot "$PG2" 3 2
if [ -z "$(ls -A "$W/elsewhere")" ]; then ok "symlink: nothing written through a link in place of crash/root"; else bad "symlink: wrote through the link"; fi
has   "symlink: the report says it was refused" "$W/symroot.log" "^core: *not kept (.*link"
has   "symlink: the report is still written" "$W/symroot.log" "prog crashed"
rm -f "$R"
# A file in place of the folder, too
: >"$R"
KEEPROOT=1 report fileroot "$PG2" 3 2
if [ -f "$R" ] && [ ! -s "$R" ]; then ok "a file in place of crash/root is left alone"; else bad "the file in place of crash/root was changed"; fi
rm -f "$R"

# A link where the crash's folder goes (prepared names can't be guessed: mktemp
# makes the name and fails on an existing one); and a link planted inside the
# root folder is never followed by the rotation
KEEPROOT=0 report plant "$PG2" 3 2
mkdir -p "$W/victim"
: >"$W/victim/important"
ln -s "$W/victim" "$R/00000000-old"
SCRIPT=$W/crash_rot.sh
sed -e 's#^KEEP=5$#KEEP=2#' "$W/crash.sh" >"$SCRIPT"
KEEPROOT=1 report r1 "$PG2" 3 2
KEEPROOT=1 report r2 "$PG2" 3 2
KEEPROOT=1 report r3 "$PG2" 3 2
unset SCRIPT
N=$(ls -1d "$R"/[0-9]* 2>/dev/null | grep -c .)
if [ "$N" = 2 ]; then ok "rotation: only the newest 2 crash folders are kept ($N)"; else bad "rotation: $N folders, wanted 2 ($(ls "$R"))"; fi
if [ -f "$W/victim/important" ]; then ok "rotation: a link in the root folder is removed, never followed"; else bad "rotation: followed a link"; fi
if [ ! -e "$R/00000000-old" ] && [ ! -L "$R/00000000-old" ]; then ok "rotation: the planted link was the oldest and went first"; else bad "rotation: the link stayed"; fi
LASTD=$(lastdir)
if ls "$LASTD"/core* >/dev/null 2>&1; then ok "rotation: the newest crash keeps its core"; else bad "rotation: the newest has no core"; fi

# The size cap: with CAP of 1 kB a core (of 4096 zero bytes, packed it is
# small, so unpacked here) doesn't fit: the report stays, no core
SCRIPT=$W/crash_cap.sh
sed -e 's#^CAP=204800$#CAP=1#' -e 's#^KEEP=5$#KEEP=50#' "$W/crash.sh" >"$SCRIPT"
rm -rf "$R"
report cap "$PG2" 3 2
unset SCRIPT
D4=$(lastdir)
if [ -n "$D4" ] && ! ls "$D4"/core* >/dev/null 2>&1; then ok "size cap: a core over the cap is not kept"; else bad "size cap: the core was kept"; fi
has   "size cap: the root report is there and says why" "$D4/report.txt" "^core:    not kept (.*limit"
has   "size cap: the user's report says why" "$W/cap.log" "^core: *not kept (.*limit"
if grep -q 'ls -1 "$R"' "$CRASH" && grep -q 'mktemp -d "$R/' "$CRASH"; then ok "(the crash folder is made by mktemp -d)"; else bad "the crash folder is not made by mktemp -d"; fi

# The log stays readable for everyone (System logs app); the core file
# mktemp makes is the owner's alone (0600)
case $(stat -c %a "$W/crash/crashes.log") in 644) ok "the log is 0644" ;; *) bad "the log is not 0644" ;; esac
if grep -q 'core=$(mktemp "$D/core.XXXXXX")' "$CRASH"; then ok "the core dump goes to a mktemp file (0600)"; else bad "the core dump file isn't made by mktemp"; fi

echo
if [ "$FAILS" = 0 ]; then echo "all passed"; else echo "$FAILS failed"; exit 1; fi
