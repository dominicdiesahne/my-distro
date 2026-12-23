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
# 1.17.0: code read from standard input or an open file (python3 < FILE,
# python3 /dev/fd/3): the command line that opens the file again, and that
# it runs the code; not a pipe, a deleted file, nor (in a sandbox) a place a
# new sandbox has empty (/tmp). The program of a sandbox from before 1.16.0
# found in bubblewrap's command line (a program, a menu's "sh -c", a guard's
# --argv0). Electron programs (resources/app.asar next to the program, or
# "electron" in my-guard's list) and the accessibility switch added; a
# terminal in a process below; a name said once. And my-sandbox: --as,
# --cwd, its marks, the accessibility bus while the reader runs.
# 1.18.0: a restarted process' XAUTHORITY is the reader's (the sandbox's
# names a copy only the sandbox has).
# 1.19.0: the bus' filter of a sandbox (xdg-dbus-proxy) led back to its
# sandbox and the programs in it, a sandbox that has the bus anyway
# (MY_A11Y_BUS), an Electron program looked at once, and never restarted in
# a circle. (The filter itself: tests/t_a11y_bus.sh.)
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
	} else if (argc >= 3 && !strcmp(argv[1], "fdcode")) {
		pid_t pid = (pid_t)atoi(argv[2]);
		char **args = command_line(pid, 0), **v;

		if (!args)
			return 2;
		v = fd_code_argv(pid, args, argc >= 4);
		for (int i = 0; v && v[i]; i++)
			printf("%s\n", v[i]);
		if (!v)
			printf("NONE\n");
		g_strfreev(v);
		g_strfreev(args);
	} else if (argc >= 3 && !strcmp(argv[1], "lasting")) {
		printf("%d\n", lasting_place(argv[2]));
	} else if (argc >= 3 && !strcmp(argv[1], "bwprog")) {
		char *v = bwrap_program((pid_t)atoi(argv[2]));

		printf("%s\n", v ? v : "NONE");
		g_free(v);
	} else if (argc >= 3 && !strcmp(argv[1], "electron")) {
		pid_t pid = (pid_t)atoi(argv[2]);
		char p[64], exe[512] = "";
		ssize_t n;

		snprintf(p, sizeof p, "/proc/%d/exe", (int)pid);
		if ((n = readlink(p, exe, sizeof exe - 1)) > 0)
			exe[n] = '\0';
		printf("%d\n", is_electron(pid, argc >= 4 ? "" : exe, argc >= 4 ? argv[3] : "x"));
	} else if (argc >= 3 && !strcmp(argv[1], "access")) {
		char **v = with_accessibility(g_strdupv(argv + 2)), *j = g_strjoinv(" ", v);

		printf("%s\n", j);
		g_free(j);
		g_strfreev(v);
	} else if (argc >= 3 && !strcmp(argv[1], "box")) {
		printf("%d\n", (int)filter_box((pid_t)atoi(argv[2])));
	} else if (argc >= 4 && !strcmp(argv[1], "inbox")) {
		printf("%d\n", in_box((pid_t)atoi(argv[2]), (pid_t)atoi(argv[3])));
	} else if (argc >= 5 && !strcmp(argv[1], "active")) {
		/* is the program with PID on the bus the one of a window that names PID 3? 4? */
		active_pid = (pid_t)atoi(argv[3]);
		printf("%d", is_active_program((guint)atoi(argv[2])));
		printf("%d", is_active_program((guint)atoi(argv[2])));   /* (as it is remembered) */
		active_pid = (pid_t)atoi(argv[4]);
		printf("%d\n", is_active_program((guint)atoi(argv[2])));
	} else if (argc >= 3 && !strcmp(argv[1], "reads")) {
		int reads = 0;

		g_free(sandbox_mark((pid_t)atoi(argv[2]), &reads));
		printf("%d\n", reads);
	} else if (argc >= 3 && !strcmp(argv[1], "look")) {
		printf("%d", first_look((pid_t)atoi(argv[2])));
		printf("%d", first_look((pid_t)atoi(argv[2])));
		printf("%d\n", first_look(getpid()));
	} else if (argc >= 2 && !strcmp(argv[1], "circle")) {
		printf("%d", may_restart("/opt/a/a", 0));   /* the first time */
		printf("%d", may_restart("/opt/a/a", 0));   /* back without the switch */
		printf("%d", may_restart("/opt/b/b", 0));   /* another program */
		may_restart("/opt/a/a", 1);                  /* seen with the switch */
		printf("%d\n", may_restart("/opt/a/a", 0));
	} else if (argc >= 3 && !strcmp(argv[1], "treepty")) {
		printf("%d\n", tree_holds_pty((pid_t)atoi(argv[2])));
	} else if (argc >= 2 && !strcmp(argv[1], "tell")) {
		GString *l = g_string_new(NULL);

		for (int i = 2; i < argc; i++)
			tell(l, argv[i]);
		printf("%s\n", l->str);
		g_string_free(l, TRUE);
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
gcc -Wall -Wextra -DPOWER_HELPER="\"$W/my-power\"" -DGUARD_ACCESSIBLE="\"$W/accessible\"" -o "$W/t" "$W/t.c" "$SRC/settings/settings.c" \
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
env FOO=bar MY_RUN_SANDBOX=permissions MY_RUN_PROGRAM=tool MY_READER_RUNS=1 XAUTHORITY=/tmp/.Xauthority \
	python3 -c 'import time; time.sleep(60)' &
P9=$!
PIDS="$PIDS $P9"
sleep 1
same "environ: its own variables" "$("$W/t" environ "$P9" FOO)" "bar 0"
# (1.18.0) the sandbox's XAUTHORITY (its /tmp copy) replaced by the reader's
same "environ: the reader's XAUTHORITY, not the sandbox's (1.18.0)" \
	"$(XAUTHORITY=/home/u/.Xauthority "$W/t" environ "$P9" XAUTHORITY)" "/home/u/.Xauthority 0"
same "... none when the reader has none (my-run then reads HOME's)" \
	"$(env -u XAUTHORITY "$W/t" environ "$P9" XAUTHORITY)" "NONE 0"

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

# --- (1.17.0) code read from standard input or from an open file
# (the code notes that it ran, with its arguments, in OUT, then waits T s)
printf 'import os, sys, time\nopen(os.environ["OUT"], "a").write("RAN %%s\\n" %% " ".join(sys.argv[1:]))\ntime.sleep(int(os.environ.get("T", "60")))\n' > "$W/code.py"
cp "$W/code.py" "$W/gone.py"
export OUT=$W/ran
python3 < "$W/code.py" & F1=$!
python3 /dev/fd/3 a b 3< "$W/code.py" & F2=$!
cat "$W/code.py" | python3 & F3=$!
python3 - < "$W/gone.py" & F4=$!
python3 /dev/fd/3 3< <(cat "$W/code.py") & F5=$!
PIDS="$PIDS $F1 $F2 $F3 $F4 $F5"
sleep 2
rm -f "$W/gone.py"
fd_words() { "$W/t" fdcode "$@" | tr '\n' '|'; }
same "stdin: a regular file is opened again for it (python3 < FILE)" "$(fd_words "$F1")" \
	"/bin/sh|-c|exec \"\$@\" <\"\$0\"|$W/code.py|python3|"
same "an open file (python3 /dev/fd/3 3< FILE): on the same descriptor" "$(fd_words "$F2")" \
	"/bin/sh|-c|exec \"\$@\" 3<\"\$0\"|$W/code.py|python3|/dev/fd/3|a|b|"
same "... not a pipe on standard input" "$(fd_words "$F3")" "NONE|"
same "... not a deleted file" "$(fd_words "$F4")" "NONE|"
same "... not a pipe on another descriptor (python3 <(...))" "$(fd_words "$F5")" "NONE|"
same "... in a sandbox not a place a new one has empty (/tmp)" "$(fd_words "$F2" sandboxed)" "NONE|"
same "... not code in the command line" "$("$W/t" fdcode "$P4")" "NONE"
# the command line it gives runs the same code with the same arguments
mapfile -t AGAIN < <("$W/t" fdcode "$F2")
rm -f "$W/ran"
(cd "$W" && T=0 "${AGAIN[@]}")
same "... and starts the code again, with its arguments" "$(cat "$W/ran" 2>/dev/null)" "RAN a b"
mapfile -t AGAIN < <("$W/t" fdcode "$F1")
rm -f "$W/ran"
(cd "$W" && T=0 "${AGAIN[@]}")
same "... also from standard input" "$(cat "$W/ran" 2>/dev/null)" "RAN "
unset OUT
for x in "$HOME/a.py:1" "$HOME/Downloads/b/c.py:1" "/usr/share/x/t.py:1" "/var/lib/x:1" "/etc/x:1" \
	"/tmp/x.py:0" "/run/user/1000/x:0" "/dev/shm/x:0" "$HOME:0" "${HOME}x/a.py:0" "/usr/../tmp/x:0" "/opt/x:0"; do
	same "lasting place: ${x%:*}" "$("$W/t" lasting "${x%:*}")" "${x##*:}"
done

# --- (1.17.0) the program of a sandbox from before 1.16.0 (no
# MY_RUN_PROGRAM), from the pretend bubblewrap's command line
bw() {   # bw WORDS...: a pretend bubblewrap with WORDS after its -c script; its child sleeps
	python3 - "$PY" "$@" <<'EOF' &
import subprocess, sys
py = sys.argv[1]
child = ('import subprocess, sys, time; py = sys.argv[1]; '
         'subprocess.Popen([py, "-c", "import time; time.sleep(60)", "bwprog-child", sys.argv[-1]], executable=py); time.sleep(60)')
subprocess.Popen(['bwrap', '-c', child, py] + sys.argv[2:], executable=py).wait()
EOF
	PIDS="$PIDS $!"
}
bw --setenv MY_RUN_SANDBOX permissions --chdir /home/u /usr/bin/foo-tool x k1
bw --setenv MY_RUN_SANDBOX permissions --chdir /home/u sh -c "/usr/bin/bar --x" k2
bw --argv0 /usr/bin/baz --setenv MY_RUN_SANDBOX yes --chdir /home/u /proc/self/fd/7 k3
bw --setenv OTHER 1 --chdir /home/u /usr/bin/foo-tool k4
bw --setenv MY_RUN_SANDBOX permissions --chdir /home/u "/usr/bin/a b" k5
sleep 2
child_of() {
	for d in /proc/[0-9]*; do
		case "$({ tr '\0' ' ' < "$d/cmdline"; } 2>/dev/null)" in "$PY -c import time; time.sleep(60) bwprog-child $1 ") echo "${d#/proc/}" ;; esac
	done
}
for k in k1 k2 k3 k4 k5; do
	[ -n "$(child_of $k)" ] || bad "bubblewrap's program ($k): the test's processes didn't start"
