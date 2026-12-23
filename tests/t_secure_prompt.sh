#!/bin/bash
# The permissions password on a screen of its own (1.14.0) without a VM and
# without root: bash tests/t_secure_prompt.sh
# "my-perms ask" (login/my-perms.c) is built as in tests/t_permissions.sh
# (folders of its own, the files owned by whoever runs this, a password hash
# of its own, waits in units of 0.1 s) and with a fake password screen
# instead of /usr/libexec/my-perms-prompt: a script that writes down what
# my-perms sent it (what is given back, who asked), then plays the steps of
# each test on the socket (fd 3) as the real one would ("V 12", "S",
# "P PASSWORD", "C") and writes down my-perms' answers. Checked: only a
# list that gives something back starts the screen; what it is told is
# given back; the right password saves, a wrong one is answered and may be
# typed again (with the waits of 1.11.0), Escape (C), a screen that ends
# before it showed (8, 1.19.0) or after (6); a password before
# the screen showed is ignored; a saved list that changed meanwhile isn't
# overwritten; one screen at a time and a pause after it; the screen
# starts with a clean environment and only the socket; PROMPT_OFF; (1.15.0)
# a password beyond ASCII (UTF-8) from the screen and from the Settings
# app's dialog ("set").
# Then my-perms-prompt's text (--dry-run: no X server): the lines it shows
# and says for what my-perms sends; (1.15.0) its password field with UTF-8
# (a dot per character, Backspace a whole character, control characters
# left out, 254 bytes at most, what it sends, nothing of it said) and the
# keyboard section it makes from the session's "setxkbmap -query";
# (1.15.0) that the login screen and the screen lock use the same code
# (login/utf8-keys.h) and limit, and my-checkpass (the lock's check, built
# with a hash of its own) takes a UTF-8 password of up to 254 bytes.
# (1.16.0) the session's current group ("Q group: 1", "GROUP": the one it
# would lock: only 0 to 3 and below the number of layouts) and that the
# screen lock leaves the layout and group alone (login layouts: t_layouts.sh).
# (1.19.0) Ctrl+Alt+Del: no password field and nothing taken before it (step
# "KEY"), the screen of --key (no password asked for, what was shown before),
# and which keys my-secure-key takes for it (--dry-run).
# The X server on its own console, the keys not reaching the session, the
# speech and the console coming back, (1.15.0) the German layout's keys
# (umlauts, AltGr, a dead key) and a keyboard plugged in are checked in
# tests/t_live.py.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
SRC=$HERE/..
W=$(mktemp -d)
trap 'rm -rf "$W"' EXIT
FAILS=0
ok() { echo "PASS $1"; }
bad() { echo "FAIL $1"; FAILS=$((FAILS + 1)); }
same() { if [ "$2" = "$3" ]; then ok "$1"; else bad "$1 (got '$2', want '$3')"; fi; }
has() { if grep -q -- "$3" "$2" 2>/dev/null; then ok "$1"; else bad "$1 (no '$3' in $2)"; fi; }
hasnt() { if grep -q -- "$3" "$2" 2>/dev/null; then bad "$1 ('$3' in $2)"; else ok "$1"; fi; }
ME=$(id -un)
P=$W/var/lib/my-distro/permissions
F=$P/$ME
C=$W/var/lib/my-distro/perms-fail/$ME

cat >"$W/hash.c" <<'EOF'
#include <crypt.h>
#include <stdio.h>
int main(int argc, char **argv) { puts(crypt(argc > 1 ? argv[1] : "right one", "$6$t_secure_prompt$")); return 0; }
EOF
gcc -o "$W/hash" "$W/hash.c" -lcrypt || { echo "FAIL can't build (gcc and libcrypt needed)"; exit 1; }
HASH=$("$W/hash")
# (1.15.0) a password beyond ASCII (UTF-8: umlauts, sharp s, the euro sign)
UTF8_PASS=$(printf 'p\303\244ssw\303\266rt \303\237 \342\202\254')
HASH_UTF8=$("$W/hash" "$UTF8_PASS")
mkdir -p "$W/var/lib"
gcc -Wall -Wextra -Werror -o "$W/my-perms" "$SRC/login/my-perms.c" -lcrypt \
	-DPERMS_DIR="\"$P\"" -DFAIL_DIR="\"${C%/*}\"" -DUNIT_MS=100 \
	-DOWNER="$(id -u)" -DTEST_HASH="\"$HASH\"" -DPROMPT="\"$W/fake-prompt\"" \
	-DPROMPT_OFF="\"$W/prompt-off\"" -DPROMPT_RUN="\"$W/run\"" ||
	{ echo "FAIL my-perms.c doesn't build"; exit 1; }
