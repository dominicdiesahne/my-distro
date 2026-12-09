#!/bin/bash
# my-guard's list of GTK and Qt programs by their real libraries (1.12.0;
# 1.13.0: and by library names as text in the files, dlopen)
# without a VM: bash tests/t_guard_libs.sh
# Small ELF files are built with gcc into a fake system tree (fake
# libgtk-3.so.0, libgtk-4.so.0, libQt5Gui.so.5, libvte, libraries in between,
# one found only by RUNPATH or $ORIGIN, links that are absolute inside the
# tree). Checked: usr/lib/my-distro/guard-libs by itself (what it finds,
# what it leaves: a program with no GUI libraries, a non-ELF file, a cut,
# 32-bit or broken file, a missing library, a terminal), and my-guard with
# it on that tree (var/lib/my-guard/accessible: a program through two
# libraries, a script by the programs it names, a closed one, the old rule
# of naming the libraries itself). Needs gcc, python3.
# 1.16.0: a program with a terminal's library counts, marked "terminal" (in
# my-guard's list "PATH terminal"); GTK 2 (by its libraries or by name) only
# once the tree has GTK 2's at-spi module (gtk-2.0/modules/libatk-bridge.so).
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
SRC=$HERE/..
GL=$SRC/desktop/overlay/usr/lib/my-distro/guard-libs
GUARD=$SRC/desktop/overlay/usr/sbin/my-guard
W=$(mktemp -d)
trap 'rm -rf "$W"' EXIT
FAILS=0
ok() { echo "PASS $1"; }
bad() { echo "FAIL $1"; FAILS=$((FAILS + 1)); }
same() { if [ "$2" = "$3" ]; then ok "$1"; else bad "$1 (got '$2', want '$3')"; fi; }

R=$W/root
mkdir -p "$R/usr/lib" "$R/usr/bin" "$R/opt/app/lib" "$R/opt/app/bin" "$R/etc/my-panel" "$R/usr/lib/my-distro" \
	"$R/usr/lib/scrapp" "$R/lib64"
cp "$GL" "$R/usr/lib/my-distro/guard-libs"

cat > "$W/lib.c" <<'EOF'
int fn(void) { return 1; }
EOF
cat > "$W/main.c" <<'EOF'
int fn(void);
int main(void) { return fn() - 1; }
EOF
# so NAME SONAME DIR [LIB...]: a library DIR/SONAME needing the LIBs (by path)
so() {
	_n=$1 _s=$2 _d=$3
	shift 3
	gcc -shared -fPIC -Wl,-soname,"$_s" -o "$_d/$_s" "$W/lib.c" -Wl,--no-as-needed "$@"
}
so g3 libgtk-3.so.0 "$R/usr/lib"
so g4 libgtk-4.so.1 "$R/opt/app/lib"
so q5 libQt5Gui.so.5 "$R/usr/lib"
so vte libvte-2.91.so.0 "$R/usr/lib"
so plain libplain.so.1 "$R/usr/lib"
so g2 libgtk-x11-2.0.so.0 "$R/usr/lib"
# through an intermediate library
so mid libmid.so.1 "$R/usr/lib" "$R/usr/lib/libgtk-3.so.0"
# libreal.so.1 behind an absolute link inside the tree, needs GTK 3
so real libreal.so.1 "$R/usr/lib" "$R/usr/lib/libgtk-3.so.0"
mkdir -p "$R/usr/lib/x"
mv "$R/usr/lib/libreal.so.1" "$R/usr/lib/x/libreal.so.1"
ln -s /usr/lib/x/libreal.so.1 "$R/usr/lib/libreal.so.1"
# a library found only by the RUNPATH of its program, needing GTK 4 (also only there)
so help libhelper.so.1 "$R/opt/app/lib" "$R/opt/app/lib/libgtk-4.so.1"
# a library needing a terminal's library next to GTK
so term libterm.so.1 "$R/usr/lib" "$R/usr/lib/libgtk-3.so.0" "$R/usr/lib/libvte-2.91.so.0"
# a library needing Qt, reached through a library with an absolute-link name
so qmid libqmid.so.1 "$R/usr/lib" "$R/usr/lib/libQt5Gui.so.5"

