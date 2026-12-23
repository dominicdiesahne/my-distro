#!/bin/bash
# The text console's keyboard layout (1.16.0) without a VM and without root:
# bash tests/t_console_keymap.sh
# my-console-keymap on a pretend root (the X layout file, our keymaps, the
# consoles as links to /dev/null) with fake loadkeys, kbd_mode and stty
# that write down how they were called: which layout it reads ("de", the
# first of "de,us", not a comment's, "us" without the file, the one asked
# for), what loadkeys gets (kbd's keymap that ours names, then ours, -u,
# the first console in Unicode mode; a console an X server has in raw
# mode is skipped), a layout we have no file for (kbd's keymap of that
# name, else US), a bad name, a missing kbd keymap, no console, --bkeymap
# (no console touched); (1.17.0) the Caps Lock light's trigger and udev's
# flag (kbd-shiftllock with our files, kbd-capslock with kbd's), and
# --initramfs (the binary keymap, the compose lines only, the light). That
# every layout the setup offers has a file and my-setup, S01keymap and
# my-mkinitramfs run it (1.17.0: my-setup runs my-mkinitramfs when the
# layout changes, which takes the system's layout, with loadkeys in the
# initramfs for the dead keys' table); no command the image's BusyBox
# lacks.
# With the build output there (BUILD_OUT, default
# ~/my-distro-build-hw/desktop-out): the files are what
# desktop/make-console-keymaps.py makes now, tests/keymap_check.py (each
# layout through the image's loadkeys: what X types on the first three
# levels, the dead keys' table, the German keys, 1.17.0: Shift+AltGr,
# Caps Lock's keymaps, the compose lines alone) and my-console-keymap
# --bkeymap and --initramfs with the image's loadkeys (ä, € as Unicode,
# ẞ on Shift+AltGr, Caps Lock, the compose lines).
# (1.19.0) The variants: their files and names, "# on:" (the layout's file
# before), XkbVariant, one we have no file for, odd names.
# What the kernel does with it (typing at the console login, the
# password) is checked in tests/t_live.py.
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

KM=$SRC/desktop/overlay/usr/share/my-distro/keymaps
SCRIPT=$SRC/desktop/overlay/usr/sbin/my-console-keymap

# --- every layout of the setup has a file, and the generator knows it -----
ids=$(sed -n '/^static const struct { const char \*id, \*label; } layouts\[\]/,/^};/p' \
	"$SRC/settings/my-setup.c" | sed -n 's/^[[:space:]]*{ "\([a-z]*\)",.*/\1/p')
[ -n "$ids" ] || bad "the setup's layouts (settings/my-setup.c) not found"
missing=""
for id in $ids; do
	[ -f "$KM/$id.map" ] && grep -q "^# base: i386/" "$KM/$id.map" || missing="$missing $id"
	grep -q "^    \"$id\": \"i386/" "$SRC/desktop/make-console-keymaps.py" || missing="$missing $id(generator)"
done
same "every layout of the setup ($(echo $ids | tr ' ' ,)) has a keymap that names kbd's" "$missing" ""
same "... and no others (without a variant)" "$(ls "$KM" | grep -v -e - | sed 's/\.map$//' | sort | tr '\n' ' ')" \
	"$(printf '%s\n' $ids | sort | tr '\n' ' ')"
# (1.19.0) the variants: LAYOUT-VARIANT.map of one of these layouts, a name
# my-login takes (kbd_console_ok), kbd's keymap, "# on:" only the layout
odd=""
for f in "$KM"/*-*.map; do
	v=${f##*/}; v=${v%.map}; l=${v%%-*}
	echo "$v" | grep -qE '^[a-z][a-z0-9_-]{0,38}$' && [ -f "$KM/$l.map" ] && [ ! -L "$f" ] &&
		grep -q "^# base: i386/" "$f" || odd="$odd $v"
	on=$(sed -n 's/^# on: //p' "$f")
	[ -z "$on" ] || [ "$on" = "$l" ] || odd="$odd $v(on $on)"
done
same "(1.19.0) the variants' files: names, layouts, kbd's keymaps" "$odd" ""
for v in de-nodeadkeys at-nodeadkeys ch-fr us-intl us-altgr-intl us-dvorak us-colemak fr-oss fr-bepo cz-qwerty tr-f; do
	[ -f "$KM/$v.map" ] && ok "... $v" || bad "... $v: no file"
