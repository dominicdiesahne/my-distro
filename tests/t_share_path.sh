#!/bin/bash
# Network share's smb:// folder handling (1.13.0) without a VM: which part of
# a link is mounted on its own (settings/my-share-path.h: ".." and odd names
# make it the whole share), and which existing mount a link reuses (the whole
# share, a folder above, or the folder itself; /proc/mounts with the folder in
# the source or in prefixpath=, \040 for spaces). Also compiles my-power.c's
# mount-share and checks that it refuses bad paths before it mounts anything.
# Needs gcc and the GLib headers: bash tests/t_share_path.sh
# The mounting itself is checked on the live system (tests/t_live.py).
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
SRC=$HERE/..
W=$(mktemp -d)
trap 'rm -rf "$W"' EXIT
cat > "$W/t.c" <<'EOF'
#include <stdio.h>
#include "my-share-path.h"

static int fails;

static void is(const char *name, const char *got, const char *want)
{
	int ok = (!got && !want) || (got && want && !strcmp(got, want));

	printf("%s %s", ok ? "PASS" : "FAIL", name);
	if (!ok)
		printf(" (got %s, want %s)", got ? got : "NULL", want ? want : "NULL");
	printf("\n");
	fails += !ok;
}

static void clean(const char *in, const char *want)
{
	char *g = share_clean_sub(in);

	is(in, g, want);
	g_free(g);
}

static void find(const char *name, const char *mounts, const char *sub, const char *want_dir,
                 const char *want_inside)
{
	char *inside, *dir = share_find_mount(mounts, "//nas/files", sub, &inside);

	is(name, dir, want_dir);
	if (want_dir)
		is(name, inside, want_inside);
	g_free(dir);
	g_free(inside);
}

int main(void)
{
	char *c;

	clean("", "");
	clean("photos", "photos");
	clean("photos/2024 holiday/", "photos/2024 holiday");
	clean("photos//a/./b", "photos/a/b");
	clean("Fotos/Zürich", "Fotos/Zürich");
	clean("photos/../../etc", NULL);
	clean("..", NULL);
	clean("a/..", NULL);
	clean("a,b", NULL);
	clean("a\"b", NULL);
	clean("a'b", NULL);
	clean("a\\b", NULL);
	clean("a~b", NULL);
	clean("a\tb", NULL);
	clean("a\xff" "b", NULL);
	/* "..." and ". ." are ordinary names */
	clean(".../x", ".../x");
	c = g_strnfill(SHARE_PATH_MAX, 'x');
	clean(c, c);
	g_free(c);
	c = g_strnfill(SHARE_PATH_MAX + 1, 'x');
	clean(c, NULL);
	g_free(c);

	const char *m =
		"tmpfs /run tmpfs rw 0 0\n"
		"//nas/files /media/nas-files cifs rw,uid=1000 0 0\n"
		"//nas/files/photos /media/nas-files~photos cifs rw 0 0\n"
		"//nas/files /media/nas-files~docs~x cifs rw,prefixpath=docs/x,guest 0 0\n"
		"//nas/files/a\\040b /media/nas-files~a_b cifs rw 0 0\n"
		"//nas/other/photos /media/nas-other~photos cifs rw 0 0\n"
		"//NAS/FILES/Zürich /media/nas-files~Zürich cifs rw 0 0\n"
		"//nas/files/up /media/sub/dir cifs rw 0 0\n";
	find("whole share, link to its top", m, "", "/media/nas-files", "");
	find("a folder of the whole share", m, "docs", "/media/nas-files", "docs");
	find("the folder itself (source)", m, "photos", "/media/nas-files~photos", "");
	find("below a folder: deepest mount", m, "photos/2024/x", "/media/nas-files~photos", "2024/x");
	find("the folder itself (prefixpath)", m, "docs/x", "/media/nas-files~docs~x", "");
	find("below the prefixpath folder", m, "docs/x/y/z", "/media/nas-files~docs~x", "y/z");
	find("a sibling of a mounted folder: whole share", m, "docs/y", "/media/nas-files", "docs/y");
	find("a name that only starts the same", m, "photos2", "/media/nas-files", "photos2");
	find("space (\\040 in the source)", m, "a b/c", "/media/nas-files~a_b", "c");
	find("non-ASCII, names without regard to case", m, "Zürich/x", "/media/nas-files~Zürich", "x");
	find("another share is not used", "//nas/other /media/nas-other cifs rw 0 0\n", "x", NULL, NULL);
	find("another server is not used", "//nas2/files /media/nas2-files cifs rw 0 0\n", "x", NULL, NULL);
	find("a mount outside /media is not used", "//nas/files /mnt/x cifs rw 0 0\n", "x", NULL, NULL);
	find("a mount deeper in /media is not used", "//nas/files /media/a/b cifs rw 0 0\n", "x", NULL, NULL);
	find("no mounts", "", "x", NULL, NULL);
	/* a link that can't be mounted alone looks for the whole share only */
	find("whole share only", "//nas/files/photos /media/nas-files~photos cifs rw 0 0\n", "", NULL, NULL);
	printf("%s\n", fails ? "FAILED" : "ALL PASSED");
	return fails != 0;
}
EOF
gcc -Wall -Wextra -o "$W/t" "$W/t.c" -I"$SRC/settings" $(pkg-config --cflags --libs glib-2.0) || exit 1
"$W/t" || rc=1

# my-power.c compiles (as the image builds it) and refuses bad paths
# (before reading a password or mounting anything: exit code 2)
gcc -Wall -Wextra -o "$W/my-power" "$SRC/login/my-power.c" || exit 1
for bad in "//nas/files/a,b" "//nas/files/../x" "//nas/files/a/../x" "//nas/files/a//b" \
	"//nas/files/" "//nas/files/a/" "//nas/files/a\"b" "//nas/files/a~b" "//nas/files/./x" \
	"//nas/fi,les/a" "//na,s/files/a" "nas/files" "//nas" "//nas/files/$(printf 'x%.0s' $(seq 200))"; do
	"$W/my-power" mount-share "$bad" </dev/null >/dev/null 2>&1
	rc2=$?
	if [ $rc2 = 2 ]; then echo "PASS my-power refuses ${bad:0:40}"; else echo "FAIL my-power ${bad:0:40} (exit $rc2)"; rc=1; fi
done
exit ${rc:-0}