done
same "a sandbox from before 1.16.0: its program, from bubblewrap's command" "$("$W/t" bwprog "$(child_of k1)")" "foo-tool"
same "... a menu's command (sh -c COMMAND): its first word" "$("$W/t" bwprog "$(child_of k2)")" "bar"
same "... a guarded program: its guard (--argv0)" "$("$W/t" bwprog "$(child_of k3)")" "baz"
same "... none without my-run's mark" "$("$W/t" bwprog "$(child_of k4)")" "NONE"
same "... none that my-run wouldn't name (a space)" "$("$W/t" bwprog "$(child_of k5)")" "NONE"

# --- (1.17.0) Electron programs
mkdir -p "$W/el/app/resources" "$W/el2/resources/app" "$W/el3"
cp "$(command -v sleep)" "$W/el/app/myapp"
cp "$(command -v sleep)" "$W/el2/other"
cp "$(command -v sleep)" "$W/el3/plain"
: > "$W/el/app/resources/app.asar"
echo '{}' > "$W/el2/resources/app/package.json"
"$W/el/app/myapp" 60 & E1=$!
"$W/el2/other" 60 & E2=$!
"$W/el3/plain" 60 & E3=$!
PIDS="$PIDS $E1 $E2 $E3"
printf '/usr/bin/xcalc\n/usr/bin/elguard electron\n/usr/bin/elterm terminal electron\n' > "$W/accessible"
sleep 1
same "Electron: resources/app.asar next to the program" "$("$W/t" electron "$E1")" 1
same "... resources/app/package.json" "$("$W/t" electron "$E2")" 1
same "... not another program" "$("$W/t" electron "$E3")" 0
same "... a guarded one by my-guard's list (its program can't be read)" "$("$W/t" electron "$E3" /usr/bin/elguard)" 1
same "... also after \"terminal\"" "$("$W/t" electron "$E3" /usr/bin/elterm)" 1
same "... not one the list names without it" "$("$W/t" electron "$E3" /usr/bin/xcalc)" 0
same "the accessibility switch: after the program" "$("$W/t" access /opt/app/app --x file)" "/opt/app/app --force-renderer-accessibility --x file"
same "... not twice" "$("$W/t" access app --force-renderer-accessibility)" "app --force-renderer-accessibility"
# a terminal in a process below (VS Code's pty host)
python3 - <<'EOF' &
import os, subprocess, sys, time
subprocess.Popen([sys.executable, "-c", "import os, time; m, s = os.openpty(); time.sleep(60)"])
time.sleep(60)
EOF
TP=$!
PIDS="$PIDS $TP"
sleep 2
same "a terminal held by a process below" "$("$W/t" treepty "$TP")" 1
same "... none below" "$("$W/t" treepty "$E3")" 0
same "a name said once" "$("$W/t" tell xcalc dillo xcalc)" "xcalc, dillo"

