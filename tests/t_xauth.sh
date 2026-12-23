#!/bin/bash
# (1.18.0) The X servers' cookies without a VM and without root:
# bash tests/t_xauth.sh
# Until 1.17.0 the login screen's X servers ran without -auth, so any
# account could open another session's display (read the screen, read or
# type keys). login/xauth-file.h writes and reads the cookie files; it is
# built into a small program here:
#   w PATH N MODE   a new cookie for display :N in PATH (MODE octal); prints it
#   r PATH N        display :N's cookie in PATH, or NONE
#   m PATH N        (1.19.0) a new cookie for :N merged into PATH, as my-login
#                   does with ~/.Xauthority (the other entries stay); prints it
# The files are checked with xauth (if there is one), and so are links,
# odd and cut-off files. login-screen runs with stand-ins for my-login,
# xinit and Xorg (its arguments, the file, the loop), my-sandbox with a
# stand-in for bubblewrap (the cookie in the sandbox), and the sources are
# checked for -auth and XAUTHORITY where the display is used. That the X
# server lets in only who has the cookie: tests/t_live.py.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
SRC=$HERE/..
W=$(mktemp -d)
trap 'chmod -R u+w "$W" 2>/dev/null; rm -rf "$W"' EXIT
FAILS=0
ok() { echo "PASS $1"; }
bad() { echo "FAIL $1"; FAILS=$((FAILS + 1)); }
same() { if [ "$2" = "$3" ]; then ok "$1"; else bad "$1 (got '$2', want '$3')"; fi; }
has() { if grep -q -- "$3" "$2" 2>/dev/null; then ok "$1"; else bad "$1 (no '$3' in $2)"; fi; }
hasnt() { if grep -q -- "$3" "$2" 2>/dev/null; then bad "$1 ('$3' in $2)"; else ok "$1"; fi; }

cat >"$W/xa.c" <<'EOF'
#include <stdlib.h>
#include "xauth-file.h"
static void hex(const unsigned char *c)
{
	for (int i = 0; i < XAUTH_LEN; i++)
		printf("%02x", c[i]);
	putchar('\n');
}
int main(int argc, char **argv)
{
	unsigned char c[XAUTH_LEN];

	if (argc == 5 && argv[1][0] == 'w') {
		if (!xauth_new_cookie(c) ||
		    !xauth_write(argv[2], atoi(argv[3]), c, XAUTH_NOBODY, 0, strtol(argv[4], NULL, 8)))
			return 1;
		hex(c);
		return 0;
	}
	if (argc == 4 && argv[1][0] == 'm') {
		if (!xauth_new_cookie(c) || !xauth_merge(argv[2], atoi(argv[3]), c))
			return 1;
		hex(c);
		return 0;
	}
	if (argc == 4 && argv[1][0] == 'r') {
		if (xauth_read(argv[2], atoi(argv[3]), c))
			hex(c);
		else
			puts("NONE");
		return 0;
	}
	return 2;
}
EOF
gcc -Wall -Wextra -Werror -I"$SRC/login" -o "$W/xa" "$W/xa.c" || { echo "FAIL xauth-file.h doesn't build"; exit 1; }
XA=$W/xa
mode() { ls -ln "$1" | cut -c 1-10; }

# --- writing and reading ------------------------------------------------------
c1=$("$XA" w "$W/auth0" 0 600)
same "a new cookie: 16 bytes" "${#c1}" 32
same "... the file 0600" "$(mode "$W/auth0")" "-rw-------"
same "... read back the same" "$("$XA" r "$W/auth0" 0)" "$c1"
same "... not for another display" "$("$XA" r "$W/auth0" 1)" NONE
same "... one record (2+2+2+1+2+18+2+16 bytes)" "$(wc -c <"$W/auth0" | tr -d ' ')" 45
[ -e "$W/auth0.new" ] && bad "... its .new is left" || ok "... no .new left"
c2=$("$XA" w "$W/auth0" 0 600)
[ "$c1" != "$c2" ] && ok "written again: another cookie" || bad "written again: the same cookie"
same "... read back the new one" "$("$XA" r "$W/auth0" 0)" "$c2"
c3=$("$XA" w "$W/auth9" 9 400)
same "display 9, mode 0400" "$(mode "$W/auth9")" "-r--------"
same "... read back" "$("$XA" r "$W/auth9" 9)" "$c3"
same "a file that isn't there: NONE" "$("$XA" r "$W/nothing" 0)" NONE