# (1.15.0) the same with the UTF-8 password's hash
gcc -Wall -Wextra -Werror -o "$W/my-perms-utf8" "$SRC/login/my-perms.c" -lcrypt \
	-DPERMS_DIR="\"$P\"" -DFAIL_DIR="\"${C%/*}\"" -DUNIT_MS=100 \
	-DOWNER="$(id -u)" -DTEST_HASH="\"$HASH_UTF8\"" -DPROMPT="\"$W/fake-prompt\"" \
	-DPROMPT_OFF="\"$W/prompt-off\"" -DPROMPT_RUN="\"$W/run\"" ||
	{ echo "FAIL my-perms.c doesn't build"; exit 1; }

# The fake screen: what my-perms sent into got, its environment, arguments
# and open files, then the steps (one per line) of $W/steps
cat >"$W/fake-prompt" <<EOF
#!/bin/bash
fds=; for f in /proc/\$\$/fd/*; do [ -e "\$f" ] && fds="\$fds \${f##*/}"; done
echo "\$fds" >"$W/fds"     # (the folder the * read, closed by now, isn't counted)
env >"$W/env"
echo "\$*" >"$W/args"
: >"$W/got"
while IFS= read -r line <&3; do [ -z "\$line" ] && break; echo "\$line" >>"$W/got"; done
while IFS= read -r step; do
	case \$step in
	send\ *) printf '%s\n' "\${step#send }" >&3 ;;
	reply) IFS= read -r r <&3; echo "\$r" >>"$W/replies" ;;
	sleep\ *) sleep "\${step#sleep }" ;;
	write\ *) printf '%b' "\${step#write }" >"$F" ;;
	exit\ *) exit "\${step#exit }" ;;
	esac
done <"$W/steps"
EOF
chmod 755 "$W/fake-prompt"
steps() { printf '%s\n' "$@" >"$W/steps"; rm -f "$W/got" "$W/replies"; }
perms() { "$W/my-perms" "$@" 2>"$W/err"; echo $?; }
lines() { grep -v '^#' "$F" 2>/dev/null | tr '\n' ';'; }
replies() { tr '\n' ';' <"$W/replies" 2>/dev/null; }
pause() { sleep 3.2; }          # (PROMPT_PAUSE: 3 s after a screen before the next)

same "a first list (takes away): tighten" \
	"$(printf 'mpv camera=no microphone=no home=read\n' | perms tighten)" 0

# --- only taking away: no screen ------------------------------------------
steps "exit 0"
same "ask with a list that only takes away: saved (0)" \
	"$(printf 'mpv camera=no microphone=no home=none\n' | perms ask)" 0
if [ -e "$W/got" ]; then bad "... but it started the screen"; else ok "... without the screen"; fi
same "... saved" "$(lines)" "mpv camera=no microphone=no home=none;"

# --- giving back: the screen, a wrong password, then the right one ---------
export MY_SECRET_VAR=leak LD_PRELOAD=
steps "send V 12" "send S" "send P wrong one" "reply" "sleep 0.3" "send P right one" "reply" "exit 0"
NEW='mpv camera=yes microphone=no home=full\nvlc camera=no\n'
same "ask giving mpv the camera and the home folder back: saved with the right password (0)" \
	"$(printf "$NEW" | perms ask)" 0
same "... the screen was told what is given back, and who asked" "$(tr '\n' ';' <"$W/got")" \
	"G mpv camera;G mpv home=full;A $(readlink /proc/$$/exe);"
