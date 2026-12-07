#!/bin/bash
# restart-pcmanfm (1.13.0): the decision "no windows -> restart, windows ->
# leave", without a VM: bash tests/t_restart_pcmanfm.sh
# A fake /proc (MY_PROC) with entries for real "sleep" processes whose exe
# link reads "/usr/bin/pcmanfm (deleted)", a fake window counter
# (MY_WINDOWS), a fake my-keepalive and su on the PATH. Checked: nothing old
# running; an old desktop PCManFM with no window is ended and started again
# through my-keepalive; with windows, or when the windows can't be counted,
# it is left; one that my-keepalive already restarted isn't started twice; an
# old one without --desktop is only ended; --wait restarts it when the last
# window closes; --adopt takes DISPLAY from the other process; --all-users
# (root) calls su once per user. Also compiles panel/my-windows.c if the X
# headers are there. Needs bash, sh, sleep.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
SRC=$HERE/..
RP=$SRC/desktop/overlay/usr/lib/my-distro/restart-pcmanfm
W=$(mktemp -d)
PIDS=""
cleanup() { for p in $PIDS; do kill -KILL "$p" 2>/dev/null; done; rm -rf "$W"; }
trap cleanup EXIT
FAILS=0
ok() { echo "PASS $1"; }
bad() { echo "FAIL $1"; FAILS=$((FAILS + 1)); }
same() { if [ "$2" = "$3" ]; then ok "$1"; else bad "$1 (got '$2', want '$3')"; fi; }

sh -n "$RP" && ok "sh -n" || bad "sh -n"

mkdir -p "$W/bin" "$W/proc"
# fake my-keepalive: notes how it was started
cat > "$W/bin/my-keepalive" <<EOF
#!/bin/sh
echo "\$*" >> "$W/started"
EOF
# fake su: notes the arguments
cat > "$W/bin/su" <<EOF
#!/bin/sh
echo "\$*" >> "$W/su.log"
EOF
# fake window counter: the number in $W/count; fails if $W/nox exists
cat > "$W/bin/my-windows" <<EOF
#!/bin/sh
[ -e "$W/nox" ] && exit 2
echo "\$DISPLAY" > "$W/display"
cat "$W/count"
EOF
chmod +x "$W/bin/"*
export PATH="$W/bin:$PATH"
export MY_PROC="$W/proc" MY_WINDOWS="$W/bin/my-windows" MY_RESTART_WAIT=1
export MY_PASSWD="$W/passwd"
printf 'root:x:0:0::/root:/bin/sh\nalice:x:1000:1000::/home/alice:/bin/sh\nbob:x:1001:1001::/home/bob:/bin/sh\n' > "$W/passwd"