# prog NAME OUT [LIBPATH...] [-Wl,...]: a program needing the libraries
prog() {
	_o=$1
	shift
	gcc -o "$_o" "$W/main.c" -Wl,--no-as-needed "$@" -Wl,-rpath-link,"$R/usr/lib" -Wl,-rpath-link,"$R/opt/app/lib" \
		-Wl,--allow-shlib-undefined
}
prog "$R/usr/bin/viamid" "$R/usr/lib/libmid.so.1"
prog "$R/usr/bin/vialink" "$R/usr/lib/x/libreal.so.1"
prog "$R/usr/bin/direct" "$R/usr/lib/libgtk-3.so.0"
prog "$R/usr/bin/viaqt" "$R/usr/lib/libqmid.so.1"
prog "$R/usr/bin/plain" "$R/usr/lib/libplain.so.1" -lm
prog "$R/usr/bin/gtk2" "$R/usr/lib/libgtk-x11-2.0.so.0"
prog "$R/usr/bin/terminal" "$R/usr/lib/libterm.so.1"
prog "$R/usr/bin/missing" "$R/usr/lib/libplain.so.1"
# RUNPATH: libhelper.so.1 is only in /opt/app/lib
prog "$R/usr/bin/withrunpath" "$R/opt/app/lib/libhelper.so.1" -Wl,--enable-new-dtags -Wl,-rpath,/opt/app/lib
prog "$R/usr/bin/withrpath" "$R/opt/app/lib/libhelper.so.1" -Wl,--disable-new-dtags -Wl,-rpath,/opt/app/lib
prog "$R/opt/app/bin/withorigin" "$R/opt/app/lib/libhelper.so.1" -Wl,--enable-new-dtags -Wl,-rpath,'$ORIGIN/../lib'
prog "$R/usr/bin/norunpath" "$R/opt/app/lib/libhelper.so.1"
# a program whose library is in the ELF's needs but not in the tree
cp "$R/usr/lib/libplain.so.1" "$W/libgone.so.1"
prog "$R/usr/bin/gone" "$W/libgone.so.1"
so g3b libgtk-3.so.0 "$W"
prog "$R/usr/bin/named-gone" "$W/libgtk-3.so.0"

# 1.13.0: names as text (dlopen). A program that dlopens GTK 3 by name, one
# whose library does (Qt 6), one with the name split over a read-chunk border,
# one with a GTK 2 name only, one with a terminal library plus the name
cat > "$W/dl.c" <<'EOF2'
#include <dlfcn.h>
int main(void) { void *h = dlopen("libgtk-3.so.0", RTLD_LAZY); return h ? 0 : 1; }
EOF2
gcc -o "$R/usr/bin/dlgtk" "$W/dl.c" -ldl
cat > "$W/dllib.c" <<'EOF2'
#include <dlfcn.h>
const char *name = "libQt6Gui.so.6";
int fn(void) { return dlopen(name, RTLD_LAZY) != 0; }
EOF2
gcc -shared -fPIC -Wl,-soname,libdlq.so.1 -o "$R/usr/lib/libdlq.so.1" "$W/dllib.c"
prog "$R/usr/bin/dlviamid" "$R/usr/lib/libdlq.so.1"
cat > "$W/dl2.c" <<'EOF2'
#include <dlfcn.h>
int main(void) { void *h = dlopen("libgtk-x11-2.0.so.0", RTLD_LAZY); return h ? 0 : 1; }
EOF2
gcc -o "$R/usr/bin/dlgtk2" "$W/dl2.c" -ldl
gcc -o "$R/usr/bin/dlterm" "$W/dl.c" -ldl -Wl,--no-as-needed "$R/usr/lib/libvte-2.91.so.0" -Wl,-rpath-link,"$R/usr/lib"
# the name split over the 1 MiB chunk border; a big file without a name; the
# name only past the 64 MiB cap
cp "$R/usr/bin/plain" "$R/usr/bin/bigname"
head -c $((1048576 * 2 - 6 - $(wc -c < "$R/usr/bin/plain"))) /dev/zero | tr '\0' 'x' >> "$R/usr/bin/bigname"
printf 'libgtk-4.so.1' >> "$R/usr/bin/bigname"
cp "$R/usr/bin/plain" "$R/usr/bin/bigwide"
head -c $((1048576 * 3)) /dev/zero | tr '\0' 'x' >> "$R/usr/bin/bigwide"
cp "$R/usr/bin/plain" "$R/usr/bin/pastcap"
head -c $((66 * 1048576)) /dev/zero >> "$R/usr/bin/pastcap"
printf 'libgtk-4.so.1' >> "$R/usr/bin/pastcap"

# not ELF, cut, 32-bit, broken
printf '#!/bin/sh\necho hi\n' > "$R/usr/bin/script"
head -c 100 "$R/usr/bin/viamid" > "$R/usr/bin/cut"
cp "$R/usr/bin/viamid" "$R/usr/bin/elf32"
printf '\001' | dd of="$R/usr/bin/elf32" bs=1 seek=4 conv=notrunc 2>/dev/null
cp "$R/usr/bin/viamid" "$R/usr/bin/broken"
printf '\377\377\377\377\377\377\377\177' | dd of="$R/usr/bin/broken" bs=1 seek=32 conv=notrunc 2>/dev/null
dd if=/dev/zero of="$R/usr/bin/broken2" bs=1 count=300 2>/dev/null
printf '\177ELF\002\001' | dd of="$R/usr/bin/broken2" conv=notrunc 2>/dev/null
: > "$R/usr/bin/empty"