# --- (1.17.0) my-sandbox: --as, --cwd, its marks, the reader's bus
mkdir -p "$W/sb/stub" "$W/sb/home" "$W/sb/run/at-spi"
printf '#!/bin/sh\necho BWRAP "$@"\n' > "$W/sb/stub/bwrap"
chmod 755 "$W/sb/stub/bwrap"
sbx() { HOME=$W/sb/home XDG_RUNTIME_DIR=$W/sb/run DISPLAY=:0 PATH=$W/sb/stub:$PATH sh "$SRC/desktop/overlay/usr/bin/my-sandbox" "$@" 2>&1; }
out=$(sbx /bin/echo hi)
case $out in *"--setenv MY_RUN_SANDBOX yes --setenv MY_SANDBOX_PROGRAM echo --chdir $W/sb/home /bin/echo hi") ok "my-sandbox: names its sandbox (MY_RUN_SANDBOX yes, MY_SANDBOX_PROGRAM)" ;;
	*) bad "my-sandbox: marks ($out)" ;; esac
case $(sbx --no-net --home /bin/echo hi) in *"--setenv MY_RUN_SANDBOX no-net,home "*) ok "... with its options" ;; *) bad "... options not in the mark" ;; esac
out=$(sbx --as tool.py --cwd /some/dir -- /usr/bin/env true)
case $out in *"--bind $W/sb/home/.local/share/my-sandbox/tool.py $W/sb/home "*"MY_SANDBOX_PROGRAM tool.py "*"/bin/sh -c "*" /some/dir /usr/bin/env true") ok "my-sandbox --as NAME --cwd DIR: NAME's folder, started in DIR" ;;
	*) bad "my-sandbox --as --cwd ($out)" ;; esac