same "... the wrong one: answered 2, the right one 0" "$(replies)" "R 2 0;R 0 0;"
same "... saved" "$(lines)" "mpv camera=yes microphone=no home=full;vlc camera=no microphone=yes home=full;"
same "... the count of wrong passwords back to 0" "$(awk '{ print $1 }' "$C")" 0
same "... the screen started with --user and the name" "$(cat "$W/args")" "--user $ME"
hasnt "... with nothing of the caller's environment" "$W/env" "MY_SECRET_VAR"
hasnt "... (nor LD_PRELOAD)" "$W/env" "LD_PRELOAD"
has  "... a PATH of its own" "$W/env" "^PATH=/usr/sbin:/usr/bin:/sbin:/bin$"
same "... and only standard input/output/error and the socket open (3; 255: bash's)" "$(cat "$W/fds")" " 0 1 2 255 3"
unset MY_SECRET_VAR LD_PRELOAD
pause

# --- the waits of 1.11.0 count on the screen too -----------------------------
printf 'right one\nmpv camera=no microphone=no home=none\n' | perms set >/dev/null
steps "send S" "send P wrong one" "reply" "sleep 0.1" "send P wrong one" "reply" "send P right one" "reply" "send C" "sleep 0.5"
same "wrong, wrong, right right after: cancelled at the end (6)" \
	"$(printf 'mpv camera=yes\n' | perms ask)" 6
case $(replies) in
"R 2 0;R 2 0;R 4 "[1-4]";") ok "... answered 2, 2, then 4 with the seconds to wait ($(replies))" ;;
*) bad "... answers $(replies) (want R 2 0;R 2 0;R 4 N)" ;;
esac
same "... nothing changed" "$(lines)" "mpv camera=no microphone=no home=none;"
sleep 0.5; printf 'right one\nmpv camera=no microphone=no home=none\n' | perms set >/dev/null
pause

# --- cancelled, gone before or after it showed --------------------------------
steps "send V 12" "send S" "send C" "sleep 1"
same "Escape on the screen (C): 6" "$(printf 'mpv camera=yes\n' | perms ask)" 6
same "... nothing changed" "$(lines)" "mpv camera=no microphone=no home=none;"
pause
steps "send V 12" "exit 1"
same "the screen ends before it showed (no X server): 8 (1.19.0; Settings asks nothing then)" \
	"$(printf 'mpv camera=yes\n' | perms ask)" 8
pause
steps "send S" "exit 0"
same "the screen ends after it showed, without an answer: 6" "$(printf 'mpv camera=yes\n' | perms ask)" 6
pause
steps "send P right one" "exit 0"
same "a password before the screen showed is ignored (8)" "$(printf 'mpv camera=yes\n' | perms ask)" 8
same "... nothing changed" "$(lines)" "mpv camera=no microphone=no home=none;"
pause

# --- the saved list changed while the screen was up -----------------------------
steps "send S" "write # changed\nmpv camera=yes microphone=no home=none\n" "send P right one" "reply" "exit 0"
same "the saved list changed meanwhile (something else given back): not saved (1)" \
	"$(printf 'mpv camera=yes microphone=no home=full\n' | perms ask)" 1
has  "... it says why" "$W/err" "changed while the password was asked"
same "... the changed list stays" "$(lines)" "mpv camera=yes microphone=no home=none;"
printf 'right one\nmpv camera=no microphone=no home=none\n' | perms set >/dev/null
pause

# --- one at a time, a pause after it -------------------------------------------
steps "send S" "sleep 1.5" "send C"
(printf 'mpv camera=yes\n' | "$W/my-perms" ask 2>/dev/null; echo $? >"$W/rc1") &
sleep 0.5
same "a second screen while one is open: 7" "$(printf 'mpv camera=yes\n' | perms ask)" 7
wait
same "... the first one: cancelled (6)" "$(cat "$W/rc1")" 6
steps "send S" "send C"
same "right after it ended: 7 (the pause)" "$(printf 'mpv camera=yes\n' | perms ask)" 7
pause
same "after the pause: shown again (cancelled: 6)" "$(printf 'mpv camera=yes\n' | perms ask)" 6
printf '%20d\n' 99999999999999 >"$W/run/lock"
pause
same "a pause in the lock's file far ahead (the clock went back) doesn't hold it up" \
	"$(printf 'mpv camera=yes\n' | perms ask)" 6
pause