# t NAME FILE EXPECT: guard-libs with the tree as root, exit 0 (EXPECT yes) or 1 (no)
t() {
	python3 -I "$GL" "$R" "$2" > "$W/out" 2>"$W/err"
	_c=$?
	if [ "$3" = yes ]; then
		[ "$_c" = 0 ] && ok "$1 ($(cat "$W/out"))" || bad "$1 (exit $_c, $(cat "$W/err"))"
	else
		[ "$_c" = 1 ] && [ ! -s "$W/err" ] && ok "$1" || bad "$1 (exit $_c, $(cat "$W/err"))"
	fi
}
t "a program naming GTK 3 itself"                       "$R/usr/bin/direct" yes
t "GTK 3 through an intermediate library"               "$R/usr/bin/viamid" yes
t "GTK 3 through a library behind an absolute link"     "$R/usr/bin/vialink" yes
t "Qt 5 through a library"                              "$R/usr/bin/viaqt" yes
t "GTK 4 through a library found by RUNPATH"            "$R/usr/bin/withrunpath" yes
t "... by RPATH"                                        "$R/usr/bin/withrpath" yes
t "... by RUNPATH with \$ORIGIN"                        "$R/opt/app/bin/withorigin" yes
t "the same library without RUNPATH isn't found"        "$R/usr/bin/norunpath" no
t "a program with no GUI libraries"                     "$R/usr/bin/plain" no
t "(1.16.0) a program that needs a terminal library (libvte) counts" "$R/usr/bin/terminal" yes
python3 -I "$GL" "$R" "$R/usr/bin/terminal" > "$W/out" 2>/dev/null
same "... marked as one with a terminal's library" "$(cat "$W/out")" "libgtk-3.so.0 terminal"
python3 -I "$GL" "$R" "$R/usr/bin/direct" > "$W/out" 2>/dev/null
same "... a program without one isn't marked" "$(cat "$W/out")" "libgtk-3.so.0"
t "GTK 2 without its at-spi module in the tree: not counted" "$R/usr/bin/gtk2" no
t "a program naming GTK 3 and nothing else" "$R/usr/bin/named-gone" yes
t "dlopen: a program naming GTK 3 as text"              "$R/usr/bin/dlgtk" yes
t "dlopen: the name is in a library it needs (Qt 6)"    "$R/usr/bin/dlviamid" yes
t "the name split over a 1 MiB chunk border"            "$R/usr/bin/bigname" yes
t "a big file without a name"                           "$R/usr/bin/bigwide" no
t "the name past the 64 MiB cap isn't looked for"       "$R/usr/bin/pastcap" no
t "dlopen of GTK 2 only: not counted"                   "$R/usr/bin/dlgtk2" no
t "(1.16.0) dlopen of GTK 3 and a terminal library: counts" "$R/usr/bin/dlterm" yes
python3 -I "$GL" "$R" "$R/usr/bin/dlterm" > "$W/out" 2>/dev/null
same "... marked (the name as text)" "$(cat "$W/out")" "libgtk-3.so terminal"
t "a library that is missing is skipped"                "$R/usr/bin/gone" no
t "a script (not ELF)"                                  "$R/usr/bin/script" no
t "a cut file"                                          "$R/usr/bin/cut" no
t "a 32-bit ELF header"                                 "$R/usr/bin/elf32" no
t "a program header table pointing past the file"       "$R/usr/bin/broken" no
t "a short broken ELF"                                  "$R/usr/bin/broken2" no
t "an empty file"                                       "$R/usr/bin/empty" no
t "a file that isn't there"                             "$R/usr/bin/nothing" no
python3 -I "$GL" "$R" >/dev/null 2>&1; same "no arguments: exit 2" "$?" 2
# several files: any one
python3 -I "$GL" "$R" "$R/usr/bin/plain" "$R/usr/bin/viamid" >/dev/null; same "several files: one is enough" "$?" 0
# the root given as "/" with files of the host: no crash (an absolute link would point into the host)
python3 -I "$GL" / /bin/sh >/dev/null 2>&1; [ $? -le 1 ] && ok "root / with a host file" || bad "root / with a host file"

