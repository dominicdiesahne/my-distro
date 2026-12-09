/*
 * my-share: opens a shared folder of a Windows PC or a NAS (SMB/CIFS) in
 * the file manager (GTK 3). Start menu, "Network share", or:
 *
 *     my-share [smb://[USER@]SERVER[/SHARE[/FOLDER]] | \\SERVER[\SHARE[\FOLDER]]]
 *
 * 1.3.0: smb:// addresses open here from anywhere: links (xdg-open, this is
 * the handler of x-scheme-handler/smb) and the file manager's address bar
 * (a patch to PCManFM, desktop/patches/pcmanfm). A folder inside the share
 * opens after the share is mounted; a share that is mounted already opens
 * at once, without this window.
 *
 * 1.4.0: the window lists the servers of the network (Samba servers and
 * NAS by mDNS, Windows PCs by WS-Discovery: /usr/lib/my-distro/find-servers);
 * a click puts the server's address in, the share's name goes after it.
 *
 * 1.6.0: and lists the server's shared folders (/usr/lib/my-distro/
 * list-shares, as a guest or with the user name and password typed below);
 * a click on one puts its whole address in.
 *
 * 1.7.0: an address with a server but no share (smb://SERVER, smb://USER@SERVER,
 * \\SERVER) lists that server's shared folders at once, the same way as a
 * click on the server.
 *
 * 1.10.0: smb://SERVER/SHARE/SUB/DIR (%20 and the like decoded) mounts the
 * whole share as before and then opens the file manager at SUB/DIR inside
 * the mount; a link to a file opens its folder; a path that isn't there
 * opens the share's top folder, with a notification saying so.
 *
 * 1.12.0: a link to a file opens its folder with the file selected
 * (`pcmanfm --select FILE`, our PCManFM patch 0002).
 *
 * 1.13.0: a link with a folder, smb://SERVER/SHARE/sub/dir, mounts only that
 * folder (mount.cifs //SERVER/SHARE/sub/dir, the prefix path) at
 * /media/SERVER-SHARE~sub~dir; a link to a file mounts its folder (the
 * server says no to a file as the folder, then my-power tries the folder
 * above). A mount of the whole share or of a folder above the link is
 * reused instead, a link with ".." or odd characters in the folder mounts
 * the whole share as before. The rules are in my-share-path.h.
 *
 * 1.16.0: a server that speaks only SMB 1 (old NAS, Windows XP, old Samba)
 * is listed too (list-shares tries SMB 1 when there's no SMB 2 answer, and
 * only if the server offers nothing newer); the window says "old protocol,
 * SMB 1" under its folders, and it is mounted with vers=1.0 (my-power
 * mount-share --smb1). A share of a server that wasn't listed is mounted as
 * before; if that fails, "list-shares --probe" asks which protocol it
 * speaks, and an SMB 1 one is mounted again with --smb1 (a notification
 * says so). Test hook: MY_SHARE_MOUNT_LOG=file gets my-power's arguments.
 *
 * You type the share's address, a user name and password (empty = as a
 * guest). "my-power mount-share" (setuid root, see login/my-power.c) mounts
 * it with mount.cifs at /media/SERVER-SHARE, so that only you can open it;
 * the password goes to it on its standard input. Then PCManFM shows it.
 * To disconnect: right-click the folder in /media, Eject (or my-eject).
 *
 * This PC doesn't share anything itself: the firewall lets no one in.
 */
#include <gtk/gtk.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "i18n.h"
#include "my-share-path.h"

static GtkWidget *win, *addr, *user, *pass, *status, *connect_btn;

/* The part of an address after "smb://[user@]" (the user name in *user, if
 * given: g_free it), slashes trimmed at both ends and \ as /. S is changed
 * and the result points into it. */
static char *addr_start(char *s, char **user)
{
	char *p = s, *slash, *at;

	g_strdelimit(s, "\\", '/');
	if (g_ascii_strncasecmp(p, "smb://", 6) == 0) {
		char *u;

		p += 6;
		/* %20 and the like in links */
		if ((u = g_uri_unescape_string(p, NULL))) {
			memmove(s, u, strlen(u) + 1);
			p = s;
			g_free(u);
		}
		/* user@server */
		slash = strchr(p, '/');
		if ((at = strchr(p, '@')) && (!slash || at < slash)) {
			if (user)
				*user = g_strndup(p, at - p);
			p = at + 1;
		}
	}
	while (*p == '/')
		p++;
	while (*p && p[strlen(p) - 1] == '/')
		p[strlen(p) - 1] = '\0';
	return p;
}

/* "smb://[user@]srv/share/dir/", "\\srv\share\dir" or "srv/share" ->
 * "//srv/share", with the folder inside the share ("dir", or "") in *rest
 * and the user name of the address (or NULL) in *user, if those are given
 * (g_free them). NULL if it doesn't name a server and a share. */
