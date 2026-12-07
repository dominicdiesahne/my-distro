/*
 * 1.13.0: the path and mount logic of my-share (settings/my-share.c) that
 * needs no window, so tests/t_share_path.sh can compile and test it on the
 * host. Only GLib.
 *
 * An smb://server/share/sub/dir link mounts only sub/dir (mount.cifs
 * //server/share/sub/dir sets the prefix path) at
 * /media/SERVER-SHARE~sub~dir (login/my-power.c). A mount that shows the
 * whole share or a parent folder of the link is reused instead.
 */
#ifndef MY_SHARE_PATH_H
#define MY_SHARE_PATH_H

#include <glib.h>
#include <string.h>

/* Longest path (bytes) that is mounted on its own: the mount point's name
 * (/media/SERVER-SHARE~a~b) has to fit in a file name. Same in my-power. */
#define SHARE_PATH_MAX 150

/* May this folder name be part of a mount's path? Valid UTF-8, no control
 * characters, none of , " ' \ : * ? < > | ~ (commas and quotes would go to
 * mount.cifs's options; ~ separates the names in /media), not "." / "..".
 * Same rule in my-power, which decides in the end. */
static gboolean share_name_ok(const char *s)
{
	if (!*s || !strcmp(s, ".") || !strcmp(s, "..") || !g_utf8_validate(s, -1, NULL))
		return FALSE;
	for (; *s; s++)
		if ((unsigned char)*s < 0x20 || *s == 0x7f || strchr(",\"'\\:*?<>|~", *s))
			return FALSE;
	return TRUE;
}

/* The folder of a link (what follows SHARE/, already decoded) in its plain
 * form "a/b/c" (empty parts and "." dropped), to mount on its own: g_free
 * it. NULL if it must not be: it goes up (".."), has a name that isn't ok,
 * or is too long. The caller then mounts the whole share, as before 1.13.0
 * (and open_folder shows a path with ".." as the top folder, with a note).
 * An empty path gives "". */
static char *share_clean_sub(const char *rest)
{
	char **parts = g_strsplit(rest ? rest : "", "/", -1);
	GString *out = g_string_new("");
	gboolean ok = TRUE;

	for (int i = 0; parts[i] && ok; i++) {
		if (!*parts[i] || !strcmp(parts[i], "."))
			continue;
		if (!share_name_ok(parts[i])) {
			ok = FALSE;
			break;
		}
		if (out->len)
			g_string_append_c(out, '/');
		g_string_append(out, parts[i]);
	}
	g_strfreev(parts);
	if (!ok || out->len > SHARE_PATH_MAX) {
		g_string_free(out, TRUE);
		return NULL;
	}
	return g_string_free(out, FALSE);
}

/* 1.15.0: the mount point of the share UNC ("//server/share[/sub/dir]") as
 * my-power (mount_name) makes it: /media/server-share~sub~dir. A space, $
 * and % in a name become %20, %24 and %25, so different names never share a
 * mount point (names without them stay as they are). LEGACY: the name
 * before 1.15.0, where a space and $ became _; a share mounted that way
 * before an update is still found under it. g_free it. */
static char *share_mount_name(const char *unc, gboolean legacy)
{
	GString *o = g_string_new("/media/");
	const char *slash = strchr(unc + 2, '/');

	for (const char *c = unc + 2; *c; c++)
		if (*c == '/')
			g_string_append_c(o, c == slash ? '-' : '~');
		else if (legacy && (*c == ' ' || *c == '$'))
			g_string_append_c(o, '_');
		else if (!legacy && (*c == ' ' || *c == '$' || *c == '%'))
			g_string_append_printf(o, "%%%02X", (unsigned char)*c);
		else
			g_string_append_c(o, *c);
	return g_string_free(o, FALSE);
}

/* /proc/mounts writes a space, tab, newline and backslash as \040 \011 \012
 * \134: back to the characters (g_free) */
