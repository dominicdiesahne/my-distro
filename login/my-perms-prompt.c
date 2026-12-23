/*
 * my-perms-prompt (1.14.0): asks for your password on a screen of its own
 * when the Settings app gives a program a permission back (Permissions).
 *
 *     my-perms-prompt --user NAME      started by "my-perms ask", as root;
 *                                      file descriptor 3: the socket to it
 *     my-perms-prompt --key            (1.19.0) started by my-secure-key, as
 *                                      root: Ctrl+Alt+Del was pressed and no
 *                                      password is being asked for
 *     my-perms-prompt --dry-run --key FROM [--lang LANG]
 *                                      (the tests) what that one shows and
 *                                      says; FROM: "session NAME", "login"
 *                                      or "console N"
 *     my-perms-prompt --dry-run [--lang LANG]
 *                                      (the tests) reads what my-perms
 *                                      sends on standard input and prints
 *                                      what it would show and say; then
 *                                      (1.15.0) lines of steps: "TYPE text"
 *                                      (UTF-8, as the keys would type it),
 *                                      "BACK" (Backspace), "ENTER" (prints
 *                                      what it would send), "Q LINE" (a
 *                                      line of "setxkbmap -query"), "CONF"
 *                                      (prints the keyboard section),
 *                                      (1.16.0) "Q group: 1" (the session's
 *                                      group), "GROUP" (prints the group
 *                                      it would lock), (1.19.0) "KEY"
 *                                      (Ctrl+Alt+Del was pressed)
 *
 * Until 1.13.0 the Settings app asked for the password in a window of the
 * session. All programs of a session share its X server, and X11 has ways
 * to see every key that a keyboard grab doesn't stop (XInput 2 raw key
 * events, XQueryKeymap, the RECORD extension). So this program asks
 * where the session's programs can't look: like the login screen, on an X
 * server of its own (display :20) on a console of its own (VT 12 to 15,
 * or the first free one). Only the X server of the console that is shown
 * reads the keyboard and the mouse (Xorg closes its input devices when its
 * console goes to the back and opens them again when it comes back), so
 * while this screen is shown the session's X server gets no keys at all,
 * and its programs can't see any: raw events, the key map and RECORD are
 * per X server. Nothing of the session can connect to this X server:
 *   - it runs in a mount and network namespace of its own: a /tmp of its
 *     own (the server's lock file, its socket and the cookie files) and
 *     the abstract socket names of its own network namespace (so no
 *     program can take the server's name first and stand in between);
 *   - it wants a cookie (-auth), which only root (and the on-screen
 *     keyboard's user, see below) can read;
 *   - this program runs as root, not as the user: the user's programs
 *     can't read its memory nor send it signals. It reads the user's
 *     settings with the user's rights (setfsuid), only what it needs:
 *     the language (one of my-distro's), the size of text, high contrast,
 *     the screen reader.
 * The password goes from here to my-perms over the socket (root to root),
 * which checks it (its count of wrong passwords and waits) and answers;
 * this program never checks it itself. What is given back comes from
 * my-perms (worked out there from the saved list), never from the Settings
 * app, and the screen shows it: "mpv: the camera", and who asked (the
 * program that started my-perms: a hint, not a proof).
 *
 * Colors are its own (dark, or the high-contrast ones), not the user's
 * theme: a program can change the user's settings, and so could make the
 * text as dark as the background. Escape or "Cancel" cancels, and so do 2
 * minutes without a key or a click. (Until 1.18.0 also leaving the console,
 * Ctrl+Alt+F7; now it can't be left, see take_console.) When it ends the X server ends too and the console that
 * was shown before comes back (the X server switches back itself; this
 * program and my-perms check it again, also when the other one crashed:
 * the X server ends with this program, PR_SET_PDEATHSIG).
 *
 * The screen reader (login/speech.h, like the login screen): when the
 * user's screen reader is on (Settings, a my-reader running) or the login
 * screen's is (/var/lib/my-distro/login-reader), it says what the screen
 * shows, "Password", and its messages; never the letters of the password.
 * It speaks as the user through their sound server (PipeWire holds the
 * sound card while the session runs), outside this program's namespaces;
 * only what is said leaves this program. Super+Alt+S switches it on and
 * off here. What is said goes to SPEECH_LOG too (for the tests).
 *
 * The on-screen keyboard (xvkbd) works here too: the "Keyboard" button,
 * and it comes up by itself when the user's session has one open. It runs
 * as a user number of its own (KBD_UID, no account), never as root (xvkbd
 * can start programs from its menus) and not as "nobody" (other programs
 * may run as nobody): it gets its own copy of the cookie.
 *
 * (1.15.0) The keyboard layout is the session's: "setxkbmap -query" on the
 * display of the user's session (/run/my-login/N says whose it is), run as
 * the user and given 3 seconds (a program of the session can hold its X
 * server); its rules, model, layout, variant and options go into an
 * InputClass section that this X server reads after the system's files
 * (-configdir: a copy of /etc/X11/xorg.conf.d in its own /tmp), so every
 * keyboard gets it, also one plugged in later. Without a session layout
 * (none found, too slow, odd characters in a name) it is the system's
 * (/etc/X11/xorg.conf.d, as on the login screen). The keys are read through
 * Xlib's own input method (utf8-keys.h, shared with the login screen and
 * the screen lock: Xutf8LookupString, no input method server), so AltGr,
 * dead keys and Compose work, and the password takes any character the
 * layout types, as UTF-8: the same bytes as the session's programs (the
 * Settings app's dialog) send, so the same password. Control characters
 * are left out. Backspace takes away a whole character, the field shows a
 * dot per character, and nothing of it is ever said.
 *
 * (1.16.0) The session's current group too. With a layout like "de,us" and a
 * key that switches between them, the session may be on "us" while the
 * layout's first group is "de". The query (as the user, in the same 3
 * seconds) also asks the session's X server for its group (XkbGetState),
 * and this X server locks that group (XkbLockGroup, on its own server only;
 * the session's is not touched) once the screen is up. Keyboards plugged in
 * later are attached to the same core keyboard and may reset it, so it is
 * locked again when the X server tells of a new keyboard (and a second after
 * udevd's events came); a group the user switches to here with the key
 * stays. Only the group's number comes from the session (0 to 3, and below
 * the number of layouts), nothing of what is typed goes the other way.
 *
 * (1.15.0) Keyboards and mice plugged in while the screen is shown work too.
 * The X server finds new devices through udevd's events (libudev), which
 * udevd sends into its network namespace only, so this X server, in a
 * network namespace of its own, got none: only the devices there were when
 * it started worked. This program listens to them in the system's network
 * namespace (a netlink socket opened before it leaves it) and sends them on
 * unchanged into its own, only udevd's (from root, with libudev's header).
 *
 * The size follows the user's setting for text (Display, 100 to 200 %) and
 * the screen's pixel density.
 *
 * (1.19.0) How the user knows that it is the real one: a program of the
 * session can draw a copy of this screen in the session's X server. So this
 * screen first asks for Ctrl+Alt+Del, which only the system gets
 * (my-secure-key reads it from the keyboards themselves and tells this
 * program over a socket only root can reach), and has no password field
 * before that. Pressed on a copy, the same keys start this program with
 * --key: a screen of the system's own comes up in front of the copy and
 * says that no password was asked for, and whose session (or the login
 * screen) was shown. Without my-secure-key running it doesn't ask at all.
 *
 * Nothing may put itself in front of this screen meanwhile: X's own keys
 * (Ctrl+Alt+F1..F12) can be pressed by a program through XTEST, also while
 * its X server is in the back, and a program may have a text console of the
 * user's. So the console is taken first (black, before the X server is up)
 * and switching is locked (VT_LOCKSWITCH, root's) until this program ends.
 * If it hangs, a watchdog ends it (WATCHDOG_S), and my-perms or
 * my-secure-key unlock the consoles.
 */
#define _GNU_SOURCE
#include <X11/XKBlib.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/cursorfont.h>
#include <X11/keysym.h>
#include <X11/Xft/Xft.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <linux/kd.h>
#include <linux/netlink.h>
#include <linux/vt.h>
#include <poll.h>
#include <pwd.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/fsuid.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/prctl.h>
#include <sys/random.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "settings.h"
#include "i18n.h"
#include "speech.h"
#include "utf8-keys.h"

#define XORG         "/usr/bin/Xorg"
#define XVKBD        "/usr/bin/xvkbd"
#define XORG_LOG     "/var/log/Xorg.perms-prompt.log"
#define LOGIN_READER "/var/lib/my-distro/login-reader"
#define SPEECH_LOG   "/run/my-login/perms-prompt-speech.log"
#define DISPLAY_NO   20
#define AUTH         "/tmp/.perms-prompt-auth"      /* in its own /tmp */
#define KBD_AUTH     "/tmp/.perms-prompt-kbd-auth"
#define KBD_UID      65530    /* the on-screen keyboard's (no account) */
#define SOCK         3        /* the socket to my-perms */
#define IDLE_S       120      /* cancelled after so long without a key */
#define XORG_WAIT_S  30
#define REPLY_WAIT_S 30
#define PASS_MAX     254      /* bytes (UTF-8); "my-perms set" takes as many */
#define ITEMS_MAX    64
#define SETXKBMAP    "/usr/bin/setxkbmap"                      /* (1.15.0) */
#define LOGIN_RUN    "/run/my-login"         /* N: whose session :N shows */
#define XORG_CONF_D  "/etc/X11/xorg.conf.d"
#define CONF_DIR     "/tmp/.perms-prompt-xorg.conf.d"  /* in its own /tmp */
#define CONF_KBD     "zzzz-my-perms-prompt-keyboard.conf"   /* (read last) */
#define QUERY_WAIT_MS 3000
#define XKB_MAX      128
#define UDEV_GROUP   2        /* libudev's netlink group: udevd's events */
#define ITEMS_SHOWN  10
#define KEY_SOCK     "/run/my-secure-key/sock"                 /* (1.19.0) */
#define PROMPT_RUN   "/run/my-perms-prompt"  /* my-perms' "lock": one screen at a time */
#define LOCK_WAIT_MS 3000     /* --key: a screen that is just ending */
#define EXIT_BUSY    9        /* --key: another one is open (my-secure-key knows it) */
#define SWITCH_S     30       /* for the session's X server to let its console go */
#define WATCHDOG_S   30       /* ended when it hangs for so long */