static char *unc_of(const char *in, char **rest, char **user)
{
	char *s = g_strstrip(g_strdup(in)), *p, *out = NULL, *slash, *dir = NULL;

	if (rest)
		*rest = NULL;
	if (user)
		*user = NULL;
	p = addr_start(s, user);
	if (*p && (slash = strchr(p, '/')) && slash[1]) {
		char *deeper = strchr(slash + 1, '/');

		if (deeper) {
			dir = g_strdup(deeper + 1);
			*deeper = '\0';
		}
		out = g_strdup_printf("//%s", p);
	}
	if (rest && out)
		*rest = dir ? dir : g_strdup("");
	else
		g_free(dir);
	if (!out && user) {
		g_free(*user);
		*user = NULL;
	}
	g_free(s);
	return out;
}

/* 1.7.0: "smb://[user@]srv", "smb://srv/", "\\srv" or "srv" -> "srv", with
 * the user name of the address (or NULL) in *user (g_free them). NULL if
 * there is no server, or the address goes on to a share (then unc_of). */
static char *server_of(const char *in, char **user)
{
	char *s = g_strstrip(g_strdup(in)), *p, *out = NULL;

	if (user)
		*user = NULL;
	p = addr_start(s, user);
	if (*p && !strchr(p, '/') && !strpbrk(p, " \t"))
		out = g_strdup(p);
	/* the usual port is no part of the name (list-shares only speaks 445) */
	if (out && g_str_has_suffix(out, ":445") && strlen(out) > 4)
		out[strlen(out) - 4] = '\0';
	if (!out && user) {
		g_free(*user);
		*user = NULL;
	}
	g_free(s);
	return out;
}

/* Where my-power mounts it: /media/SERVER-SHARE (1.15.0: a space and $ as
 * %20 and %24; LEGACY: as _, how it was before) */
static char *mount_dir(const char *unc, gboolean legacy)
{
	return share_mount_name(unc, legacy);
}

static int is_mounted(const char *dir)
{
	char *text = NULL, **lines;
	int found = 0;

	if (!g_file_get_contents("/proc/mounts", &text, NULL, NULL))
		return 0;
	lines = g_strsplit(text, "\n", -1);
	for (int i = 0; lines[i] && !found; i++) {
		char **f = g_strsplit(lines[i], " ", 3);

		found = f[0] && f[1] && strcmp(f[1], dir) == 0;
		g_strfreev(f);
	}
	g_strfreev(lines);
	g_free(text);
	return found;
}

/* 1.13.0: the mount that shows the link's folder: the whole share, a folder
 * above REST or REST itself, as it is in /proc/mounts (or, as before, the
 * mount at /media/SERVER-SHARE, whatever its source). Returns its mount
 * point (g_free) and in *open_rest what to open inside it (g_free): the
 * rest as it is for a link that can't be mounted alone (".."), else the
 * part below the mount. NULL if nothing is mounted for it. */
static char *find_mount(const char *unc, const char *rest, char **open_rest)
{
	char *text = NULL, *sub = share_clean_sub(rest), *inside = NULL, *dir = NULL;

	*open_rest = NULL;
	if (g_file_get_contents("/proc/mounts", &text, NULL, NULL)) {
		dir = share_find_mount(text, unc, sub ? sub : "", &inside);
		g_free(text);
	}
	if (!dir) {
		char *whole = mount_dir(unc, FALSE), *old = mount_dir(unc, TRUE);

		/* (the name before 1.15.0: a share mounted before an update) */
		if (is_mounted(whole)) {
			dir = whole;
			whole = NULL;
		} else if (is_mounted(old)) {
			dir = old;
			old = NULL;
		}
		if (dir)
			inside = g_strdup(sub ? sub : "");
		g_free(whole);
		g_free(old);
	}
	if (dir)
		*open_rest = sub ? inside : g_strdup(rest ? rest : "");
	if (dir && sub)
		inside = NULL;
	g_free(inside);
	g_free(sub);
	return dir;
}

/* 1.10.0: a note on the desktop (this window may be gone at once) */
static void note(const char *title, const char *body)
{
	const char *argv[] = { "my-notify", "-i", "folder-remote", title, body, NULL };

	g_spawn_async(NULL, (char **)argv, NULL, G_SPAWN_SEARCH_PATH | G_SPAWN_STDOUT_TO_DEV_NULL |
	              G_SPAWN_STDERR_TO_DEV_NULL, NULL, NULL, NULL, NULL);
}