# my-guard on the tree: its list
cat > "$R/etc/my-panel/menu" <<'EOF'
Viamid|viamid|x
Plain|plain|x
Terminal|terminal|x
Named|named-gone|x
Script|scrgtk|x
ScriptNo|scrno|x
ScriptOwn|scrown|x
Qt|viaqt|x
Dlopen|dlgtk|x
Dlviamid|dlviamid|x
Dlnone|dlgtk2|x
Gtk2|gtk2|x
EOF
mkdir -p "$R/usr/lib/scrapp"
cp "$R/usr/bin/viamid" "$R/usr/lib/scrapp/gui.bin"
cp "$R/usr/bin/plain" "$R/usr/lib/scrapp/cli.bin"
printf '#!/bin/sh\n# my-guard-also: /usr/lib/scrapp/gui.bin\nexec /usr/lib/scrapp/gui.bin "$@"\n' > "$R/usr/bin/scrgtk"
printf '#!/bin/sh\n# my-guard-also: /usr/lib/scrapp/cli.bin\nexec /usr/lib/scrapp/cli.bin "$@"\n' > "$R/usr/bin/scrno"
printf '#!/bin/sh\n# uses libgtk-3.so.0 by itself\nexec true\n' > "$R/usr/bin/scrown"
chmod 755 "$R/usr/bin/scrgtk" "$R/usr/bin/scrno" "$R/usr/bin/scrown"
# the programs must be readable for this test's user in .my-guard (root only in the image)
sh "$GUARD" "$R" > "$W/guard.out" 2>&1
same "my-guard runs" "$?" 0
L=$R/var/lib/my-guard/accessible
[ -f "$L" ] && ok "the list is written" || bad "the list is written"
has() { grep -qx "$2" "$L" 2>/dev/null && r=yes || r=no; same "$1" "$r" "$3"; }
has "listed: GTK through two libraries"       /usr/bin/viamid yes
has "listed: Qt through a library"            /usr/bin/viaqt yes
has "listed: it names GTK itself" /usr/bin/named-gone yes
has "listed: dlopen of GTK by name (1.13.0)"  /usr/bin/dlgtk yes
has "listed: dlopen in a library it needs (1.13.0)" /usr/bin/dlviamid yes
has "not listed: dlopen of GTK 2 only"        /usr/bin/dlgtk2 no
has "not listed: no GUI libraries"            /usr/bin/plain no
has "(1.16.0) listed, marked: a terminal's libraries" "/usr/bin/terminal terminal" yes
has "... not without the mark"                /usr/bin/terminal no
has "not listed: GTK 2 without its at-spi module" /usr/bin/gtk2 no
has "listed: a script by the program it names" /usr/bin/scrgtk yes
has "not listed: a script naming a plain program" /usr/bin/scrno no
has "listed: a script naming the libraries (old rule)" /usr/bin/scrown yes
[ -f "$R/usr/bin/.my-guard/viamid" ] && ok "viamid is guarded (the program is in .my-guard)" || bad "viamid is guarded"
[ -f "$R/usr/lib/scrapp/.my-guard/gui.bin" ] && ok "the script's program is closed" || bad "the script's program is closed"
# again: the same list (the closed program is read from .my-guard, a guard from its own place)
cp "$L" "$W/list1"
sh "$GUARD" "$R" >/dev/null 2>&1
cmp -s "$L" "$W/list1" && ok "a second run gives the same list" || bad "a second run gives the same list"
# without python3 on the path: the old rule only
mkdir -p "$W/nopy"
for c in sh awk sed grep head tr cat chmod chown mkdir mv rm rmdir ln readlink id sort wc cp dirname; do
	p=$(command -v "$c") && ln -sf "$p" "$W/nopy/$c"
done
PATH=$W/nopy /bin/sh "$GUARD" "$R" >/dev/null 2>&1
has "no python3: the one that names GTK itself stays" /usr/bin/named-gone yes
has "no python3: no list by libraries" /usr/bin/viamid no
sh "$GUARD" "$R" >/dev/null 2>&1
has "python3 again: found again" /usr/bin/viamid yes

# (1.16.0) GTK 2's at-spi module in the tree: GTK 2 counts, by its libraries
# and by name (dlopen)
mkdir -p "$R/usr/lib/gtk-2.0/modules"
: > "$R/usr/lib/gtk-2.0/modules/libatk-bridge.so"
t "GTK 2 with its at-spi module in the tree"            "$R/usr/bin/.my-guard/gtk2" yes
t "... dlopen of GTK 2 by name too (guarded by now)"   "$R/usr/bin/.my-guard/dlgtk2" yes
sh "$GUARD" "$R" >/dev/null 2>&1
has "listed: GTK 2 with its at-spi module"   /usr/bin/gtk2 yes
has "listed: dlopen of GTK 2 with its module" /usr/bin/dlgtk2 yes

echo
if [ "$FAILS" = 0 ]; then echo "all passed"; else echo "$FAILS FAILED"; exit 1; fi