static Display *dpy;
static int scr, sw, sh;
static Window root, win;
static Visual *vis;
static Colormap cmap;
static Pixmap buf;
static XftDraw *draw;
static XftFont *f_title, *f_text, *f_small;
static XftColor c_bg, c_card, c_text, c_dim, c_accent, c_field, c_error, c_on_accent;
static double scale = 1;

struct rect { int x, y, w, h; };
static struct rect r_field, r_ok, r_cancel, r_kbd;

static char items[ITEMS_MAX][192], who[256], pass[PASS_MAX + 1], message[256];
static int nitems, extra, checking, reader, dry_run;
/* (1.19.0) --key; what was shown before it (FROM_NAME: whose session, or the
 * console's number); no password field before the key; the socket to
 * my-secure-key; the console of ours, its keyboard mode before */
static enum { FROM_OTHER, FROM_LOGIN, FROM_SESSION, FROM_CONSOLE } from;
static char from_name[64];
static int key_mode, await_key = 1, key_fd = -1, tty_mine = -1, kb_mode = -1;
static time_t last_input, reply_until;

static struct settings cfg;
static char user_name[64], user_home[256];
static uid_t user_uid;
static gid_t user_gid;
static int vt_orig, vt_mine, ns_mnt = -1, ns_net = -1, kbd_ok;
static pid_t xorg_pid, kbd_pid;
static volatile sig_atomic_t stopping;

/* (1.15.0) the session's keyboard layout, the input method, the relay of
 * udevd's events */
static const char *xkb_keys[] = { "rules", "model", "layout", "variant", "options" };
static const char *xkb_opts[] = { "XkbRules", "XkbModel", "XkbLayout", "XkbVariant", "XkbOptions" };
static char xkb[5][XKB_MAX];
static int xkb_bad, conf_ok, uev_in = -1, uev_out = -1;
/* (1.16.0) the session's current group (0 to 3; -1: not known), the one to
 * keep locked on this X server, its Xkb event number, when to lock again */
static int sess_group = -1, want_group = -1, xkb_event;
static time_t relock_at;

static int px(double v)
{
	return (int)(v * scale + 0.5);
}

/* --- What is given back (from my-perms) ----------------------------------- */

/* A line from FD (without the "\n") within MS milliseconds: 1, else 0 */
static int fd_line(int fd, char *line, size_t len, int ms)
{
	size_t n = 0;

	for (;;) {
		struct pollfd p = { fd, POLLIN, 0 };
		char c;
		ssize_t r = poll(&p, 1, ms);

		if (r < 0 && errno == EINTR && !stopping)
			continue;
		if (r <= 0)
			return 0;
		r = read(fd, &c, 1);
		if (r < 0 && errno == EINTR)
			continue;
		if (r <= 0)
			return 0;
		if (c == '\n') {
			line[n] = '\0';
			return 1;
		}
		if (n + 1 < len)
			line[n++] = c;
	}
}

/* "G PROGRAM what" -> "PROGRAM: the camera" (translated) */
static void add_item(const char *prog, const char *what)
{
	const char *fmt = !strcmp(what, "camera") ? _("%s: the camera") :
	                  !strcmp(what, "microphone") ? _("%s: the microphone") :
	                  !strcmp(what, "home=full") ? _("%s: the whole home folder") :
	                  !strcmp(what, "home=read") ? _("%s: the home folder, read-only") :
	                  !strcmp(what, "home=downloads") ? _("%s: the Downloads folder") : NULL;

	if (!fmt)
		return;
	if (nitems >= ITEMS_MAX || nitems >= ITEMS_SHOWN) {
		extra++;
		return;
	}
	snprintf(items[nitems++], sizeof items[0], fmt, prog);
}

/* What my-perms sends first: "G ..." lines, "A WHO", an empty line */
static int read_request(int fd)
{
	char line[512], prog[64], what[32];

	while (fd_line(fd, line, sizeof line, 10000)) {
		if (!line[0])
			return nitems > 0;
		for (char *p = line; *p; p++)
			if ((unsigned char)*p < 0x20 || *p == 0x7f)
				*p = '?';
		if (!strncmp(line, "A ", 2))
			snprintf(who, sizeof who, "%.255s", line + 2);
		else if (sscanf(line, "G %63s %31s", prog, what) == 2)
			add_item(prog, what);
	}
	return 0;
}

/* --- The user's settings, language and screen reader -------------------- */

/* Is a process COMM of the user running? */
static int user_runs(const char *comm)
{
	DIR *d = opendir("/proc");
	struct dirent *e;
	int found = 0;

	while (d && !found && (e = readdir(d))) {
		char path[300], name[64] = "";
		struct stat st;
		FILE *f;

		if (e->d_name[0] < '1' || e->d_name[0] > '9')
			continue;
		snprintf(path, sizeof path, "/proc/%s", e->d_name);
		if (stat(path, &st) != 0 || st.st_uid != user_uid)
			continue;
		snprintf(path, sizeof path, "/proc/%s/comm", e->d_name);
		if ((f = fopen(path, "r"))) {
			if (fgets(name, sizeof name, f))
				name[strcspn(name, "\n")] = '\0';
			fclose(f);
		}
		found = !strcmp(name, comm);
	}
	if (d)
		closedir(d);
	return found;
}

/* One of my-distro's languages, else the system's */
static void set_language(const char *wanted)
{
	static const char *langs[][2] = { LANGUAGES };
	char lang[64], language[80];

	i18n_system_language(lang, sizeof lang);
	for (size_t i = 0; wanted && i < sizeof langs / sizeof langs[0]; i++)
		if (!strcmp(wanted, langs[i][0]))
			snprintf(lang, sizeof lang, "%s", wanted);
	snprintf(language, sizeof language, "%.*s:en", (int)strcspn(lang, "."), lang);
	setenv("LANG", lang, 1);
	setenv("LANGUAGE", language, 1);
	unsetenv("LC_ALL");
	unsetenv("LC_MESSAGES");
	i18n_init();
	speech_language(lang);
}

static void load_user(const char *name)
{
	struct passwd *pw = name ? getpwnam(name) : NULL;

	if (!name) {                             /* (1.19.0) --key without a session */
		settings_load(&cfg, "/nonexistent");
		set_language(NULL);
		reader = access(LOGIN_READER, F_OK) == 0;
		return;
	}
	if (!pw || pw->pw_uid == 0) {
		fprintf(stderr, "my-perms-prompt: no such user\n");
		exit(5);
	}
	snprintf(user_name, sizeof user_name, "%s", pw->pw_name);
	snprintf(user_home, sizeof user_home, "%s", pw->pw_dir);
	user_uid = pw->pw_uid;
	user_gid = pw->pw_gid;
	/* with the user's rights: a link in the home folder to a file of
	 * root's reads nothing */
	setfsgid(user_gid);
	setfsuid(user_uid);
	settings_load(&cfg, user_home);
	setfsuid(0);
	setfsgid(0);
	set_language(cfg.language[0] ? cfg.language : NULL);
	reader = cfg.screen_reader || access(LOGIN_READER, F_OK) == 0 || user_runs("my-reader");
}

/* In the child that speaks (speech.h): out of this program's namespaces,
 * the user's sound server as the user (else ALSA's sysdefault, as root:
 * no session sound server) */
static void speak_outside(void)
{
	char rt[64], sock[96];

	for (int fd = 3; fd < 1024; fd++)
		if (fd != ns_mnt && fd != ns_net)
			close(fd);
	if ((ns_mnt >= 0 && setns(ns_mnt, CLONE_NEWNS) != 0) ||
	    (ns_net >= 0 && setns(ns_net, CLONE_NEWNET) != 0))
		_exit(1);
	close(ns_mnt);
	close(ns_net);
	snprintf(rt, sizeof rt, "/run/user/%u", (unsigned)user_uid);
	snprintf(sock, sizeof sock, "%s/pipewire-0", rt);
	if (access(sock, F_OK) != 0) {
		speech_device = "sysdefault";
		return;
	}
	if (initgroups(user_name, user_gid) != 0 || setgid(user_gid) != 0 || setuid(user_uid) != 0)
		_exit(1);
	clearenv();
	setenv("PATH", "/usr/bin:/bin", 1);
	setenv("HOME", user_home, 1);
	setenv("XDG_RUNTIME_DIR", rt, 1);
	speech_device = NULL;
}

static void say(const char *text)
{
	if (dry_run)
		printf("SAY %s\n", text);
	else if (reader)
		speech_say(text);
}

/* (1.19.0) The texts about the key */
static const char *t_press(void)
{
	return _("Press Ctrl+Alt+Del to type your password.");
}