# --- (1.15.0) a password beyond ASCII: UTF-8, from the screen and the dialog ---
steps "send S" "send P $UTF8_PASS" "reply" "exit 0"
same "a UTF-8 password from the screen: saved (0)" \
	"$(printf 'mpv camera=yes microphone=no home=none\n' | "$W/my-perms-utf8" ask 2>"$W/err"; echo $?)" 0
same "... answered 0" "$(replies)" "R 0 0;"
same "... saved" "$(lines)" "mpv camera=yes microphone=no home=none;"
pause
steps "send S" "send P $(printf 'pa\303\244ssw\303\266rt \303\237 \342\202\254')" "reply" "send C" "sleep 0.5"
same "... a byte more: wrong (2), then cancelled (6)" \
	"$(printf 'mpv camera=yes microphone=yes home=none\n' | "$W/my-perms-utf8" ask 2>"$W/err"; echo $?)" 6
same "... answered 2" "$(replies)" "R 2 0;"
sleep 0.5
same "the Settings app's dialog (my-perms set) takes the UTF-8 password too (0)" \
	"$(printf '%s\nmpv camera=no microphone=no home=none\n' "$UTF8_PASS" | "$W/my-perms-utf8" set 2>"$W/err"; echo $?)" 0
same "... saved" "$(lines)" "mpv camera=no microphone=no home=none;"
pause

# --- switched off; root; usage --------------------------------------------------
touch "$W/prompt-off"
steps "send S" "send C"
same "PROMPT_OFF there: 5 (Settings asks in its window)" "$(printf 'mpv camera=yes\n' | perms ask)" 5
if [ -e "$W/got" ]; then bad "... but it started the screen"; else ok "... without starting the screen"; fi
has  "... it says so" "$W/err" "switched off"
rm -f "$W/prompt-off"
same "ask --user is for root only" "$(printf 'mpv camera=yes\n' | perms ask --user root)" 1
same "an unknown command still: 1" "$(printf '' | perms loosen)" 1

# --- my-perms-prompt's text (--dry-run) -------------------------------------------
gcc -Wall -Wextra -Werror -I"$SRC/settings" -o "$W/my-perms-prompt" "$SRC/login/my-perms-prompt.c" \
	"$SRC/settings/settings.c" $(pkg-config --cflags --libs x11 xft xrender) ||
	{ echo "FAIL my-perms-prompt.c doesn't build (X11, Xft, Xrender headers)"; exit 1; }
printf 'G mpv camera\nG mpv home=full\nG vlc microphone\nG gimp home=read\nG zoom home=downloads\nG odd frobnicate\nA /usr/bin/my-settings\n\nKEY\n' |
	"$W/my-perms-prompt" --dry-run --lang en_US.UTF-8 >"$W/dry"
has  "the screen shows its title" "$W/dry" "^SHOW Give permissions back$"
has  "... the camera" "$W/dry" "^SHOW • mpv: the camera$"
has  "... the whole home folder" "$W/dry" "^SHOW • mpv: the whole home folder$"
has  "... the microphone" "$W/dry" "^SHOW • vlc: the microphone$"
has  "... the home folder read-only" "$W/dry" "^SHOW • gimp: the home folder, read-only$"
has  "... the Downloads folder" "$W/dry" "^SHOW • zoom: the Downloads folder$"
hasnt "... not what it doesn't know" "$W/dry" "odd"
has  "... who asked" "$W/dry" "^SHOW Asked for by /usr/bin/my-settings$"
has  "... the password field" "$W/dry" "^SHOW Password$"
has  "... Cancel and OK" "$W/dry" "^BUTTON Cancel$"
has  "... that the session can't see it" "$W/dry" "can't see what you type here"
has  "it says the title, what is given back, who asked and (1.19.0) to press the key" "$W/dry" \
	"^SAY Give permissions back\. .*mpv: the camera\. mpv: the whole home folder\. .*Asked for by /usr/bin/my-settings\. Press Ctrl+Alt+Del to type your password\. .*power button"
has  "... then the field" "$W/dry" "^SAY Password$"
{ for i in $(seq 1 12); do echo "G prog$i camera"; done; printf 'A /bin/sh\n\n'; } |
	"$W/my-perms-prompt" --dry-run >"$W/dry2"