/* Does the path REST (inside a share) go up with ".." anywhere? */
static gboolean goes_up(const char *rest)
{
	char **parts = g_strsplit(rest, "/", -1);
	gboolean up = FALSE;

	for (int i = 0; parts[i]; i++)
		if (!strcmp(parts[i], ".."))
			up = TRUE;
	g_strfreev(parts);
	return up;
}

/* The file manager in DIR (where the share is mounted), or, 1.10.0, at REST
 * inside it (smb://server/share/sub/dir): a folder opens itself, a file
 * opens its folder with the file selected (1.12.0: pcmanfm --select), a
 * path that isn't there opens the share's top folder, with a note saying
 * so. MY_SHARE_OPEN_LOG (test hook): the folder is also written to that
 * file, and for a file PCManFM adds "selected: PATH" once it has selected
 * it (its hidden --select-log). */
/* Is a PCManFM of ours running whose program an update replaced (it shows
 * as "... (deleted)")? It is the one a new pcmanfm hands the folder to, and
 * one from before 1.12.0 doesn't know --select. */
static gboolean old_pcmanfm_runs(void)
{
	GDir *d = g_dir_open("/proc", 0, NULL);
	const char *n;
	gboolean old = FALSE;

	while (d && !old && (n = g_dir_read_name(d))) {
		char exe[64], *link;

		if (!g_ascii_isdigit(n[0]))
			continue;
		g_snprintf(exe, sizeof exe, "/proc/%s/exe", n);
		link = g_file_read_link(exe, NULL);    /* (only our own processes) */
		if (link && g_str_has_prefix(link, "/usr/bin/pcmanfm") && g_str_has_suffix(link, " (deleted)"))
			old = TRUE;
		g_free(link);
	}
	if (d)
		g_dir_close(d);
	return old;
}

static void open_folder(const char *dir, const char *rest)
{
	char *path = g_strdup(dir), *full = NULL;
	const char *files[] = { "pcmanfm", NULL, NULL, NULL, NULL, NULL };
	const char *log = g_getenv("MY_SHARE_OPEN_LOG");
	gboolean select = FALSE;

	if (rest && *rest) {
		full = goes_up(rest) ? NULL : g_build_filename(dir, rest, NULL);
		if (full && g_file_test(full, G_FILE_TEST_IS_DIR)) {
			g_free(path);
			path = g_strdup(full);
		} else if (full && g_file_test(full, G_FILE_TEST_EXISTS)) {
			g_free(path);
			path = g_path_get_dirname(full);      /* a file: its folder */
			select = TRUE;                        /* with the file selected */
		} else {
			char *body = g_strdup_printf(_("\"%s\" is not on the share. Its top folder is open instead."),
			                             rest);

			note(_("Folder not found"), body);
			g_free(body);
		}
	}
	if (log) {
		FILE *f = fopen(log, "a");

		if (f) {
			fprintf(f, "%s\n", path);
			fclose(f);
		}
	}
	if (select && old_pcmanfm_runs())
		select = FALSE;                       /* (just the folder, as before 1.12.0) */
	if (select) {
		int n = 1;

		if (log) {
			files[n++] = "--select-log";
			files[n++] = log;
		}
		files[n++] = "--select";
		files[n++] = full;
	} else
		files[1] = path;
	g_spawn_async(NULL, (char **)files, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL);
	g_free(full);
	g_free(path);
}

static void say(const char *msg)
{
	gtk_label_set_text(GTK_LABEL(status), msg);
}

static GtkWidget *shares, *shares_caption;
static void list_shares(const char *server);
/* the server whose folders are listed, and (1.16.0) its protocol as
 * list-shares said: 0 not known, 1 SMB 1 only, 2 SMB 2 or newer */
static char *shares_server;
static int shares_proto;

#define SMB1_NOTE _("Old protocol, SMB 1: this server speaks nothing newer. It is not encrypted and less safe.")

/* my-power mount-share [--smb1] TARGET [USER], the password on its standard
 * input. TRUE if it mounted; what it printed in *out, its complaints in *err
 * (g_free both). MY_SHARE_MOUNT_LOG (test hook): the arguments are added to
 * that file, one line per try. */
