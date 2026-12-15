#!/bin/bash
# App permissions (1.10.0) without a VM and without root:
# bash tests/t_permissions.sh
# my-perms (login/my-perms.c) is built with a folder of its own here instead
# of /var/lib/my-distro/permissions, the files owned by whoever runs this
# instead of root, and a password hash of its own instead of /etc/shadow's
# (-DTEST_HASH): "tighten" saves only lists that take away, "set" needs the
# password, both write only what they understood. Then my-run (a copy with
# that folder and that my-perms) reads only that file: not the old
# ~/.config/my-distro/permissions nor MY_GUARD_CONF, and "my-run --sync"
# brings the old file over once and renames it. And installed-fixups' part
# that does the same as root at an update reads lists the way my-perms does.
# (1.11.0) Wrong passwords in a row: one check at a time, a growing wait,
# set back by the right one, a count's file that makes no sense; built
# with a wait unit of 0.1 s instead of 1 s (-DUNIT_MS=100, which only a
# build with -DOWNER takes).
# (1.16.0) my-run names the sandbox's program to bubblewrap
# (MY_RUN_PROGRAM), and "my-run --as NAME [--cwd DIR]" (the screen reader's
# restart of a script given as code) starts a command with NAME's permissions.
# (1.17.0) And with --sandbox[=OPTS] my-sandbox's limits on top.
# That root owns the files, that a user can't write them and the setuid
# part are only checked on the live system (tests/t_live.py).
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
SRC=$HERE/..
W=$(mktemp -d)
trap 'rm -rf "$W"' EXIT
FAILS=0
ok() { echo "PASS $1"; }
bad() { echo "FAIL $1"; FAILS=$((FAILS + 1)); }
same() { if [ "$2" = "$3" ]; then ok "$1"; else bad "$1 (got '$2', want '$3')"; fi; }
has() { if grep -q -- "$3" "$2"; then ok "$1"; else bad "$1 (no '$3' in $2)"; fi; }
hasnt() { if grep -q -- "$3" "$2" 2>/dev/null; then bad "$1 ('$3' in $2)"; else ok "$1"; fi; }
ME=$(id -un)
P=$W/var/lib/my-distro/permissions
F=$P/$ME

# The password "right one", hashed by libcrypt itself
cat >"$W/hash.c" <<'EOF'
#include <crypt.h>
#include <stdio.h>
int main(void) { puts(crypt("right one", "$6$t_permissions$")); return 0; }
EOF
gcc -o "$W/hash" "$W/hash.c" -lcrypt || { echo "FAIL can't build (gcc and libcrypt needed)"; exit 1; }
HASH=$("$W/hash")
mkdir -p "$W/var/lib"
C=$W/var/lib/my-distro/perms-fail/$ME          # (1.11.0) the count of wrong passwords
gcc -Wall -Wextra -Werror -o "$W/my-perms" "$SRC/login/my-perms.c" -lcrypt \
	-DPERMS_DIR="\"$P\"" -DFAIL_DIR="\"${C%/*}\"" -DUNIT_MS=100 \
	-DOWNER="$(id -u)" -DTEST_HASH="\"$HASH\"" ||
	{ echo "FAIL my-perms.c doesn't build"; exit 1; }
perms() { "$W/my-perms" "$@" 2>"$W/err"; echo $?; }
lines() { grep -v '^#' "$F" 2>/dev/null | tr '\n' ';'; }

# --- my-perms -------------------------------------------------------------
same "a first list only takes away: tighten saves it" \
	"$(printf 'mpv camera=no microphone=yes home=read\n' | perms tighten)" 0
same "... as written" "$(lines)" "mpv camera=no microphone=yes home=read;"
same "... the file is 0644" "$(stat -c %a "$F")" 644
same "... the folder is 0755" "$(stat -c %a "$P")" 755
same "giving the camera back: tighten refuses (3)" \
	"$(printf 'mpv camera=yes microphone=yes home=read\n' | perms tighten)" 3