if command -v xauth >/dev/null; then
	xauth -f "$W/auth0" list >"$W/list" 2>&1
	has "xauth reads the file: display 0, MIT-MAGIC-COOKIE-1, the cookie" "$W/list" ":0  MIT-MAGIC-COOKIE-1  $c2"
	same "... one line" "$(wc -l <"$W/list" | tr -d ' ')" 1
	# a file of xauth's with several displays: the right one is found
	k1=00112233445566778899aabbccddeeff; k3=ffeeddccbbaa99887766554433221100
	xauth -f "$W/many" add myhost/unix:1 MIT-MAGIC-COOKIE-1 $k1 2>/dev/null
	xauth -f "$W/many" add myhost/unix:13 MIT-MAGIC-COOKIE-1 $k1 2>/dev/null
	xauth -f "$W/many" add myhost/unix:3 MIT-MAGIC-COOKIE-1 $k3 2>/dev/null
	xauth -f "$W/many" add myhost/unix:2 XDM-AUTHORIZATION-1 $k3 2>/dev/null
	same "xauth's file with :1, :13, :3: display 3's" "$("$XA" r "$W/many" 3)" "$k3"
	same "... display 1's (not 13's)" "$("$XA" r "$W/many" 1)" "$k1"
	same "... display 2 has another kind only: NONE" "$("$XA" r "$W/many" 2)" NONE
else
	echo "SKIP xauth's checks: no xauth on this computer"
fi

# --- odd files ----------------------------------------------------------------
head -c 40 "$W/auth0" >"$W/cut"
same "a cut-off file: NONE" "$("$XA" r "$W/cut" 0)" NONE
{ cat "$W/auth0"; printf '\377\377\000'; } >"$W/tail"
same "a whole record and a cut-off one: the whole one" "$("$XA" r "$W/tail" 0)" "$c2"
printf '\377\377\377\377' >"$W/long"
same "a length past the end: NONE" "$("$XA" r "$W/long" 0)" NONE
{ head -c 5000 /dev/zero; cat "$W/auth0"; } >"$W/big"
same "a file over 4096 bytes: NONE" "$("$XA" r "$W/big" 0)" NONE
ln -s "$W/auth0" "$W/link"
same "a link: not read (NONE)" "$("$XA" r "$W/link" 0)" NONE
mkdir "$W/dir"
same "a folder: NONE" "$("$XA" r "$W/dir" 0)" NONE
: >"$W/empty"
same "an empty file: NONE" "$("$XA" r "$W/empty" 0)" NONE

# --- writing past links (the user's home folder is theirs) --------------------
echo victim >"$W/victim"
ln -s "$W/victim" "$W/to-victim"
"$XA" w "$W/to-victim" 0 600 >/dev/null
same "written over a link: the file the link pointed to is unchanged" "$(cat "$W/victim")" victim
[ -f "$W/to-victim" ] && [ ! -L "$W/to-victim" ] && ok "... the link is replaced by a file" || bad "... the link is still there"
ln -s "$W/victim" "$W/a.new"
"$XA" w "$W/a" 0 600 >/dev/null
same "a link in the .new's place: not followed" "$(cat "$W/victim")" victim
[ -f "$W/a" ] && ok "... and the file written" || bad "... the file not written"
mkdir "$W/ro"
chmod 555 "$W/ro"
if [ "$(id -u)" != 0 ]; then
	"$XA" w "$W/ro/auth" 0 600 >/dev/null
	same "a folder that can't be written: fails" "$?" 1
fi
chmod 755 "$W/ro"