static const char *t_why(void)
{
	return _("Only the system gets these keys. On a copy of this screen that a program made "
	         "they bring up the system's own screen, which says so.");
}

static const char *t_other_ways(void)
{
	return _("Ctrl+Alt+End works too. Without a keyboard, hold both mouse buttons for "
	         "3 seconds or press the power button briefly.");
}

static const char *t_not_asked(void)
{
	return _("The system is not asking for a password. If a screen for giving permissions "
	         "back was shown just now, a program made it: don't type your password there.");
}

/* What was shown before --key, "" if unknown */
static const char *t_from(void)
{
	static char line[400];

	line[0] = '\0';
	if (from == FROM_SESSION)
		snprintf(line, sizeof line, _("Before this, the session of %s was shown. If you saw a "
		         "login screen there, a program made it too."), from_name);
	else if (from == FROM_LOGIN)
		snprintf(line, sizeof line, "%s", _("Before this, the system's own login screen was shown."));
	else if (from == FROM_CONSOLE)
		snprintf(line, sizeof line, _("Before this, the text console %s was shown."), from_name);
	return line;
}

/* What the screen says when it comes up (after BEFORE: "Screen reader on") */
static void say_all(const char *before)
{
	char all[4096];
	size_t n = 0;

	if (before)
		n += snprintf(all + n, sizeof all - n, "%s. ", before);
	if (key_mode) {                          /* (1.19.0) */
		snprintf(all + n, sizeof all - n, "%s. %s %s %s", _("The system's own screen"),
		         t_not_asked(), t_from(), _("Press Enter or Escape to go back. Nothing was "
		         "closed or changed."));
		say(all);
		return;
	}
	n += snprintf(all + n, sizeof all - n, "%s. %s ", _("Give permissions back"),
	              _("Give these programs back what you took from them?"));
	for (int i = 0; i < nitems && n < sizeof all; i++)
		n += snprintf(all + n, sizeof all - n, "%s. ", items[i]);
	if (extra && n < sizeof all)
		n += snprintf(all + n, sizeof all - n, "(+%d). ", extra);
	if (n < sizeof all) {
		n += snprintf(all + n, sizeof all - n, _("Asked for by %s"), who);
		if (n < sizeof all && await_key)
			snprintf(all + n, sizeof all - n, ". %s %s", t_press(), t_other_ways());
		else if (n < sizeof all)
			snprintf(all + n, sizeof all - n, ". %s", _("Password"));
	}
	say(all);
}

/* --- Console, namespaces, X server ---------------------------------------- */

static int vt_active(void)
{
	char b[16] = "";
	FILE *f = fopen("/sys/class/tty/tty0/active", "r");
	int vt = 0;

	if (f) {
		if (fgets(b, sizeof b, f))
			sscanf(b, "tty%d", &vt);
		fclose(f);
	}
	return vt;
}

/* A free console (12 to 15, else the first free one); the one shown now
 * in *ORIG */
static int pick_vt(int *orig)
{
	struct vt_stat st;
	int fd = open("/dev/tty0", O_RDWR | O_NOCTTY | O_CLOEXEC), vt = 0, n;

	if (fd < 0)
		return 0;
	if (ioctl(fd, VT_GETSTATE, &st) == 0) {
		*orig = st.v_active;
		for (n = 12; n <= 15 && !vt; n++)
			if (!(st.v_state & (1 << n)))
				vt = n;
	}
	if (!vt && ioctl(fd, VT_OPENQRY, &n) == 0 && n > 1)
		vt = n;
	close(fd);
	return vt;
}

static void on_alarm(int sig)
{
	(void)sig;
}

/* (1.19.0) A text console a user is logged in on is that user's: one of
 * their programs may have asked to be told before it is left (VT_PROCESS)
 * and never let it go. That is taken back. 0: it is root's (also an X
 * server's: that one lets go) */