has  "... and says it needs the password" "$W/err" "needs your password"
same "... nothing changed" "$(lines)" "mpv camera=no microphone=yes home=read;"
same "leaving the line out (all back): refused" "$(printf '' | perms tighten)" 3
same "home read -> full: refused" \
	"$(printf 'mpv camera=no microphone=yes home=full\n' | perms tighten)" 3
same "home read -> downloads, microphone off, another program: saved" \
	"$(printf 'mpv camera=no microphone=no home=downloads\nvlc camera=no\n' | perms tighten)" 0
same "... as written" "$(lines)" \
	"mpv camera=no microphone=no home=downloads;vlc camera=no microphone=yes home=full;"
same "home downloads -> read: refused" \
	"$(printf 'mpv camera=no microphone=no home=read\nvlc camera=no\n' | perms tighten)" 3
same "home downloads -> none: saved" \
	"$(printf 'mpv camera=no microphone=no home=none\nvlc camera=no\n' | perms tighten)" 0
same "set with the wrong password: 2" \
	"$(printf 'wrong one\nvlc camera=no\n' | perms set)" 2
same "... nothing changed" "$(lines)" \
	"mpv camera=no microphone=no home=none;vlc camera=no microphone=yes home=full;"
same "set without a password: 2" "$(printf 'vlc camera=no\n' | perms set)" 2
sleep 0.3                     # (1.11.0: two wrong ones in a row: 4 units' wait, 2 of them over)
same "set with the right password gives mpv everything back" \
	"$(printf 'right one\nvlc camera=no\n' | perms set)" 0
same "... saved" "$(lines)" "vlc camera=no microphone=yes home=full;"
same "set with the right password may also take away" \
	"$(printf 'right one\nvlc camera=no home=none\n' | perms set)" 0
same "--user is for root only" "$(printf 'x camera=no\n' | perms tighten --user root)" 1
same "an unknown command: 1" "$(printf '' | perms loosen)" 1
same "a list over 64 KB: 1" "$(head -c 70000 /dev/zero | tr '\0' 'a' | perms tighten)" 1
same "... nothing changed" "$(lines)" "vlc camera=no microphone=yes home=none;"

# What it understands: comments, odd names, the first line of a program,
# values it doesn't know (as my-run read them), CR, tabs; lines that take
# nothing are left out
printf 'right one\n%s' \
'# a comment
mpv	camera=maybe microphone=	home=nowhere
mpv camera=yes microphone=yes home=full
../evil camera=no
-x camera=no
.hidden camera=no
a/b camera=no
gimp camera=yes microphone=yes home=full
firefox home=read camera=no camera=yes
chromium microphone=no
foo$(id) camera=no
libre_office-7.1+x home=none
' | perms set >/dev/null
same "set writes only what it understood" "$(lines)" \
"mpv camera=no microphone=yes home=full;firefox camera=no microphone=yes home=read;chromium camera=yes microphone=no home=full;libre_office-7.1+x camera=yes microphone=yes home=none;"
cp "$F" "$W/normalized"
printf 'right one\nkdenlive camera=no\r\n' | perms set >/dev/null
same "a CR at the end of a line is no part of a value" "$(lines)" "kdenlive camera=no microphone=yes home=full;"
same "no files of its own left in the folder" "$(ls -A "$P" | tr '\n' ' ')" "$ME "

# A link in the folder's place: refused (a folder of the owner's, not a link)
mv "$P" "$P.real" && ln -s "$P.real" "$P"
same "the folder is a link: refused" "$(printf 'x camera=no\n' | perms tighten)" 1
rm "$P" && mv "$P.real" "$P"
chmod 775 "$P"
same "the folder is writable for its group: refused" "$(printf 'x camera=no\n' | perms tighten)" 1
chmod 755 "$P"

