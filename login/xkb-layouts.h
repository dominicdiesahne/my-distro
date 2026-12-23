/*
 * A user's keyboard layout, remembered for the login screen (1.16.0).
 *
 * A user can switch the layout in the session ("setxkbmap de,us", or a
 * switch key between the groups of "de,us"). The login screen showed the
 * system's layout only (/etc/X11/xorg.conf.d/00-keyboard.conf) so the
 * password had to be typed on another one than the session's. Now my-login
 * (as root, when a session ends: the session's X server is the login
 * screen's, it still has the layout the user left it with) writes down
 * what "setxkbmap -query" says and the current group (XkbGetState) into
 * /var/lib/my-distro/layouts/NAME, in the form of setxkbmap's own output:
 *
 *     rules:      evdev
 *     model:      pc105
 *     layout:     de,us
 *     variant:    nodeadkeys,
 *     options:    grp:alt_shift_toggle
 *     group:      1
 *
 * (1.17.0: also at login and whenever the layout or the group changes during
 * the session, so a crash or a power cut leaves the last one written down)
 * and when the user name is chosen on the login screen, it sets that
 * layout (setxkbmap, then XkbLockGroup) before the password is typed. No
 * file for the name (unknown user, never logged in, odd content): the
 * system's layout, the one the X server started with.
 *
 * What is in the file comes from a session (a user can run setxkbmap with
 * any text), so it is read defensively: only the names of XKB's files
 * (letters, digits and _-+.,:() up to 127 characters, one word), group 0 to
 * 3 and below the number of layouts, no line that is odd; any odd line
 * makes the whole file unused. The options "srvrkeys:" are left out (they
 * could take away Ctrl+Alt+F1..F12, which switch the consoles). The
 * program is started without a shell (an argument vector), so a name could
 * not do more than be a name anyway.
 *
 * (1.17.0) kbd_console(): the session's layout for the text consoles, only
 * one of the setup's layouts or (1.19.0) a common variant of one; kbd_wish()
 * and kbd_wanted(): which session's, with more than one (see there).
 *
 * Included by my-login.c only; the test (tests/t_layouts.sh) includes it
 * too, so no X headers here.
 */
#ifndef MY_XKB_LAYOUTS_H
#define MY_XKB_LAYOUTS_H

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define KBD_MAX 128             /* a name, with the '\0' */
#define KBD_FILE_MAX 2048       /* a file of names, bytes */

struct kbd {
	char v[5][KBD_MAX];     /* rules, model, layout, variant, options */
	int group;              /* 0 to 3: the group that was current */
	int bad;                /* an odd line was met */
};

static const char *kbd_keys[5] = { "rules", "model", "layout", "variant", "options" };

static void kbd_clear(struct kbd *k)
{
	memset(k, 0, sizeof *k);
}

/* The number of layouts ("de,us": 2) */
static int kbd_groups(const struct kbd *k)
{
	int n = 1;

	for (const char *p = k->v[2]; *p; p++)
		n += *p == ',';
	return n;
}

/* One line ("layout:     de,us", or "group: 1"; no '\n'): into K. A line
 * with an odd value sets K->bad; other keys ("geometry:") are ignored. */
static void kbd_line(struct kbd *k, const char *line)
{
	size_t kl, n;
	const char *v;

	for (int i = 0; i < 5; i++) {
		kl = strlen(kbd_keys[i]);
		if (strncmp(line, kbd_keys[i], kl) || line[kl] != ':')
			continue;
		v = line + kl + 1;
		v += strspn(v, " \t");
		n = strcspn(v, " \t\r");
		if (n >= KBD_MAX || v[n + strspn(v + n, " \t\r")]) {
			k->bad = 1;
			return;
		}
		for (size_t j = 0; j < n; j++)
			if (!isalnum((unsigned char)v[j]) && !strchr("_-+.,:()", v[j]))
				k->bad = 1;
		if (!k->bad) {
			memcpy(k->v[i], v, n);
			k->v[i][n] = '\0';
		}
		return;
	}
	if (!strncmp(line, "group:", 6)) {
		v = line + 6;
		v += strspn(v, " \t");
		if (v[0] >= '0' && v[0] <= '3' && !v[1 + strspn(v + 1, " \t\r")])
			k->group = v[0] - '0';
		else
			k->bad = 1;
	}
}

/* A whole text (changed: the lines are cut in it); 1: usable (a layout, no
 * odd line, a group that exists), else 0 and K cleared */