# --- (1.19.0) ~/.Xauthority: the other entries stay ----------------------------
H=$W/home
X=$H/.Xauthority
mkdir -p "$H"
size() { wc -c <"$1" | tr -d ' '; }
m1=$("$XA" m "$X" 0)
same "merge without a file: made, with the cookie" "$("$XA" r "$X" 0)" "$m1"
same "... 0600, one record" "$(mode "$X") $(size "$X")" "-rw------- 45"
same "... no .new, no lock left" "$(ls -A "$H")" ".Xauthority"
m2=$("$XA" m "$X" 0)
same "... again: the new cookie only" "$("$XA" r "$X" 0) $(size "$X")" "$m2 45"
"$XA" m "$X" 1 >/dev/null
same "... for :1: :0's stays" "$("$XA" r "$X" 0) $(size "$X")" "$m2 90"
rm -f "$X"
# records by hand: family, address, number, name, data
rec() { python3 -c '
import struct, sys
f, a, n, d = int(sys.argv[1]), sys.argv[2].encode(), sys.argv[3].encode(), bytes.fromhex(sys.argv[4])
b = struct.pack(">H", f)
for x in (a, n, b"MIT-MAGIC-COOKIE-1", d):
    b += struct.pack(">H", len(x)) + x
sys.stdout.buffer.write(b)' "$@"; }
if command -v python3 >/dev/null; then
	HOSTN=$(python3 -c 'import socket; print(socket.gethostname())')
	A1=11111111111111111111111111111111; A2=22222222222222222222222222222222
	{ rec 256 "$HOSTN" 10 $A1; rec 0 "$(printf '\012\001')" 0 $A2; rec 256 other-host 0 $A2; } >"$W/keep"
	{ rec 65535 "" 0 $A1; cat "$W/keep"; rec 256 "$HOSTN" 0 $A1; rec 65535 "" "" $A1; rec 256 "$HOSTN" "" $A1; } >"$X"
	m3=$("$XA" m "$X" 0)
	head -c "$(size "$W/keep")" "$X" >"$W/kept"
	cmp -s "$W/keep" "$W/kept" && ok "ssh -X's entry (:10), another computer's :0: kept as they are" ||
		bad "ssh -X's entry (:10), another computer's :0: kept as they are"
	same "... this display's old ones (any address, this computer's, any number): gone; ours last" \
		"$(size "$X") $(tail -c 45 "$X" >"$W/last"; "$XA" r "$W/last" 0)" "$(($(size "$W/keep") + 45)) $m3"
	if command -v xauth >/dev/null; then
		same "... xauth reads all four" "$(xauth -f "$X" list 2>/dev/null | wc -l | tr -d ' ')" 4
		has  "... the right one for ssh's display" - "$A1" <<-LIST
			$(xauth -f "$X" list "$HOSTN/unix:10" 2>/dev/null)
		LIST
	fi
	# broken: whole records before the break stay, the rest goes
	for cut in 1 3 20; do
		{ cat "$W/keep"; rec 256 "$HOSTN" 11 $A1 | head -c $cut; } >"$X"
		m4=$("$XA" m "$X" 0)
		same "a file cut off after $cut bytes of a record: the whole ones stay" \
			"$(size "$X") $(tail -c 45 "$X" >"$W/last"; "$XA" r "$W/last" 0)" "$(($(size "$W/keep") + 45)) $m4"
	done
	{ rec 256 "$HOSTN" 0 "$(head -c 60000 /dev/zero | od -An -v -tx1 | tr -d ' \n' | head -c 100000)" 2>/dev/null; } >"$X" || :
	"$XA" m "$X" 0 >/dev/null
	same "one big entry (50000 bytes) of this display's: replaced" "$(size "$X")" 45
else
	echo "SKIP the merge's records: no python3"
fi
head -c 3000 /dev/urandom >"$X"
m5=$("$XA" m "$X" 0)
same "random bytes: our cookie is in it" "$? $(tail -c 45 "$X" >"$W/last"; "$XA" r "$W/last" 0)" "0 $m5"
head -c 70000 /dev/zero >"$X"
m5=$("$XA" m "$X" 0)
same "a file over 64 kB: replaced" "$(size "$X") $("$XA" r "$X" 0)" "45 $m5"
rm -f "$X"; mkfifo "$X"
m5=$(timeout 10 "$XA" m "$X" 0)
same "a pipe: not waited for, replaced" "$? $("$XA" r "$X" 0)" "0 $m5"
rm -f "$X"
{ cat "$W/auth9"; } >"$W/elsewhere"
ln -s "$W/elsewhere" "$X"
"$XA" m "$X" 0 >/dev/null
same "a link: not followed, not read, replaced; its target unchanged" \
	"$([ -L "$X" ] && echo link) $(size "$X") $("$XA" r "$W/elsewhere" 9)" " 45 $c3"
rm -f "$X"; mkdir "$X"
"$XA" m "$X" 0 >/dev/null
same "a folder in its place: fails (my-login then takes /run/user/UID)" "$?" 1
same "... no .new, no lock left" "$(ls -A "$H")" ".Xauthority"
rmdir "$X"
# xauth's lock files (XauLockAuth: FILE-c and its link FILE-l)
m6=$("$XA" m "$X" 0)
: >"$X-c"; ln "$X-c" "$X-l"
"$XA" m "$X" 0 >/dev/null
same "xauth holds the lock: given up after 2 seconds" "$?" 1
same "... the file and the lock unchanged" "$("$XA" r "$X" 0) $(ls -A "$H" | tr '\n' ' ')" \
	"$m6 .Xauthority .Xauthority-c .Xauthority-l "
(sleep 1; rm -f "$X-c" "$X-l") &
"$XA" m "$X" 0 >/dev/null
same "... let go after a second: done" "$? $(ls -A "$H")" "0 .Xauthority"
wait
grep -q 'now - st.st_ctime > XAUTH_LOCK_OLD || now - st.st_ctime > up.tv_sec + 1' "$SRC/login/xauth-file.h" &&
	ok "a leftover lock (10 minutes, or from before the start) is taken away" || bad "a leftover lock"
sed 's/#define XAUTH_LOCK_OLD 600 /#define XAUTH_LOCK_OLD 1 /' "$SRC/login/xauth-file.h" >"$W/xauth-file.h"
grep -q 'XAUTH_LOCK_OLD 1 ' "$W/xauth-file.h" || bad "XAUTH_LOCK_OLD not found"
sed 's/"xauth-file.h"/"old\/xauth-file.h"/' "$W/xa.c" >"$W/xa-old.c"
mkdir -p "$W/old"; mv "$W/xauth-file.h" "$W/old/"
gcc -Wall -Wextra -Werror -I"$W" -o "$W/xa-old" "$W/xa-old.c" || bad "xa-old.c doesn't build"
: >"$X-c"; ln "$X-c" "$X-l"; sleep 3
"$W/xa-old" m "$X" 0 >/dev/null
same "... (with 1 second instead of 600): done, no lock left" "$? $(ls -A "$H")" "0 .Xauthority"
if command -v xauth >/dev/null; then
	xauth -f "$X" add "$(uname -n)/unix:12" MIT-MAGIC-COOKIE-1 00112233445566778899aabbccddeeff 2>/dev/null
	m7=$("$XA" m "$X" 0)
	xauth -f "$X" list >"$W/list" 2>&1
	has  "xauth adds one, my-login merges: xauth lists it" "$W/list" 'unix:12 .*00112233445566778899aabbccddeeff'
	has  "... and this display's" "$W/list" ":0 .*$m7"
fi

# --- login-screen with stand-ins ----------------------------------------------
# my-login --new-auth writes a file (a fake cookie), xinit writes down its
# arguments, XAUTHORITY and whether the file is there, Xorg is never run.
LS=$SRC/desktop/overlay/usr/lib/my-distro/login-screen
mkdir -p "$W/ls/bin" "$W/ls/run"
cat >"$W/ls/bin/my-login" <<EOF
#!/bin/sh
[ "\$1" = --wait-vt ] && { echo "WAIT \$2" >>"$W/ls/calls"; exit 0; }
[ "\$1" = --new-auth ] || exit 3
[ -f "$W/ls/fail" ] && exit 1
echo "cookie-\$(date +%s%N)" >"$W/ls/run/xauth-\${2#:}"
EOF
cat >"$W/ls/bin/xinit" <<EOF
#!/bin/sh
echo "XAUTHORITY=\$XAUTHORITY FILE=\$([ -f "\$XAUTHORITY" ] && cat "\$XAUTHORITY") ARGS=\$*" >>"$W/ls/calls"
EOF
chmod 755 "$W/ls/bin/"*
sed -e "s#/usr/bin/my-login#$W/ls/bin/my-login#g" -e "s#/run/my-login#$W/ls/run#g" "$LS" >"$W/ls/login-screen"
for want in "$W/ls/bin/my-login --new-auth" "auth=$W/ls/run/xauth-"; do
	grep -qF "$want" "$W/ls/login-screen" || { echo "FAIL login-screen has no line to change for $want"; exit 1; }
done
lscr() { PATH=$W/ls/bin:$PATH sh "$W/ls/login-screen" "$@" >/dev/null 2>&1; }

lscr :1 vt8 --once
same "--once: exits 0" "$?" 0
same "... xinit once" "$(wc -l <"$W/ls/calls" | tr -d ' ')" 1
has  "... XAUTHORITY is the server's file" "$W/ls/calls" "^XAUTHORITY=$W/ls/run/xauth-1 "
has  "... which is there, with the new cookie" "$W/ls/calls" "FILE=cookie-"
has  "... my-login --once, Xorg :1 vt8 with -auth that file, no TCP" "$W/ls/calls" \
	"ARGS=$W/ls/bin/my-login --once -- /usr/bin/Xorg :1 vt8 -auth $W/ls/run/xauth-1 -nolisten tcp\$"
[ -e "$W/ls/run/xauth-1" ] && bad "... the file is left" || ok "... the file is removed afterwards"

# without --once: again and again, a new cookie each time; an X server that
# ends at once, 5 times in a row: it gives up (exit 1)
rm -f "$W/ls/calls"
lscr :0 vt7
same "the first screen, ending at once: gives up after 5 (exit 1)" "$?" 1
same "... xinit 5 times" "$(grep -c ^XAUTHORITY "$W/ls/calls")" 5
same "... (1.19.0) before each but the first: until console 7 is in front" "$(cut -c 1-6 "$W/ls/calls" | tr '\n' ' ')" \
	"XAUTHO WAIT 7 XAUTHO WAIT 7 XAUTHO WAIT 7 XAUTHO WAIT 7 XAUTHO "
same "... (1.19.0) then each with -background none" "$(grep -c -- '-novtswitch -background none$' "$W/ls/calls")" 4
has  "... my-login, Xorg :0 vt7 -auth, -novtswitch" "$W/ls/calls" \
	"ARGS=$W/ls/bin/my-login -- /usr/bin/Xorg :0 vt7 -auth $W/ls/run/xauth-0 -nolisten tcp -novtswitch\$"
same "... a new cookie every time" "$(sed -n 's/.*FILE=\([^ ]*\).*/\1/p' "$W/ls/calls" | sort -u | wc -l | tr -d ' ')" 5
rm -f "$W/ls/calls"
touch "$W/ls/fail"
lscr :0 vt7
same "no cookie file (my-login --new-auth fails): exit 1" "$?" 1
[ -e "$W/ls/calls" ] && bad "... the X server started anyway" || ok "... no X server started"
rm -f "$W/ls/fail"
for args in ":10 vt7" ":a vt7" ":0 tty7" ":0 vt7 --twice" "0 vt7"; do
	# shellcheck disable=SC2086
	lscr $args
	same "odd arguments ($args): exit 2" "$?" 2
done
[ -e "$W/ls/calls" ] && bad "... an X server started" || ok "... no X server started for them"

# --- my-sandbox with a stand-in for bubblewrap: the cookie in the sandbox -----
mkdir -p "$W/sb/stub" "$W/sb/home" "$W/sb/run"
printf '#!/bin/sh\necho BWRAP "$@"\n' >"$W/sb/stub/bwrap"
chmod 755 "$W/sb/stub/bwrap"
SB=$SRC/desktop/overlay/usr/bin/my-sandbox
sbx() { env -u XAUTHORITY "HOME=$W/sb/home" "XDG_RUNTIME_DIR=$W/sb/run" DISPLAY=:0 "PATH=$W/sb/stub:$PATH" "$@" sh "$SB" /bin/echo hi 2>&1; }
"$XA" w "$W/sb/run/Xauthority" 0 600 >/dev/null
out=$(sbx XAUTHORITY="$W/sb/run/Xauthority")
case $out in *"--tmpfs /tmp --ro-bind-try /tmp/.X11-unix /tmp/.X11-unix --ro-bind $W/sb/run/Xauthority /tmp/.Xauthority --setenv XAUTHORITY /tmp/.Xauthority "*)
	ok "my-sandbox: XAUTHORITY's file read-only in its /tmp, XAUTHORITY says so" ;;
	*) bad "my-sandbox: the cookie ($out)" ;; esac