same "12 programs: 10 shown" "$(grep -c '^SHOW • prog' "$W/dry2")" 10
has  "... and (+2)" "$W/dry2" "^SHOW (+2)$"
printf 'G mpv camera\nA /tmp/\033[2Jevil\n\n' | "$W/my-perms-prompt" --dry-run >"$W/dry3"
has  "control characters in who asked are shown as ?" "$W/dry3" "Asked for by /tmp/?\[2Jevil"
printf 'A /bin/sh\n\n' | "$W/my-perms-prompt" --dry-run >/dev/null
same "nothing given back: it doesn't show (1)" "$?" 1
printf 'G mpv camera\nA /bin/sh\n\n' | "$W/my-perms-prompt" --dry-run --lang "../../tmp/x" >"$W/dry4"
has  "a language that isn't one of my-distro's: the system's (English here)" "$W/dry4" "^SHOW • mpv: the camera$"

# --- (1.15.0) the password field: UTF-8 (--dry-run steps) ------------------------
fields() { grep '^FIELD' "$1" | sed 's/^FIELD *//' | LC_ALL=C awk '{ printf "%d ", length($0) / 3 }'; }  # (a dot: 3 bytes)
{ printf 'G mpv camera\nA /bin/sh\n\nKEY\n'
  printf 'TYPE d\303\266\nTYPE \342\202\254\nTYPE \303\237\nBACK\nTYPE \001x\302\205y\033\177\nTYPE \377\303\nENTER\n'; } |
	"$W/my-perms-prompt" --dry-run --lang en_US.UTF-8 >"$W/dry5"
same "the field: a dot per character (d, o umlaut, euro sign, sharp s; Backspace; control characters and broken UTF-8 left out)" \
	"$(fields "$W/dry5")" "2 3 4 3 5 5 0 "
same "... it sends the UTF-8 bytes (Backspace took the whole sharp s)" "$(grep '^SEND' "$W/dry5")" \
	"SEND P $(printf 'd\303\266\342\202\254xy')"
hasnt "... and never says them" "$W/dry5" "^SAY.*$(printf '\303\266')"
hasnt "... (nor the euro sign)" "$W/dry5" "^SAY.*$(printf '\342\202\254')"
has  "... it says Checking" "$W/dry5" "^SAY Checking"
A126=$(for i in $(seq 1 126); do printf '\303\244'; done)
printf 'G mpv camera\nA /bin/sh\n\nKEY\nTYPE %s\nTYPE \342\202\254\nTYPE a\nTYPE b\nTYPE c\nENTER\n' "$A126" |
	"$W/my-perms-prompt" --dry-run >"$W/dry6"
same "254 bytes at most, whole characters only (126 umlauts: 252; the euro sign doesn't fit, a and b do, c not)" \
	"$(fields "$W/dry6")" "126 126 127 128 128 0 "
same "... sent: 254 bytes" "$(grep '^SEND' "$W/dry6" | cut -c 8- | tr -d '\n' | wc -c)" 254

# --- (1.15.0) the login screen and the screen lock: the same UTF-8 field -------
# my-login and my-lock read the keys and keep the password with the same
# code (login/utf8-keys.h, checked above through my-perms-prompt) and the
# same 254 bytes; my-lock hands it to my-checkpass ("PASSWORD\n" on its
# standard input), built here with a hash of its own instead of /etc/shadow's
for f in my-login my-lock my-perms-prompt; do
	has  "$f uses login/utf8-keys.h" "$SRC/login/$f.c" '#include "utf8-keys.h"'
	has  "... reads the keys through it (keys_lookup)" "$SRC/login/$f.c" 'keys_lookup(e, typed'
	has  "... passes events to its input method first (dead keys)" "$SRC/login/$f.c" 'XFilterEvent(&e, None)'
	has  "... adds and takes away whole UTF-8 characters" "$SRC/login/$f.c" 'utf8_back('
	has  "... 254 bytes at most" "$SRC/login/$f.c" '#define PASS_MAX *254'
	hasnt "... no plain-ASCII filter left (XLookupString)" "$SRC/login/$f.c" 'XLookupString('
done
gcc -Wall -Wextra -Werror -o "$W/my-checkpass" "$SRC/login/my-checkpass.c" -lcrypt -DTEST_HASH="\"$HASH_UTF8\"" ||
	{ echo "FAIL my-checkpass.c doesn't build"; exit 1; }
