#!/bin/bash
# The accessibility bus in the sandboxes and Electron's switch (1.19.0)
# without a VM: bash tests/t_a11y_bus.sh
# desktop/overlay/usr/lib/my-distro/a11y-start with my-run and my-sandbox
# (copies that read this tree's a11y-start and a permissions file here).
#   1. with a pretend xdg-dbus-proxy and a pretend bubblewrap that prints its
#      options: the sandbox gets the filter's socket at the bus' place whether
#      the reader runs or not, never the bus' own; nothing without a screen,
#      without the bus, or when the filter doesn't start; the descriptors of
#      my-guard-exec's open files stay and don't reach the filter; sockets of
#      sandboxes that ended go
#   2. Electron programs get --force-renderer-accessibility while the reader
#      runs, through my-run, my-run --menu, my-sandbox; not twice, not
#      scripts, not other programs, not as Node.js, not without the reader
#   3. with the real xdg-dbus-proxy, bubblewrap and dbus-daemon (skipped
#      without them; XDG_DBUS_PROXY=PATH names one that isn't installed): in
#      the sandbox the registry answers what a program needs, any other
#      program and any other call is refused, no name can be had, and the
#      filter ends with the sandbox
# Runs under BASH_SH (default sh). Needs python3.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
SRC=$HERE/..
SH=${BASH_SH:-sh}
W=$(mktemp -d)
PIDS=""
# shellcheck disable=SC2086 # (a list)
trap 'kill $PIDS 2>/dev/null; rm -rf "$W"' EXIT
FAILS=0
ok() { echo "PASS $1"; }
bad() { echo "FAIL $1"; FAILS=$((FAILS + 1)); }
same() { if [ "$2" = "$3" ]; then ok "$1"; else bad "$1 (got '$2', want '$3')"; fi; }
has() { case $2 in *"$3"*) ok "$1" ;; *) bad "$1 ('$3' not in '$2')" ;; esac; }
hasnt() { case $2 in *"$3"*) bad "$1 ('$3' in '$2')" ;; *) ok "$1" ;; esac; }

mkdir -p "$W/bin" "$W/stub" "$W/home" "$W/perms" "$W/run/at-spi"
chmod 700 "$W/run"
A=$SRC/desktop/overlay/usr/lib/my-distro/a11y-start
sed "s#/var/lib/my-guard/accessible#$W/accessible#" "$A" > "$W/a11y-start"
for p in my-run my-sandbox; do
	sed -e "s#^A11Y=.*#A11Y=$W/a11y-start#" -e "s#^PERMS_DIR=.*#PERMS_DIR=$W/perms#" \
		"$SRC/desktop/overlay/usr/bin/$p" > "$W/bin/$p"
	grep -q "^A11Y=$W/a11y-start" "$W/bin/$p" || { echo "FAIL $p doesn't read a11y-start"; exit 1; }
done
echo "tool camera=no microphone=yes home=read" > "$W/perms/$(id -un)"
printf '#!/bin/sh\necho plain "$@"\n' > "$W/tool"
chmod 755 "$W/tool"
printf '#!/bin/sh\necho BWRAP "$@"\n' > "$W/stub/bwrap"
# the pretend filter: notes its options and open files, makes its socket,
# says so and ends when the other end of the pipe is closed
cat > "$W/stub/xdg-dbus-proxy" <<EOF2
#!$(command -v python3)
import os, select, socket, sys
fd = int(sys.argv[1].split("=")[1])
o = open("$W/filter", "w")
o.write(" ".join(sys.argv[2:]) + "\n")
o.write("FDS " + " ".join(str(n) for n in range(3, 10) if n != fd and os.path.exists("/proc/self/fd/%d" % n) and "$W/filter" != os.readlink("/proc/self/fd/%d" % n)) + "\n")
o.close()
if os.path.exists("$W/fail"):
    sys.exit(1)
