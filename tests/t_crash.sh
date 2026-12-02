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
echo "#0  0x0000000000401136 in crash_here (...) at prog.c:3"
EOF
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
	head -c 4096 /dev/zero | sh "$W/crash.sh" "$2" "$UID_" 11 1700000000 "$3" ${4:+"$4"}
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
if [ -s "$W/closed.gdb" ]; then bad "closed: gdb was started"; else ok "closed: gdb was not started"; fi
has   "closed: the notification" "$W/closed.notify" "plain crashed"

# Mode 2 in .my-guard, but set-user-ID: not a guarded program
report suid "$PS" suid 2
has   "suid in .my-guard: treated as closed" "$W/suid.log" "^closed: "
if [ -s "$W/suid.gdb" ]; then bad "suid in .my-guard: gdb was started"; else ok "suid in .my-guard: gdb was not started"; fi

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
if [ -s "$W/suidgone.gdb" ]; then bad "replaced set-user-ID: gdb was started"; else ok "replaced set-user-ID: gdb was not started"; fi
report plaingone "$PP" plain 2
has   "replaced program outside .my-guard (mode 2): closed" "$W/plaingone.log" "^closed: "
if [ -s "$W/plaingone.gdb" ]; then bad "replaced outside .my-guard: gdb was started"; else ok "replaced outside .my-guard: gdb was not started"; fi
# A normal (mode 1) program replaced while it ran: gdb gets the old file too
report normalgone "$PP" plain 1
has   "replaced normal program: gdb reads the old file" "$W/normalgone.gdb" "/proc/$PP/exe "
has   "replaced normal program: the report says so" "$W/normalgone.log" "^replaced: "

# The log stays readable for everyone (System logs app); the core file
# mktemp makes is the owner's alone (0600)
case $(stat -c %a "$W/crash/crashes.log") in 644) ok "the log is 0644" ;; *) bad "the log is not 0644" ;; esac
if grep -q 'core=$(mktemp "$D/core.XXXXXX")' "$CRASH"; then ok "the core dump goes to a mktemp file (0600)"; else bad "the core dump file isn't made by mktemp"; fi

echo
if [ "$FAILS" = 0 ]; then echo "all passed"; else echo "$FAILS failed"; exit 1; fi