# --- 1.11.0: wrong passwords in a row ---------------------------------------
# (units of 0.1 s here; the setuid build's are seconds)
ms() { echo $(($(date +%s%N) / 1000000)); }
count() { awk '{ print $1 }' "$C" 2>/dev/null; }
RIGHT='right one\nkdenlive camera=no\n'
WRONG='wrong one\nkdenlive camera=no\n'
same "the count's folder is 0700" "$(stat -c %a "${C%/*}")" 700
same "... its file 0600" "$(stat -c %a "$C")" 600
same "... and the right password set it back to 0" "$(count)" 0
t=$(ms); r=$(printf "$WRONG" | perms set); t=$(($(ms) - t))
same "a wrong password: 2" "$r" 2
if [ "$t" -ge 200 ]; then ok "... after 2 units ($t ms)"; else bad "... after only $t ms (want 200)"; fi
same "... counted" "$(count)" 1
same "a second wrong one right after: checked (its 2 units were the wait), 2" "$(printf "$WRONG" | perms set)" 2
same "then even the right one is not checked: 4" "$(printf "$RIGHT" | perms set)" 4
has  "... and it says how long to wait (4 units after the 2nd, 2 of them over)" "$W/err" "try again in [12] s"
same "... the refused try isn't counted" "$(count)" 2
sleep 0.3
same "after the wait a third wrong one: 2" "$(printf "$WRONG" | perms set)" 2
printf "$RIGHT" | perms set >/dev/null
has  "... now the wait is 8 units (6 left)" "$W/err" "try again in [56] s"
sleep 0.7
same "after it the right password: 0" "$(printf "$RIGHT" | perms set)" 0
same "... the count back to 0" "$(count)" 0
same "... and the list saved" "$(lines)" "kdenlive camera=no microphone=yes home=full;"
printf "$WRONG" | perms set >/dev/null
same "after the right one the waits start again from 2 units" "$(printf "$WRONG" | perms set)" 2
sleep 0.3; printf "$RIGHT" | perms set >/dev/null

# side by side: one check at a time; who comes after the 2nd wrong one finds the wait
t=$(ms)
for i in 1 2 3 4; do (printf "$WRONG" | "$W/my-perms" set 2>/dev/null; echo $? >"$W/rc$i") & done
wait
t=$(($(ms) - t))
same "4 wrong tries side by side: 2 checked, 2 refused (4)" "$(cat "$W"/rc[1-4] | sort | tr '\n' ' ')" "2 2 4 4 "
if [ "$t" -ge 400 ]; then ok "... one after the other ($t ms)"; else bad "... side by side ($t ms, want 400 at least)"; fi
same "... 2 counted" "$(count)" 2
sleep 0.3; printf "$RIGHT" | perms set >/dev/null

# stopped during the check (kill): counted all the same
printf "$WRONG" | "$W/my-perms" set 2>/dev/null &
pid=$!
sleep 0.1; kill -9 "$pid" 2>/dev/null; wait "$pid" 2>/dev/null
same "a check killed half way is counted as wrong" "$(count)" 1
same "... and the next one waits all the same: 4" "$(printf "$RIGHT" | perms set)" 4
sleep 0.25; printf "$RIGHT" | perms set >/dev/null

# taking away needs no password: not counted, never refused
printf '         1 99999999999999\n' >"$C"
same "while the wait lasts, tighten still saves (0)" "$(printf 'kdenlive camera=no\nvlc camera=no\n' | perms tighten)" 0

# a count's file that makes no sense: no lockout for good
printf '         3 99999999999999999999999\n' >"$C"
printf "$RIGHT" | perms set >/dev/null
has  "a wait far ahead (the clock went back) is 60 units at most" "$W/err" "try again in 60 s"
printf '    999999 0\n' >"$C"
printf "$WRONG" | perms set >/dev/null
printf "$RIGHT" | perms set >/dev/null
has  "a huge count waits 60 units at most" "$W/err" "try again in 5[89] s"
echo 'garbage' >"$C"
same "garbage in the file counts as 0" "$(printf "$RIGHT" | perms set)" 0
: >"$C"
printf "$WRONG" | perms set >/dev/null
same "... an empty one too (and the count goes on from it)" "$(count)" 1
sleep 0.25
printf '%s\n' '-5 -7' >"$C"
same "... and negative numbers" "$(printf "$RIGHT" | perms set)" 0

# a link in the count's place, a folder others may look into: refused
rm -f "$C"; ln -s "$W/elsewhere" "$C"
same "the count's file is a link: refused (1)" "$(printf "$RIGHT" | perms set)" 1
if [ -e "$W/elsewhere" ]; then bad "... it wrote through the link"; else ok "... nothing written through it"; fi
rm -f "$C"
chmod 750 "${C%/*}"
same "the count's folder is open to its group: refused (1)" "$(printf "$RIGHT" | perms set)" 1
chmod 700 "${C%/*}"
same "... 0700 again: 0" "$(printf "$RIGHT" | perms set)" 0

# the setuid build (no -DOWNER) can't have a shorter wait
if gcc -fsyntax-only "$SRC/login/my-perms.c" -DUNIT_MS=100 2>/dev/null; then
	bad "a build for root takes -DUNIT_MS"
else
	ok "a build for root doesn't take -DUNIT_MS"
fi

# --- my-run reads only that file ------------------------------------------
mkdir -p "$W/stub" "$W/home/.config/my-distro" "$W/bin"
printf '#!/bin/sh\necho BWRAP "$@"\n' >"$W/stub/bwrap"
printf '#!/bin/sh\necho PLAIN\n' >"$W/stub/fakeprog"
chmod 755 "$W/stub/"*
cp "$W/my-perms" "$W/bin/my-perms"
RUN=$SRC/desktop/overlay/usr/bin/my-run
sed -e "s#^PERMS_DIR=/var/lib/my-distro/permissions\$#PERMS_DIR=$P#" \
    -e "s#/usr/bin/my-perms#$W/bin/my-perms#g" "$RUN" >"$W/my-run"
for want in "PERMS_DIR=$P" "$W/bin/my-perms tighten"; do
	grep -qF "$want" "$W/my-run" || { echo "FAIL my-run has no line to change for $want"; exit 1; }
done
myrun() { HOME=$W/home PATH=$W/stub:$PATH sh "$W/my-run" "$@" 2>&1 | head -c 2000; }

printf 'right one\nfakeprog camera=no\n' | perms set >/dev/null
case $(myrun fakeprog) in BWRAP*) ok "my-run: a program with a line starts in its sandbox" ;; *) bad "my-run: no sandbox for a program with a line" ;; esac
printf 'right one\n' | perms set >/dev/null
echo "fakeprog camera=no microphone=no home=none" >"$W/home/.config/my-distro/permissions"
same "my-run: the old ~/.config file is not read" "$(myrun fakeprog)" PLAIN
same "my-run: nor a file in MY_GUARD_CONF" "$(MY_GUARD_CONF=$W/home/.config/my-distro/permissions myrun fakeprog)" PLAIN

# my-run --sync: the old file once into root's place, then renamed
myrun --sync >/dev/null
same "--sync brought the old file over" "$(lines)" "fakeprog camera=no microphone=no home=none;"
if [ -f "$W/home/.config/my-distro/permissions.old" ] && [ ! -e "$W/home/.config/my-distro/permissions" ]; then
	ok "--sync renamed the old file permissions.old"
else
	bad "--sync didn't rename the old file"
fi
has  "--sync made the starter" "$W/home/.local/share/my-run/bin/fakeprog" "exec /usr/bin/my-run"
case $(myrun fakeprog) in BWRAP*) ok "my-run: the brought-over line applies" ;; *) bad "my-run: the brought-over line doesn't apply" ;; esac

# (1.16.0) bubblewrap names the program whose permissions the sandbox has
# (MY_RUN_PROGRAM, for the screen reader), and "my-run --as NAME [--cwd DIR]"
# starts another command with them (the reader: python3 -c CODE in the
# sandbox of the script that started it)
case $(myrun fakeprog) in *"--setenv MY_RUN_PROGRAM fakeprog "*) ok "my-run: the sandbox names its program (MY_RUN_PROGRAM)" ;;
	*) bad "my-run: no MY_RUN_PROGRAM in bubblewrap's command line" ;; esac
case $(myrun --as fakeprog /bin/echo hi) in "BWRAP "*"--setenv MY_RUN_PROGRAM fakeprog "*" /bin/echo hi") ok "my-run --as: the command in the sandbox of NAME" ;;
	*) bad "my-run --as: not in NAME's sandbox ($(myrun --as fakeprog /bin/echo hi))" ;; esac
case $(myrun --as fakeprog --cwd /some/dir /bin/echo hi) in *" /bin/sh -c "*" /some/dir /bin/echo hi") ok "my-run --as --cwd: started in DIR inside the sandbox" ;;
	*) bad "my-run --as --cwd: $(myrun --as fakeprog --cwd /some/dir /bin/echo hi)" ;; esac
mkdir -p "$W/there"
same "my-run --as a name without a line: as it is, in DIR" "$(myrun --as nolineprog --cwd "$W/there" /bin/sh -c pwd)" "$W/there"
same "... a DIR that isn't there: the home folder" "$(myrun --as nolineprog --cwd "$W/nothing" /bin/sh -c pwd)" "$W/home"
same "my-run --as: not a path as the name (2)" "$(HOME=$W/home sh "$W/my-run" --as a/b /bin/true 2>/dev/null; echo $?)" 2
same "my-run --as: not without a command (2)" "$(HOME=$W/home sh "$W/my-run" --as fakeprog 2>/dev/null; echo $?)" 2
# (1.17.0) --as NAME --sandbox[=OPTS]: with my-sandbox's limits on top (the
# reader: a script in a guarded program's my-sandbox sandbox), also for a
# name without a line; only the options' words
case $(myrun --as nolineprog --sandbox=no-net --cwd /some/dir /bin/echo hi) in
	"BWRAP "*"--unshare-net "*"--setenv MY_RUN_SANDBOX no-net --setenv MY_RUN_PROGRAM nolineprog "*" /some/dir /bin/echo hi")
	ok "my-run --as --sandbox=no-net: a sandbox without the network, marked so, in DIR" ;;
	*) bad "my-run --as --sandbox: $(myrun --as nolineprog --sandbox=no-net --cwd /some/dir /bin/echo hi)" ;; esac
case $(myrun --as fakeprog --sandbox /bin/echo hi) in *"--setenv MY_RUN_SANDBOX yes "*) ok "... --sandbox alone: yes" ;;
	*) bad "... --sandbox alone: $(myrun --as fakeprog --sandbox /bin/echo hi)" ;; esac
same "my-run --as --sandbox: only its options' words (2)" \
	"$(HOME=$W/home sh "$W/my-run" --as fakeprog '--sandbox=x;y' /bin/true 2>/dev/null; echo $?)" 2

# An old file that would give back what root's file takes: root's counts
echo "fakeprog camera=yes" >"$W/home/.config/my-distro/permissions"
myrun --sync >/dev/null
same "--sync: an old file can't loosen root's" "$(lines)" "fakeprog camera=no microphone=no home=none;"
if [ -f "$W/home/.config/my-distro/permissions.old" ] && [ ! -e "$W/home/.config/my-distro/permissions" ]; then
	ok "... and it is renamed all the same"
else
	bad "... it isn't renamed"
fi
# my-perms not there (or failing): the old file stays for the next login
echo "fakeprog camera=no home=read" >"$W/home/.config/my-distro/permissions"
mv "$W/bin/my-perms" "$W/bin/my-perms.away"
myrun --sync >/dev/null
if [ -f "$W/home/.config/my-distro/permissions" ]; then ok "--sync without my-perms keeps the old file"; else bad "--sync without my-perms renamed the old file"; fi
mv "$W/bin/my-perms.away" "$W/bin/my-perms"
rm -f "$W/home/.config/my-distro/permissions"

# --- installed-fixups (as root at an update): the same reading ------------
FIX=$SRC/desktop/overlay/usr/lib/my-distro/installed-fixups
R=$W/root
mkdir -p "$R/etc" "$R/home/anna/.config/my-distro" "$R/home/ben/.config/my-distro" "$R/home/carl/.config/my-distro" "$R/var/lib"
printf 'root:x:0:0::/root:/bin/sh\nanna:x:%s:100::/home/anna:/bin/sh\nben:x:%s:100::/home/ben:/bin/sh\ncarl:x:%s:100::/home/carl:/bin/sh\nnobody:x:65534:65534::/home/anna:/bin/sh\n' \
	"$(id -u)" "$(id -u)" "$((1000 + $(id -u) % 50000 + 1))" >"$R/etc/passwd"
# anna: the same list as above; ben: root's file there already; carl: the
# file isn't carl's
printf '%s' '# a comment
mpv	camera=maybe microphone=	home=nowhere
mpv camera=yes microphone=yes home=full
../evil camera=no
-x camera=no
.hidden camera=no
a/b camera=no
gimp camera=yes microphone=yes home=full
firefox home=read camera=no camera=yes
chromium microphone=no
foo$(id) camera=no
libre_office-7.1+x home=none
' >"$R/home/anna/.config/my-distro/permissions"
echo "vlc camera=no" >"$R/home/ben/.config/my-distro/permissions"
echo "vlc camera=no" >"$R/home/carl/.config/my-distro/permissions"
mkdir -p "$R/var/lib/my-distro/permissions"
echo "# root's" >"$R/var/lib/my-distro/permissions/ben"
# its part (from "# 1.10.0: app permissions" on), chown left out (not root)
sed -n '/^# 1.10.0: app permissions/,$p' "$FIX" | sed 's/chown 0:0/: chown/g' >"$W/fixup.sh"
grep -q 'awk -F:' "$W/fixup.sh" || { echo "FAIL installed-fixups has no permissions part"; exit 1; }
R=$R sh -c 'R=$1; . "$2"' sh "$R" "$W/fixup.sh" 2>"$W/fixerr"
sed "s/ of $ME / of anna /" "$W/normalized" >"$W/normalized.anna"
if cmp -s "$W/normalized.anna" "$R/var/lib/my-distro/permissions/anna"; then
	ok "installed-fixups writes what my-perms writes (anna)"
else
	bad "installed-fixups and my-perms read a list differently:"
	diff "$W/normalized.anna" "$R/var/lib/my-distro/permissions/anna" | sed 's/^/    /'
fi
same "installed-fixups leaves root's file alone (ben)" "$(cat "$R/var/lib/my-distro/permissions/ben")" "# root's"
if [ "$(id -u)" != 0 ]; then
	if [ -e "$R/var/lib/my-distro/permissions/carl" ]; then bad "installed-fixups took a file that isn't the user's (carl)"; else ok "installed-fixups takes only the user's own file (carl)"; fi
fi
if [ -e "$R/home/anna/.config/my-distro/permissions" ]; then ok "installed-fixups leaves the user's file (my-run --sync renames it)"; else bad "installed-fixups removed the user's file"; fi
same "installed-fixups: no file of its own left" "$(ls -A "$R/var/lib/my-distro/permissions" | tr '\n' ' ')" "anna ben "
same "installed-fixups: the files are 0644" "$(stat -c %a "$R/var/lib/my-distro/permissions/anna")" 644

echo
if [ "$FAILS" = 0 ]; then echo "all passed"; else echo "$FAILS failed"; exit 1; fi