same "my-sandbox --as: not a path (2)" "$(sbx --as a/b /bin/true >/dev/null; echo $?)" 2
same "my-sandbox --as: not a hidden name (2)" "$(sbx --as .x /bin/true >/dev/null; echo $?)" 2
case $(sbx /bin/echo hi) in *MY_READER_RUNS*) bad "my-sandbox: says the reader runs without it" ;; *) ok "my-sandbox: doesn't say the reader runs while it doesn't" ;; esac
cp "$SRC/desktop/overlay/usr/lib/my-distro/a11y-start" "$W/sb/a11y-start"
sed "s#^A11Y=.*#A11Y=$W/sb/a11y-start#" "$SRC/desktop/overlay/usr/bin/my-sandbox" > "$W/sb/my-sandbox"
sleep 60 & RP=$!
PIDS="$PIDS $RP"
echo "$RP" > "$W/sb/run/my-reader.pid"
out=$(HOME=$W/sb/home XDG_RUNTIME_DIR=$W/sb/run DISPLAY='' PATH=$W/sb/stub:$PATH sh "$W/sb/my-sandbox" /bin/echo hi 2>&1)
case $out in *"--setenv MY_READER_RUNS 1 "*) ok "... while it runs: MY_READER_RUNS" ;;
	*) bad "my-sandbox with the reader running ($out)" ;; esac