static int free_console(int vt)
{
	struct vt_mode m = { .mode = VT_AUTO };
	char path[32];
	struct stat st;
	int fd, users;

	snprintf(path, sizeof path, "/dev/tty%d", vt);
	fd = open(path, O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
	if (fd < 0)
		return 0;
	users = fstat(fd, &st) == 0 && st.st_uid != 0;
	if (users) {
		ioctl(fd, KDSETMODE, KD_TEXT);
		ioctl(fd, VT_SETMODE, &m);
	}
	close(fd);
	return users;
}

/* (1.19.0) Console VT to the front, black and deaf, at once (the X server
 * takes seconds), and no other one may come to the front until
 * unlock_consoles. From here on only root decides what is on the screen. */
static int take_console(int vt)
{
	static const char black[] = "\033[0m\033[2J\033[H\033[?25l\n  my-distro\n";
	char path[32];
	int fd = open("/dev/tty0", O_RDWR | O_NOCTTY | O_CLOEXEC), theirs, ok = 0;

	snprintf(path, sizeof path, "/dev/tty%d", vt);
	tty_mine = open(path, O_RDWR | O_NOCTTY | O_CLOEXEC);
	if (fd < 0 || tty_mine < 0)
		goto out;
	if (ioctl(tty_mine, KDGKBMODE, &kb_mode) != 0)
		kb_mode = -1;
	ioctl(tty_mine, KDSKBMODE, K_OFF);           /* (nothing typed shows up on it) */
	if (write(tty_mine, black, sizeof black - 1) < 0) {
		/* (not black then) */
	}
	ioctl(fd, VT_UNLOCKSWITCH, 0);               /* (one that crashed left it locked) */
	theirs = free_console(vt_orig);
	if (ioctl(fd, VT_ACTIVATE, vt) != 0)
		goto out;
	for (int i = 0; i < SWITCH_S * 50 && !stopping && vt_active() != vt; i++) {
		usleep(20000);
		if (theirs && i % 5 == 4) {              /* (asked for again: taken back again) */
			free_console(vt_orig);
			ioctl(fd, VT_ACTIVATE, vt);
		}
	}
	ok = ioctl(fd, VT_LOCKSWITCH, 0) == 0 && vt_active() == vt;
out:
	if (fd >= 0)
		close(fd);
	if (!ok)
		fprintf(stderr, "my-perms-prompt: can't take console %d\n", vt);
	return ok;
}

/* (1.19.0) --key without an X server: at least the text, on our console */
static void say_on_console(void)
{
	dprintf(tty_mine, "\033[2J\033[H\n  %s\n\n  %s\n\n  %s\n", _("The system's own screen"),
	        t_not_asked(), t_from());
	for (int i = 0; i < 10 && !stopping; i++)
		sleep(1);
}

/* (1.19.0) --key: one screen at a time (my-perms holds this lock while the
 * password screen is open, and a moment longer) */
static int one_screen(void)
{
	int fd;

	mkdir(PROMPT_RUN, 0700);
	fd = open(PROMPT_RUN "/lock", O_RDWR | O_CREAT | O_NOFOLLOW | O_NOCTTY | O_CLOEXEC, 0600);
	for (int i = 0; fd >= 0 && i < LOCK_WAIT_MS / 50; i++) {
		if (flock(fd, LOCK_EX | LOCK_NB) == 0)
			return 1;                        /* (held until this program ends) */
		usleep(50000);
	}
	return 0;
}

/* The console that was shown before back (if ours is still shown), and
 * ours freed */
static void restore_vt(void)
{
	int fd;

	if (tty_mine >= 0) {
		if (kb_mode >= 0)
			ioctl(tty_mine, KDSKBMODE, kb_mode);
		close(tty_mine);
		tty_mine = -1;
	}
	if (!vt_mine)
		return;
	fd = open("/dev/tty0", O_RDWR | O_NOCTTY | O_CLOEXEC);
	if (fd < 0)
		return;
	ioctl(fd, VT_UNLOCKSWITCH, 0);           /* (1.19.0) */
	if (!vt_orig || vt_orig == vt_mine) {
		close(fd);
		return;
	}
	if (vt_active() == vt_mine) {
		signal(SIGALRM, on_alarm);           /* (WAITACTIVE: 3 s at most) */
		ioctl(fd, VT_ACTIVATE, vt_orig);
		alarm(3);
		ioctl(fd, VT_WAITACTIVE, vt_orig);
		alarm(0);
	}
	ioctl(fd, VT_DISALLOCATE, vt_mine);
	close(fd);
}

static void stop_xorg(void)
{
	if (xorg_pid <= 0)
		return;
	kill(xorg_pid, SIGTERM);
	for (int i = 0; i < 100 && waitpid(xorg_pid, NULL, WNOHANG) == 0; i++)
		usleep(50000);
	if (waitpid(xorg_pid, NULL, WNOHANG) == 0) {
		kill(xorg_pid, SIGKILL);
		waitpid(xorg_pid, NULL, 0);
	}
	xorg_pid = 0;
}

static void stop_keyboard(void)
{
	if (kbd_pid > 0) {
		kill(-kbd_pid, SIGTERM);
		waitpid(kbd_pid, NULL, 0);
	}
	kbd_pid = 0;
}

/* Ends it all: the on-screen keyboard, the X server, the console back */
static void finish(int code)
{
	memset(pass, 0, sizeof pass);
	stop_keyboard();
	if (dpy) {
		XUngrabKeyboard(dpy, CurrentTime);
		XCloseDisplay(dpy);
		dpy = NULL;
	}
	stop_xorg();
	restore_vt();
	speech_hush();
	exit(code);
}

static void cancel(void)
{
	if (!key_mode && write(SOCK, "C\n", 2) != 2) {
		/* (my-perms is gone: it ends all the same) */
	}
	finish(0);
}

static int on_io_error(Display *d)
{
	(void)d;
	dpy = NULL;                              /* (the server is gone) */
	cancel();
	return 0;
}

static int ignore_x_errors(Display *d, XErrorEvent *e)
{
	(void)d; (void)e;
	return 0;
}

static void on_stop(int sig)
{
	(void)sig;
	stopping = 1;
}

/* A mount and network namespace of its own, with a /tmp of its own (see
 * the top); the old ones kept for the speech */
static int own_namespaces(void)
{
	ns_mnt = open("/proc/self/ns/mnt", O_RDONLY | O_CLOEXEC);
	ns_net = open("/proc/self/ns/net", O_RDONLY | O_CLOEXEC);
	if (ns_mnt < 0 || ns_net < 0 || unshare(CLONE_NEWNS | CLONE_NEWNET) != 0 ||
	    mount(NULL, "/", NULL, MS_REC | MS_PRIVATE, NULL) != 0 ||
	    mount("tmpfs", "/tmp", "tmpfs", MS_NOSUID | MS_NODEV | MS_NOEXEC, "mode=1777,size=8m") != 0)
		return 0;
	return mkdir("/tmp/.X11-unix", 01777) == 0 && chmod("/tmp/.X11-unix", 01777) == 0;
}

static void put16(unsigned char *b, size_t *n, size_t v)
{
	b[(*n)++] = (unsigned char)(v >> 8);
	b[(*n)++] = (unsigned char)v;
}

/* An X authority file for display :DISPLAY_NO with COOKIE, OWNER's (0400) */
static int write_auth(const char *path, uid_t owner, const unsigned char *cookie)
{
	static const char name[] = "MIT-MAGIC-COOKIE-1";
	unsigned char rec[128];
	char num[8];
	size_t n = 0;
	int fd, ok;

	snprintf(num, sizeof num, "%d", DISPLAY_NO);
	put16(rec, &n, 0xffff);                   /* FamilyWild: any address */
	put16(rec, &n, 0);
	put16(rec, &n, strlen(num));
	memcpy(rec + n, num, strlen(num));
	n += strlen(num);
	put16(rec, &n, sizeof name - 1);
	memcpy(rec + n, name, sizeof name - 1);
	n += sizeof name - 1;
	put16(rec, &n, 16);
	memcpy(rec + n, cookie, 16);
	n += 16;
	fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
	if (fd < 0)
		return 0;
	ok = write(fd, rec, n) == (ssize_t)n && fchown(fd, owner, owner) == 0 && fchmod(fd, 0400) == 0;
	return close(fd) == 0 && ok;
}

/* --- (1.15.0) The session's keyboard layout -------------------------------- */

/* A line of "setxkbmap -query" ("layout:     de,us"); a value with
 * characters other than XKB's names have, or too long, makes it all unused */
static void xkb_line(const char *line)
{
	/* (1.16.0) "group: 1" (from this program's own query, XkbGetState): one
	 * digit 0 to 3; anything else: not known */
	if (!strncmp(line, "group:", 6)) {
		const char *g = line + 6 + strspn(line + 6, " \t");

		sess_group = g[0] >= '0' && g[0] <= '3' && !g[1 + strspn(g + 1, " \t\r\n")] ? g[0] - '0' : -1;
		return;
	}
	for (int i = 0; i < 5; i++) {
		size_t k = strlen(xkb_keys[i]), n;
		const char *v;

		if (strncmp(line, xkb_keys[i], k) || line[k] != ':')
			continue;
		v = line + k + 1;
		v += strspn(v, " \t");
		n = strcspn(v, " \t\r\n");
		if (n >= XKB_MAX || v[n + strspn(v + n, " \t\r\n")])
			xkb_bad = 1;
		for (size_t j = 0; j < n; j++)
			if (!isalnum((unsigned char)v[j]) && !strchr("_-+.,:()", v[j]))
				xkb_bad = 1;
		if (!xkb_bad)
			snprintf(xkb[i], sizeof xkb[i], "%.*s", (int)n, v);
	}
}

/* The InputClass section with the session's layout into BUF; 0: none to
 * use (no layout, or odd names). Options "srvrkeys:" are left out (they
 * could take away Ctrl+Alt+F1..F12, which leave and so cancel the screen). */
static int xkb_conf(char *buf, size_t len)
{
	char opts[XKB_MAX] = "", copy[XKB_MAX], *o, *save;
	size_t n;

	if (xkb_bad || !xkb[2][0])
		return 0;
	snprintf(copy, sizeof copy, "%s", xkb[4]);
	for (o = strtok_r(copy, ",", &save); o; o = strtok_r(NULL, ",", &save))
		if (strncmp(o, "srvrkeys:", 9))
			snprintf(opts + strlen(opts), sizeof opts - strlen(opts), "%s%s", opts[0] ? "," : "", o);
	n = snprintf(buf, len, "# The keyboard layout of the session (my-perms-prompt, 1.15.0)\n"
	             "Section \"InputClass\"\n"
	             "    Identifier \"my-perms-prompt keyboard\"\n"
	             "    MatchIsKeyboard \"on\"\n");
	for (int i = 0; i < 5 && n < len; i++)
		if (xkb[i][0] || i >= 3)        /* (variant and options: also empty) */
			n += snprintf(buf + n, len - n, "    Option \"%s\" \"%s\"\n", xkb_opts[i],
			              i == 4 ? opts : xkb[i]);
	if (n < len)
		n += snprintf(buf + n, len - n, "EndSection\n");
	return n < len;
}

/* The group to lock on this X server: the session's, when its layout is
 * used and has so many groups ("de,us": 2); -1: none (the first one then) */
static int group_to_lock(void)
{
	char text[2048];
	int n = 1;

	if (sess_group < 0 || !xkb_conf(text, sizeof text))
		return -1;
	for (const char *p = xkb[2]; *p; p++)
		n += *p == ',';
	return sess_group < n ? sess_group : -1;
}

/* Locks WANT_GROUP on this X server's keyboard (all of its keyboards are
 * one, the core keyboard: devices plugged in later are attached to it, and
 * may reset it, so this is done again, see the event loop) */
static void lock_group(void)
{
	XkbStateRec st;

	if (want_group < 0 || XkbGetState(dpy, XkbUseCoreKbd, &st) != Success || st.locked_group == want_group)
		return;
	XkbLockGroup(dpy, XkbUseCoreKbd, (unsigned)want_group);
	XFlush(dpy);
}

/* The Xkb events that tell of a keyboard that changed or a group that was
 * switched; the group of the session is locked once */
static void group_setup(void)
{
	int op, err, major = XkbMajorVersion, minor = XkbMinorVersion;

	want_group = group_to_lock();
	if (want_group < 0 || !XkbQueryExtension(dpy, &op, &xkb_event, &err, &major, &minor)) {
		want_group = -1;
		return;
	}
	XkbSelectEvents(dpy, XkbUseCoreKbd, XkbNewKeyboardNotifyMask | XkbStateNotifyMask,
	                XkbNewKeyboardNotifyMask | XkbStateNotifyMask);
	lock_group();
}

/* An Xkb event: a new keyboard (plugged in): lock the group again; a group
 * the user switched with a key here: the one to keep from now on */
static void group_event(XEvent *e)
{
	XkbEvent *x = (XkbEvent *)e;

	if (x->any.xkb_type == XkbNewKeyboardNotify) {
		lock_group();
	} else if (x->any.xkb_type == XkbStateNotify && (x->state.changed & XkbGroupLockMask) &&
	           (x->state.event_type == KeyPress || x->state.event_type == KeyRelease)) {
		want_group = x->state.locked_group;
	}
}

/* Whose session display :N shows (my-login writes the user's name into
 * LOGIN_RUN/N while it runs, "waiting" while the login screen is shown);
 * 0: no such display */
static int display_state(int n, char *who_there, size_t len)
{
	char path[64];
	int fd;
	ssize_t r;

	snprintf(path, sizeof path, LOGIN_RUN "/%d", n);
	fd = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
	if (fd < 0)
		return 0;
	r = read(fd, who_there, len - 1);
	close(fd);
	who_there[r > 0 ? r : 0] = '\0';
	who_there[strcspn(who_there, "\n")] = '\0';
	return 1;
}

/* The display of the user's session; -1: none */
static int session_display(void)
{
	char who_there[80];

	for (int n = 0; n <= 9 && user_name[0]; n++)
		if (display_state(n, who_there, sizeof who_there) && !strcmp(who_there, user_name))
			return n;
	return -1;
}

/* (1.19.0) --key: what console VT_ORIG shows (display :N is on console
 * 7 + N): a session, the login screen or a text console */
static void find_from(void)
{
	if (vt_orig >= 7 && vt_orig <= 16 && display_state(vt_orig - 7, from_name, sizeof from_name) &&
	    from_name[0]) {
		from = !strcmp(from_name, "waiting") ? FROM_LOGIN : FROM_SESSION;
	} else if (vt_orig > 0) {
		snprintf(from_name, sizeof from_name, "%d", vt_orig);
		from = FROM_CONSOLE;
	}
}

/* The session's layout: "setxkbmap -query" on its display, as the user,
 * QUERY_WAIT_MS at most (a program of the session may hold its X server) */
static void session_layout(void)
{
	char out[4096], *line, *save;
	size_t len = 0;
	int n = session_display(), p[2], st = 0;
	struct timespec t0;
	pid_t pid;

	if (n < 0 || access(SETXKBMAP, X_OK) != 0 || pipe2(p, O_CLOEXEC) != 0)
		return;
	pid = fork();
	if (pid == 0) {
		char d[16];
		int null = open("/dev/null", O_RDWR);

		if (null < 0 || dup2(null, 0) != 0 || dup2(p[1], 1) != 1 || dup2(null, 2) != 2)
			_exit(1);
		for (int fd = 3; fd < 1024; fd++)
			close(fd);
		if (initgroups(user_name, user_gid) != 0 || setgid(user_gid) != 0 || setuid(user_uid) != 0)
			_exit(1);
		snprintf(d, sizeof d, ":%d", n);
		clearenv();
		setenv("DISPLAY", d, 1);
		setenv("HOME", user_home, 1);           /* (~/.Xauthority, if any) */
		{                                       /* (1.19.0) or where my-login put the
		                                         * cookie: no home folder to write to */
			char xa[64];

			snprintf(xa, sizeof xa, "/run/user/%u/Xauthority", (unsigned)user_uid);
			if (access(xa, R_OK) == 0)
				setenv("XAUTHORITY", xa, 1);
		}
		setenv("PATH", "/usr/bin:/bin", 1);
		{                                       /* (1.16.0) the current group: "group: 1" */
			Display *sd = XOpenDisplay(d);
			XkbStateRec st;
			char g[16];

			if (sd && XkbGetState(sd, XkbUseCoreKbd, &st) == Success) {
				snprintf(g, sizeof g, "group: %d\n", (int)st.group);
				if (write(1, g, strlen(g)) < 0)
					_exit(1);
			}
			if (sd)
				XCloseDisplay(sd);
		}
		execl(SETXKBMAP, "setxkbmap", "-query", (char *)NULL);
		_exit(127);
	}
	close(p[1]);
	if (pid < 0) {
		close(p[0]);
		return;
	}
	clock_gettime(CLOCK_MONOTONIC, &t0);
	for (;;) {
		struct timespec t;
		struct pollfd pf = { p[0], POLLIN, 0 };
		long left;
		ssize_t r;

		clock_gettime(CLOCK_MONOTONIC, &t);
		left = QUERY_WAIT_MS - ((t.tv_sec - t0.tv_sec) * 1000 + (t.tv_nsec - t0.tv_nsec) / 1000000);
		if (left <= 0 || len >= sizeof out - 1) {
			st = -1;                             /* (too slow, or too much) */
			break;
		}
		r = poll(&pf, 1, (int)left);
		if (r < 0 && errno == EINTR)
			continue;
		if (r <= 0)
			continue;
		r = read(p[0], out + len, sizeof out - 1 - len);
		if (r < 0 && errno == EINTR)
			continue;
		if (r <= 0)
			break;
		len += (size_t)r;
	}
	close(p[0]);
	kill(pid, SIGKILL);
	if (waitpid(pid, &n, 0) != pid || !WIFEXITED(n) || WEXITSTATUS(n) != 0 || st < 0)
		return;
	out[len] = '\0';
	for (line = strtok_r(out, "\n", &save); line; line = strtok_r(NULL, "\n", &save))
		xkb_line(line);
}

static int conf_file(const struct dirent *e)
{
	size_t n = strlen(e->d_name);

	return e->d_name[0] != '.' && n > 5 && !strcmp(e->d_name + n - 5, ".conf");
}

/* LEN bytes of DATA into a new file PATH (0644) */
static int new_file(const char *path, const char *data, size_t len)
{
	int fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0644), ok;

	if (fd < 0)
		return 0;
	ok = write(fd, data, len) == (ssize_t)len;
	return close(fd) == 0 && ok;
}