static gboolean run_mount(const char *target, const char *name, gboolean smb1, char **out, char **err)
{
	const char *argv[6], *log = g_getenv("MY_SHARE_MOUNT_LOG");
	char *pw;
	GPid pid;
	int n = 0, in, outfd, errfd, st = 0;
	GError *e = NULL;

	argv[n++] = "/usr/bin/my-power";
	argv[n++] = "mount-share";
	if (smb1)
		argv[n++] = "--smb1";
	argv[n++] = target;
	if (name[0])
		argv[n++] = name;
	argv[n] = NULL;
	*out = *err = NULL;
	if (log) {
		FILE *f = fopen(log, "a");

		if (f) {
			for (int i = 1; argv[i]; i++)
				fprintf(f, "%s%s", i > 1 ? " " : "", argv[i]);
			fprintf(f, "\n");
			fclose(f);
		}
	}
	if (!g_spawn_async_with_pipes(NULL, (char **)argv, NULL, G_SPAWN_DO_NOT_REAP_CHILD,
	                              NULL, NULL, &pid, &in, &outfd, &errfd, &e)) {
		*err = g_strdup(e->message);
		g_error_free(e);
		return FALSE;
	}
	pw = g_strdup_printf("%s\n", gtk_entry_get_text(GTK_ENTRY(pass)));
	if (write(in, pw, strlen(pw)) < 0) {
		/* my-power then reads an empty password */
	}
	close(in);
	memset(pw, 0, strlen(pw));
	g_free(pw);
	{
		GIOChannel *o = g_io_channel_unix_new(outfd), *er = g_io_channel_unix_new(errfd);

		g_io_channel_read_to_end(o, out, NULL, NULL);
		g_io_channel_read_to_end(er, err, NULL, NULL);
		g_io_channel_shutdown(o, FALSE, NULL);
		g_io_channel_shutdown(er, FALSE, NULL);
		g_io_channel_unref(o);
		g_io_channel_unref(er);
	}
	waitpid(pid, &st, 0);
	g_spawn_close_pid(pid);
	return g_spawn_check_wait_status(st, NULL) && *out && (*out)[0] == '/';
}

/* 1.16.0: does SERVER speak only SMB 1? (list-shares --probe; a few seconds
 * at most) */
static gboolean only_smb1(const char *server)
{
	const char *argv[] = { "/usr/lib/my-distro/list-shares", "--probe", server, NULL };
	char *out = NULL;
	int st = 0;
	gboolean yes;

	if (!g_spawn_sync(NULL, (char **)argv, NULL, G_SPAWN_STDERR_TO_DEV_NULL, NULL, NULL, &out, NULL,
	                  &st, NULL))
		return FALSE;
	yes = g_spawn_check_wait_status(st, NULL) && out && !strcmp(g_strstrip(out), "SMB 1");
	g_free(out);
	return yes;
}

static void on_connect(GtkButton *b, gpointer d)
{
	char *rest = NULL, *unc = unc_of(gtk_entry_get_text(GTK_ENTRY(addr)), &rest, NULL);
	const char *name = gtk_entry_get_text(GTK_ENTRY(user));
	char *sub = NULL, *target = NULL, *dir = NULL, *open_rest = NULL, *server;
	char *out = NULL, *err = NULL;
	gboolean ok, smb1;

	(void)b; (void)d;
	if (!unc) {
		/* 1.7.0: only a server: list its shared folders (Enter in the
		 * password field tries again) */
		char *u = NULL, *server = server_of(gtk_entry_get_text(GTK_ENTRY(addr)), &u);

		if (server && shares) {
			if (u && !name[0])
				gtk_entry_set_text(GTK_ENTRY(user), u);
			list_shares(server);
			g_free(server);
			g_free(u);
			g_free(rest);
			return;
		}
		g_free(server);
		g_free(u);
		say(_("Write the address as \\\\SERVER\\SHARE or smb://SERVER/SHARE."));
		return;
	}
	/* 1.13.0: already mounted (the share or a folder above the link): open it */
	if ((dir = find_mount(unc, rest, &open_rest))) {
		open_folder(dir, open_rest);
		g_free(dir);
		g_free(open_rest);
		g_free(unc);
		g_free(rest);
		gtk_main_quit();
		return;
	}
	/* only the link's folder is mounted: //server/share/sub/dir (not when it
	 * goes up or has odd characters: then the whole share) */
	sub = share_clean_sub(rest);
	target = sub && *sub ? g_strdup_printf("%s/%s", unc, sub) : g_strdup(unc);
	/* 1.16.0: SMB 1 if list-shares said this server speaks only that */
	server = g_strndup(unc + 2, strcspn(unc + 2, "/"));
	smb1 = shares_server && shares_proto == 1 && !g_ascii_strcasecmp(server, shares_server);
	say(smb1 ? _("Connecting (old protocol, SMB 1)…") : _("Connecting…"));
	gtk_widget_set_sensitive(connect_btn, FALSE);
	while (gtk_events_pending())
		gtk_main_iteration();

	ok = run_mount(target, name, smb1, &out, &err);
	/* not listed here (a link, a typed address): if it speaks only SMB 1,
	 * once more with --smb1 */
	if (!ok && !smb1 && !(shares_server && shares_proto && !g_ascii_strcasecmp(server, shares_server)) &&
	    only_smb1(server)) {
		say(_("Connecting (old protocol, SMB 1)…"));
		while (gtk_events_pending())
			gtk_main_iteration();
		g_free(out);
		g_free(err);
		smb1 = TRUE;
		ok = run_mount(target, name, TRUE, &out, &err);
	}
	gtk_widget_set_sensitive(connect_btn, TRUE);

	if (ok) {
		/* my-power prints the mount point, then (if it had to mount a folder
		 * above the link, e.g. for a file) what is left of the folder */
		char **lines = g_strsplit(g_strstrip(out), "\n", 2);

		if (smb1)                         /* (this window closes now) */
			note(_("Old protocol, SMB 1"), SMB1_NOTE);
		open_folder(lines[0], sub ? (sub[0] ? (lines[1] ? g_strstrip(lines[1]) : "") : rest) : rest);
		g_strfreev(lines);
		gtk_main_quit();
	} else {
		say(err && err[0] ? g_strstrip(err)
		    : _("The share could not be opened (wrong name or password, or the server "
		        "can't be reached)."));
	}
	g_free(out);
	g_free(err);
	g_free(unc);
	g_free(rest);
	g_free(sub);
	g_free(target);
	g_free(server);
}