# fake_proc NAME CMDLINE EXE [UID]: a real sleep, with a fake /proc entry
fake_proc() {
	sleep 300 &
	_p=$!
	PIDS="$PIDS $_p"
	mkdir -p "$W/proc/$_p"
	ln -sf "$3" "$W/proc/$_p/exe"
	printf '%s' "$2" | tr ' ' '\0' > "$W/proc/$_p/cmdline"
	printf 'Name:\tpcmanfm\nUid:\t%s\t%s\t%s\t%s\n' "${4:-1000}" "${4:-1000}" "${4:-1000}" "${4:-1000}" > "$W/proc/$_p/status"
	printf 'DISPLAY=:7\0XAUTHORITY=/home/alice/.Xauthority\0' > "$W/proc/$_p/environ"
	FP=$_p
}
reset() {
	for p in $PIDS; do kill -KILL "$p" 2>/dev/null; done
	PIDS=""
	rm -rf "$W/proc"/* "$W/started" "$W/su.log" "$W/nox" "$W/display"
	echo 0 > "$W/count"
}
alive() { kill -0 "$1" 2>/dev/null && [ "$(sed 's/.*) //; s/ .*//' /proc/$1/stat 2>/dev/null)" != Z ]; }
OLD="/usr/bin/pcmanfm (deleted)"
# the helper starts my-keepalive in the background (nohup ... &): give it a
# moment to write its note before counting, else a loaded host counts 0
started() { sleep 1; if [ -s "$W/started" ]; then wc -l < "$W/started" | tr -d ' '; else echo 0; fi; }

# 1. nothing old runs
reset
fake_proc a "pcmanfm --desktop" /usr/bin/pcmanfm
sh "$RP"; same "no old PCManFM: exit 0" "$?" 0
same "no old PCManFM: the new one keeps running" "$(alive $FP && echo yes)" yes
same "no old PCManFM: nothing started" "$(started)" 0

# 2. old desktop PCManFM, no window
reset
fake_proc a "pcmanfm --desktop" "$OLD"
sh "$RP"; same "old desktop, no window: exit 0" "$?" 0
same "old desktop, no window: ended" "$(alive $FP && echo yes || echo no)" no
same "old desktop, no window: started through my-keepalive once" "$(started)" 1
same "... as my-keepalive pcmanfm --desktop" "$(cat "$W/started" 2>/dev/null)" "pcmanfm --desktop"

# 3. windows open: left alone
reset
fake_proc a "pcmanfm --desktop" "$OLD"
echo 2 > "$W/count"
sh "$RP"; same "old desktop, 2 windows: exit 1" "$?" 1
same "old desktop, 2 windows: still running" "$(alive $FP && echo yes)" yes
same "old desktop, 2 windows: nothing started" "$(started)" 0

# 4. windows can't be counted: left alone
reset
fake_proc a "pcmanfm --desktop" "$OLD"
touch "$W/nox"
sh "$RP"; same "no way to count windows: exit 1" "$?" 1
same "no way to count windows: still running" "$(alive $FP && echo yes)" yes
reset
fake_proc a "pcmanfm --desktop" "$OLD"
echo abc > "$W/count"
sh "$RP"; same "garbage instead of a count: exit 1" "$?" 1
same "garbage instead of a count: still running" "$(alive $FP && echo yes)" yes

# 5. my-keepalive restarted it already: not started twice
reset
fake_proc a "pcmanfm --desktop" "$OLD"
old=$FP
fake_proc b "pcmanfm --desktop" /usr/bin/pcmanfm
sh "$RP"; same "restarted by my-keepalive: exit 0" "$?" 0
same "restarted by my-keepalive: the old one ended" "$(alive $old && echo yes || echo no)" no
same "restarted by my-keepalive: the new one stays" "$(alive $FP && echo yes)" yes
same "restarted by my-keepalive: not started again" "$(started)" 0

# 6. old one without --desktop: only ended
reset
fake_proc a "pcmanfm /home/alice" "$OLD"
sh "$RP"; same "old, no desktop, no window: exit 0" "$?" 0
same "old, no desktop, no window: ended" "$(alive $FP && echo yes || echo no)" no
same "old, no desktop, no window: nothing started" "$(started)" 0

# 7. --wait: restarted when the last window closes
reset
fake_proc a "pcmanfm --desktop" "$OLD"
echo 1 > "$W/count"
( sleep 2; echo 0 > "$W/count" ) &
sh "$RP" --wait; same "--wait: exit 0 after the window closed" "$?" 0
same "--wait: ended" "$(alive $FP && echo yes || echo no)" no
same "--wait: started" "$(started)" 1
# 1.15.0: the default look is every 2 seconds, so the restart follows the
# last window closing within a few seconds (before: 20)
same "default: a look every 2 seconds" "$(sed -n 's/^STEP=\${MY_RESTART_WAIT:-\([0-9]*\)}.*/\1/p' "$RP")" 2
same "default: gives up after 24 hours" "$(sed -n 's/^LIMIT=\${MY_RESTART_LIMIT:-\([0-9]*\)}.*/\1/p' "$RP")" 43200
reset
fake_proc a "pcmanfm --desktop" "$OLD"
echo 1 > "$W/count"
( sleep 1; echo 0 > "$W/count" ) &
t0=$(date +%s)
env -u MY_RESTART_WAIT sh "$RP" --wait; same "--wait (default step): exit 0" "$?" 0
t1=$(date +%s)
same "--wait (default step): restarted within 5 s of the window closing" "$([ $((t1 - t0)) -le 5 ] && echo yes || echo "no, $((t1 - t0)) s")" yes
same "--wait (default step): started" "$(started)" 1
# ... gives up after its limit
reset
fake_proc a "pcmanfm --desktop" "$OLD"
echo 1 > "$W/count"
MY_RESTART_LIMIT=2 sh "$RP" --wait; same "--wait: a window stays open: gives up with 1" "$?" 1
same "--wait: a window stays open: still running" "$(alive $FP && echo yes)" yes

# 8. --adopt: the session of that process
reset
fake_proc a "pcmanfm --desktop" "$OLD"
env -u DISPLAY sh "$RP" --adopt "$FP"
same "--adopt: DISPLAY from that process" "$(cat "$W/display" 2>/dev/null)" ":7"
# wrong arguments
sh "$RP" --bogus 2>/dev/null; same "wrong argument: exit 2" "$?" 2
sh "$RP" --adopt 12x 2>/dev/null; same "--adopt with a non-number: exit 2" "$?" 2

# 9. --all-users: su once per user, as that user
reset
fake_proc a "pcmanfm --desktop" "$OLD" 1000
fake_proc b "pcmanfm /home/alice" "$OLD" 1000
b=$FP
fake_proc c "pcmanfm --desktop" "$OLD" 1001
c=$FP
fake_proc d "pcmanfm --desktop" "$OLD" 4242
fake_proc e "pcmanfm --desktop" /usr/bin/pcmanfm 0
sh "$RP" --all-users; same "--all-users: exit 0" "$?" 0
sleep 1
same "--all-users: su called twice (alice, bob; not the unknown user, not the new one)" "$(wc -l < "$W/su.log" | tr -d ' ')" 2
same "--all-users: alice, with her PCManFM's session" "$(grep -c "^-s /bin/sh alice -c sh .*restart-pcmanfm --adopt [0-9]* --wait$" "$W/su.log")" 1
same "--all-users: bob" "$(grep -c "^-s /bin/sh bob -c " "$W/su.log")" 1
same "--all-users: bob's process is the one adopted" "$(grep -c -- "--adopt $c --wait" "$W/su.log")" 1
same "--all-users: nothing was killed by root's pass" "$(alive $b && echo yes)" yes

# my-windows.c compiles (needs the X headers)
if echo '#include <X11/Xlib.h>' | gcc -E -x c - >/dev/null 2>&1; then
	gcc -Wall -Wextra -Werror -o "$W/my-windows" "$SRC/panel/my-windows.c" -lX11 && ok "my-windows.c compiles without warnings" || bad "my-windows.c compiles"
	"$W/my-windows" >/dev/null 2>&1; same "my-windows without an argument: exit 2" "$?" 2
	env -u DISPLAY "$W/my-windows" pcmanfm >/dev/null 2>&1; same "my-windows without a display: exit 2" "$?" 2
else
	echo "SKIP my-windows.c (no X headers)"
fi

echo
if [ "$FAILS" = 0 ]; then echo "all passed"; else echo "$FAILS FAILED"; exit 1; fi