/* The X server's configuration folder in its own /tmp (CONF_DIR): the
 * system's files, then the session's layout. 0: none (it then reads the
 * system's own folder, as before) */
static int write_conf(void)
{
	static char data[64 * 1024];
	char text[2048], path[600];
	struct dirent **list = NULL;
	int n, ok;

	if (!xkb_conf(text, sizeof text) || mkdir(CONF_DIR, 0755) != 0)
		return 0;
	n = scandir(XORG_CONF_D, &list, conf_file, alphasort);
	ok = n >= 0 || errno == ENOENT;
	for (int i = 0; i < n; i++) {
		int fd;
		ssize_t r = -1;
		struct stat st;

		snprintf(path, sizeof path, XORG_CONF_D "/%s", list[i]->d_name);
		fd = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
		if (fd >= 0 && fstat(fd, &st) == 0 && S_ISREG(st.st_mode))
			r = read(fd, data, sizeof data);
		if (fd >= 0)
			close(fd);
		snprintf(path, sizeof path, CONF_DIR "/%s", list[i]->d_name);
		if (r < 0 || r == (ssize_t)sizeof data || !new_file(path, data, (size_t)r))
			ok = 0;                              /* (a part only: none) */
		free(list[i]);
	}
	free(list);
	return ok && new_file(CONF_DIR "/" CONF_KBD, text, strlen(text));
}

/* --- (1.15.0) Keyboards and mice plugged in: udevd's events relayed -------- */

/* A netlink socket for uevents in the network namespace it is made in;
 * GROUPS: the groups to listen to (0: only to send) */
static int uevent_socket(unsigned groups)
{
	struct sockaddr_nl a = { .nl_family = AF_NETLINK, .nl_groups = groups };
	int on = 1, size = 1 << 20,
	    fd = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC | SOCK_NONBLOCK, NETLINK_KOBJECT_UEVENT);

	if (fd < 0)
		return -1;
	if (groups && (setsockopt(fd, SOL_SOCKET, SO_PASSCRED, &on, sizeof on) != 0 ||
	               (setsockopt(fd, SOL_SOCKET, SO_RCVBUFFORCE, &size, sizeof size) != 0 &&
	                setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &size, sizeof size) != 0))) {
		close(fd);
		return -1;
	}
	if (bind(fd, (struct sockaddr *)&a, sizeof a) != 0) {
		close(fd);
		return -1;
	}
	return fd;
}

/* udevd's events (from root, libudev's header) from the system's network
 * namespace on into this one's, where the X server's libudev listens */
static void relay_uevents(void)
{
	static char data[64 * 1024];

	for (;;) {
		char ctl[CMSG_SPACE(sizeof(struct ucred))];
		struct sockaddr_nl from = { 0 }, to = { .nl_family = AF_NETLINK, .nl_groups = UDEV_GROUP };
		struct iovec iov = { data, sizeof data };
		struct msghdr m = { 0 };
		struct ucred *cred = NULL;
		ssize_t n;

		m.msg_name = &from;
		m.msg_namelen = sizeof from;
		m.msg_iov = &iov;
		m.msg_iovlen = 1;
		m.msg_control = ctl;
		m.msg_controllen = sizeof ctl;
		n = recvmsg(uev_in, &m, 0);
		if (n < 0 && (errno == EINTR || errno == ENOBUFS))
			continue;                            /* (ENOBUFS: some were lost) */
		if (n <= 0)
			return;
		for (struct cmsghdr *c = CMSG_FIRSTHDR(&m); c; c = CMSG_NXTHDR(&m, c))
			if (c->cmsg_level == SOL_SOCKET && c->cmsg_type == SCM_CREDENTIALS)
				cred = (struct ucred *)CMSG_DATA(c);
		if ((m.msg_flags & (MSG_TRUNC | MSG_CTRUNC)) || !cred || cred->uid != 0 ||
		    from.nl_groups != UDEV_GROUP || n < 8 || memcmp(data, "libudev", 8))
			continue;
		if (sendto(uev_out, data, (size_t)n, 0, (struct sockaddr *)&to, sizeof to) < 0) {
			/* (nobody listens yet, or full: this one is lost) */
		}
	}
}

/* Xorg on console VT; returns when it is ready (it sends SIGUSR1 to its
 * parent when it was started with SIGUSR1 ignored, as xinit does) */
static int start_xorg(int vt)
{
	char dpyname[16], vtarg[16];
	sigset_t set, old;
	siginfo_t info;
	struct timespec wait = { XORG_WAIT_S, 0 };
	pid_t me = getpid();

	snprintf(dpyname, sizeof dpyname, ":%d", DISPLAY_NO);
	snprintf(vtarg, sizeof vtarg, "vt%d", vt);
	sigemptyset(&set);
	sigaddset(&set, SIGUSR1);
	sigaddset(&set, SIGCHLD);
	sigprocmask(SIG_BLOCK, &set, &old);
	xorg_pid = fork();
	if (xorg_pid == 0) {
		int null = open("/dev/null", O_RDWR);

		prctl(PR_SET_PDEATHSIG, SIGTERM);   /* this program gone: it ends too */
		if (getppid() != me)
			_exit(1);
		signal(SIGUSR1, SIG_IGN);
		sigprocmask(SIG_SETMASK, &old, NULL);
		if (null >= 0) {
			dup2(null, 0);
			dup2(null, 1);
			dup2(null, 2);
		}
		if (conf_ok)                         /* (1.15.0) the session's layout */
			execl(XORG, "Xorg", dpyname, vtarg, "-auth", AUTH, "-nolisten", "tcp", "-noreset",
			      "-logfile", XORG_LOG, "-configdir", CONF_DIR, (char *)NULL);
		else
			execl(XORG, "Xorg", dpyname, vtarg, "-auth", AUTH, "-nolisten", "tcp", "-noreset",
			      "-logfile", XORG_LOG, (char *)NULL);
		_exit(127);
	}
	for (;;) {
		int sig = xorg_pid > 0 ? sigtimedwait(&set, &info, &wait) : -1;

		if (sig == SIGUSR1)
			break;
		if (sig == SIGCHLD && waitpid(xorg_pid, NULL, WNOHANG) != xorg_pid)
			continue;
		if (sig < 0 && errno == EINTR && !stopping)
			continue;
		if (sig == SIGCHLD)
			xorg_pid = 0;                     /* it ended */
		sigprocmask(SIG_SETMASK, &old, NULL);
		stop_xorg();                          /* (too slow, or stopped) */
		fprintf(stderr, "my-perms-prompt: the X server didn't start (" XORG_LOG ")\n");
		return 0;
	}
	sigprocmask(SIG_SETMASK, &old, NULL);
	return 1;
}

