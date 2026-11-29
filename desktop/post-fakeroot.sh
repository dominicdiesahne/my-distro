#!/bin/sh
# Runs while Buildroot makes each image (ISO, update package), after it has
# added the users (users.table) and set the files' owners and permissions,
# just before packing. $1 = the folder with the finished root filesystem.
set -e
T="$1"

# 1.7.0: the guarded programs' folders (.my-guard) belong to root and the
# group my-guard (users.table; only here it exists, and only here files can
# be given to root), and my-guard-exec runs with that group (setgid). The
# programs were moved there in post-build.sh; my-guard sets the owners.
sh "$T/usr/sbin/my-guard" "$T"
grep -q '^my-guard:' "$T/etc/group" || { echo "post-fakeroot: the group my-guard is missing"; exit 1; }
[ -g "$T/usr/libexec/my-guard-exec" ] || { echo "post-fakeroot: my-guard-exec is not setgid"; exit 1; }

# Factory reset (my-reset): the first state of everything that updates keep
# (users and passwords, home folders, settings in /etc, /var, ...), copied
# from this fresh image with owners and permissions. A reset puts these
# copies back; every update brings the new version's. Only root may look
# inside (the password files are in it).
F="$T/usr/share/my-distro/factory"
rm -rf "$F"
mkdir -p "$F"
chmod 700 "$F"
python3 "$T/usr/bin/my-update" keep-list | while read -r k; do
	case "$k" in
	tmp|run|proc|sys|dev|mnt|media|lost+found|boot/*|.my-update|etc/fstab) continue ;;
	esac
	[ -e "$T/$k" ] || [ -L "$T/$k" ] || continue
	mkdir -p "$F/$(dirname "$k")"
	cp -a "$T/$k" "$F/$k"
done
grep -q '^root:' "$F/etc/shadow" || { echo "post-fakeroot: factory copy failed"; exit 1; }

# The system's own files, for my-pkg (the Software app): a package may never
# replace or remove one of them. Paths relative to /, files and links.
( cd "$T" && find . \( -type f -o -type l \) ! -path './usr/share/my-distro/factory/*' |
	sed 's|^\./||' | LC_ALL=C sort ) | gzip -9n >"$T/usr/share/my-distro/base-files.gz"