printf '%s\n' "$UTF8_PASS" | "$W/my-checkpass"
same "my-checkpass (the lock's check): the UTF-8 password is right (0)" "$?" 0
printf 'p\303\244ssw\303\266rt \303\237 \342\202\n' | "$W/my-checkpass"
same "... a byte less (the euro sign cut): wrong (2)" "$?" 2
A127=$(for i in $(seq 1 127); do printf '\303\244'; done)
gcc -Wall -Wextra -Werror -o "$W/my-checkpass-long" "$SRC/login/my-checkpass.c" -lcrypt \
	-DTEST_HASH="\"$("$W/hash" "$A127")\"" || { echo "FAIL my-checkpass.c doesn't build"; exit 1; }
printf '%s\n' "$A127" | "$W/my-checkpass-long"
same "... a password of 254 bytes (127 umlauts, the field's most) is taken whole (0)" "$?" 0

# --- (1.15.0) the session's keyboard layout (--dry-run: setxkbmap -query lines) --
printf 'G mpv camera\nA /bin/sh\n\nQ rules:      evdev\nQ model:      pc105\nQ layout:     de,us\nQ variant:    nodeadkeys,\nQ options:    grp:alt_shift_toggle,srvrkeys:none,compose:ralt\nCONF\n' |
	"$W/my-perms-prompt" --dry-run >"$W/dry7"
has  "the session's layout: an InputClass section for keyboards" "$W/dry7" '^CONF     MatchIsKeyboard "on"$'
has  "... its rules" "$W/dry7" '^CONF     Option "XkbRules" "evdev"$'
has  "... its model" "$W/dry7" '^CONF     Option "XkbModel" "pc105"$'
has  "... its layouts" "$W/dry7" '^CONF     Option "XkbLayout" "de,us"$'
has  "... its variants" "$W/dry7" '^CONF     Option "XkbVariant" "nodeadkeys,"$'
has  "... its options, without srvrkeys" "$W/dry7" \
	'^CONF     Option "XkbOptions" "grp:alt_shift_toggle,compose:ralt"$'
printf 'G mpv camera\nA /bin/sh\n\nQ rules:      evdev\nQ layout:     at\nCONF\n' | "$W/my-perms-prompt" --dry-run >"$W/dry8"
has  "... no variant nor options: empty ones (not the system's)" "$W/dry8" '^CONF     Option "XkbVariant" ""$'
hasnt "... no model: none" "$W/dry8" 'XkbModel'
printf 'G mpv camera\nA /bin/sh\n\nQ rules:      evdev\nQ layout:     de"\nCONF\n' | "$W/my-perms-prompt" --dry-run >"$W/dry9"
same "... a name with a quote: not used (the system's layout)" "$(grep '^CONF' "$W/dry9")" "CONF none"
printf 'G mpv camera\nA /bin/sh\n\nQ layout:     de us\nCONF\n' | "$W/my-perms-prompt" --dry-run >"$W/dry9"
same "... two words: not used" "$(grep '^CONF' "$W/dry9")" "CONF none"
printf 'G mpv camera\nA /bin/sh\n\nQ rules:      evdev\nCONF\n' | "$W/my-perms-prompt" --dry-run >"$W/dry9"
same "... no layout: not used" "$(grep '^CONF' "$W/dry9")" "CONF none"

# --- (1.16.0) the session's current group (Q group: N; GROUP: the one it would lock) --
grp() { printf 'G mpv camera\nA /bin/sh\n\n%s\nGROUP\n' "$1" | "$W/my-perms-prompt" --dry-run | grep '^GROUP'; }
same "the session is on its second group (de,us on us): that one is locked" \
	"$(grp 'Q group: 1