static int kbd_parse(struct kbd *k, char *text)
{
	char *save, *l;

	kbd_clear(k);
	for (l = strtok_r(text, "\n", &save); l; l = strtok_r(NULL, "\n", &save))
		kbd_line(k, l);
	if (k->bad || !k->v[2][0] || k->group >= kbd_groups(k)) {
		kbd_clear(k);
		return 0;
	}
	return 1;
}

/* The options without "srvrkeys:..." into OUT */
static void kbd_options(const struct kbd *k, char *out, size_t len)
{
	char copy[KBD_MAX], *o, *save;

	out[0] = '\0';
	snprintf(copy, sizeof copy, "%s", k->v[4]);
	for (o = strtok_r(copy, ",", &save); o; o = strtok_r(NULL, ",", &save))
		if (strncmp(o, "srvrkeys:", 9))
			snprintf(out + strlen(out), len - strlen(out), "%s%s", out[0] ? "," : "", o);
}

/* The text of the file for K (parse it again to read it); 0: too long */
static int kbd_format(const struct kbd *k, char *buf, size_t len)
{
	int n = 0;

	for (int i = 0; i < 5 && n >= 0 && (size_t)n < len; i++)
		if (k->v[i][0])
			n += snprintf(buf + n, len - n, "%s: %s\n", kbd_keys[i], k->v[i]);
	if ((size_t)n < len)
		n += snprintf(buf + n, len - n, "group: %d\n", k->group);
	return (size_t)n < len;
}

/* The argument vector of setxkbmap that sets K (rules, model, layout,
 * variant and options: those not in K are emptied, so nothing of the
 * layout before stays). ARGV: room for 14; STORE: for the options. */
static void kbd_argv(const struct kbd *k, const char *prog, const char **argv, char *store,
                     size_t len)
{
	int n = 0;

	argv[n++] = prog;
	if (k->v[0][0]) {
		argv[n++] = "-rules";
		argv[n++] = k->v[0];
	}
	if (k->v[1][0]) {
		argv[n++] = "-model";
		argv[n++] = k->v[1];
	}
	argv[n++] = "-layout";
	argv[n++] = k->v[2];
	argv[n++] = "-variant";
	argv[n++] = k->v[3];
	kbd_options(k, store, len);
	argv[n++] = "-option";
	argv[n++] = "";                       /* (clears the options before) */
	if (store[0]) {
		argv[n++] = "-option";
		argv[n++] = store;
	}
	argv[n] = NULL;
}

/* The Nth item (from 0) of the comma list LIST into OUT ("" if none) */
static void kbd_item(const char *list, int n, char *out, size_t len)
{
	for (; n > 0 && *list; n--) {
		list = strchr(list, ',');
		list = list ? list + 1 : "";
	}
	snprintf(out, len, "%.*s", (int)strcspn(list, ","), list);
}

/* The name of the current group's layout ("us", "de (nodeadkeys)") into OUT */
static void kbd_label(const struct kbd *k, char *out, size_t len)
{
	char lay[KBD_MAX], var[KBD_MAX];

	kbd_item(k->v[2], k->group, lay, sizeof lay);
	kbd_item(k->v[3], k->group, var, sizeof var);
	snprintf(out, len, "%.60s%s%.60s%s", lay, var[0] ? " (" : "", var, var[0] ? ")" : "");
}

/*
 * (1.17.0) The text console's layout for a session. my-login (root) runs
 * my-console-keymap with it while the session runs, so it must be one the
 * console has a keymap of ours for: the file DIR/NAME.map
 * (/usr/share/my-distro/keymaps: the setup's layouts and, 1.19.0, common
 * variants of them, "de-nodeadkeys" for "de(nodeadkeys)") is there, and
 * NAME is a lower-case letter, then lower-case letters, digits, "_" and "-",
 * 39 at most (so no path, and never an option of the script's). Anything
 * else: none (the system's layout).
 */
#define KBD_CON_MAX 40

static int kbd_console_ok(const char *name, const char *dir)
{
	char path[512];
	struct stat sb;
	size_t n = strlen(name);

	if (!n || n >= KBD_CON_MAX || name[0] < 'a' || name[0] > 'z' ||
	    strspn(name, "abcdefghijklmnopqrstuvwxyz0123456789_-") != n)
		return 0;
	snprintf(path, sizeof path, "%s/%s.map", dir, name);
	return lstat(path, &sb) == 0 && S_ISREG(sb.st_mode);
}