/* 1.4.0: the servers of the network (/usr/lib/my-distro/find-servers: mDNS
 * and WS-Discovery), as a list; one click puts smb://ADDRESS/ into the
 * address field, and the share's name is typed after it. 1.6.0: the click
 * also asks the server for its shared folders (list-shares), listed below
 * the servers; a click on one puts smb://ADDRESS/SHARE in. */
static GtkWidget *servers, *servers_note, *shares_scroll;

static void clear_list(GtkWidget *list)
{
	GList *rows = gtk_container_get_children(GTK_CONTAINER(list));

	for (GList *i = rows; i; i = i->next)
		gtk_widget_destroy(GTK_WIDGET(i->data));
	g_list_free(rows);
}

static void add_row(GtkWidget *list, const char *text, const char *key, const char *value)
{
	GtkWidget *label = gtk_label_new(text), *r = gtk_list_box_row_new();

	gtk_label_set_xalign(GTK_LABEL(label), 0);
	gtk_widget_set_margin_start(label, 6);
	gtk_widget_set_margin_top(label, 3);
	gtk_widget_set_margin_bottom(label, 3);
	gtk_container_add(GTK_CONTAINER(r), label);
	g_object_set_data_full(G_OBJECT(r), key, g_strdup(value), g_free);
	gtk_list_box_insert(GTK_LIST_BOX(list), r, -1);
	gtk_widget_show_all(r);
}

static void on_share(GtkListBox *l, GtkListBoxRow *r, gpointer d)
{
	const char *s = r ? g_object_get_data(G_OBJECT(r), "share") : NULL;
	char *url;

	(void)l;
	(void)d;
	if (!s || !shares_server)
		return;
	url = g_strdup_printf("smb://%s/%s", shares_server, s);
	gtk_entry_set_text(GTK_ENTRY(addr), url);
	g_free(url);
	gtk_widget_grab_focus(connect_btn);
}

static void on_listed(GObject *src, GAsyncResult *res, gpointer d)
{
	char *out = NULL, **lines, *caption;
	const char *names;
	int n = 0, rc = 1, proto = 0;

	if (g_subprocess_communicate_utf8_finish(G_SUBPROCESS(src), res, &out, NULL, NULL) &&
	    g_subprocess_get_if_exited(G_SUBPROCESS(src)))
		rc = g_subprocess_get_exit_status(G_SUBPROCESS(src));
	/* 1.16.0: the first line "protocol: SMB 1" or "protocol: SMB 2" (list-shares
	 * --with-protocol), as soon as the server answered */
	names = out ? out : "";
	if (g_str_has_prefix(names, "protocol: ")) {
		proto = g_str_has_prefix(names, "protocol: SMB 1\n") || !strcmp(names, "protocol: SMB 1") ? 1 : 2;
		names = strchr(names, '\n') ? strchr(names, '\n') + 1 : "";
	}
	if (shares_server && d && !strcmp(d, shares_server))
		shares_proto = proto;             /* (not when another server was clicked meanwhile) */
	g_free(d);
	clear_list(shares);
	lines = g_strsplit(names, "\n", -1);
	for (int i = 0; rc == 0 && lines[i]; i++)
		if (lines[i][0]) {
			add_row(shares, lines[i], "share", lines[i]);
			n++;
		}
	g_strfreev(lines);
	gtk_widget_set_visible(shares_scroll, n > 0);
	if (n)
		caption = g_strdup_printf(_("Shared folders on %s"), shares_server);
	else if (rc == 2)
		caption = g_strdup(servers ?
			_("This server wants a user name and password: type them below, then click "
			  "the server again.") :
			_("This server wants a user name and password: type them below, then press "
			  "Enter or click Connect."));
	else
		caption = g_strdup(_("No shared folders could be listed: type the share's name after the address."));
	if (proto == 1) {                     /* 1.16.0: say so */
		char *c = g_strdup_printf("%s\n%s", caption, SMB1_NOTE);

		g_free(caption);
		caption = c;
	}
	gtk_label_set_text(GTK_LABEL(shares_caption), caption);
	/* (the tests read what was listed from here; 1.16.0: and the protocol
	 * and the caption) */
	if (g_getenv("MY_SHARE_DUMP")) {
		char *dump = g_strdup_printf("rc=%d\nprotocol=%s\n%scaption=%s\n", rc,
		                             proto == 1 ? "SMB 1" : proto == 2 ? "SMB 2" : "",
		                             rc == 0 ? names : "", caption);

		g_file_set_contents(g_getenv("MY_SHARE_DUMP"), dump, -1, NULL);
		g_free(dump);
	}
	g_free(caption);
	g_free(out);
	g_object_unref(src);
}

