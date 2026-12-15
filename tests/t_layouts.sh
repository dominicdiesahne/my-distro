#!/bin/bash
# The login screen's keyboard layout per user (1.16.0) without a VM and
# without root: bash tests/t_layouts.sh
# login/xkb-layouts.h (what my-login writes down when a session ends and
# reads back when the user name is chosen) is built into a small program that
# reads a text on standard input and prints what my-login would do with it:
#   PARSE: the layout it takes ("USABLE", or "none")
#   ARGV:  the setxkbmap command line that sets it
#   LABEL: the name shown and said ("de", "de (nodeadkeys)")
#   CONSOLE: (1.17.0) the text consoles' layout for it, or "none"
#   FILE:  the text it would write down for it
# The file is user-written (a session can run setxkbmap with any text), so
# odd names, extra words, too long values, groups beyond the layouts and
# options "srvrkeys:" are checked. my-login.c itself is built too, with
# -Werror (the X server's side: tests/t_live.py).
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

cat >"$W/kbd.c" <<'EOF'
#include "xkb-layouts.h"
int main(void)
{
	static char in[8192], out[KBD_MAX * 2];
	struct kbd k;
	const char *argv[16];
	char store[KBD_MAX], text[KBD_FILE_MAX], con[KBD_CON_MAX];
	size_t n = fread(in, 1, sizeof in - 1, stdin);

	in[n] = '\0';
	if (!kbd_parse(&k, in)) {
		puts("PARSE none");
		return 0;
	}
	puts("PARSE usable");
	kbd_argv(&k, "setxkbmap", argv, store, sizeof store);
	printf("ARGV");
	for (int i = 0; argv[i]; i++)
		printf(" [%s]", argv[i]);
	printf("\nGROUP %d\n", k.group);
	kbd_label(&k, out, sizeof out);
	printf("LABEL %s\n", out);
	if (kbd_console(&k, getenv("MAPS"), con, sizeof con))
		printf("CONSOLE %s\n", con);
	else
		puts("CONSOLE none");
	if (kbd_format(&k, text, sizeof text))
		printf("FILE %s", text), puts("END");
	return 0;
}
EOF
gcc -Wall -Wextra -Werror -I"$SRC/login" -o "$W/kbd" "$W/kbd.c" || { echo "FAIL xkb-layouts.h doesn't build"; exit 1; }
k() { printf '%b' "$1" | "$W/kbd"; }
# (1.17.0) the consoles' keymaps (a pretend /usr/share/my-distro/keymaps):
# de, us, fr; "dir.map" a folder, "link.map" a link to de.map
export MAPS=$W/maps
mkdir -p "$MAPS/dir.map"
for m in de us fr; do echo "# base: i386/x" >"$MAPS/$m.map"; done
ln -s de.map "$MAPS/link.map"

# --- a usable file ----------------------------------------------------------
GOOD='rules:      evdev\nmodel:      pc105\nlayout:     de,us\nvariant:    nodeadkeys,\noptions:    grp:alt_shift_toggle,srvrkeys:none,compose:ralt\ngroup:      1\n'
k "$GOOD" >"$W/o1"
has  "a layout de,us on group 1 (us): usable" "$W/o1" '^PARSE usable$'
has  "... the group" "$W/o1" '^GROUP 1$'
has  "... what is shown and said: the group's layout (us)" "$W/o1" '^LABEL us$'
has  "... setxkbmap's arguments: rules, model, layout, variant, the options cleared first and then set (no srvrkeys)" \
	"$W/o1" '^ARGV \[setxkbmap\] \[-rules\] \[evdev\] \[-model\] \[pc105\] \[-layout\] \[de,us\] \[-variant\] \[nodeadkeys,\] \[-option\] \[\] \[-option\] \[grp:alt_shift_toggle,compose:ralt\]$'