case $(sbx) in *"--ro-bind"*"/tmp/.Xauthority"*) bad "... without XAUTHORITY nor ~/.Xauthority: a cookie bound" ;; *) ok "... without XAUTHORITY nor ~/.Xauthority: none" ;; esac
"$XA" w "$W/sb/home/.Xauthority" 0 600 >/dev/null
case $(sbx) in *"--ro-bind $W/sb/home/.Xauthority /tmp/.Xauthority --setenv XAUTHORITY /tmp/.Xauthority "*)
	ok "... without XAUTHORITY: ~/.Xauthority (also when its home folder is another)" ;;
	*) bad "... ~/.Xauthority not bound" ;; esac
cp "$W/sb/home/.Xauthority" "$W/sb/odd name"
case $(sbx XAUTHORITY="$W/sb/odd name") in *"odd"*) bad "... a path with a space: passed on (it would be split)" ;; *) ok "... a path with a space: left out" ;; esac
case $(sbx XAUTHORITY="relative") in *"--ro-bind relative"*) bad "... a relative path: passed on" ;; *) ok "... a relative path: left out" ;; esac
case $(sbx XAUTHORITY="$W/sb/none") in *"/tmp/.Xauthority"*) bad "... a file that isn't there: bound" ;; *) ok "... a file that isn't there: left out" ;; esac
# my-run has the same lines
blk() { sed -n '/^# 1.18.0: the screen.s cookie/,/^\txauth=/p' "$1"; }
same "my-run's cookie lines are my-sandbox's" "$(blk "$SRC/desktop/overlay/usr/bin/my-run")" "$(blk "$SB")"
has  "my-run: \$xauth in bubblewrap's arguments, after the /tmp it makes" "$SRC/desktop/overlay/usr/bin/my-run" \
	'--tmpfs /tmp --ro-bind-try /tmp/.X11-unix /tmp/.X11-unix $xauth '