static char *share_unescape(const char *s)
{
	GString *o = g_string_new("");

	for (; *s; s++)
		if (s[0] == '\\' && s[1] >= '0' && s[1] <= '3' && g_ascii_isdigit(s[2]) &&
		    g_ascii_isdigit(s[3])) {
			g_string_append_c(o, (char)(((s[1] - '0') << 6) | ((s[2] - '0') << 3) | (s[3] - '0')));
			s += 3;
		} else
			g_string_append_c(o, *s);
	return g_string_free(o, FALSE);
}

/* The folder inside the share that a cifs mount shows: from its source
 * (//server/share/sub/dir) or, if that has no folder, from the option
 * prefixpath=sub/dir (g_free). NULL if the source isn't //server/share...;
 * "?" (matches no link) if the folder is not a plain one. *server and
 * *share get the names (g_free). */
static char *share_mount_path(const char *source, const char *opts, char **server, char **share)
{
	char *src = share_unescape(source), *p, *s2, *path = NULL, *clean;

	g_strdelimit(src, "\\", '/');
	*server = *share = NULL;
	if (strncmp(src, "//", 2) != 0) {
		g_free(src);
		return NULL;
	}
	p = src + 2;
	s2 = strchr(p, '/');
	if (!s2 || !s2[1]) {
		g_free(src);
		return NULL;
	}
	*server = g_strndup(p, s2 - p);
	p = s2 + 1;
	s2 = strchr(p, '/');
	*share = s2 ? g_strndup(p, s2 - p) : g_strdup(p);
	path = g_strdup(s2 ? s2 + 1 : "");
	if (!*path && opts) {
		char **o = g_strsplit(opts, ",", -1);

		for (int i = 0; o[i]; i++)
			if (g_str_has_prefix(o[i], "prefixpath=")) {
				g_free(path);
				path = share_unescape(o[i] + 11);
				g_strdelimit(path, "\\", '/');
			}
		g_strfreev(o);
	}
	g_free(src);
	clean = share_clean_sub(path);
	g_free(path);
	return clean ? clean : g_strdup("?");
}

/* A mount to reuse for the folder SUB (share_clean_sub's form) of the share
 * UNC ("//server/share"), from the text of /proc/mounts: a mount directly
 * in /media that shows the whole share, SUB or a folder above SUB, the
 * deepest of them. Returns its mount point (g_free), and in *inside where
 * SUB is inside of it ("" if SUB is its top; g_free). NULL if there is none.
 * Server and share names compare without regard to case. */
static char *share_find_mount(const char *mounts, const char *unc, const char *sub, char **inside)
{
	char **lines = g_strsplit(mounts, "\n", -1), *best = NULL, *want_srv, *want_share;
	int best_len = -1;
	const char *slash = strchr(unc + 2, '/');

	*inside = NULL;
	want_srv = g_strndup(unc + 2, slash - unc - 2);
	want_share = g_strdup(slash + 1);
	for (int i = 0; lines[i]; i++) {
		char **f = g_strsplit(lines[i], " ", 5);

		if (f[0] && f[1] && f[2] && f[3]) {
			char *dir = share_unescape(f[1]), *srv, *shr;
			char *path = share_mount_path(f[0], f[3], &srv, &shr);

			if (path && g_str_has_prefix(dir, "/media/") && dir[7] && !strchr(dir + 7, '/') &&
			    !g_ascii_strcasecmp(srv, want_srv) && !g_ascii_strcasecmp(shr, want_share)) {
				int len = strlen(path);
				gboolean covers = !len || !strcmp(path, sub) ||
				                  (g_str_has_prefix(sub, path) && sub[len] == '/');

				if (covers && len > best_len) {
					g_free(best);
					g_free(*inside);
					best = g_strdup(dir);
					best_len = len;
					*inside = g_strdup(!len ? sub : sub[len] ? sub + len + 1 : "");
				}
			}
			g_free(srv);
			g_free(shr);
			g_free(path);
			g_free(dir);
		}
		g_strfreev(f);
	}
	g_strfreev(lines);
	g_free(want_srv);
	g_free(want_share);
	return best;
}

#endif