# --- (1.19.0) the bus' filter of a sandbox, a child of its bubblewrap
# (pretend ones: python3 named so)
python3 - "$PY" <<'EOF' &
import subprocess, sys
py = sys.argv[1]
child = ('import subprocess, sys, time; py = sys.argv[1]; '
         'subprocess.Popen(["xdg-dbus-proxy", "-c", "import time; time.sleep(60)", "box-filter"], executable=py); '
         'subprocess.Popen([py, "-c", "import time; time.sleep(60)", "box-program"], executable=py); time.sleep(60)')
subprocess.Popen(['bwrap', '-c', child, py, '--setenv', 'MY_RUN_SANDBOX', 'permissions',
                  '--setenv', 'MY_A11Y_BUS', '1', 'box-itself'], executable=py).wait()
EOF
PIDS="$PIDS $!"
(exec -a xdg-dbus-proxy "$PY" -c 'import time; time.sleep(60)' box-other) & PIDS="$PIDS $!"
sleep 2
last_word() {
	for d in /proc/[0-9]*; do
		case "$({ tr '\0' ' ' < "$d/cmdline"; } 2>/dev/null)" in *" $1 ") echo "${d#/proc/}" ;; esac
	done
}
BX=$(last_word box-itself) BF=$(last_word box-filter) BP=$(last_word box-program) BO=$(last_word box-other)
if [ -z "$BX" ] || [ -z "$BF" ] || [ -z "$BP" ] || [ -z "$BO" ]; then
	bad "the filter's test processes didn't start"
else
	same "(1.19.0) a filter leads to its sandbox's bubblewrap" "$("$W/t" box "$BF")" "$BX"
	same "... not a program with another name" "$("$W/t" box "$BP")" 0
	same "... not a filter of somebody else's (no bubblewrap above it)" "$("$W/t" box "$BO")" 0
	same "... the program is in that sandbox" "$("$W/t" inbox "$BP" "$BX")" 1
	same "... another isn't" "$("$W/t" inbox "$BO" "$BX")" 0
	same "... a sandbox marked MY_A11Y_BUS has the bus: no restart" "$("$W/t" reads "$BP")" 1
fi
# a window names the PID in the sandbox: found through the filter (a real
# PID namespace: user namespaces needed)
if unshare -Urpf --mount-proc true 2>/dev/null; then
	python3 - "$PY" <<'EOF' &
import subprocess, sys
py = sys.argv[1]
child = ('import subprocess, sys, time; py = sys.argv[1]; '
         'subprocess.Popen(["xdg-dbus-proxy", "-c", "import time; time.sleep(60)", "ns-filter"], executable=py); '
         'subprocess.Popen(["unshare", "-Urpf", "--kill-child", "--mount-proc", py, "-c", "import time; time.sleep(60)", "ns-program"]); time.sleep(60)')
subprocess.Popen(['bwrap', '-c', child, py], executable=py).wait()
EOF
	PIDS="$PIDS $!"
	sleep 2
	NF=$(last_word ns-filter)
	same "a window that names a PID in the sandbox (1) is the filter's program's, one with another (7777) isn't" \
		"$("$W/t" active "$NF" 1 7777)" 110
else
	echo "SKIP a window's PID in a sandbox (user namespaces needed)"
fi
same "an Electron program is looked at once, another one again" "$("$W/t" look "$$")" 101
same "... started again once, not in a circle; again when it came back with its switch" "$("$W/t" circle)" 1011

echo
if [ "$FAILS" = 0 ]; then echo "all passed"; else echo "$FAILS failed"; exit 1; fi