/* --- On-screen keyboard ---------------------------------------------------- */

static void toggle_keyboard(void)
{
	char geo[64];
	int kw = sw * 2 / 3, kh = kw / 3;
	pid_t pid;

	if (kbd_pid) {
		stop_keyboard();
		return;
	}
	if (!kbd_ok)
		return;
	snprintf(geo, sizeof geo, "%dx%d+%d+%d", kw, kh, (sw - kw) / 2, sh - kh - px(16));
	pid = fork();
	if (pid == 0) {
		char d[8];

		setsid();
		if (setgroups(0, NULL) != 0 || setgid(KBD_UID) != 0 || setuid(KBD_UID) != 0)
			_exit(1);
		snprintf(d, sizeof d, ":%d", DISPLAY_NO);
		clearenv();
		setenv("DISPLAY", d, 1);
		setenv("XAUTHORITY", KBD_AUTH, 1);
		setenv("HOME", "/tmp", 1);
		setenv("PATH", "/usr/bin:/bin", 1);
		execl(XVKBD, "xvkbd", "-compact", "-no-keypad", "-geometry", geo, (char *)NULL);
		_exit(127);
	}
	if (pid > 0)
		kbd_pid = pid;
}

/* --- Drawing ----------------------------------------------------------------- */

static int text_width(XftFont *f, const char *s, int len)
{
	XGlyphInfo g;

	XftTextExtentsUtf8(dpy, f, (const FcChar8 *)s, len, &g);
	return g.xOff;
}

static void text_at(XftFont *f, XftColor *c, int x, int top, int h, const char *s)
{
	int y = top + (h - (f->ascent + f->descent)) / 2 + f->ascent;

	XftDrawStringUtf8(draw, c, f, x, y, (const FcChar8 *)s, strlen(s));
}

/* S wrapped into width W from (X, Y); returns the y under it. DOIT = 0:
 * only measures. --dry-run: prints it. */
static int para(XftFont *f, XftColor *c, int x, int y, int w, const char *s, int doit)
{
	int lh = f ? f->ascent + f->descent + px(4) : 0;

	if (dry_run) {
		if (doit)
			printf("SHOW %s\n", s);
		return y;
	}
	while (*s) {
		int len = 0, fit = 0;

		while (s[len]) {                        /* as many words as fit */
			int end = len;

			while (s[end] == ' ')
				end++;
			while (s[end] && s[end] != ' ')
				end++;
			if (fit && text_width(f, s, end) > w)
				break;
			fit = end;
			len = end;
		}
		if (doit)
			XftDrawStringUtf8(draw, c, f, x, y + f->ascent, (const FcChar8 *)s, fit);
		s += fit;
		while (*s == ' ')
			s++;
		y += lh;
	}
	return y;
}

static void button(struct rect *r, const char *label, int strong, int doit)
{
	if (dry_run) {
		if (doit)
			printf("BUTTON %s\n", label);
		return;
	}
	if (!doit)
		return;
	XftDrawRect(draw, strong ? &c_accent : &c_field, r->x, r->y, r->w, r->h);
	text_at(f_text, strong ? &c_on_accent : &c_text,
	        r->x + (r->w - text_width(f_text, label, strlen(label))) / 2, r->y, r->h, label);
}

/* (1.19.0) The screen of --key: no password was asked for */
static int render_key(int x, int y, int w, int doit)
{
	int bw = px(130);

	y = para(f_title, &c_text, x, y, w, _("The system's own screen"), doit) + px(8);
	y = para(f_text, &c_text, x, y, w, t_not_asked(), doit) + px(10);
	if (from != FROM_OTHER)
		y = para(f_text, &c_text, x, y, w, t_from(), doit) + px(10);
	y = para(f_small, &c_dim, x, y, w, _("Press Enter or Escape to go back. Nothing was closed "
	         "or changed."), doit) + px(14);
	r_ok = (struct rect){ x + w - bw, y, bw, px(42) };
	button(&r_ok, _("Back"), 1, doit);
	return y + px(42);
}

/* Lays the screen out and (DOIT) draws it; returns the card's height */
static int render(int top, int doit)
{
	int cw = sw - 2 * px(24) < px(640) ? sw - 2 * px(24) : px(640);
	int pad = px(32), x = (sw - cw) / 2 + pad, w = cw - 2 * pad, y = top + pad, bw, i;
	char line[256], dots[PASS_MAX * 3 + 1] = "";

	if (doit && !dry_run) {
		XftDrawRect(draw, &c_bg, 0, 0, sw, sh);
		/* (the card's height from the measuring pass) */
		XftDrawRect(draw, &c_card, (sw - cw) / 2, top, cw, render(top, 0));
		XftDrawRect(draw, &c_accent, (sw - cw) / 2, top, cw, px(3));
	}
	if (key_mode)
		return render_key(x, y, w, doit) + pad - top;
	y = para(f_title, &c_text, x, y, w, _("Give permissions back"), doit) + px(8);
	y = para(f_text, &c_text, x, y, w, _("Give these programs back what you took from them?"),
	         doit) + px(6);
	for (i = 0; i < nitems; i++) {
		snprintf(line, sizeof line, "\xe2\x80\xa2 %s", items[i]);     /* "• " */
		y = para(f_text, &c_text, x + px(12), y, w - px(12), line, doit);
	}
	if (extra) {
		snprintf(line, sizeof line, "(+%d)", extra);
		y = para(f_text, &c_text, x + px(12), y, w - px(12), line, doit);
	}
	snprintf(line, sizeof line, _("Asked for by %s"), who);
	y = para(f_small, &c_dim, x, y + px(6), w, line, doit) + px(14);

	r_field = r_ok = r_kbd = (struct rect){ 0, 0, 0, 0 };
	if (await_key) {                         /* (1.19.0) no field before the key */
		y = para(f_title, &c_accent, x, y, w, t_press(), doit) + px(6);
		y = para(f_small, &c_dim, x, y, w, t_why(), doit) + px(4);
		y = para(f_small, &c_dim, x, y, w, t_other_ways(), doit) + px(14);
		r_cancel = (struct rect){ x + w - px(130), y, px(130), px(42) };
		button(&r_cancel, _("Cancel"), 0, doit);
		return y + px(42) + pad - top;
	}
	y = para(f_small, &c_dim, x, y, w, _("Password"), doit) + px(2);
	r_field = (struct rect){ x, y, w, px(42) };
	if (doit && !dry_run) {
		int maxw = w - px(24);

		XftDrawRect(draw, &c_field, x, y, w, r_field.h);
		XftDrawRect(draw, &c_accent, x, y + r_field.h - px(2), w, px(2));
		utf8_dots(pass, dots);
		while (dots[0] && text_width(f_text, dots, strlen(dots)) > maxw)
			memmove(dots, dots + 3, strlen(dots + 3) + 1);
		if (dots[0])
			text_at(f_text, &c_text, x + px(12), y, r_field.h, dots);
		else if (!checking)
			text_at(f_small, &c_dim, x + px(12), y, r_field.h,
			        _("Type your password and press Enter"));
		if (!checking)                                    /* the text cursor */
			XftDrawRect(draw, &c_accent, x + px(12) + (dots[0] ? text_width(f_text, dots,
			            strlen(dots)) + 1 : 0), y + px(10), px(2), r_field.h - px(20));
	}
	y += r_field.h + px(8);
	if (checking)
		y = para(f_small, &c_dim, x, y, w, _("Checking…"), doit);
	else if (message[0])
		y = para(f_small, &c_error, x, y, w, message, doit);
	else
		y += f_small ? f_small->ascent + f_small->descent + px(4) : 0;

	bw = px(130);
	r_ok = (struct rect){ x + w - bw, y + px(10), bw, px(42) };
	r_cancel = (struct rect){ x + w - 2 * bw - px(12), y + px(10), bw, px(42) };
	button(&r_cancel, _("Cancel"), 0, doit);
	button(&r_ok, _("OK"), 1, doit);
	y += px(10) + px(42) + px(18);
	y = para(f_small, &c_dim, x, y, w, _("Type your password and press Enter to allow it. "
	         "Escape cancels, and so do 2 minutes without a key."), doit) + px(4);
	y = para(f_small, &c_dim, x, y, w, _("This is a screen of the system's own: the programs "
	         "of your session can't see what you type here."), doit);

	if (kbd_ok && !dry_run) {
		const char *k = _("Keyboard");

		r_kbd = (struct rect){ px(16), sh - px(56), text_width(f_text, k, strlen(k)) + px(32),
		                       px(40) };
		button(&r_kbd, k, kbd_pid > 0, doit);
	}
	return y + pad - top;
}

