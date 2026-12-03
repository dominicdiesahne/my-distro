#!/bin/bash
# The screen reader's restart of sandboxed programs (1.11.0) without a VM:
# bash tests/t_reader_restart.sh
# panel/my-reader.c is built with a small test main of its own (its own
# main renamed) that calls the pure parts: which libraries in
# /proc/PID/maps talk to the accessibility bus (GTK, Qt; not a terminal),
# which programs are interpreters, which first lines ("#!...") start a
# script with an interpreter, and which script an interpreter process runs
# (real processes here: python3 with a script by a full path, by a relative
# one, with -c; and a guarded script started from an open file under a
# pretend bubblewrap that names it after its guard, --argv0). Restarting
# itself, the sandboxes and the speech are checked on the live system
# (tests/t_live.py). Needs gcc, pkg-config with at-spi2, X11, XInput, D-Bus
# and GLib headers, python3.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
SRC=$HERE/..
W=$(mktemp -d)
PIDS=""
trap 'for p in $PIDS; do kill "$p" 2>/dev/null; done; rm -rf "$W"' EXIT
FAILS=0
ok() { echo "PASS $1"; }
bad() { echo "FAIL $1"; FAILS=$((FAILS + 1)); }
same() { if [ "$2" = "$3" ]; then ok "$1"; else bad "$1 (got '$2', want '$3')"; fi; }

cat > "$W/t.c" <<'EOF'
#define main reader_main
#include "my-reader.c"
#undef main

int main(int argc, char **argv)
{
	if (argc >= 3 && !strcmp(argv[1], "maps")) {
		char *data = NULL;

		if (!g_file_get_contents(argv[2], &data, NULL, NULL))
			return 2;
		printf("%d\n", maps_talk_at_spi(data));
		g_free(data);
	} else if (argc >= 3 && !strcmp(argv[1], "interp")) {
		printf("%d\n", is_interpreter(argv[2]));
	} else if (argc >= 4 && !strcmp(argv[1], "shebang")) {
		printf("%d\n", shebang_starts(argv[2], argv[3], argv + 4, argc - 4));
	} else if (argc >= 3 && !strcmp(argv[1], "script")) {
		pid_t pid = (pid_t)atoi(argv[2]);
		char **args = command_line(pid, 0), *s;
		int at = 0;

		if (!args)
			return 2;
		s = interpreted_script(pid, args, &at);
		printf("%s %d\n", s ? s : "NONE", s ? at : 0);
		g_free(s);
		g_strfreev(args);
	} else {
		return 2;
	}
	return 0;
}
EOF
# shellcheck disable=SC2046 # pkg-config's words are meant to be split
gcc -Wall -Wextra -o "$W/t" "$W/t.c" "$SRC/settings/settings.c" -I"$SRC/panel" -I"$SRC/settings" \
	$(pkg-config --cflags --libs x11 xi atspi-2 dbus-1 glib-2.0 gobject-2.0) ||
	{ echo "FAIL can't build (gcc and the at-spi2, X11, D-Bus, GLib headers needed)"; exit 1; }

# --- maps
m() { printf '%s\n' "$@" > "$W/maps"; "$W/t" maps "$W/maps"; }
LIBC="7f00-7f01 r-xp 00000000 08:01 1 /usr/lib/libc.so.6"
same "maps: GTK 3 talks to the bus" "$(m "$LIBC" "7f02-7f03 r-xp 0 08:01 2 /usr/lib/libgtk-3.so.0.2400.41")" 1
same "maps: GTK 4" "$(m "7f02-7f03 r-xp 0 08:01 2 /usr/lib/libgtk-4.so.1")" 1
same "maps: at-spi alone" "$(m "7f02-7f03 r-xp 0 08:01 2 /usr/lib/libatspi.so.0.0.1")" 1
same "maps: Qt 5 (QtGui)" "$(m "$LIBC" "7f02-7f03 r-xp 0 08:01 2 /usr/lib/libQt5Gui.so.5.15.16")" 1
same "maps: Qt 6 (QtGui)" "$(m "$LIBC" "7f02-7f03 r-xp 0 08:01 2 /usr/lib/libQt6Gui.so.6.8.2")" 1
same "maps: Qt Core alone (no GUI) doesn't" "$(m "$LIBC" "7f02-7f03 r-xp 0 08:01 2 /usr/lib/libQt6Core.so.6")" 0
same "maps: libc alone doesn't" "$(m "$LIBC")" 0
same "maps: a GTK terminal (VTE) doesn't" \
	"$(m "7f02-7f03 r-xp 0 08:01 2 /usr/lib/libgtk-3.so.0" "7f04-7f05 r-xp 0 08:01 3 /usr/lib/libvte-2.91.so.0")" 0
same "maps: a Qt terminal (qtermwidget) doesn't" \
	"$(m "7f02-7f03 r-xp 0 08:01 2 /usr/lib/libQt5Gui.so.5" "7f04-7f05 r-xp 0 08:01 3 /usr/lib/libqtermwidget5.so.1")" 0

# --- interpreters
for n in python3 python3.12 python perl ruby php8.2 node lua5.4 gjs; do
	same "interpreter: $n" "$("$W/t" interp "$n")" 1