has  "... written back without srvrkeys' trace being kept as a line of its own" "$W/o1" '^group: 1$'
k "$GOOD" | sed -n '/^FILE/,/^END/p' | sed 's/^FILE //; /^END$/d' >"$W/file1"
"$W/kbd" <"$W/file1" >"$W/o2"
same "... what it writes can be read back the same" "$(grep -v '^FILE\|^END\|^[a-z]*:' "$W/o2")" "$(grep -v '^FILE\|^END\|^[a-z]*:' "$W/o1")"
k 'layout: de,us\nvariant: nodeadkeys,\ngroup: 0\n' >"$W/o3"
has  "group 0 (de): its variant in the label" "$W/o3" '^LABEL de (nodeadkeys)$'
has  "... no options: the options cleared, none set" "$W/o3" '\[-option\] \[\]$'
k 'layout: de,us\nvariant: nodeadkeys,\ngroup: 1\n' >"$W/o3"
has  "... the second layout has no variant" "$W/o3" '^LABEL us$'
k 'layout: at\n' >"$W/o4"
has  "no group line: group 0" "$W/o4" '^GROUP 0$'
has  "... only a layout: no rules or model arguments" "$W/o4" '^ARGV \[setxkbmap\] \[-layout\] \[at\] \[-variant\] \[\]'
same "options of srvrkeys only: nothing set after the clearing" \
	"$(k 'layout: us\noptions: srvrkeys:none\n' | grep '^ARGV' | grep -c 'srvrkeys')" "0"
k 'layout: us\ngeometry: pc(pc105)\nkeycodes: evdev+aliases(qwerty)\nsymbols: x\n' >"$W/o5"
has  "setxkbmap's other lines (geometry, ...) are ignored" "$W/o5" '^PARSE usable$'

# --- odd files: unused (the system's layout) --------------------------------
none() { same "$1" "$(k "$2" | head -1)" "PARSE none"; }
none "no layout: not used" 'rules: evdev\ngroup: 0\n'
none "an empty file: not used" ''
none "a name with a quote: not used" 'layout: de"\n'
none "a name with a semicolon (a shell would run it): not used" 'layout: de;reboot\n'
none "a name with a dollar sign: not used" 'layout: $(id)\n'
none "a name with a slash: not used" 'layout: ../../etc/passwd\n'
none "two words: not used" 'layout: de us\n'
none "an odd model next to a good layout: the whole file is not used" 'layout: de\nmodel: pc105!\n'
none "an odd variant: not used" 'layout: de\nvariant: a b\n'
none "an odd option: not used" 'layout: de\noptions: grp:x`id`\n'
none "a group of 4: not used" 'layout: de,us\ngroup: 4\n'
none "a group of 9: not used" 'layout: de,us\ngroup: 9\n'
none "a negative group: not used" 'layout: de,us\ngroup: -1\n'
none "a text as the group: not used" 'layout: de,us\ngroup: one\n'
none "two digits as the group: not used" 'layout: de,us\ngroup: 10\n'
none "the group beyond the layouts (one layout, group 1): not used" 'layout: de\ngroup: 1\n'
none "the group beyond the layouts (de,us, group 2): not used" 'layout: de,us\ngroup: 2\n'
LONG=$(head -c 200 /dev/zero | tr '\0' a)
none "a name of 200 characters: not used" "layout: $LONG\n"
OK127=$(head -c 127 /dev/zero | tr '\0' a)
same "a name of 127 characters: used" "$(k "layout: $OK127\n" | head -1)" "PARSE usable"
none "a name of 128 characters: not used" "layout: ${OK127}a\n"
none "binary junk: not used" 'layout: \001\002\n'
none "a non-ASCII name: not used" 'layout: d\303\244\n'
same "Windows line ends are fine" "$(k 'layout: de,us\r\ngroup: 1\r\n' | head -1)" "PARSE usable"
same "a layout line indented by tabs after the colon is fine" "$(k 'layout:\t\tus\n' | head -1)" "PARSE usable"
same "a name that merely starts like a key is not that key (layouts:)" "$(k 'layouts: us\n' | head -1)" "PARSE none"