static void list_shares(const char *server)
{
	const char *name = gtk_entry_get_text(GTK_ENTRY(user));
	const char *argv[] = { "/usr/lib/my-distro/list-shares", "--with-protocol", server, name[0] ? name : NULL,
	                       NULL };
	char *pw = g_strdup_printf("%s\n", gtk_entry_get_text(GTK_ENTRY(pass)));
	GSubprocess *p = g_subprocess_newv(argv, G_SUBPROCESS_FLAGS_STDIN_PIPE | G_SUBPROCESS_FLAGS_STDOUT_PIPE |
	                                   G_SUBPROCESS_FLAGS_STDERR_SILENCE, NULL);

	g_free(shares_server);
	shares_server = g_strdup(server);
	shares_proto = 0;
	clear_list(shares);
	gtk_widget_set_visible(shares_scroll, FALSE);
	gtk_widget_set_visible(shares_caption, TRUE);
	gtk_label_set_text(GTK_LABEL(shares_caption), _("Asking the server for its shared folders..."));
	if (p)                       /* (the reference goes in on_listed, and the server's name) */
		g_subprocess_communicate_utf8_async(p, pw, NULL, on_listed, g_strdup(server));
	else
		gtk_label_set_text(GTK_LABEL(shares_caption),
			_("No shared folders could be listed: type the share's name after the address."));
	memset(pw, 0, strlen(pw));
	g_free(pw);
}

static void on_server(GtkListBox *l, GtkListBoxRow *r, gpointer d)
{
	const char *a = r ? g_object_get_data(G_OBJECT(r), "address") : NULL;
	char *url;

	(void)l;
	(void)d;
	if (!a)
		return;
	url = g_strdup_printf("smb://%s/", a);
	gtk_entry_set_text(GTK_ENTRY(addr), url);
	gtk_widget_grab_focus(addr);
	gtk_editable_set_position(GTK_EDITABLE(addr), -1);
	g_free(url);
	list_shares(a);
}

/* 1.9.0: after the quick first pass, find-servers --background walks the rest
 * of a big network (/16 to /22; 1.16.0: from /8, the /16 around this
 * computer first, then outward) slowly and prints each server it finds, one
 * line NAME<tab>ADDRESS as it comes; they are added to the list. It stops
 * with this window (and by itself when its starter is gone). */
static GSubprocess *bg_proc;

static gboolean has_address(const char *address)
{
	GList *rows = gtk_container_get_children(GTK_CONTAINER(servers)), *i;
	gboolean found = FALSE;

	for (i = rows; i && !found; i = i->next) {
		const char *a = g_object_get_data(G_OBJECT(i->data), "address");

		found = a && !strcmp(a, address);
	}
	g_list_free(rows);
	return found;
}

static void on_bg_line(GObject *src, GAsyncResult *res, gpointer d)
{
	GDataInputStream *in = G_DATA_INPUT_STREAM(src);
	char *line = g_data_input_stream_read_line_finish_utf8(in, res, NULL, NULL);

	(void)d;
	if (!line) {                       /* the walk is over (or find-servers is gone) */
		g_object_unref(in);
		return;
	}
	char **f = g_strsplit(line, "\t", 2);

	if (f[0] && f[1] && f[0][0] && f[1][0] && !has_address(f[1])) {
		char *text = strcmp(f[0], f[1]) ? g_strdup_printf("%s (%s)", f[0], f[1]) : g_strdup(f[1]);

		add_row(servers, text, "address", f[1]);
		g_free(text);
		gtk_widget_set_visible(servers_note, FALSE);
	}
	g_strfreev(f);
	g_free(line);
	g_data_input_stream_read_line_async(in, G_PRIORITY_DEFAULT, NULL, on_bg_line, NULL);
}