done
same "... all of them small (kB, 1200 at most)" "$([ "$(cat "$KM"/*.map | wc -c)" -le 1228800 ] && echo yes)" yes

# --- my-console-keymap on a pretend root ----------------------------------
R=$W/root
B=$W/bin
mkdir -p "$R/etc/X11/xorg.conf.d" "$R/usr/share/my-distro" "$R/usr/share/keymaps/i386/qwertz" \
	"$R/usr/share/keymaps/i386/qwerty" "$R/usr/share/keymaps/i386/azerty" "$R/dev" "$B"
cp -r "$KM" "$R/usr/share/my-distro/keymaps"
for f in qwertz/de-latin1 qwerty/us azerty/fr-latin1; do
	echo "# kbd $f" | gzip >"$R/usr/share/keymaps/i386/$f.map.gz"
done
for n in 1 2 3 4 5 6; do ln -s /dev/null "$R/dev/tty$n"; done
# a keyboard's Caps Lock light (1.17.0) and /run for udev's flag
mkdir -p "$R/sys/class/leds/input0::capslock" "$R/run"
echo kbd-capslock >"$R/sys/class/leds/input0::capslock/trigger"
LED=$R/sys/class/leds/input0::capslock/trigger
# fake programs: their arguments into $W/calls; loadkeys fails for
# the names in $W/no-keymap, kbd_mode for the consoles in $W/raw
cat >"$B/loadkeys" <<EOF
#!/bin/sh
echo "loadkeys \$*" >>"$W/calls"
for a; do grep -qx -- "\$a" "$W/no-keymap" 2>/dev/null && exit 1; done
case " \$* " in *" -b "*) printf 'bkeymap' ;; esac
case " \$* " in *" -t "*) printf 'keymaps 0-2\\nkeycode 1 = Escape\\ncompose U+0027 U+0065 to U+00E9\\n' ;; esac
exit 0
EOF
cat >"$B/kbd_mode" <<EOF
#!/bin/sh
echo "kbd_mode \$*" >>"$W/calls"
for a; do grep -qx -- "\$a" "$W/raw" 2>/dev/null && exit 1; done
exit 0
EOF
cat >"$B/stty" <<EOF
#!/bin/sh
echo "stty \$*" >>"$W/calls"
EOF
chmod 755 "$B"/*
sed "s|^PATH=.*|PATH=$B:/usr/bin:/bin|" "$SCRIPT" >"$W/my-console-keymap"
chmod 755 "$W/my-console-keymap"
CONF=$R/etc/X11/xorg.conf.d/00-keyboard.conf
conf() { printf '%s\n' "$@" >"$CONF"; }
run() { rm -f "$W/calls"; "$W/my-console-keymap" --root "$R" "$@" >"$W/out" 2>"$W/err"; echo $?; }
loads() { grep '^loadkeys' "$W/calls" 2>/dev/null | sed "s|$R|R|g" | tr '\n' ';'; }
K=R/usr/share/keymaps/i386
O=R/usr/share/my-distro/keymaps

cp "$SRC/desktop/overlay/etc/X11/xorg.conf.d/00-keyboard.conf" "$CONF"
same "the image's file (de): loaded (0)" "$(run)" 0
same "... kbd's de-latin1, then ours, in Unicode, on the first console" "$(loads)" \
	"loadkeys -q -u -C R/dev/tty1 $K/qwertz/de-latin1.map.gz $O/de.map;"
same "... consoles 1-6 in Unicode mode, UTF-8 line editing" \
	"$(grep -c '^kbd_mode -u -C ' "$W/calls") $(grep -c '^stty -F .* iutf8$' "$W/calls")" "6 6"
hasnt "... nothing of 7 and up (the X servers')" "$W/calls" 'tty[7-9]'
same "... (1.17.0) the Caps Lock light follows our Caps Lock (shiftl's lock), udev's flag" \
	"$(cat "$LED") $([ -f "$R/run/my-console-capslock" ] && echo flag)" "kbd-shiftllock flag"

conf '# "XkbLayout" "fr"' 'Section "InputClass"' '    Option "XkbLayout" "de,us"' 'EndSection'
run >/dev/null
same "\"de,us\" (and a comment with fr): de" "$(loads)" \
	"loadkeys -q -u -C R/dev/tty1 $K/qwertz/de-latin1.map.gz $O/de.map;"
rm -f "$CONF"
same "no file: the US layout (0)" "$(run)" 0
same "... kbd's us and ours" "$(loads)" "loadkeys -q -u -C R/dev/tty1 $K/qwerty/us.map.gz $O/us.map;"
conf '    Option "XkbLayout" "de"'
run fr >/dev/null
same "a layout asked for (fr) instead of the file's" "$(loads)" \
	"loadkeys -q -u -C R/dev/tty1 $K/azerty/fr-latin1.map.gz $O/fr.map;"

# (1.19.0) variants
same "a variant (de-nodeadkeys): loaded (0)" "$(run de-nodeadkeys)" 0
same "... kbd's keymap, then its file (whole)" "$(loads)" \
	"loadkeys -q -u -C R/dev/tty1 $K/qwertz/de-latin1.map.gz $O/de-nodeadkeys.map;"
same "one that only says what differs (de-qwerty): (0)" "$(run de-qwerty)" 0
same "... kbd's keymap, the layout's file, its own" "$(loads)" \
	"loadkeys -q -u -C R/dev/tty1 $K/qwertz/de-latin1.map.gz $O/de.map $O/de-qwerty.map;"
same "a variant we have no file for (de-neo): the layout alone (0)" "$(run de-neo)" 0
same "... de" "$(loads)" "loadkeys -q -u -C R/dev/tty1 $K/qwertz/de-latin1.map.gz $O/de.map;"
conf '    Option "XkbLayout" "de,us"' '    Option "XkbVariant" "nodeadkeys,"'
run >/dev/null
same "XkbVariant in the file (set by hand): the first one's" "$(loads)" \
	"loadkeys -q -u -C R/dev/tty1 $K/qwertz/de-latin1.map.gz $O/de-nodeadkeys.map;"
conf '    Option "XkbLayout" "de,us"' '    Option "XkbVariant" ",intl"'
run >/dev/null
same "... none for the first one: de" "$(loads)" "loadkeys -q -u -C R/dev/tty1 $K/qwertz/de-latin1.map.gz $O/de.map;"
conf '    Option "XkbLayout" "de"' '    Option "XkbVariant" "../us"'
run >/dev/null
same "... an odd one: de" "$(loads)" "loadkeys -q -u -C R/dev/tty1 $K/qwertz/de-latin1.map.gz $O/de.map;"
conf '    Option "XkbLayout" "de"'
for n in "-b" "de-x/../../us" "de-A" "de b" "1de"; do
	same "a bad name ($n): refused (2)" "$(run -- "$n" 2>/dev/null; "$W/my-console-keymap" --root "$R" "$n" >/dev/null 2>&1; echo $?)" "2
2"
	same "... nothing loaded" "$(loads)" ""
done

same "a bad name (../de): refused (2)" "$(run ../de)" 2
same "... nothing loaded" "$(loads)" ""
same "a name in capitals (DE): refused (2)" "$(run DE)" 2

same "one we have no file for (se): kbd's keymap of that name (0)" "$(run se)" 0
same "... loadkeys -u se" "$(loads)" "loadkeys -q -u -C R/dev/tty1 se;"
same "... kbd's Caps Lock: its light is the kernel's again, no flag for udev" \
	"$(cat "$LED") $([ -f "$R/run/my-console-capslock" ] && echo flag)" "kbd-capslock "
echo se >"$W/no-keymap"
same "... and kbd has none either: failed (1)" "$(run se)" 1
same "... then the US layout, not the one from before" "$(loads)" \
	"loadkeys -q -u -C R/dev/tty1 se;loadkeys -q -u -C R/dev/tty1 $K/qwerty/us.map.gz $O/us.map;"
has  "... said" "$W/err" "could not load the layout se"
rm -f "$W/no-keymap"

echo "$R/dev/tty1" >"$W/raw"
run >/dev/null
same "console 1 in raw mode (an X server): loaded on console 2" "$(loads)" \
	"loadkeys -q -u -C R/dev/tty2 $K/qwertz/de-latin1.map.gz $O/de.map;"
hasnt "... console 1's line editing left alone" "$W/calls" "stty -F $R/dev/tty1 "
rm -f "$W/raw"

mv "$R/usr/share/keymaps/i386/qwerty/us.map.gz" "$W/us.map.gz"
same "kbd's keymap missing (us): failed (1)" "$(run us)" 1
has  "... said which" "$W/err" 'i386/qwerty/us.*missing'
mv "$W/us.map.gz" "$R/usr/share/keymaps/i386/qwerty/us.map.gz"

mkdir -p "$W/root2/usr" && ln -s "$R/usr/share" "$W/root2/usr/share"
rm -f "$W/calls"
"$W/my-console-keymap" --root "$W/root2" de >/dev/null 2>"$W/err"
same "no consoles: failed (1)" "$?" 1
has  "... said" "$W/err" "no text console"
rm -f "$W/calls"
out=$("$W/my-console-keymap" --root "$W/root2" --bkeymap de 2>"$W/err")
same "--bkeymap: works without consoles (0)" "$?" 0
same "... loadkeys' binary keymap on stdout" "$out" bkeymap
same "... of kbd's keymap and ours, in Unicode" "$(sed "s|$W/root2|R|g" "$W/calls")" \
	"loadkeys -q -b -u $K/qwertz/de-latin1.map.gz $O/de.map"
mkdir -p "$W/ird"
rm -f "$W/calls"
"$W/my-console-keymap" --root "$W/root2" --initramfs "$W/ird" de >"$W/out" 2>"$W/err"
same "(1.17.0) --initramfs DIR: works without consoles (0), says nothing" "$? $(cat "$W/out" "$W/err")" "0 "
same "... the files: keymap, keymap.compose, keymap.led" "$(ls "$W/ird" | tr '\n' ' ')" \
	"keymap keymap.compose keymap.led "
same "... keymap: the binary one" "$(cat "$W/ird/keymap")" bkeymap
same "... keymap.compose: only the compose lines of loadkeys -t" "$(cat "$W/ird/keymap.compose")" \
	"compose U+0027 U+0065 to U+00E9"
same "... keymap.led: our Caps Lock's light" "$(cat "$W/ird/keymap.led")" kbd-shiftllock
same "... loadkeys -b and -t of kbd's keymap and ours" "$(sed "s|$W/root2|R|g" "$W/calls" | tr '\n' ';')" \
	"loadkeys -q -b -u $K/qwertz/de-latin1.map.gz $O/de.map;loadkeys -q -t -u $K/qwertz/de-latin1.map.gz $O/de.map;"
rm -rf "$W/ird"/*
"$W/my-console-keymap" --root "$W/root2" --initramfs "$W/ird" se >/dev/null 2>&1
same "... kbd's own keymap (se): the kernel's Caps Lock light" "$(cat "$W/ird/keymap.led")" kbd-capslock
rm -rf "$W/ird"/*
echo se >"$W/no-keymap"
"$W/my-console-keymap" --root "$W/root2" --initramfs "$W/ird" se >/dev/null 2>"$W/err"
same "... loadkeys fails: failed (1), no files left" "$? $(ls "$W/ird")" "1 "
rm -f "$W/no-keymap"

# --- who runs it ------------------------------------------------------------
has  "my-setup runs it when the layout changes" "$SRC/settings/my-setup.c" \
	'#define CONSOLE_KEYMAP "/usr/sbin/my-console-keymap"'
has  "... in set_layout, after the file is written" "$SRC/settings/my-setup.c" 'run(console);'
has  "S01keymap runs it at the start" "$SRC/desktop/overlay/etc/init.d/S01keymap" \
	'/usr/sbin/my-console-keymap'
has  "my-mkinitramfs makes the passphrase's keymap with it" \
	"$SRC/desktop/overlay/usr/sbin/my-mkinitramfs" 'my-console-keymap" --root "$R" --initramfs "$W/etc"'
has  "... (1.17.0) for the system's layout (00-keyboard.conf), not only the installation's" \
	"$SRC/desktop/overlay/usr/sbin/my-mkinitramfs" '"$R/etc/X11/xorg.conf.d/00-keyboard.conf"'
has  "... (1.19.0) with its variant, if there is a keymap for it" \
	"$SRC/desktop/overlay/usr/sbin/my-mkinitramfs" '^	LAYOUT=$LAYOUT-$VARIANT$'
has  "... with kbd's loadkeys in the initramfs" "$SRC/desktop/overlay/usr/sbin/my-mkinitramfs" \
	'copy /usr/bin/loadkeys'
has  "... and the initramfs loads it with loadkmap" \
	"$SRC/desktop/overlay/usr/lib/my-distro/initramfs-init" 'loadkmap </etc/keymap'
has  "... (1.17.0) and the dead keys' whole table with loadkeys" \
	"$SRC/desktop/overlay/usr/lib/my-distro/initramfs-init" 'loadkeys -q -u /etc/keymap.compose'
has  "... and the Caps Lock light" \
	"$SRC/desktop/overlay/usr/lib/my-distro/initramfs-init" 'cat /etc/keymap.led >"$l/trigger"'
has  "(1.17.0) my-setup makes the initramfs again when the layout changes" \
	"$SRC/settings/my-setup.c" 'run(initramfs);'
has  "... my-mkinitramfs" "$SRC/settings/my-setup.c" '#define MKINITRAMFS   "/usr/sbin/my-mkinitramfs"'
has  "... and updates do (installed-fixups, after every update)" \
	"$SRC/desktop/overlay/usr/lib/my-distro/installed-fixups" '"$R/usr/sbin/my-mkinitramfs" "$R"'
U=$SRC/desktop/overlay/etc/udev/rules.d/60-my-capslock.rules
has  "(1.17.0) udev gives keyboards plugged in later the light of our Caps Lock" "$U" \
	'ATTR{trigger}="kbd-shiftllock"'
has  "... when my-console-keymap's flag is there" "$U" 'TEST=="/run/my-console-capslock"'
for f in usr/sbin/my-console-keymap etc/init.d/S01keymap usr/sbin/my-mkinitramfs usr/lib/my-distro/initramfs-init; do
	sh -n "$SRC/desktop/overlay/$f" && ok "$f: sh -n" || bad "$f: sh -n"
	hasnt "$f: no command the image lacks (pgrep, pkill, stat, setupcon, ckbcomp)" \
		"$SRC/desktop/overlay/$f" '\(^\|[ |;(]\)\(pgrep\|pkill\|stat\|setupcon\|ckbcomp\)\( \|$\)'
done

# --- with the build output: the image's loadkeys and xkeyboard-config ------
OUT=${BUILD_OUT:-$HOME/my-distro-build-hw/desktop-out}
T=$OUT/target
if [ -x "$T/usr/bin/loadkeys" ] && [ -x "$T/usr/bin/xkbcomp" ] && command -v python3 >/dev/null; then
	python3 "$SRC/desktop/make-console-keymaps.py" --check "$OUT" >"$W/gen" 2>&1
	same "the keymaps are what make-console-keymaps.py makes from this build" "$?" 0
	python3 "$HERE/keymap_check.py" "$OUT" >"$W/kc" 2>&1
	rc=$?
	cat "$W/kc"
	FAILS=$((FAILS + $(grep -c '^FAIL' "$W/kc")))
	[ "$rc" = 0 ] || grep -q '^FAIL' "$W/kc" || bad "keymap_check.py failed ($rc): $(tail -n 3 "$W/kc")"
	# my-console-keymap --bkeymap with the image's loadkeys and keymaps
	R3=$W/root3
	mkdir -p "$R3/usr/share/my-distro"
	ln -s "$T/usr/share/keymaps" "$R3/usr/share/keymaps"
	ln -s "$KM" "$R3/usr/share/my-distro/keymaps"
	mkdir -p "$W/bin3"
	printf '#!/bin/sh\nexec "%s" --library-path "%s" "%s" "$@"\n' "$T/lib/ld-linux-x86-64.so.2" \
		"$T/lib:$T/usr/lib" "$T/usr/bin/loadkeys" >"$W/bin3/loadkeys"
	chmod 755 "$W/bin3/loadkeys"
	sed "s|^PATH=.*|PATH=$W/bin3:/usr/bin:/bin|" "$SCRIPT" >"$W/mck3"
	sh "$W/mck3" --root "$R3" --bkeymap de >"$W/de.bk" 2>"$W/err"
	same "--bkeymap de with the image's loadkeys (0)" "$?" 0
	# bkeymap: "bkeymap", 256 flags, then 128 u16 per keymap that is there
	# (de-latin1: 0 plain, 1 Shift, 2 AltGr, ...); € = U+20AC ^ 0xF000
	val() { od -An -tu2 -j $((7 + 256 + ($1 * 128 + $2) * 2)) -N2 "$W/de.bk" | tr -d ' '; }
	same "... ä (key 40) a Latin-1 letter (0x0be4)" "$(val 0 40)" $((0x0be4))
	same "... AltGr+E (key 18) the euro sign in Unicode (0xd0ac)" "$(val 2 18)" $((0xd0ac))
	same "... ´ (key 13) dead_acute" "$(val 0 13)" $((0x0401))
	# (keymap 3 comes 4th: 0, 1, 2, 3, ...)
	same "... (1.17.0) Shift+AltGr+S (keymap 3, key 31) ẞ in Unicode (0xee9e)" "$(val 3 31)" $((0xee9e))
	same "... (1.17.0) Caps Lock (key 58) ShiftL_Lock (0x0a04)" "$(val 0 58)" $((0x0a04))
	mkdir -p "$W/ird3"
	sh "$W/mck3" --root "$R3" --initramfs "$W/ird3" cz 2>"$W/err"
	same "--initramfs cz with the image's loadkeys (0)" "$?" 0
	same "... keymap.compose: only compose lines, caron's č among them" \
		"$(grep -vc '^compose ' "$W/ird3/keymap.compose") $(grep -c "^compose 'c' 'c' to" "$W/ird3/keymap.compose")" "0 1"
else
	echo "SKIP the image's loadkeys and xkeyboard-config: no build output in $OUT"
fi

echo
if [ "$FAILS" = 0 ]; then echo "all passed"; else echo "$FAILS failed"; exit 1; fi