static void redraw(void)
{
	int h = render(0, 0), top = (sh - h) / 2;

	render(top < px(16) ? px(16) : top, 1);
	XCopyArea(dpy, buf, win, DefaultGC(dpy, scr), 0, 0, sw, sh, 0, 0);
	XFlush(dpy);
}

static void color(XftColor *c, const char *name)
{
	XftColorAllocName(dpy, vis, cmap, name, c);
}

static XftFont *font(const char *style, double size)
{
	char name[96];

	snprintf(name, sizeof name, "DejaVu Sans:%spixelsize=%d", style, px(size));
	return XftFontOpenName(dpy, scr, name);
}

/* The screen: colors of its own, the size from the setting and the
 * screen's density */
static void setup_screen(void)
{
	XSetWindowAttributes a = { 0 };
	double mm = DisplayHeightMM(dpy, DefaultScreen(dpy));
	int hc = settings_high_contrast(&cfg);

	scr = DefaultScreen(dpy);
	root = RootWindow(dpy, scr);
	vis = DefaultVisual(dpy, scr);
	cmap = DefaultColormap(dpy, scr);
	sw = DisplayWidth(dpy, scr);
	sh = DisplayHeight(dpy, scr);
	scale = cfg.scale >= 100 && cfg.scale <= 200 ? cfg.scale / 100.0 : 1;
	if (mm > 0 && sh / (mm / 25.4) >= 170 && scale < 2)
		scale = 2;                                /* ~ 4K on a laptop */
	else if (sh >= 2000 && scale < 1.5)
		scale = 1.5;
	color(&c_bg, hc ? "#000000" : "#14171c");
	color(&c_card, hc ? "#000000" : "#1f242c");
	color(&c_text, "#ffffff");
	color(&c_dim, hc ? "#ffffff" : "#b4bcc6");
	color(&c_accent, hc ? "#ffff00" : "#3db8a5");
	color(&c_field, hc ? "#1a1a1a" : "#2b313b");
	color(&c_error, hc ? "#ffff00" : "#ff9a8f");
	color(&c_on_accent, "#000000");
	f_title = font("bold:", 26);
	f_text = font("", 17);
	f_small = font("", 15);
	if (!f_title || !f_text || !f_small) {
		fprintf(stderr, "my-perms-prompt: no font\n");
		cancel();
	}
	buf = XCreatePixmap(dpy, root, sw, sh, DefaultDepth(dpy, scr));
	draw = XftDrawCreate(dpy, buf, vis, cmap);
	a.override_redirect = True;
	a.background_pixel = BlackPixel(dpy, scr);
	a.event_mask = ExposureMask | KeyPressMask | ButtonPressMask;
	win = XCreateWindow(dpy, root, 0, 0, sw, sh, 0, CopyFromParent, InputOutput, CopyFromParent,
	                    CWOverrideRedirect | CWBackPixel | CWEventMask, &a);
	XStoreName(dpy, win, "my-perms-prompt");
	XDefineCursor(dpy, win, XCreateFontCursor(dpy, XC_left_ptr));
	XDefineCursor(dpy, root, XCreateFontCursor(dpy, XC_left_ptr));
	XMapRaised(dpy, win);
	XSync(dpy, False);
	for (int i = 0; i < 100; i++) {          /* (nothing else holds it here) */
		if (XGrabKeyboard(dpy, win, True, GrabModeAsync, GrabModeAsync, CurrentTime) == GrabSuccess)
			break;
		usleep(20000);
	}
	XSetInputFocus(dpy, win, RevertToParent, CurrentTime);
	keys_setup(dpy, win, a.event_mask);   /* (1.15.0) UTF-8: utf8-keys.h */
}

/* --- Input ------------------------------------------------------------------- */

static void submit(void)
{
	char line[PASS_MAX + 4];
	int n;

	if (!pass[0] || checking)
		return;
	n = snprintf(line, sizeof line, "P %s\n", pass);
	memset(pass, 0, sizeof pass);
	if (dry_run)
		printf("SEND %.*s\n", n - 1, line);      /* (the tests: what it sends) */
	else if (write(SOCK, line, n) != n) {
		memset(line, 0, sizeof line);
		finish(0);                               /* (my-perms is gone) */
	}
	memset(line, 0, sizeof line);
	checking = 1;
	message[0] = '\0';
	reply_until = time(NULL) + REPLY_WAIT_S;
	if (!dry_run)
		redraw();
	say(_("Checking…"));
}

/* (1.19.0) The key was pressed: the password field */
static void key_pressed(void)
{
	last_input = time(NULL);
	if (!await_key)
		return;
	await_key = 0;
	message[0] = '\0';
	if (!dry_run) {
		if (user_runs("xvkbd"))
			toggle_keyboard();           /* the session has one open */
		redraw();
	}
	say(_("Password"));
}

/* Connected to my-secure-key? (again when it was restarted) */
static int key_connect(void)
{
	struct sockaddr_un a = { .sun_family = AF_UNIX, .sun_path = KEY_SOCK };

	if (key_fd >= 0)
		return 1;
	key_fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
	if (key_fd >= 0 && connect(key_fd, (struct sockaddr *)&a, sizeof a) != 0) {
		close(key_fd);
		key_fd = -1;
	}
	return key_fd >= 0;
}

/* my-perms' answer: "R CODE SECONDS" */
static void reply(const char *line)
{
	int code = 1, wait_s = 0;

	if (sscanf(line, "R %d %d", &code, &wait_s) < 1)
		return;
	checking = 0;
	if (code == 0)
		finish(0);                               /* right: saved by my-perms */
	if (code == 2)
		snprintf(message, sizeof message, "%s", _("Wrong password"));
	else if (code == 4)
		snprintf(message, sizeof message, _("Too many wrong passwords: try again in %d s"),
		         wait_s > 0 ? wait_s : 1);
	else
		snprintf(message, sizeof message, "%s", _("The password could not be checked."));
	redraw();
	say(message);
}

static void key(XKeyEvent *e)
{
	char typed[64];
	KeySym ks;
	int n = keys_lookup(e, typed, sizeof typed, &ks);   /* (1.15.0) UTF-8 */

	last_input = time(NULL);
	if ((ks == XK_s || ks == XK_S) && (e->state & Mod4Mask) && (e->state & Mod1Mask)) {
		/* Super+Alt+S, as in the session (here only, not saved) */
		if (reader) {
			speech_say(_("Screen reader off"));
			reader = 0;
		} else {
			reader = 1;
			say_all(_("Screen reader on"));
		}
		memset(typed, 0, sizeof typed);
		return;
	}
	if (ks == XK_Escape || (key_mode && (ks == XK_Return || ks == XK_KP_Enter)))
		cancel();
	if (key_mode || await_key) {             /* (1.19.0) nothing is typed here (yet) */
		if (!key_mode && n > 0 && !(e->state & (ControlMask | Mod1Mask)))
			say(t_press());
		memset(typed, 0, sizeof typed);
		return;
	}
	if (checking) {
		memset(typed, 0, sizeof typed);
		return;
	}
	switch (ks) {
	case XK_Return: case XK_KP_Enter:
		submit();
		return;
	case XK_BackSpace:
		utf8_back(pass);                         /* (1.15.0) a whole character */
		break;
	default:
		/* (1.15.0) any character the layout types, as UTF-8 (control
		 * characters left out); until 1.14.0 plain ASCII only */
		utf8_type(pass, PASS_MAX, typed, n);
		memset(typed, 0, sizeof typed);
	}
	message[0] = '\0';
	redraw();
}

static int inside(struct rect *r, int x, int y)
{
	return x >= r->x && x < r->x + r->w && y >= r->y && y < r->y + r->h;
}

static void click(int x, int y)
{
	last_input = time(NULL);
	if (inside(&r_cancel, x, y) || (key_mode && inside(&r_ok, x, y)))
		cancel();
	else if (inside(&r_ok, x, y))
		submit();
	else if (inside(&r_kbd, x, y)) {
		toggle_keyboard();
		redraw();
	}
}

/* --- Main -------------------------------------------------------------------- */

static int dry(const char *lang, const char *key_from)
{
	dry_run = 1;
	set_language(lang);
	char line[1024], dots[PASS_MAX * 3 + 1], text[2048];

	if (key_from) {                          /* (1.19.0) --key */
		key_mode = 1;
		from = !strcmp(key_from, "login") ? FROM_LOGIN :
		       sscanf(key_from, "session %63s", from_name) == 1 ? FROM_SESSION :
		       sscanf(key_from, "console %63s", from_name) == 1 ? FROM_CONSOLE : FROM_OTHER;
		render(0, 1);
		say_all(NULL);
		return 0;
	}
	if (!read_request(0))
		return 1;
	render(0, 1);
	say_all(NULL);
	/* (1.15.0) the steps: the field (FIELD: its dots), what is sent, the
	 * session's layout */
	while (fd_line(0, line, sizeof line, 10000)) {
		if (!strcmp(line, "KEY")) {              /* (1.19.0) */
			key_pressed();
			render(0, 1);
			continue;
		}
		if (await_key && strncmp(line, "Q ", 2) && strcmp(line, "GROUP") && strcmp(line, "CONF"))
			continue;
		if (!strncmp(line, "TYPE ", 5))
			utf8_type(pass, PASS_MAX, line + 5, (int)strlen(line + 5));
		else if (!strcmp(line, "BACK"))
			utf8_back(pass);
		else if (!strcmp(line, "ENTER")) {
			submit();
			checking = 0;
		} else if (!strncmp(line, "Q ", 2))
			xkb_line(line + 2);
		else if (!strcmp(line, "GROUP")) {      /* (1.16.0) the group it would lock */
			if (group_to_lock() < 0)
				printf("GROUP none\n");
			else
				printf("GROUP %d\n", group_to_lock());
			continue;
		} else if (!strcmp(line, "CONF")) {
			if (!xkb_conf(text, sizeof text))
				printf("CONF none\n");
			else
				for (char *l = strtok(text, "\n"); l; l = strtok(NULL, "\n"))
					printf("CONF %s\n", l);
			continue;
		} else
			continue;
		if (strncmp(line, "Q ", 2)) {
			utf8_dots(pass, dots);
			printf("FIELD %s\n", dots);
		}
		memset(line, 0, sizeof line);
	}
	memset(pass, 0, sizeof pass);
	return 0;
}