# --- (1.17.0) the text consoles' layout: one of the setup's, else none ------
con() { same "$1" "$(k "$2" | sed -n 's/^CONSOLE //p')" "$3"; }
con "the consoles get the current group's layout (de,us on group 1: us)" 'layout: de,us\ngroup: 1\n' us
con "... on group 0: de" 'layout: de,us\ngroup: 0\n' de
con "... a variant doesn't count (de nodeadkeys: de)" 'layout: de\nvariant: nodeadkeys\n' de
con "... the group's own, not the first (fr,de on group 1: de)" 'layout: fr,de\ngroup: 1\n' de
con "a layout without a console keymap (se): none (the system's)" 'layout: se\n' none
con "... also as the current group (de,se on group 1)" 'layout: de,se\ngroup: 1\n' none
con "a name with capitals (DE): none" 'layout: DE\n' none
con "a name with a dot (de.map): none" 'layout: de.map\n' none
con "a name with digits (us2): none" 'layout: us2\n' none
con "a name with a parenthesis (de(nodeadkeys)): none" 'layout: de(nodeadkeys)\n' none
con "a keymap that is a folder (dir): none" 'layout: dir\n' none
con "a keymap that is a link (link): none" 'layout: link\n' none
con "a name of 16 letters: none" 'layout: abcdefghijklmnop\n' none
same "an odd file: nothing at all for the consoles either" "$(k 'layout: de;x\n' | grep -c CONSOLE)" 0

# --- the code around it (my-login.c) -----------------------------------------
L=$SRC/login/my-login.c
has  "my-login uses the header" "$L" '#include "xkb-layouts.h"'
has  "the file is opened without following links" "$L" 'O_RDONLY | O_NOFOLLOW'
has  "programs are started without a shell (execv)" "$L" 'execv(path, (char \*const \*)argv)'
has  "... and bounded (alarm)" "$L" 'alarm(secs)'
has  "... setxkbmap for 3 seconds at most" "$L" 'run_prog(SETXKBMAP, argv, out_fd, 3)'
has  "the layout is written down when the session ended" "$L" 'save_layout(name, &k);'
has  "(1.17.0) ... at login" "$L" 'follow_session(name, 1);'
has  "(1.17.0) ... and when it changes in the session (once a second)" "$L" 'follow_session(name, 0);'
has  "(1.17.0) ... a change seen in _XKB_RULES_NAMES and the group" "$L" '"_XKB_RULES_NAMES"'
has  "(1.17.0) ... a group left beyond fewer layouts is wrapped as the server does" "$L" 'k->group = group % kbd_groups(k);'
has  "(1.17.0) the consoles get only a name kbd_console checked" "$L" 'kbd_console(&k, CONSOLE_MAPS, want'
has  "(1.17.0) ... checked again before my-console-keymap gets it" "$L" 'kbd_console_ok(line, CONSOLE_MAPS)'
has  "(1.17.0) ... the system's again when the session ends" "$L" 'console_follow(NULL);    /\* (1.17.0) the consoles'
has  "(1.17.0) ... one my-login at a time" "$L" 'flock(lock, LOCK_EX)'
has  "(1.17.0) the user name field gets the system's layout" "$L" 'layout_for_name_field();'
has  "... in a folder of root's only (0700)" "$L" 'mkdir(LAYOUT_DIR, 0700)'
has  "the group is locked after setxkbmap (XkbLockGroup)" "$L" 'XkbLockGroup(dpy, XkbUseCoreKbd'
has  "the user's layout is set when the focus goes to the password" "$L" 'layout_for_user();'
if gcc -Wall -Wextra -Werror -I"$SRC/settings" -I"$SRC/login" -fsyntax-only "$L" \
	$(pkg-config --cflags x11 xft xrender freetype2 imlib2 2>/dev/null || pkg-config --cflags x11 xft xrender freetype2) 2>"$W/cc"; then
	ok "my-login.c builds (-Wall -Wextra -Werror)"
else
	if grep -q "No such file" "$W/cc"; then
		echo "SKIP my-login.c: headers missing (imlib2, X11, Xft)"
	else
		bad "my-login.c builds"; cat "$W/cc"
	fi
fi

echo
if [ "$FAILS" = 0 ]; then echo "all passed"; else echo "$FAILS failed"; exit 1; fi
