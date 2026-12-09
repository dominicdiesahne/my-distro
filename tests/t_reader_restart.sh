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
# 1.16.0: what the libraries in maps say beyond yes or no (a terminal's
# library: counts, marked; GTK 2 only with its at-spi module; the toolkit of
# one that tells a reader nothing: SDL, FLTK, Tk, Xaw, Java, X11), whether a
# process holds a terminal (/dev/ptmx), "my-power libs PID" (built here
# without setuid: the caller's own processes; not PID 1's), the reader
# asking it, relative script paths made full (the same file by inode, not
# through a link before ".."), which command lines can run again as they
# are (-c CODE; not standard input), a process' environment without its
# sandbox's variables, and bubblewrap's MY_RUN_PROGRAM.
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
	if (argc >= 4 && !strcmp(argv[1], "maps")) {
		char *data = NULL;
		const char *tk;
		int term, r;

		if (!g_file_get_contents(argv[2], &data, NULL, NULL))
			return 2;
		r = maps_talk_at_spi(data, argv[3], &tk, &term);
		printf("%d %s %d\n", r, tk ? tk : "-", term);
		g_free(data);
	} else if (argc >= 3 && !strcmp(argv[1], "pty")) {
		printf("%d\n", holds_pty((pid_t)atoi(argv[2])));
	} else if (argc >= 3 && !strcmp(argv[1], "helper")) {
		int pty, term, r;
		const char *tk;
		char *libs = helper_libs((pid_t)atoi(argv[2]), &pty);

		if (!libs) {
			printf("NONE\n");
			return 0;
		}
		r = maps_talk_at_spi(libs, "", &tk, &term);
		printf("%d %s %d %d\n", r, tk ? tk : "-", term, pty);
		g_free(libs);
	} else if (argc >= 4 && !strcmp(argv[1], "talks")) {
		int pty, term, r;
		const char *tk;

		r = talks_at_spi((pid_t)atoi(argv[2]), argv[3], &tk, &term, &pty);
		printf("%d %s %d %d\n", r, tk ? tk : "-", term, pty);
	} else if (argc >= 3 && !strcmp(argv[1], "again")) {
		const char *code;
		int r = argv_runs_again(argv + 2, &code);

		printf("%d %s\n", r, code ? code : "-");
	} else if (argc >= 4 && !strcmp(argv[1], "environ")) {
		char **e = process_environ((pid_t)atoi(argv[2]));
		const char *v = e ? g_environ_getenv(e, argv[3]) : NULL;
		int sandbox = 0;

		for (int i = 0; e && e[i]; i++)
			sandbox += g_str_has_prefix(e[i], "MY_RUN_") || g_str_has_prefix(e[i], "MY_READER_RUNS=");
		printf("%s %d\n", v ? v : "NONE", sandbox);
		g_strfreev(e);
	} else if (argc >= 4 && !strcmp(argv[1], "setenv")) {
		char *v = bwrap_setenv((pid_t)atoi(argv[2]), argv[3], NULL);

		printf("%s\n", v ? v : "NONE");
		g_free(v);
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
gcc -Wall -Wextra -Wno-format-truncation -o "$W/my-power" "$SRC/login/my-power.c" ||
	{ echo "FAIL can't build my-power"; exit 1; }
gcc -Wall -Wextra -DPOWER_HELPER="\"$W/my-power\"" -o "$W/t" "$W/t.c" "$SRC/settings/settings.c" \
	-I"$SRC/panel" -I"$SRC/settings" $(pkg-config --cflags --libs x11 xi atspi-2 dbus-1 glib-2.0 gobject-2.0) ||
	{ echo "FAIL can't build (gcc and the at-spi2, X11, D-Bus, GLib headers needed)"; exit 1; }

# --- maps (1.16.0: "TALKS TOOLKIT TERMINAL")
mkdir -p "$W/nogtk2" "$W/gtk2/usr/lib/gtk-2.0/modules"
: > "$W/gtk2/usr/lib/gtk-2.0/modules/libatk-bridge.so"
MR=$W/nogtk2
m() { printf '%s\n' "$@" > "$W/maps"; "$W/t" maps "$W/maps" "$MR"; }
L() { echo "7f02-7f03 r-xp 0 08:01 2 /usr/lib/$1"; }
LIBC="7f00-7f01 r-xp 00000000 08:01 1 /usr/lib/libc.so.6"
same "maps: GTK 3 talks to the bus" "$(m "$LIBC" "$(L libgtk-3.so.0.2400.41)")" "1 - 0"
same "maps: GTK 4" "$(m "$(L libgtk-4.so.1)")" "1 - 0"
same "maps: at-spi alone" "$(m "$(L libatspi.so.0.0.1)")" "1 - 0"
same "maps: Qt 5 (QtGui)" "$(m "$LIBC" "$(L libQt5Gui.so.5.15.16)")" "1 - 0"
same "maps: Qt 6 (QtGui)" "$(m "$LIBC" "$(L libQt6Gui.so.6.8.2)")" "1 - 0"
same "maps: Qt Core alone (no GUI) doesn't" "$(m "$LIBC" "$(L libQt6Core.so.6)")" "0 - 0"
same "maps: libc alone doesn't" "$(m "$LIBC")" "0 - 0"
same "maps: a GTK terminal (VTE) talks, marked (1.16.0)" "$(m "$(L libgtk-3.so.0)" "$(L libvte-2.91.so.0)")" "1 - 1"
same "maps: a Qt terminal (qtermwidget) talks, marked" "$(m "$(L libQt5Gui.so.5)" "$(L libqtermwidget5.so.1)")" "1 - 1"
same "maps: EFL (Elementary's own bridge)" "$(m "$(L libelementary.so.1)" "$(L libX11.so.6)")" "1 - 0"
same "maps: Java with java-atk-wrapper" "$(m "$(L libawt_xawt.so)" "$(L libatk-wrapper.so.6)")" "1 - 0"
same "maps: Java without it: Java" "$(m "$(L libawt_xawt.so)" "$(L libX11.so.6)")" "0 Java 0"
same "maps: GTK 2 without its at-spi module: GTK 2" "$(m "$(L libgtk-x11-2.0.so.0)" "$(L libX11.so.6)")" "0 GTK 2 0"
MR=$W/gtk2
same "maps: GTK 2 with the module in the process' root" "$(m "$(L libgtk-x11-2.0.so.0)" "$(L libX11.so.6)")" "1 - 0"
same "maps: GTK 2 with the module loaded already" "$(m "$(L libgtk-x11-2.0.so.0)" "7f04-7f05 r-xp 0 08:01 3 /usr/lib/gtk-2.0/modules/libatk-bridge.so")" "1 - 0"
MR=$W/nogtk2
same "maps: SDL (1.2)" "$(m "$(L libSDL-1.2.so.0.11.4)" "$(L libX11.so.6)")" "0 SDL 0"
same "maps: SDL 2" "$(m "$(L libSDL2-2.0.so.0)")" "0 SDL 0"
same "maps: FLTK (dillo)" "$(m "$(L libfltk.so.1.3)" "$(L libX11.so.6)")" "0 FLTK 0"
same "maps: Tk" "$(m "$(L libtk8.6.so)" "$(L libX11.so.6)")" "0 Tk 0"
same "maps: Xaw (xcalc)" "$(m "$(L libXaw7.so.7)" "$(L libX11.so.6)")" "0 Xaw 0"
same "maps: Motif" "$(m "$(L libXm.so.4)" "$(L libX11.so.6)")" "0 Motif 0"
same "maps: plain X11" "$(m "$LIBC" "$(L libX11.so.6.4.0)")" "0 X11 0"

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
same "(1.16.0) a relative path: made full by its folder" "$("$W/t" script "$P3")" "$W/tool 1"
same "python3 -c: not (no script)" "$("$W/t" script "$P4")" "NONE 0"
same "a file that names another interpreter: not" "$("$W/t" script "$P5")" "NONE 0"
same "(1.16.0) a path with ..: without it" "$("$W/t" script "$P6")" "$W/tool 1"
# a link before "..": the kernel goes up from the link's target, the words
# from the link: another file (real/tool, a copy) than the full path names
mkdir -p "$W/real/deep"
cp "$W/tool" "$W/real/tool"
ln -s "$W/real/deep" "$W/lnk"
(cd "$W" && exec python3 lnk/../tool) & P7=$!
cp "$W/tool" "$W/tool-noexec"
chmod 644 "$W/tool-noexec"
(cd "$W" && exec python3 ./tool-noexec) & P8=$!
PIDS="$PIDS $P7 $P8"
sleep 1
same "... not through a link before .. (another file there: not the same inode)" "$("$W/t" script "$P7")" "NONE 0"
same "... not one that may not be started (my-run starts it by its path)" "$("$W/t" script "$P8")" "NONE 0"

# --- (1.16.0) command lines that can run again as they are
same "again: python3 -c CODE" "$("$W/t" again python3 -c 'import time')" "1 -c"
same "again: python3 -u -m MODULE" "$("$W/t" again python3 -u -m http.server)" "1 -m"
same "again: perl -e CODE" "$("$W/t" again perl -e 1)" "1 -e"
same "again: a script by a relative path" "$("$W/t" again python3 ./tool a)" "1 -"
same "again: not -c without its code" "$("$W/t" again python3 -c)" "0 -c"
same "again: not standard input (nothing named)" "$("$W/t" again python3 -u)" "0 -"
same "again: not standard input (-)" "$("$W/t" again python3 -)" "0 -"
same "again: not an open file" "$("$W/t" again python3 /proc/self/fd/7)" "0 -"

# --- (1.16.0) a process' environment, without its sandbox's variables
env FOO=bar MY_RUN_SANDBOX=permissions MY_RUN_PROGRAM=tool MY_READER_RUNS=1 python3 -c 'import time; time.sleep(60)' &
P9=$!
PIDS="$PIDS $P9"
sleep 1
same "environ: its own variables" "$("$W/t" environ "$P9" FOO)" "bar 0"

# --- (1.16.0) what the libraries of a running process say; my-power libs
cat > "$W/fake.c" <<'EOF'
int fake(void) { return 1; }
EOF
mkdir -p "$W/fl"
for n in libgtk-3.so.0 libvte-2.91.so.0 libSDL-1.2.so.0 libsecret-thing.so.1; do
	gcc -shared -fPIC -o "$W/fl/$n" "$W/fake.c"
done
# lib NAME... [pty]: python3 loading the fake libraries (and holding a pty)
lib() {
	python3 - "$W/fl" "$@" <<'EOF' &
import ctypes, os, sys, time
for n in sys.argv[2:]:
    if n == "pty":
        m, s = os.openpty()
    else:
        ctypes.CDLL(os.path.join(sys.argv[1], n))
time.sleep(60)
EOF
	PIDS="$PIDS $!"
	LP=$!
}
lib libgtk-3.so.0; G=$LP
lib libgtk-3.so.0 libvte-2.91.so.0 pty; T=$LP
lib libgtk-3.so.0 libvte-2.91.so.0; TN=$LP
lib libSDL-1.2.so.0 libsecret-thing.so.1; S=$LP
sleep 2
same "pty: a process that holds a terminal's master side" "$("$W/t" pty "$T")" 1
same "pty: one that doesn't" "$("$W/t" pty "$G")" 0
same "talks: GTK in its maps, no terminal" "$("$W/t" talks "$G" /usr/bin/x)" "1 - 0 0"
same "talks: VTE and a terminal open in it" "$("$W/t" talks "$T" /usr/bin/x)" "1 - 1 1"
same "talks: VTE, no terminal open" "$("$W/t" talks "$TN" /usr/bin/x)" "1 - 1 0"
same "talks: SDL" "$("$W/t" talks "$S" /usr/bin/x)" "0 SDL 0 0"
out=$("$W/my-power" libs "$T"); rc=$?
same "my-power libs: exit 0 for the caller's own process" "$rc" 0
same "... names the toolkit libraries" "$(echo $(printf '%s\n' "$out" | sort))" "/libgtk-3.so.0 /libvte-2.91.so.0 pty"
same "... only those of its list (not libc, python's, others)" \
	"$(echo $("$W/my-power" libs "$S" | sort))" "/libSDL-1.2.so.0"
same "... no folders" "$(printf '%s\n' "$out" | grep -c "$W")" 0
"$W/my-power" libs 1 >/dev/null 2>&1; same "... not another user's process (PID 1, root's): exit 1" "$?" 1
"$W/my-power" libs 1x >/dev/null 2>&1; same "... not a word that isn't a number: exit 2" "$?" 2
"$W/my-power" libs 0 >/dev/null 2>&1; same "... not 0: exit 2" "$?" 2
"$W/my-power" libs 4000000 >/dev/null 2>&1; same "... a process that isn't there: exit 1" "$?" 1
same "the reader through my-power: GTK" "$("$W/t" helper "$G")" "1 - 0 0"
same "... VTE and a terminal open" "$("$W/t" helper "$T")" "1 - 1 1"
same "... SDL" "$("$W/t" helper "$S")" "0 SDL 0 0"
same "... nothing for PID 1" "$("$W/t" helper 1)" "NONE"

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

# (1.16.0) bubblewrap's MY_RUN_PROGRAM (my-run's: whose permissions the
# sandbox has), from the pretend bubblewrap's command line
python3 - "$PY" <<'EOF' &
import subprocess, sys
py = sys.argv[1]
child = ('import subprocess, sys, time; py = sys.argv[1]; '
         'subprocess.Popen([py, "-c", "import time; time.sleep(60)", "bwrap-child"], executable=py); time.sleep(60)')
subprocess.Popen(['bwrap', '-c', child, py, '--setenv', 'MY_RUN_SANDBOX', 'permissions',
                  '--setenv', 'MY_RUN_PROGRAM', 'a11y-code'], executable=py).wait()
EOF
PIDS="$PIDS $!"
sleep 2
C=""
for d in /proc/[0-9]*; do
	[ "$(tr '\0' ' ' < "$d/cmdline" 2>/dev/null)" = "$PY -c import time; time.sleep(60) bwrap-child " ] && C=${d#/proc/}
done
if [ -n "$C" ]; then
	same "bubblewrap's MY_RUN_PROGRAM" "$("$W/t" setenv "$C" MY_RUN_PROGRAM)" "a11y-code"
	same "... and its mark, as before" "$("$W/t" setenv "$C" MY_RUN_SANDBOX)" "permissions"
	same "... nothing for another name" "$("$W/t" setenv "$C" MY_OTHER)" "NONE"
else
	bad "MY_RUN_PROGRAM: the test's processes didn't start"
fi

echo
if [ "$FAILS" = 0 ]; then echo "all passed"; else echo "$FAILS failed"; exit 1; fi