int main(int argc, char **argv)
{
	unsigned char cookie[16];
	char line[256];
	const char *name = NULL;
	int vt = 0, fd, shown_vt;

	if (argc >= 4 && !strcmp(argv[1], "--dry-run") && !strcmp(argv[2], "--key"))
		return dry(argc == 6 && !strcmp(argv[4], "--lang") ? argv[5] : NULL, argv[3]);
	if (argc >= 2 && !strcmp(argv[1], "--dry-run"))
		return dry(argc == 4 && !strcmp(argv[2], "--lang") ? argv[3] : NULL, NULL);
	if (argc == 3 && !strcmp(argv[1], "--user"))
		name = argv[2];
	key_mode = argc == 2 && !strcmp(argv[1], "--key");
	if (!name && !key_mode) {
		fprintf(stderr, "usage: my-perms-prompt --user NAME   (my-perms ask starts it)\n"
		                "       my-perms-prompt --key         (my-secure-key starts it)\n");
		return 1;
	}
	if (getuid() != 0 || geteuid() != 0) {
		fprintf(stderr, "my-perms-prompt: for root only (my-perms ask starts it)\n");
		return 5;
	}
	signal(SIGTERM, on_stop);
	signal(SIGHUP, on_stop);
	signal(SIGINT, on_stop);
	signal(SIGPIPE, SIG_IGN);
	signal(SIGCHLD, SIG_DFL);
	if (key_mode) {
		/* (1.19.0) our console first: what the session shows is gone from
		 * here on; then whose it is */
		if (dup2(open("/dev/null", O_RDWR), SOCK) != SOCK || !one_screen())
			return EXIT_BUSY;
		vt = pick_vt(&vt_orig);
		if (!vt)
			return 5;
		vt_mine = vt;
		if (!take_console(vt)) {
			restore_vt();
			return 5;
		}
		find_from();
		if (from == FROM_SESSION) {
			struct passwd *pw = getpwnam(from_name);

			name = pw && pw->pw_uid != 0 ? from_name : NULL;
		}
	}
	fcntl(SOCK, F_SETFD, FD_CLOEXEC);
	load_user(name);
	if (!key_mode && !read_request(SOCK))
		return 5;
	/* (1.19.0) without the key the user can't tell this screen from a copy */
	if (!key_mode && !key_connect()) {
		fprintf(stderr, "my-perms-prompt: my-secure-key isn't running\n");
		return 5;
	}

	/* (1.15.0) the session's keyboard layout, and udevd's events heard in
	 * the system's network namespace (before it has one of its own) */
	session_layout();
	uev_in = uevent_socket(UDEV_GROUP);

	/* Its own namespaces, console, cookies and X server */
	if (!key_mode)
		vt = pick_vt(&vt_orig);
	if (!vt || !own_namespaces()) {
		fprintf(stderr, "my-perms-prompt: no console or namespace of its own\n");
		restore_vt();
		return 5;
	}
	uev_out = uevent_socket(0);              /* (in its own) */
	if (uev_in < 0 || uev_out < 0)
		fprintf(stderr, "my-perms-prompt: devices plugged in won't be found\n");
	conf_ok = write_conf();
	if (!conf_ok)
		fprintf(stderr, "my-perms-prompt: the system's keyboard layout (no session layout)\n");
	if (getrandom(cookie, sizeof cookie, 0) != sizeof cookie || !write_auth(AUTH, 0, cookie)) {
		restore_vt();
		return 5;
	}
	kbd_ok = access(XVKBD, X_OK) == 0 && !getpwuid(KBD_UID) &&
	         write_auth(KBD_AUTH, KBD_UID, cookie);
	memset(cookie, 0, sizeof cookie);
	vt_mine = vt;
	/* (my-perms knows our console before it is taken: it unlocks the
	 * consoles if this program is killed) */
	snprintf(line, sizeof line, "V %d\n", vt);
	if ((!key_mode && (write(SOCK, line, strlen(line)) < 0 || !take_console(vt))) ||
	    !start_xorg(vt)) {
		if (key_mode)
			say_on_console();
		restore_vt();
		return 5;
	}
	setenv("XAUTHORITY", AUTH, 1);
	snprintf(line, sizeof line, ":%d", DISPLAY_NO);
	dpy = XOpenDisplay(line);
	if (!dpy) {
		fprintf(stderr, "my-perms-prompt: can't open the display\n");
		finish(5);
	}
	fcntl(ConnectionNumber(dpy), F_SETFD, FD_CLOEXEC);
	XSetErrorHandler(ignore_x_errors);
	XSetIOErrorHandler(on_io_error);
	setup_screen();
	group_setup();                           /* (1.16.0) the session's current group */
	redraw();
	if (write(SOCK, "S\n", 2) != 2)
		finish(0);

	/* speech (as the user, see speak_outside) */
	speech_child = speak_outside;
	mkdir("/run/my-login", 0755);
	fd = open(SPEECH_LOG, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600);
	if (fd >= 0) {
		close(fd);
		speech_log = SPEECH_LOG;
	}
	say_all(NULL);
	last_input = time(NULL);
	signal(SIGALRM, SIG_DFL);                /* (1.19.0) the watchdog */

	for (;;) {
		fd_set fds;
		struct timeval tv = { 1, 0 };
		int xfd = ConnectionNumber(dpy), max;

		alarm(WATCHDOG_S);
		while (XPending(dpy)) {
			XEvent e;

			XNextEvent(dpy, &e);
			/* (1.16.0) a key is read on the group kept locked: its event
			 * carries the core keyboard's group, and until the first key
			 * of a keyboard that one has the X server's default map (one
			 * group: the lock wraps to the first), so the first key
			 * would be read on the first group (Y typed z on "de,us") */
			if ((e.type == KeyPress || e.type == KeyRelease) && want_group >= 0)
				e.xkey.state = (e.xkey.state & ~(3u << 13)) | ((unsigned)want_group << 13);
			if (XFilterEvent(&e, None))
				continue;                        /* (the input method's: a dead key) */
			if (e.type == MappingNotify) {
				XRefreshKeyboardMapping(&e.xmapping);
				if (e.xmapping.request == MappingKeyboard)
					lock_group();            /* (1.16.0) a keyboard that came */
			} else if (xkb_event && e.type == xkb_event)
				group_event(&e);
			else if (e.type == Expose && e.xexpose.count == 0)
				redraw();
			else if (e.type == KeyPress)
				key(&e.xkey);
			else if (e.type == ButtonPress)
				click(e.xbutton.x, e.xbutton.y);
		}
		if (stopping)
			finish(0);
		FD_ZERO(&fds);
		FD_SET(xfd, &fds);
		max = xfd > SOCK ? xfd : SOCK;
		if (!key_mode)
			FD_SET(SOCK, &fds);
		if (!key_mode && key_connect()) {        /* (1.19.0) */
			FD_SET(key_fd, &fds);
			max = key_fd > max ? key_fd : max;
		}
		if (uev_in >= 0 && uev_out >= 0) {
			FD_SET(uev_in, &fds);                /* (1.15.0) devices plugged in */
			max = uev_in > max ? uev_in : max;
		}
		if (select(max + 1, &fds, NULL, NULL, &tv) > 0) {
			if (uev_in >= 0 && uev_out >= 0 && FD_ISSET(uev_in, &fds)) {
				relay_uevents();
				relock_at = time(NULL) + 1;      /* (1.16.0) the group again, when it is in */
			}
			if (key_fd >= 0 && FD_ISSET(key_fd, &fds)) {
				char k[16];

				if (read(key_fd, k, sizeof k) > 0)
					key_pressed();
				else {                           /* (it ended: again in a second) */
					close(key_fd);
					key_fd = -1;
					sleep(1);
				}
			}
			if (FD_ISSET(SOCK, &fds)) {
				if (!fd_line(SOCK, line, sizeof line, 1000))
					finish(0);                   /* my-perms is gone */
				reply(line);
			}
		}
		if (relock_at && time(NULL) >= relock_at) {
			relock_at = 0;
			lock_group();
		}
		if (kbd_pid > 0 && waitpid(kbd_pid, NULL, WNOHANG) == kbd_pid) {
			kbd_pid = 0;                         /* closed from its window */
			redraw();
		}
		if (checking && time(NULL) > reply_until) {
			checking = 0;
			snprintf(message, sizeof message, "%s", _("The password could not be checked."));
			redraw();
			say(message);
		}
		/* 2 minutes without a key, or the console left (it is locked, so not
		 * by a key: 1.19.0) */
		shown_vt = vt_active();
		if (time(NULL) - last_input >= IDLE_S || (shown_vt && shown_vt != vt_mine))
			cancel();
	}
}