/* The current group's layout of K ("de,us" on group 1: "us") into OUT if
 * the console has it, else "" and 0. (1.19.0) With its variant
 * ("de-nodeadkeys") if there is a keymap for that, else without. */
static int kbd_console(const struct kbd *k, const char *dir, char *out, size_t len)
{
	char lay[KBD_MAX], var[KBD_MAX], name[KBD_MAX * 2 + 2];

	kbd_item(k->v[2], k->group, lay, sizeof lay);
	kbd_item(k->v[3], k->group, var, sizeof var);
	snprintf(name, sizeof name, "%s-%s", lay, var);
	if (!var[0] || strspn(lay, "abcdefghijklmnopqrstuvwxyz") != strlen(lay) ||
	    !kbd_console_ok(name, dir))
		snprintf(name, sizeof name, "%s", lay);
	if (!kbd_console_ok(name, dir)) {
		out[0] = '\0';
		return 0;
	}
	snprintf(out, len, "%.39s", name);          /* (checked: 39 at most) */
	return 1;
}

/*
 * (1.19.0) Which session's layout the consoles have. RUN/kbd-N
 * (/run/my-login) is display :N's session's wish: one line, the console
 * layout's name or empty (the system's); no file: no session there. Its
 * modification time is not a date but CLOCK_MONOTONIC at the last time that
 * session came to the front (a changed clock can't mix them up). So the one
 * with the newest time is the session in front or, while a text console or
 * a login screen is, the one that was in front last. Until 1.18.0 it was
 * the one whose layout changed last.
 */

/* Display N's wish NAME ("": the system's; NULL: its session is over).
 * FRONT: its session is in front now; else it keeps the time it had (a new
 * one: the oldest there is) */
static inline void kbd_wish(const char *run, int n, const char *name, int front)
{
	struct timespec t[2] = { { 0, 0 }, { 0, 0 } };
	char path[512], tmp[520];
	struct stat sb;
	FILE *f;
	int ok;

	snprintf(path, sizeof path, "%s/kbd-%d", run, n);
	if (!name) {
		unlink(path);
		return;
	}
	if (front)
		clock_gettime(CLOCK_MONOTONIC, &t[1]);
	else if (lstat(path, &sb) == 0 && S_ISREG(sb.st_mode))
		t[1] = sb.st_mtim;
	t[0] = t[1];
	snprintf(tmp, sizeof tmp, "%s.new", path);
	f = fopen(tmp, "w");
	if (!f)
		return;
	ok = fprintf(f, "%s\n", name) > 0 && fflush(f) == 0 && futimens(fileno(f), t) == 0;
	ok = fclose(f) == 0 && ok;
	if (!ok || rename(tmp, path) != 0)
		unlink(tmp);
}

/* The consoles' layout by all wishes into OUT (KBD_CON_MAX): a name DIR has
 * a keymap for, or "" (the system's) */
static inline void kbd_wanted(const char *run, const char *dir, char *out)
{
	struct timespec bt = { 0, 0 };
	char path[512], line[KBD_CON_MAX + 2];
	int found = 0;

	out[0] = '\0';
	for (int n = 0; n <= 9; n++) {
		struct stat sb;
		FILE *f;

		snprintf(path, sizeof path, "%s/kbd-%d", run, n);
		if (lstat(path, &sb) != 0 || !S_ISREG(sb.st_mode))
			continue;
		if (found && (sb.st_mtim.tv_sec < bt.tv_sec ||
		              (sb.st_mtim.tv_sec == bt.tv_sec && sb.st_mtim.tv_nsec <= bt.tv_nsec)))
			continue;
		if (!(f = fopen(path, "r")))
			continue;
		if (!fgets(line, sizeof line, f))
			line[0] = '\0';
		fclose(f);
		line[strcspn(line, "\n")] = '\0';
		found = 1;
		bt = sb.st_mtim;
		snprintf(out, KBD_CON_MAX, "%.39s", kbd_console_ok(line, dir) ? line : "");
	}
}

/* The console in front ("tty8": 8) of the text of /sys/class/tty/tty0/active,
 * or -1 */
static inline int kbd_vt(const char *active)
{
	char *end;
	long n;

	if (strncmp(active, "tty", 3) || active[3] < '1' || active[3] > '9')
		return -1;
	n = strtol(active + 3, &end, 10);
	return n <= 63 && (*end == '\0' || *end == '\n') ? (int)n : -1;
}

#endif