static void start_background(void)
{
	GInputStream *pipe;
	GDataInputStream *in;

	if (bg_proc)
		return;
	bg_proc = g_subprocess_new(G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_SILENCE,
	                           NULL, "/usr/lib/my-distro/find-servers", "--background", NULL);
	if (!bg_proc)
		return;
	pipe = g_subprocess_get_stdout_pipe(bg_proc);
	in = g_data_input_stream_new(pipe);
	g_data_input_stream_read_line_async(in, G_PRIORITY_DEFAULT, NULL, on_bg_line, NULL);
}

static void on_found(GObject *src, GAsyncResult *res, gpointer d)
{
	char *out = NULL, **lines;
	int n = 0;

	(void)d;
	if (!g_subprocess_communicate_utf8_finish(G_SUBPROCESS(src), res, &out, NULL, NULL))
		out = NULL;
	lines = g_strsplit(out ? out : "", "\n", -1);
	for (int i = 0; lines[i]; i++) {
		char **f = g_strsplit(lines[i], "\t", 2), *text;

		if (f[0] && f[1] && f[0][0] && f[1][0]) {
			text = strcmp(f[0], f[1]) ? g_strdup_printf("%s (%s)", f[0], f[1]) : g_strdup(f[1]);
			add_row(servers, text, "address", f[1]);
			g_free(text);
			n++;
		}
		g_strfreev(f);
	}
	g_strfreev(lines);
	g_free(out);
	gtk_label_set_text(GTK_LABEL(servers_note), n ? "" :
		_("No servers found. Type the address of the share below."));
	gtk_widget_set_visible(servers_note, n == 0);
	start_background();
}

static void find_servers(void)
{
	GSubprocess *p = g_subprocess_new(G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_SILENCE,
	                                  NULL, "/usr/lib/my-distro/find-servers", NULL);

	if (!p) {
		gtk_label_set_text(GTK_LABEL(servers_note),
			_("No servers found. Type the address of the share below."));
		return;
	}
	g_subprocess_communicate_utf8_async(p, NULL, NULL, on_found, NULL);
	g_object_unref(p);
}

static GtkWidget *row(GtkWidget *grid, int y, const char *caption, GtkWidget *w)
{
	GtkWidget *l = gtk_label_new(caption);

	gtk_label_set_xalign(GTK_LABEL(l), 0);
	gtk_widget_set_hexpand(w, TRUE);
	gtk_grid_attach(GTK_GRID(grid), l, 0, y, 1, 1);
	gtk_grid_attach(GTK_GRID(grid), w, 1, y, 1, 1);
	return w;
}

