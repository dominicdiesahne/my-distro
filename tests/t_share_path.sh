#!/bin/bash
# Network share's smb:// folder handling (1.13.0) without a VM: which part of
# a link is mounted on its own (settings/my-share-path.h: ".." and odd names
# make it the whole share), and which existing mount a link reuses (the whole
# share, a folder above, or the folder itself; /proc/mounts with the folder in
# the source or in prefixpath=, \040 for spaces). Also compiles my-power.c's
# mount-share and checks that it refuses bad paths before it mounts anything.
# 1.15.0: the mount point's name (a space, $ and % are %20, %24, %25, so
# "a b" and "a_b" differ; the old name with _ is still found), the same
# in my-share-path.h and my-power.c.
# 1.16.0: my-power mount-share --smb1 adds vers=1.0 (and only then), and
# refuses the same bad paths with it.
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

static void name(const char *unc, const char *want, const char *want_legacy)
{
	char *n = share_mount_name(unc, FALSE), *l = share_mount_name(unc, TRUE);

	is(unc, n, want);
	is(unc, l, want_legacy);
	g_free(n);
	g_free(l);
}

int main(void)
{
	char *c;

	/* 1.15.0 names; plain names are as before */
	name("//nas/files", "/media/nas-files", "/media/nas-files");
	name("//nas/files/photos/2024", "/media/nas-files~photos~2024", "/media/nas-files~photos~2024");
	name("//nas/files/a b", "/media/nas-files~a%20b", "/media/nas-files~a_b");
	name("//nas/files/a_b", "/media/nas-files~a_b", "/media/nas-files~a_b");
	name("//nas/files/a$b", "/media/nas-files~a%24b", "/media/nas-files~a_b");
	name("//nas/files/a%20b", "/media/nas-files~a%2520b", "/media/nas-files~a%20b");
	name("//nas/My Share$", "/media/nas-My%20Share%24", "/media/nas-My_Share_");
	name("//nas/Zürich/ä x", "/media/nas-Zürich~ä%20x", "/media/nas-Zürich~ä_x");
	{
		const char *u[] = { "//nas/f/a b", "//nas/f/a_b", "//nas/f/a$b", "//nas/f/a%20b", "//nas/f/a%2520b",
		                    "//nas/f/a b/c", "//nas/f/a_b/c", "//nas/f/a/b" };
		int clash = 0;

		for (int i = 0; i < 8; i++)
			for (int j = i + 1; j < 8; j++) {
				char *x = share_mount_name(u[i], FALSE), *y = share_mount_name(u[j], FALSE);

				clash += !strcmp(x, y);
				g_free(x);
				g_free(y);
			}
		is("distinct names, distinct mount names", clash ? "clash" : "none", "none");
	}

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
	/* a share mounted under the pre-1.15.0 name (_) or the new one (%20) is found by its source */
	find("new name (%20)", "//nas/files/a\\040b /media/nas-files~a%20b cifs rw 0 0\n", "a b/c", "/media/nas-files~a%20b", "c");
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

# 1.15.0: my-power.c's mount_name gives the same names as share_mount_name
cat > "$W/t2.c" <<'EOF2'
#include <stdio.h>
#define main my_power_main
#include "my-power.c"
#undef main
#include "my-share-path.h"

int main(void)
{
	const char *u[] = { "//nas/files", "//nas/files/photos/2024", "//nas/files/a b", "//nas/files/a_b",
	                    "//nas/files/a$b", "//nas/files/a%20b", "//nas/My Share$",
	                    "//nas/Z\xc3\xbcrich/\xc3\xa4 x", "//a-b/c.d/e f/g%h/i$" };
	int bad = 0;
	char out[PATH_MAX];

	for (unsigned i = 0; i < sizeof u / sizeof *u; i++)
		for (int legacy = 0; legacy < 2; legacy++) {
			char *w = share_mount_name(u[i], legacy);
			int ok = mount_name(u[i], legacy, out, sizeof out) && !strcmp(out, w);

			printf("%s my-power name %s%s -> %s\n", ok ? "PASS" : "FAIL", legacy ? "(old) " : "", u[i], out);
			bad += !ok;
			g_free(w);
		}
	/* too long for a file name: refused (the folder above is then mounted) */
	{
		char big[600] = "//nas/files/";
		int ok;

		memset(big + 12, ' ', 100);
		big[112] = '\0';
		ok = !mount_name(big, 0, out, sizeof out) && mount_name(big, 1, out, sizeof out);
		printf("%s my-power: 100 spaces are too long (300 bytes) but fit as _\n", ok ? "PASS" : "FAIL");
		bad += !ok;
	}
	/* 1.16.0: vers=1.0 only with --smb1 (an old server); else mount.cifs's own choice */
	{
		char o[256];
		int ok;

		mount_opts(o, sizeof o, 1000, 1000, "anna", 1);
		ok = strstr(o, "username=anna,vers=1.0") != NULL;
		printf("%s my-power --smb1: vers=1.0 (%s)\n", ok ? "PASS" : "FAIL", o);
		bad += !ok;
		mount_opts(o, sizeof o, 1000, 1000, NULL, 0);
		ok = !strstr(o, "vers=") && strstr(o, ",guest");
		printf("%s my-power without --smb1: no vers= (%s)\n", ok ? "PASS" : "FAIL", o);
		bad += !ok;
	}
	return bad != 0;
}
EOF2
gcc -w -I"$SRC/settings" -I"$SRC/login" -o "$W/t2" "$W/t2.c" $(pkg-config --cflags --libs glib-2.0) || exit 1
"$W/t2" || rc=1

# my-power.c compiles (as the image builds it) and refuses bad paths
# (before reading a password or mounting anything: exit code 2)
gcc -Wall -Wextra -o "$W/my-power" "$SRC/login/my-power.c" || exit 1
for bad in "//nas/files/a,b" "//nas/files/../x" "//nas/files/a/../x" "//nas/files/a//b" \
	"//nas/files/" "//nas/files/a/" "//nas/files/a\"b" "//nas/files/a~b" "//nas/files/./x" \
	"//nas/fi,les/a" "//na,s/files/a" "nas/files" "//nas" "//nas/files/$(printf 'x%.0s' $(seq 200))"; do
	"$W/my-power" mount-share "$bad" </dev/null >/dev/null 2>&1
	rc2=$?
	if [ $rc2 = 2 ]; then echo "PASS my-power refuses ${bad:0:40}"; else echo "FAIL my-power ${bad:0:40} (exit $rc2)"; rc=1; fi
	# 1.16.0: the same with --smb1 in front
	"$W/my-power" mount-share --smb1 "$bad" </dev/null >/dev/null 2>&1
	rc2=$?
	if [ $rc2 = 2 ]; then echo "PASS my-power --smb1 refuses ${bad:0:40}"; else echo "FAIL my-power --smb1 ${bad:0:40} (exit $rc2)"; rc=1; fi
done
# --smb1 without a share, or with too many words: the usage (exit 2)
for args in "--smb1" "--smb1 //nas/files anna extra"; do
	"$W/my-power" mount-share $args </dev/null >/dev/null 2>"$W/err"
	rc2=$?
	if [ $rc2 = 2 ] && grep -q usage "$W/err"; then echo "PASS my-power mount-share $args: usage"
	else echo "FAIL my-power mount-share $args (exit $rc2)"; rc=1; fi
done
exit ${rc:-0}