# --- the sources ----------------------------------------------------------------
S90=$SRC/desktop/overlay/etc/init.d/S90desktop
SL=$SRC/desktop/overlay/usr/lib/my-distro/second-login
L=$SRC/login/my-login.c
has  "S90desktop starts login-screen :0 vt7 (under my-keepalive)" "$S90" 'my-keepalive -a /usr/lib/my-distro/login-screen :0 vt7'
hasnt "... not xinit itself" "$S90" '^[^#]*xinit /usr'
has  "second-login starts login-screen --once" "$SL" '/usr/lib/my-distro/login-screen "$display" "$vt" --once'
hasnt "... not xinit itself" "$SL" '^[^#]*xinit '
# every X server the system starts has -auth: xinit and Xorg only in login-screen
# and my-perms-prompt (its own, since 1.14.0)
grep -rln '^[^#]*\bxinit [/a-z]' "$SRC/desktop/overlay" "$SRC/desktop/post-build.sh" >"$W/xinits"
same "xinit is started only by login-screen" "$(sed "s#^$SRC/##" "$W/xinits")" "desktop/overlay/usr/lib/my-distro/login-screen"
same "... no C program starts xinit" "$(grep -l '"xinit"\|/usr/bin/xinit"' "$SRC"/login/*.c "$SRC"/panel/*.c "$SRC"/settings/*.c 2>/dev/null)" ""
same "... both of its Xorg lines have -auth" "$(grep -c '/usr/bin/Xorg "$display" "$vt" -auth "$auth" -nolisten tcp' "$LS")" 2
same "my-perms-prompt's Xorg lines have -auth" "$(grep -c 'execl(XORG, "Xorg", dpyname, vtarg, "-auth", AUTH' "$SRC/login/my-perms-prompt.c")" 2
has  "my-login --new-auth writes the server's file, root's 0600" "$L" 'xauth_write(path, d\[1\] - .0., c, 0, 0, 0600)'
has  "my-login reads the cookie from XAUTHORITY" "$L" 'cookie_ok = xauth_read(auth_file, display_no, cookie);'
has  "... the session's file written after root is dropped (as the user)" "$L" 'xauth_write(ra, display_no, cookie, XAUTH_NOBODY, 0, 0600)'
has  "... (1.19.0) ~/.Xauthority with its other entries" "$L" 'if (xauth_merge(xa, display_no, cookie)) {'
same "... both after setuid" "$(awk '/initgroups\(name, gid\) != 0/ { u = NR } /xauth_merge\(xa/ { m = NR } END { print (u && m > u) ? "yes" : "no" }' "$L")" yes
has  "(1.19.0) my-perms-prompt finds the cookie in /run/user/UID too" "$SRC/login/my-perms-prompt.c" '"/run/user/%u/Xauthority"'
has  "... ~/.Xauthority" "$L" '"%s/.Xauthority", home'
has  "... else /run/user/UID/Xauthority" "$L" '"%s/Xauthority", runtime'
has  "... XAUTHORITY set for the session" "$L" 'setenv("XAUTHORITY", xa, 1);'
has  "... the first-boot setup gets the server's file" "$L" 'setenv("XAUTHORITY", auth_file, 1);'
has  "... the on-screen keyboard a file of its own, its account's" "$L" 'xauth_write(kbd_auth, display_no, cookie, KBD_UID, KBD_UID, 0600)'
hasnt "... no longer runs as nobody" "$L" 'getpwnam("nobody")'
python3 - "$L" >"$W/after" <<'EOF'
import re, sys
s = open(sys.argv[1]).read()
m = re.search(r'\trun_session\(pw\);\n(.*?)\n}\n', s, re.S)
print('EXIT' if m and re.search(r'\n\tend_server\(\);\n\texit\(0\);$', m.group(1)) else 'NO')
EOF
same "my-login ends after every session (a new X server, a new cookie)" "$(cat "$W/after")" EXIT
has  "in-session passes the session's XAUTHORITY on" "$SRC/desktop/overlay/usr/lib/my-distro/in-session" 'export XAUTHORITY="$xauth"'
has  "my-admin: root's programs get the server's file" "$SRC/login/my-admin.c" '"/run/my-login/xauth-%d"'
has  "restart-pcmanfm passes XAUTHORITY on (since 1.13.0)" "$SRC/desktop/overlay/usr/lib/my-distro/restart-pcmanfm" 'DISPLAY XAUTHORITY'
# root's commands on :0 in the live test name the server's file
grep -n 'DISPLAY=:0' "$SRC/tests/t_live.py" | grep -v "su dominic -c\|XAUTHORITY=/run/my-login/xauth-0" >"$W/rootx"
same "t_live: root's DISPLAY=:0 commands have the server's cookie" "$(cat "$W/rootx")" ""
if gcc -Wall -Wextra -Werror -I"$SRC/settings" -I"$SRC/login" -fsyntax-only "$L" \
	$(pkg-config --cflags x11 xft xrender freetype2 imlib2 2>/dev/null || pkg-config --cflags x11 xft xrender freetype2) 2>"$W/cc"; then
	ok "my-login.c builds (-Wall -Wextra -Werror)"