int main(int argc, char **argv)
{
	GtkWidget *box, *grid, *intro, *buttons, *cancel;
	char *url_user = NULL, *start_server = NULL;

	i18n_init();
	gtk_init(&argc, &argv);
	/* a share that is mounted already: open it, no questions */
	if (argc > 1) {
		char *rest = NULL, *unc = unc_of(argv[1], &rest, &url_user);

		/* 1.7.0: a server without a share: its shared folders are listed below */
		if (!unc)
			start_server = server_of(argv[1], &url_user);
		if (unc) {
			char *open_rest = NULL, *dir = find_mount(unc, rest, &open_rest);
			int done = dir != NULL;

			if (done)
				open_folder(dir, open_rest);
			g_free(dir);
			g_free(open_rest);
			g_free(unc);
			g_free(rest);
			if (done)
				return 0;
		}
	}
	win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
	gtk_window_set_title(GTK_WINDOW(win), _("Network share"));
	gtk_window_set_icon_name(GTK_WINDOW(win), "folder-remote");
	gtk_window_set_default_size(GTK_WINDOW(win), 460, -1);
	g_signal_connect(win, "destroy", G_CALLBACK(gtk_main_quit), NULL);

	box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
	gtk_container_set_border_width(GTK_CONTAINER(box), 18);
	gtk_container_add(GTK_CONTAINER(win), box);
	intro = gtk_label_new(_("Open a shared folder of a Windows PC or a network drive (NAS). "
		"Leave the user name empty to connect as a guest."));
	gtk_label_set_line_wrap(GTK_LABEL(intro), TRUE);
	gtk_label_set_max_width_chars(GTK_LABEL(intro), 50);
	gtk_label_set_xalign(GTK_LABEL(intro), 0);
	gtk_box_pack_start(GTK_BOX(box), intro, FALSE, FALSE, 0);

	/* the servers of the network (not when an address came along) */
	if (argc < 2) {
		GtkWidget *caption = gtk_label_new(_("Servers on the network")), *scroll;

		gtk_label_set_xalign(GTK_LABEL(caption), 0);
		gtk_box_pack_start(GTK_BOX(box), caption, FALSE, FALSE, 0);
		servers = gtk_list_box_new();
		g_signal_connect(servers, "row-activated", G_CALLBACK(on_server), NULL);
		scroll = gtk_scrolled_window_new(NULL, NULL);
		gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER,
		                               GTK_POLICY_AUTOMATIC);
		gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(scroll), GTK_SHADOW_IN);
		gtk_widget_set_size_request(scroll, -1, 110);
		gtk_container_add(GTK_CONTAINER(scroll), servers);
		gtk_box_pack_start(GTK_BOX(box), scroll, FALSE, FALSE, 0);
		servers_note = gtk_label_new(_("Looking for servers..."));
		gtk_label_set_xalign(GTK_LABEL(servers_note), 0);
		gtk_label_set_line_wrap(GTK_LABEL(servers_note), TRUE);
		gtk_box_pack_start(GTK_BOX(box), servers_note, FALSE, FALSE, 0);
		find_servers();
	}
	/* the shared folders of a server (clicked, or named in the address) */
	if (argc < 2 || start_server) {
		shares_caption = gtk_label_new("");
		gtk_label_set_xalign(GTK_LABEL(shares_caption), 0);
		gtk_label_set_line_wrap(GTK_LABEL(shares_caption), TRUE);
		gtk_box_pack_start(GTK_BOX(box), shares_caption, FALSE, FALSE, 0);
		shares = gtk_list_box_new();
		g_signal_connect(shares, "row-activated", G_CALLBACK(on_share), NULL);
		shares_scroll = gtk_scrolled_window_new(NULL, NULL);
		gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(shares_scroll), GTK_POLICY_NEVER,
		                               GTK_POLICY_AUTOMATIC);
		gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(shares_scroll), GTK_SHADOW_IN);
		gtk_widget_set_size_request(shares_scroll, -1, 110);
		gtk_container_add(GTK_CONTAINER(shares_scroll), shares);
		gtk_box_pack_start(GTK_BOX(box), shares_scroll, FALSE, FALSE, 0);
	}

	grid = gtk_grid_new();
	gtk_grid_set_row_spacing(GTK_GRID(grid), 8);
	gtk_grid_set_column_spacing(GTK_GRID(grid), 12);
	addr = row(grid, 0, _("Address"), gtk_entry_new());
	gtk_entry_set_placeholder_text(GTK_ENTRY(addr), "\\\\server\\share");
	user = row(grid, 1, _("User name"), gtk_entry_new());
	pass = row(grid, 2, _("Password"), gtk_entry_new());
	gtk_entry_set_visibility(GTK_ENTRY(pass), FALSE);
	gtk_entry_set_activates_default(GTK_ENTRY(pass), TRUE);
	gtk_entry_set_activates_default(GTK_ENTRY(addr), TRUE);
	if (argc > 1)
		gtk_entry_set_text(GTK_ENTRY(addr), argv[1]);
	if (argc > 1)                      /* the address is there: the login next */
		gtk_widget_grab_focus(url_user ? pass : user);
	if (url_user) {
		gtk_entry_set_text(GTK_ENTRY(user), url_user);
		g_free(url_user);
	}
	gtk_box_pack_start(GTK_BOX(box), grid, FALSE, FALSE, 0);

	status = gtk_label_new("");
	gtk_label_set_line_wrap(GTK_LABEL(status), TRUE);
	gtk_label_set_xalign(GTK_LABEL(status), 0);
	gtk_box_pack_start(GTK_BOX(box), status, FALSE, FALSE, 0);

	buttons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	cancel = gtk_button_new_with_label(_("Cancel"));
	g_signal_connect(cancel, "clicked", G_CALLBACK(gtk_main_quit), NULL);
	connect_btn = gtk_button_new_with_label(_("Connect"));
	gtk_style_context_add_class(gtk_widget_get_style_context(connect_btn), "suggested-action");
	gtk_widget_set_can_default(connect_btn, TRUE);
	g_signal_connect(connect_btn, "clicked", G_CALLBACK(on_connect), NULL);
	gtk_box_pack_end(GTK_BOX(buttons), connect_btn, FALSE, FALSE, 0);
	gtk_box_pack_end(GTK_BOX(buttons), cancel, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(box), buttons, FALSE, FALSE, 0);

	gtk_widget_show_all(win);
	if (shares_scroll) {
		gtk_widget_hide(shares_scroll);
		gtk_widget_hide(shares_caption);
	}
	gtk_widget_grab_default(connect_btn);
	if (start_server) {                /* smb://SERVER: its shared folders at once */
		list_shares(start_server);
		g_free(start_server);
	}
	gtk_main();
	if (bg_proc)
		g_subprocess_force_exit(bg_proc);
	return 0;
}