Q layout: de,us')" "GROUP 1"
same "... the first group: 0 (locking it is harmless)" "$(grp 'Q layout: de,us
Q group: 0')" "GROUP 0"
same "... a third group of three layouts" "$(grp 'Q layout: de,us,at
Q group: 2')" "GROUP 2"
same "... a group beyond the layouts (de,us: 2): none" "$(grp 'Q layout: de,us
Q group: 2')" "GROUP none"
same "... one layout, group 1: none" "$(grp 'Q layout: de
Q group: 1')" "GROUP none"
same "... a group that is not 0 to 3: none" "$(grp 'Q layout: de,us
Q group: 7')" "GROUP none"
same "... a negative or odd group: none" "$(grp 'Q layout: de,us
Q group: -1')" "GROUP none"
same "... two words after it: none" "$(grp 'Q layout: de,us
Q group: 1 1')" "GROUP none"
same "... no group asked (no session): none" "$(grp 'Q layout: de,us')" "GROUP none"
same "... a group but no layout (the system's is used): none" "$(grp 'Q group: 1')" "GROUP none"
same "... a layout with an odd name: none (the system's layout and group)" "$(grp 'Q layout: de"
Q group: 0')" "GROUP none"
has  "the group is read as the user from the session's display (XkbGetState)" \
	"$SRC/login/my-perms-prompt.c" 'XkbGetState(sd, XkbUseCoreKbd'
has  "... and locked on the prompt's own X server (XkbLockGroup)" \
	"$SRC/login/my-perms-prompt.c" 'XkbLockGroup(dpy, XkbUseCoreKbd'
has  "... again when a new keyboard comes (XkbNewKeyboardNotify)" \
	"$SRC/login/my-perms-prompt.c" 'x->any.xkb_type == XkbNewKeyboardNotify'
has  "... and a key is read on that group, the first key too (the core keyboard's map has one group until then)" \
	"$SRC/login/my-perms-prompt.c" 'e.xkey.state = (e.xkey.state & ~(3u << 13)) | ((unsigned)want_group << 13)'
hasnt "... never on the session's display (only the query opens it)" \
	"$SRC/login/my-perms-prompt.c" 'XkbLockGroup(sd'
# the screen lock runs in the session, on its X server: it never changes the layout or group
hasnt "the screen lock leaves the keyboard layout and group alone (it runs in the session)" \
	"$SRC/login/my-lock.c" 'XkbLockGroup\|XkbLatchGroup\|XkbSelectEvents\|exec.*setxkbmap'

# --- (1.19.0) Ctrl+Alt+Del: no password field before it ---------------------------
printf 'G mpv camera\nA /bin/sh\n\nTYPE secret\nENTER\nBACK\n' |
	"$W/my-perms-prompt" --dry-run --lang en_US.UTF-8 >"$W/dry10"
has  "before the key: it asks for Ctrl+Alt+Del" "$W/dry10" "^SHOW Press Ctrl+Alt+Del to type your password\.$"
has  "... says why" "$W/dry10" "^SHOW Only the system gets these keys\."
has  "... and the other ways" "$W/dry10" "^SHOW Ctrl+Alt+End works too\..*mouse buttons.*power button"
has  "... Cancel is there" "$W/dry10" "^BUTTON Cancel$"
hasnt "... but no password field" "$W/dry10" "^SHOW Password$"
hasnt "... no OK" "$W/dry10" "^BUTTON OK$"
hasnt "... nothing typed is taken" "$W/dry10" "^FIELD"
hasnt "... nor sent" "$W/dry10" "^SEND"
printf 'G mpv camera\nA /bin/sh\n\nTYPE early\nKEY\nTYPE late\nENTER\n' | "$W/my-perms-prompt" --dry-run >"$W/dry11"
same "what was typed before the key isn't in the password" "$(grep '^SEND' "$W/dry11")" "SEND P late"
"$W/my-perms-prompt" --dry-run --key "session anna" --lang en_US.UTF-8 >"$W/key1" </dev/null
has  "the key without a password screen (--key): the system's own screen" "$W/key1" "^SHOW The system's own screen$"
has  "... it says that no password is asked for" "$W/key1" "^SHOW The system is not asking for a password\."
has  "... whose session was shown, and that a login screen there is a copy" "$W/key1" \
	"^SHOW Before this, the session of anna was shown\. .*login screen"
has  "... Back" "$W/key1" "^BUTTON Back$"
hasnt "... no password field" "$W/key1" "^SHOW Password$"
has  "... it says the same" "$W/key1" "^SAY The system's own screen\. The system is not asking.*session of anna.*go back"
"$W/my-perms-prompt" --dry-run --key login --lang en_US.UTF-8 >"$W/key2" </dev/null
has  "... on the login screen: that it is the system's" "$W/key2" "^SHOW Before this, the system's own login screen was shown\.$"
"$W/my-perms-prompt" --dry-run --key "console 1" --lang en_US.UTF-8 >"$W/key3" </dev/null
has  "... on a text console: which one" "$W/key3" "^SHOW Before this, the text console 1 was shown\.$"