done
for n in pythonw mousepad bash sh my-logs luajitx node-gyp; do
	same "not an interpreter: $n" "$("$W/t" interp "$n")" 0
done

# --- first lines
same "#!: directly" "$("$W/t" shebang '#!/usr/bin/python3' python3)" 1
same "#!: with spaces" "$("$W/t" shebang '#! /usr/bin/python3' python3)" 1
same "#!: through env" "$("$W/t" shebang '#!/usr/bin/env python3' python3)" 1
same "#!: env -S with options" "$("$W/t" shebang '#!/usr/bin/env -S python3 -u' python3 -u)" 1
same "#!: its option" "$("$W/t" shebang '#!/usr/bin/python3 -u' python3 -u)" 1
same "#!: not without its option" "$("$W/t" shebang '#!/usr/bin/python3 -u' python3)" 0
same "#!: not with another option" "$("$W/t" shebang '#!/usr/bin/python3' python3 -u)" 0
same "#!: another interpreter" "$("$W/t" shebang '#!/usr/bin/perl' python3)" 0
same "#!: none" "$("$W/t" shebang 'import gi' python3)" 0

# --- the script of a running interpreter
PY=$(command -v python3) || { bad "python3 is needed"; exit 1; }
printf '#!/usr/bin/env python3\nimport time\ntime.sleep(60)\n' > "$W/tool"
printf '#!%s -u\nimport time\ntime.sleep(60)\n' "$PY" > "$W/tool-u"
printf '#!/usr/bin/perl\nimport time\ntime.sleep(60)\n' > "$W/not-python"   # (Python runs it too)
chmod 755 "$W/tool" "$W/tool-u"
"$W/tool" a b & P1=$!
"$W/tool-u" & P2=$!
(cd "$W" && exec python3 ./tool) & P3=$!
python3 -c 'import time; time.sleep(60)' & P4=$!
python3 "$W/not-python" 2>/dev/null & P5=$!
mkdir -p "$W/sub"
python3 "$W/sub/../tool" & P6=$!
PIDS="$P1 $P2 $P3 $P4 $P5 $P6"
sleep 1
same "a script by its full path (#!/usr/bin/env python3)" "$("$W/t" script "$P1")" "$W/tool 1"
same "a script whose first line has an option (#!python3 -u)" "$("$W/t" script "$P2")" "$W/tool-u 2"
same "a relative path: not" "$("$W/t" script "$P3")" "NONE 0"
same "python3 -c: not" "$("$W/t" script "$P4")" "NONE 0"
same "a file that names another interpreter: not" "$("$W/t" script "$P5")" "NONE 0"
same "a path with ..: not" "$("$W/t" script "$P6")" "NONE 0"

# A guarded script: bubblewrap (pretend: python3 named bwrap) started it
# from an open file (/proc/self/fd/N) with --argv0 GUARD; the guard is a
# my-guard guard ("# my-run guard" in its second line)
printf '#!/bin/sh\n# my-run guard: tool starts with your permissions\nexec /usr/bin/my-run /x/tool "$@"\n' > "$W/guard"
printf '#!/bin/sh\necho not a guard\n' > "$W/no-guard"
for g in guard no-guard; do
	# (the pretend bubblewrap's own sys.executable would be a real bwrap
	# found in PATH: the interpreter's path is handed over)
	python3 - "$W/tool" "$W/$g" "$PY" <<'EOF' &
import os, subprocess, sys
fd = os.open(sys.argv[1], os.O_RDONLY)
os.dup2(fd, 7)
child = ('import subprocess, sys, time; py = sys.argv[3]; '
         'subprocess.Popen([py, "/proc/self/fd/7", "x"], executable=py, pass_fds=(7,)); time.sleep(60)')
p = subprocess.Popen(['bwrap', '-c', child, '--argv0', sys.argv[2], sys.argv[3]], executable=sys.argv[3],
                     pass_fds=(7,))
p.wait()
EOF
	PIDS="$PIDS $!"
done
sleep 2
for g in guard no-guard; do
	S=""
	for d in /proc/[0-9]*; do
		[ "$(tr '\0' ' ' < "$d/cmdline" 2>/dev/null)" = "$PY /proc/self/fd/7 x " ] || continue
		b=$(awk '{ print $4 }' "$d/stat")       # (its parent: the pretend bubblewrap)
		case "$(tr '\0' ' ' < "/proc/$b/cmdline" 2>/dev/null)" in *"--argv0 $W/$g "*) S=${d#/proc/} ;; esac
	done
	if [ -z "$S" ]; then
		bad "guarded script ($g): the test's processes didn't start"
		continue
	fi
	case $g in
	guard) same "a guarded script from an open file: its guard (bubblewrap's --argv0)" "$("$W/t" script "$S")" "$W/guard 1" ;;
	*) same "... not when --argv0 isn't a guard" "$("$W/t" script "$S")" "NONE 0" ;;
	esac
done

echo
if [ "$FAILS" = 0 ]; then echo "all passed"; else echo "$FAILS failed"; exit 1; fi