else
	# no headers here: the build's own compiler, if there is a build
	XH=${BUILD:-$HOME/my-distro-build-hw}/desktop-out/host/bin
	if grep -q "No such file" "$W/cc" && [ -x "$XH/x86_64-linux-gcc" ]; then
		if "$XH/x86_64-linux-gcc" -Wall -Wextra -Werror -I"$SRC/settings" -I"$SRC/login" -fsyntax-only "$L" \
			$("$XH/pkg-config" --cflags x11 xft xrender freetype2 imlib2) 2>"$W/cc"; then
			ok "my-login.c builds (-Wall -Wextra -Werror; the build's compiler)"
		else
			bad "my-login.c builds (the build's compiler)"; cat "$W/cc"
		fi
	elif grep -q "No such file" "$W/cc"; then
		echo "SKIP my-login.c: headers missing (imlib2, X11, Xft)"
	else
		bad "my-login.c builds"; cat "$W/cc"
	fi
fi
if gcc -Wall -Wextra -Werror -fsyntax-only "$SRC/login/my-admin.c" 2>"$W/cc2"; then
	ok "my-admin.c builds (-Wall -Wextra -Werror)"
else
	bad "my-admin.c builds"; cat "$W/cc2"
fi

echo
if [ "$FAILS" = 0 ]; then echo "all passed"; else echo "$FAILS failed"; exit 1; fi