# --- (1.19.0) my-secure-key: which keys count (--dry-run: "DEVICE CODE VALUE") ----
# 29/97 Ctrl left/right, 56/100 Alt left/right, 111 Del, 83 Del on the number
# pad, 107 End, 14 Backspace, 116 power, 272/273 mouse left/right
gcc -Wall -Wextra -Werror -o "$W/my-secure-key" "$SRC/login/my-secure-key.c" ||
	{ echo "FAIL my-secure-key.c doesn't build"; exit 1; }
presses() { printf '%s\n' "$@" | "$W/my-secure-key" --dry-run | grep -c '^KEY$'; }
same "Ctrl, Alt, Del: the key" "$(presses "0 29 1" "0 56 1" "0 111 1")" 1
same "... the right ones and the number pad's Del" "$(presses "0 97 1" "0 100 1" "0 83 1")" 1
same "... Ctrl+Alt+End" "$(presses "0 56 1" "0 29 1" "0 107 1")" 1
same "... on two keyboards" "$(presses "0 29 1" "0 56 1" "3 111 1")" 1
same "... held (it repeats): once" "$(presses "0 29 1" "0 56 1" "0 111 1" "0 111 2" "0 111 2" "0 111 0")" 1
same "... Del pressed twice: twice" "$(presses "0 29 1" "0 56 1" "0 111 1" "0 111 0" "0 111 1")" 2
same "Del alone: no" "$(presses "0 111 1")" 0
same "Ctrl+Del: no" "$(presses "0 29 1" "0 111 1")" 0
same "Alt+Del: no" "$(presses "0 56 1" "0 111 1")" 0
same "Ctrl let go before Del: no" "$(presses "0 29 1" "0 56 1" "0 29 0" "0 111 1")" 0
same "... the other Ctrl still held: yes" "$(presses "0 29 1" "0 97 1" "0 56 1" "0 29 0" "0 111 1")" 1
same "Ctrl+Alt+Backspace: no" "$(presses "0 29 1" "0 56 1" "0 14 1")" 0
same "the power button: yes" "$(presses "2 116 1" "2 116 0")" 1
same "... the press that woke the computer up: no, the next one: yes" \
	"$(presses "SLEPT" "2 116 1" "2 116 0" "WAIT 500" "2 116 1")" 1
same "both mouse buttons for 3 seconds: yes, once" \
	"$(presses "1 272 1" "1 273 1" "WAIT 2900" "WAIT 200" "WAIT 5000" "1 272 0")" 1
same "... for 2 seconds: no" "$(presses "1 272 1" "1 273 1" "WAIT 2000" "1 273 0" "WAIT 5000")" 0
same "... one of them: no" "$(presses "1 272 1" "WAIT 9000")" 0
same "... one on each of two mice: no" "$(presses "1 272 1" "4 273 1" "WAIT 9000")" 0
has  "the kernel hands over only these keys (EVIOCSMASK), else the device isn't read" \
	"$SRC/login/my-secure-key.c" '!wanted || !only_our_keys(fd)'
has  "Ctrl+Alt+Del doesn't restart the computer on a text console" \
	"$SRC/desktop/overlay/etc/sysctl.d/50-my-distro.conf" '^kernel.ctrl-alt-del = 0$'
if [ "$(id -u)" != 0 ]; then
	"$W/my-secure-key" 2>/dev/null
	same "my-secure-key as a user: refused" "$?" 1
	"$W/my-perms-prompt" --key 3</dev/null >/dev/null 2>&1
	same "my-perms-prompt --key as a user: refused (5)" "$?" 5
fi

if [ "$(id -u)" != 0 ]; then
	"$W/my-perms-prompt" --user "$ME" 3</dev/null >/dev/null 2>"$W/perr"
	same "my-perms-prompt as a user: refused (5)" "$?" 5
	has  "... for root only" "$W/perr" "for root only"
fi

echo
if [ "$FAILS" = 0 ]; then echo "all passed"; else echo "$FAILS failed"; exit 1; fi