s = socket.socket(socket.AF_UNIX)
s.bind(sys.argv[3])
os.write(fd, b"x")
p = select.poll()
p.register(fd, 0)
p.poll(20000)
open("$W/ended", "w").close()
EOF2
chmod 755 "$W/stub"/*
mksock() { python3 -c 'import socket, sys; socket.socket(socket.AF_UNIX).bind(sys.argv[1])' "$1"; }
mksock "$W/run/at-spi/bus_7"
go() {   # go PROGRAM ARGS: a starter in a pretend session (screen :7)
	HOME=$W/home XDG_RUNTIME_DIR=$W/run DISPLAY=${D-:7} DBUS_SESSION_BUS_ADDRESS='' PATH=$W/stub:$PATH \
		"$SH" "$W/bin/$1" "${@:2}" 2>&1
}

# --- 1. the sandbox's options
for s in my-run my-sandbox; do
	rm -f "$W/ended"
	out=$(go $s "$W/tool" a)
	has "$s: the filter's socket at the bus' place, without the reader" "$out" "--ro-bind $W/run/my-a11y/bus."
	has "... at at-spi/bus_7" "$out" " $W/run/at-spi/bus_7 --setenv AT_SPI_BUS_ADDRESS unix:path=$W/run/at-spi/bus_7 "
	hasnt "... never the bus' own folder or socket" "$out" "--ro-bind $W/run/at-spi"
	has "... Chromium's, Qt's and GTK 2's switches" "$out" "QT_LINUX_ACCESSIBILITY_ALWAYS_ON 1 --setenv QT_ACCESSIBILITY 1 --setenv GTK2_MODULES gail:atk-bridge --setenv ACCESSIBILITY_ENABLED 1 --setenv MY_SCREEN_READER orca "
	has "... marked for the reader" "$out" "--setenv MY_A11Y_BUS 1"
	hasnt "... and doesn't say that the reader runs" "$out" "MY_READER_RUNS"
	has "... the program and its words as before" "$out" "$W/tool a"
	sleep 1
	if [ -e "$W/ended" ]; then ok "... the filter ends with the sandbox"; else bad "... the filter goes on after the sandbox"; fi
done
f=$(cat "$W/filter")
has "the filter filters" "$f" " --filter --sloppy-names "
same "... it allows two signals and seven calls" "$(echo "$f" | tr ' ' '\n' | grep -c -E '^--(broadcast|call)=org.a11y.atspi.Registry=org.a11y.atspi.[A-Za-z.]+@/org/a11y/atspi/')" 9
same "... and nothing else (no --talk, --own, --see, no other --call)" \
	"$(echo "$f" | tr ' ' '\n' | grep '^--' | grep -c -v -E '^--(filter|sloppy-names)$|^--(broadcast|call)=org.a11y.atspi.Registry=org.a11y.atspi.[A-Za-z.]+@/org/a11y/atspi/')" 0
sleep 60 & RP=$!
PIDS="$PIDS $RP"
echo "$RP" > "$W/run/my-reader.pid"
has "while the reader runs: MY_READER_RUNS too" "$(go my-run "$W/tool")" "--setenv MY_READER_RUNS 1"
has "... in my-sandbox" "$(go my-sandbox "$W/tool")" "--setenv MY_READER_RUNS 1"
hasnt "... still the filter only" "$(go my-run "$W/tool")" "--ro-bind $W/run/at-spi"
rm -f "$W/run/my-reader.pid"
hasnt "no screen: no bus" "$(D='' go my-run "$W/tool")" "at-spi"
hasnt "a screen without a bus: none" "$(D=:8 go my-run "$W/tool")" "at-spi"
: > "$W/fail"
out=$(go my-run "$W/tool" a)
hasnt "a filter that doesn't start: no bus" "$out" "at-spi"
has "... the program starts all the same" "$out" "$W/tool a"
rm -f "$W/fail"
# (a PID that is no process: over the kernel's largest)
: > "$W/run/my-a11y/bus.99999999"
go my-run "$W/tool" >/dev/null
same "the socket of a sandbox that ended goes" "$(ls "$W/run/my-a11y" | grep -c 99999999)" 0
# (two of the descriptors my-guard-exec may hand over)
out=$(go my-run "$W/tool" 9<"$W/tool" 8<"$W/tool")
has "open files on 8 and 9: another descriptor" "$out" "--sync-fd 7 "
same "... they aren't handed to the filter" "$(grep ^FDS "$W/filter")" "FDS "

# --- 2. Electron's switch
mkdir -p "$W/el/resources" "$W/els/resources" "$W/plain"
cp /bin/echo "$W/el/app"
cp /bin/echo "$W/plain/app"
printf '#!/bin/sh\necho "$@"\n' > "$W/els/app"
chmod 755 "$W/els/app"
: > "$W/el/resources/app.asar"
: > "$W/els/resources/app.asar"
ln -s "$W/el/app" "$W/el-link"
S=--force-renderer-accessibility
same "Electron without the reader: as it is" "$(go my-run "$W/el/app" x)" "x"
echo "$RP" > "$W/run/my-reader.pid"
same "Electron while the reader runs: the switch first" "$(go my-run "$W/el/app" x 'a b')" "$S x a b"
same "... by a link" "$(go my-run "$W/el-link" x)" "$S x"
same "... from the Start menu" "$(go my-run --menu "$W/el/app x")" "$S x"
has "... in my-sandbox" "$(go my-sandbox "$W/el/app" x)" "$W/el/app $S x"
same "... not twice" "$(go my-run "$W/el/app" $S x)" "$S x"
same "... not as Node.js" "$(ELECTRON_RUN_AS_NODE=1 go my-run "$W/el/app" x)" "x"
same "... not a script next to such a folder" "$(go my-run "$W/els/app" x)" "x"
same "... not another program" "$(go my-run "$W/plain/app" x)" "x"
echo "$W/plain/app terminal electron" > "$W/accessible"
same "a guarded one: by my-guard's list" "$(go my-run "$W/plain/app" x)" "$S x"
rm -f "$W/run/my-reader.pid" "$W/accessible"

# --- 3. the real filter
PX=${XDG_DBUS_PROXY:-$(command -v xdg-dbus-proxy || true)}
if [ -z "$PX" ] || ! command -v bwrap >/dev/null || ! command -v dbus-daemon >/dev/null ||
   ! command -v dbus-test-tool >/dev/null || ! bwrap --ro-bind / / --unshare-pid true 2>/dev/null; then
	echo "SKIP the real filter (xdg-dbus-proxy, bubblewrap, dbus-daemon, dbus-test-tool needed)"
else
	rm -f "$W/stub/bwrap" "$W/stub/xdg-dbus-proxy" "$W/run/at-spi/bus_7"
	# (the dynamic linker's folder is another one on Debian than in the image)
	[ ! -e /usr/lib64/ld-linux-x86-64.so.2 ] || sed -i 's#--symlink lib /lib64#--symlink usr/lib64 /lib64#' "$W/bin/my-sandbox"
	ln -s "$PX" "$W/stub/xdg-dbus-proxy"
	BUS=unix:path=$W/run/at-spi/bus_7
	dbus-daemon --session --nofork --address="$BUS" 2>/dev/null & PIDS="$PIDS $!"
	sleep 1
	# (a pretend registry and a pretend other program: both answer anything)
	DBUS_SESSION_BUS_ADDRESS=$BUS dbus-test-tool echo --session --name=org.a11y.atspi.Registry & REGPID=$!
	PIDS="$PIDS $REGPID"
	DBUS_SESSION_BUS_ADDRESS=$BUS dbus-test-tool echo --session --name=org.test.Other & PIDS="$PIDS $!"
	sleep 1
	other=$(dbus-send --bus="$BUS" --print-reply=literal --dest=org.freedesktop.DBus / \
		org.freedesktop.DBus.GetNameOwner string:org.test.Other | tr -d ' ')
	# ask WHERE DEST PATH METHOD [ARG]: OK, or the error's last word
	ask() {
		set -- "$1" dbus-send --bus="$BUS" --print-reply "--dest=$2" "$3" "$4" ${5+"$5"}
		if [ "$1" = in ]; then shift; go my-sandbox "$@"; else shift; "$@" 2>&1; fi |
			awk '/^Error/ { sub(/:$/, "", $2); n = split($2, w, "."); print w[n]; e = 1 } /^method return/ && !e { print "OK"; e = 1 } END { if (!e) print "NOTHING" }'
	}
	REG=/org/a11y/atspi/registry
	same "outside, any program can be called" "$(ask out org.test.Other / a.b.C)" OK
	same "in the sandbox: what the reader listens to" "$(ask in org.a11y.atspi.Registry $REG org.a11y.atspi.Registry.GetRegisteredEvents)" OK
	same "... announcing itself" "$(ask in org.a11y.atspi.Registry /org/a11y/atspi/accessible/root org.a11y.atspi.Socket.Embed)" OK
	same "... not another call of the registry (a list of all programs)" \
		"$(ask in org.a11y.atspi.Registry /org/a11y/atspi/accessible/root org.a11y.atspi.Accessible.GetChildren)" AccessDenied
	same "... nor keys for others (GenerateKeyboardEvent)" \
		"$(ask in org.a11y.atspi.Registry $REG/deviceeventcontroller org.a11y.atspi.DeviceEventController.GenerateKeyboardEvent)" AccessDenied
	r=$(ask in org.test.Other / a.b.C)
	case $r in OK | NOTHING) bad "... another program by its name is out of reach ($r)" ;; *) ok "... another program by its name is out of reach ($r)" ;; esac
	r=$(ask in "$other" / org.a11y.atspi.Accessible.GetChildren)
	case $r in OK | NOTHING) bad "... and by its number ($other: $r)" ;; *) ok "... and by its number ($other: $r)" ;; esac
	r=$(ask in org.freedesktop.DBus / org.freedesktop.DBus.RequestName "string:org.test.Mine")
	case $r in OK | NOTHING) bad "... no name for itself ($r)" ;; *) ok "... no name for itself ($r)" ;; esac
	same "... nor watching the others (BecomeMonitor)" \
		"$(ask in org.freedesktop.DBus /org/freedesktop/DBus org.freedesktop.DBus.Monitoring.BecomeMonitor)" AccessDenied
	# ... nor what other programs tell the reader (their events carry text that
	# is typed). A client that asks for every signal, and a sender with two
	# connections: the registry's own signal (has to arrive: so it does
	# listen) and another program's
	cat > "$W/bus.py" <<'EOF3'
import os, socket, struct, sys, time
class Bus:
    def __init__(self, path):
        self.s = socket.socket(socket.AF_UNIX); self.s.connect(path); self.n = 0
        self.s.sendall(b"\0AUTH EXTERNAL " + str(os.getuid()).encode().hex().encode() + b"\r\n")
        self.s.recv(200); self.s.sendall(b"BEGIN\r\n"); self.call("Hello")
    def send(self, kind, path, iface, member, args, dest=None):
        fields = [(1, "o", path), (2, "s", iface), (3, "s", member)] + ([(6, "s", dest)] if dest else [])
        body, sig = b"", ""
        for a in args:
            body += b"\0" * (-len(body) % 4)
            if isinstance(a, int): body += struct.pack("<I", a); sig += "u"
            else: body += struct.pack("<I", len(a)) + a.encode() + b"\0"; sig += "s"
        f = b""
        for code, t, v in fields + ([(8, "g", sig)] if sig else []):
            f += b"\0" * (-len(f) % 8) + bytes([code, 1]) + t.encode() + b"\0"
            if t == "g": f += bytes([len(v)]) + v.encode() + b"\0"
            else: f += struct.pack("<I", len(v)) + v.encode() + b"\0"
        self.n += 1
        h = struct.pack("<cBBBIII", b"l", kind, 0, 1, len(body), self.n, len(f)) + f
        self.s.sendall(h + b"\0" * (-len(h) % 8) + body)
    def call(self, member, *args):
        self.send(1, "/org/freedesktop/DBus", "org.freedesktop.DBus", member, args, "org.freedesktop.DBus")
if sys.argv[1] == "listen":
    b = Bus(sys.argv[2]); b.call("AddMatch", "type='signal'"); b.s.settimeout(0.5); got = b""; end = time.time() + 5
    while time.time() < end:
        try: got += b.s.recv(65536)
        except socket.timeout: pass
    print("HEARD registry=%d other=%d" % (b"FROM-REGISTRY" in got, b"FROM-OTHER" in got))
else:
    r, o = Bus(sys.argv[2]), Bus(sys.argv[2]); r.call("RequestName", "org.a11y.atspi.Registry", 0)
    for _ in range(100):
        r.send(4, "/org/a11y/atspi/registry", "org.a11y.atspi.Registry", "EventListenerRegistered", ["FROM-REGISTRY"])
        o.send(4, "/org/a11y/atspi/accessible/3", "org.a11y.atspi.Event.Object", "TextChanged", ["FROM-OTHER"])
        time.sleep(0.3)
EOF3
	kill "$REGPID"
	sleep 1
	python3 "$W/bus.py" send "$W/run/at-spi/bus_7" & PIDS="$PIDS $!"
	sleep 1
	same "outside: a program hears the others' events" "$(python3 "$W/bus.py" listen "$W/run/at-spi/bus_7")" "HEARD registry=1 other=1"
	same "... in the sandbox only the registry's own signals" \
		"$(go my-sandbox /usr/bin/python3 -c "$(cat "$W/bus.py")" listen "$W/run/at-spi/bus_7")" "HEARD registry=1 other=0"
	sleep 1
	n=0
	for d in /proc/[0-9]*; do
		case "$({ tr '\0' ' ' < "$d/cmdline"; } 2>/dev/null)" in *"xdg-dbus-proxy --fd="*"$W/run"*) n=$((n + 1)) ;; esac
	done
	same "no filter is left after its sandbox" "$n" 0
	go my-sandbox sleep 5 >/dev/null & PIDS="$PIDS $!"
	sleep 2
	n=""
	for d in /proc/[0-9]*; do
		case "$({ tr '\0' ' ' < "$d/cmdline"; } 2>/dev/null)" in *"xdg-dbus-proxy --fd="*"$W/run"*)
			n=$(tr '\0' ' ' < "/proc/$(awk '{ print $4 }' "$d/stat")/cmdline" | cut -d' ' -f1) ;; esac
	done
	same "a filter is its sandbox's child (bubblewrap's)" "${n##*/}" bwrap
fi

echo
if [ "$FAILS" = 0 ]; then echo "all passed"; else echo "$FAILS failed"; exit 1; fi
