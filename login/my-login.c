/*
 * my-login: the graphical login screen of my-distro (Xlib, Xft, Imlib2).
 *
 * S90desktop starts login-screen, which starts the X server with this
 * program as its only client (and a cookie, see 1.18.0 below):
 *
 *     xinit /usr/bin/my-login -- /usr/bin/Xorg :0 vt7 -auth /run/my-login/xauth-0 ...
 *
 * It runs as root. On the first start it runs the setup (my-setup
 * --first-boot), then:
 *   1. show the login screen (wallpaper, clock, user name + password),
 *   2. check the password against /etc/shadow with crypt(),
 *   3. start the desktop as that user: fork, setgid/initgroups/setuid,
 *      then run ~/.xinitrc (which starts Openbox),
 *   4. wait until the user logs out, stop what the session left running,
 *      and end: xinit stops the X server, and login-screen starts a new
 *      one with this program again (until 1.17.0 this program went back to
 *      1 on the same X server).
 * The "Keyboard" button at the bottom shows an on-screen keyboard (xvkbd).
 *
 * "Switch user" (my-power switch-user) starts another X server with
 * "my-login --once" on display :1 (console 8) or higher: it ends after one
 * session, or when "Back" is clicked. /run/my-login/N says what display :N
 * shows: "waiting" (this screen) or the name of the user whose session runs.
 * Someone who has a session already is sent to it instead of a second one.
 *
 * Parental controls (/etc/my-distro/parental, set in "Users and system"):
 * a user may only log in during their allowed hours and while their daily
 * time is not used up. While a session runs, my-login counts its minutes
 * (/var/lib/my-distro/usage), shows a notice 5 and 1 minutes before the
 * end and then ends the session.
 *
 * Screen reader (1.3.0, speech.h): when /var/lib/my-distro/login-reader
 * exists, this screen says the field that has the keyboard, the letters
 * typed into the user name (not the password's) and its messages. Super+Alt+S
 * here switches it on and off, like in the session; it also comes on after
 * a user with the screen reader on logs out. No sound server runs before
 * login, so it plays straight on the sound card (ALSA's sysdefault).
 * What it says goes to /run/my-login/speech.log too (for the tests).
 *
 * (1.15.0) The password takes any character the keyboard layout types (the
 * system's, /etc/X11/xorg.conf.d/00-keyboard.conf, chosen in the setup or
 * in "Users and system"), as UTF-8, with AltGr, dead keys and Compose
 * (utf8-keys.h): ä ö ü ß € on the German layout, the same bytes as the
 * setup and "Users and system" (GTK) hash when they set a password, and
 * passwd in a terminal. Backspace takes away a whole character, the field
 * shows a dot per character. Until 1.14.0 it took plain ASCII only. The
 * user name stays plain ASCII.
 *
 * (1.16.0) The keyboard layout is the user's: when a session ends, this
 * program writes down the layout the user left the X server with (what
 * "setxkbmap -query" says, and the current group: de,us on "us"), in
 * /var/lib/my-distro/layouts/NAME (login/xkb-layouts.h says how it is read
 * back: defensively). When the user name is chosen (the focus goes to the
 * password, or the name is filled in), the screen sets that layout and
 * group before the password is typed, shows "Keyboard layout: de" above
 * the password and says it. An unknown user, or none written down yet: the
 * system's layout (the one the X server started with).
 *
 * (1.17.0) It is written down at login too, and every time the layout or
 * the group changes during the session (looked at once a second: the root
 * window's _XKB_RULES_NAMES, which setxkbmap sets, and XkbGetState), so a
 * crash or a power cut leaves the last one. The text consoles follow it:
 * the current group's layout, if it is one of the setup's (a keymap in
 * /usr/share/my-distro/keymaps), is loaded with my-console-keymap while the
 * session runs, and the system's again when it ends. The keymap belongs to
 * all consoles at once, so with two sessions (Switch user) the one whose
 * layout changed last has it: /run/my-login/kbd-N says what display :N's
 * session wants, /run/my-login/console-layout what is loaded ("": the
 * system's). Only this program (root) sets it, only with such a name.
 * The user name field has the system's layout (when it gets the focus).
 *
 * (1.18.0) Each X server has a cookie of its own (xauth-file.h): login-screen
 * runs "my-login --new-auth :N" (the server's file, /run/my-login/xauth-N)
 * before it starts the server with -auth, and this program connects with
 * it (XAUTHORITY). The session gets the cookie in ~/.Xauthority (written as
 * the user; XAUTHORITY says where), the on-screen keyboard in a file of its
 * own (it runs as an account of its own, no longer "nobody"). A cookie
 * can't be changed while its server runs, so on display :0 too this program
 * ends after one session and login-screen starts a new X server with a new
 * cookie: whoever logged out can't watch the next session with the old one.
 *
 * (1.19.0) ~/.Xauthority keeps the user's other entries (xauth_merge). With
 * two sessions the text consoles have the layout of the one in front
 * (console_follow). The new X server after a session comes without a black
 * screen of seconds: this program stops the old one itself (end_server;
 * xinit always takes a second for it), paints the login screen's wallpaper
 * where the console's text would show until the next one draws (cover), and
 * draws the wallpaper before it does anything else. When a session on :0
 * ends while another console is in front, login-screen starts the next X
 * server only when console 7 comes back ("my-login --wait-vt 7").
 */
#define _GNU_SOURCE
#include <X11/Xatom.h>
#include <X11/XKBlib.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/cursorfont.h>
#include <X11/keysym.h>
#include <X11/Xft/Xft.h>
#include <X11/extensions/Xrender.h>
#include <Imlib2.h>
#include <crypt.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <grp.h>
#include <limits.h>
#include <linux/fb.h>
#include <poll.h>
#include <pwd.h>
#include <shadow.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/pidfd.h>
#include <sys/prctl.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "settings.h"
#include "i18n.h"
#include "speech.h"
#include "utf8-keys.h"
#include "xkb-layouts.h"
#include "xauth-file.h"

#define LOGIN_RUN    "/run/my-login"
#define LOGIN_READER "/var/lib/my-distro/login-reader"
#define LAYOUT_DIR   "/var/lib/my-distro/layouts"      /* (1.16.0) NAME: the layout */
#define SETXKBMAP    "/usr/bin/setxkbmap"
#define CONSOLE_KEYMAP "/usr/sbin/my-console-keymap"           /* (1.17.0) */
#define CONSOLE_MAPS   "/usr/share/my-distro/keymaps"          /* its layouts */
#define KBD_UID        65529   /* (1.18.0) the on-screen keyboard's (no account) */

#define CARD_W    380
#define CARD_H    400
#define FIELD_H   38
#define USER_MAX  32
#define PASS_MAX  254      /* bytes (UTF-8, 1.15.0) */

enum { F_USER, F_PASS };

struct rect { int x, y, w, h; };

static Display *dpy;
static int scr, sw, sh;
static Window root, win;
static Visual *vis;
static Colormap cmap;
static Pixmap wall, buf;
static XftDraw *draw;
static XftFont *font, *bold, *small, *huge;
static XftColor c_text, c_dim, c_accent, c_field, c_field_on, c_button,
	c_button_text, c_error;
static Imlib_Image avatar, icon_reboot, icon_power, icon_keyboard;
static pid_t keyboard_pid;      /* the on-screen keyboard, while it is shown */
static char kbd_auth[64];       /* (1.18.0) its cookie's file, while it is shown */

static char user[USER_MAX + 1], pass[PASS_MAX + 1], error[160];
static int focus = F_USER;
/* (1.16.0) the user's keyboard layout, see layout_for_user() */
static struct kbd sys_kbd;                /* the layout the X server started with */
static int sys_ok;
static char kbd_user[USER_MAX + 1];       /* whose layout is set: "" the system's */
static int kbd_known = 1;                 /* 0: the server has another one's */
static char kbd_text[KBD_MAX + 40], kbd_hint[KBD_MAX + 64];  /* shown; to be said */
static struct rect r_user, r_pass, r_login, r_reboot, r_power, r_keyboard, r_back;
static int once;                  /* --once: a "Switch user" screen, see above */
static int display_no;            /* N of display :N */
static char display_name[32] = ":0";
/* (1.18.0) the X server's cookie, from its file (XAUTHORITY): xauth-file.h */
static unsigned char cookie[XAUTH_LEN];
static int cookie_ok;
static char auth_file[256];               /* the server's file, "" if none */
static char clock_text[32], date_text[64];

/* Colors and wallpaper: the settings of the user shown on the screen (the
 * Settings app writes them), so the login screen matches their desktop. */
static struct settings cfg;
static unsigned short bg_r, bg_g, bg_b;   /* cfg.pal.bg as numbers, for shade() */

static int ignore_x_errors(Display *d, XErrorEvent *e)
{
	(void)d; (void)e;
	return 0;
}

static void color(XftColor *c, const char *name)
{
	XftColorAllocName(dpy, vis, cmap, name, c);
}

static Imlib_Image theme_icon(const char *name)
{
	char pat[256];
	glob_t g;
	Imlib_Image img = NULL;

	snprintf(pat, sizeof pat, "/usr/share/icons/Adwaita/48x48/*/%s.png", name);
	if (glob(pat, 0, NULL, &g) == 0 && g.gl_pathc > 0)
		img = imlib_load_image(g.gl_pathv[0]);
	globfree(&g);
	return img;
}

static int text_width(XftFont *f, const char *s)
{
	XGlyphInfo g;

	XftTextExtentsUtf8(dpy, f, (const FcChar8 *)s, strlen(s), &g);
	return g.xOff;
}

/* Draws s vertically centred in the box (top, h); x < 0 centres it on -x. */
static void text(XftFont *f, XftColor *c, int x, int top, int h, const char *s)
{
	int y = top + (h - (f->ascent + f->descent)) / 2 + f->ascent;

	if (x < 0)
		x = -x - text_width(f, s) / 2;
	XftDrawStringUtf8(draw, c, f, x, y, (const FcChar8 *)s, strlen(s));
}

/* Rectangle with transparency (Xft's own rectangles can't blend). */
static void shade(int x, int y, int w, int h, unsigned short r,
                  unsigned short g, unsigned short b, unsigned short a)
{
	XRenderColor c = { r * a / 255 * 257, g * a / 255 * 257,
	                   b * a / 255 * 257, a * 257 };   /* premultiplied */

	XRenderFillRectangle(dpy, PictOpOver, XftDrawPicture(draw), &c, x, y, w, h);
}

static void icon(Imlib_Image img, int x, int y, int size)
{
	if (!img)
		return;
	imlib_context_set_drawable(buf);
	imlib_context_set_image(img);
	imlib_context_set_blend(1);
	imlib_render_image_on_drawable_at_size(x, y, size, size);
}

static int inside(struct rect *r, int x, int y)
{
	return x >= r->x && x < r->x + r->w && y >= r->y && y < r->y + r->h;
}

/* The wallpaper, scaled to cover the whole screen, drawn once into "wall". */
static void make_wallpaper(void)
{
	char file[512];
	Imlib_Image img;

	settings_wallpaper_file(&cfg, file, sizeof file);
	img = file[0] ? imlib_load_image(file) : NULL;
	if (wall)
		XFreePixmap(dpy, wall);
	wall = XCreatePixmap(dpy, root, sw, sh, DefaultDepth(dpy, scr));
	if (!img) {
		XftDraw *d = XftDrawCreate(dpy, wall, vis, cmap);
		XftColor bg;

		color(&bg, cfg.pal.bg);
		XftDrawRect(d, &bg, 0, 0, sw, sh);
		XftDrawDestroy(d);
		return;
	}
	imlib_context_set_image(img);
	int iw = imlib_image_get_width(), ih = imlib_image_get_height();
	/* crop the image to the screen's shape, then scale */
	double scale = (double)sw / iw > (double)sh / ih ? (double)sw / iw
	                                                 : (double)sh / ih;
	int cw = sw / scale, ch = sh / scale;

	imlib_context_set_drawable(wall);
	imlib_context_set_blend(0);
	imlib_render_image_part_on_drawable_at_size((iw - cw) / 2, (ih - ch) / 2,
	                                            cw, ch, 0, 0, sw, sh);
	imlib_free_image();
}

static void field(struct rect *r, const char *label, const char *value,
                  int secret, int focused)
{
	char shown[PASS_MAX * 3 + 1] = "";
	int maxw = r->w - 24;

	text(small, &c_dim, r->x, r->y - 24, 20, label);
	XftDrawRect(draw, focused ? &c_field_on : &c_field, r->x, r->y, r->w, r->h);
	XftDrawRect(draw, focused ? &c_accent : &c_dim, r->x, r->y + r->h - 2,
	            r->w, 2);
	if (secret) {
		utf8_dots(value, shown);                    /* (1.15.0) a dot per character */
		/* too many dots? show only the last ones */
		while (shown[0] && text_width(font, shown) > maxw)
			memmove(shown, shown + 3, strlen(shown + 3) + 1);
	} else {
		snprintf(shown, sizeof shown, "%s", value);
	}
	text(font, &c_text, r->x + 12, r->y, r->h, shown);
	if (focused) {                                  /* text cursor */
		int cx = r->x + 12 + text_width(font, shown) + 1;
		XftDrawRect(draw, &c_accent, cx, r->y + 9, 2, r->h - 18);
	}
}

static void redraw(void)
{
	int cx = sw / 2;
	int x = cx - CARD_W / 2;
	int y = sh / 2 - CARD_H / 2 + 40;
	char host[64] = "my-distro";

	XCopyArea(dpy, wall, buf, DefaultGC(dpy, scr), 0, 0, sw, sh, 0, 0);

	/* Clock above the card */
	text(huge, &c_text, -cx, y - 170, 90, clock_text);
	text(font, &c_dim, -cx, y - 80, 30, date_text);

	/* The card */
	shade(x, y, CARD_W, CARD_H, bg_r, bg_g, bg_b, 220);
	XftDrawRect(draw, &c_accent, x, y, CARD_W, 2);

	icon(avatar, cx - 32, y + 26, 64);
	text(bold, &c_text, -cx, y + 96, 30, _("Welcome"));

	r_user = (struct rect){ x + 30, y + 160, CARD_W - 60, FIELD_H };
	r_pass = (struct rect){ x + 30, y + 236, CARD_W - 60, FIELD_H };
	r_login = (struct rect){ x + 30, y + 296, CARD_W - 60, 42 };
	field(&r_user, _("User"), user, 0, focus == F_USER);
	field(&r_pass, _("Password"), pass, 1, focus == F_PASS);

	XftDrawRect(draw, &c_button, r_login.x, r_login.y, r_login.w, r_login.h);
	text(bold, &c_button_text, -cx, r_login.y, r_login.h, _("Log in"));

	if (kbd_text[0])                         /* (1.16.0) the layout, by the password's label */
		text(small, &c_dim, r_pass.x + r_pass.w - text_width(small, kbd_text), r_pass.y - 24, 20,
		     kbd_text);
	if (error[0])
		text(small, &c_error, -cx, y + 352, 30, error);

	/* Bottom bar: host name left, reboot / power off right */
	shade(0, sh - 48, sw, 48, bg_r, bg_g, bg_b, 180);
	gethostname(host, sizeof host - 1);
	text(font, &c_dim, 20, sh - 48, 48, host);

	r_power = (struct rect){ sw - 140, sh - 44, 124, 40 };
	r_reboot = (struct rect){ sw - 264, sh - 44, 116, 40 };
	icon(icon_reboot, r_reboot.x + 8, r_reboot.y + 10, 20);
	text(font, &c_text, r_reboot.x + 36, r_reboot.y, r_reboot.h, _("Reboot"));
	icon(icon_power, r_power.x + 8, r_power.y + 10, 20);
	text(font, &c_text, r_power.x + 36, r_power.y, r_power.h, _("Power off"));
	r_keyboard = (struct rect){ sw - 400, sh - 44, 128, 40 };
	icon(icon_keyboard, r_keyboard.x + 8, r_keyboard.y + 10, 20);
	text(font, keyboard_pid ? &c_accent : &c_text, r_keyboard.x + 36, r_keyboard.y,
	     r_keyboard.h, _("Keyboard"));
	/* "Switch user" screen: back to the desktop that is already running */
	r_back = (struct rect){ 0, 0, 0, 0 };
	if (once) {
		const char *b = _("Back to the other desktop");

		r_back = (struct rect){ 200, sh - 44,
		                        text_width(font, b) + 32, 40 };
		XftDrawRect(draw, &c_field, r_back.x, r_back.y, r_back.w, r_back.h);
		text(font, &c_text, r_back.x + 16, r_back.y, r_back.h, b);
	}

	XCopyArea(dpy, buf, win, DefaultGC(dpy, scr), 0, 0, sw, sh, 0, 0);
	XFlush(dpy);
}

static int update_clock(void)
{
	char old[32];
	time_t now = time(NULL);
	struct tm *tm = localtime(&now);

	strcpy(old, clock_text);
	struct settings c = cfg;

	c.clock_seconds = 0;
	settings_format_time(&c, tm, clock_text, sizeof clock_text);
	/* TRANSLATORS: the date on the login screen, see "man strftime" */
	strftime(date_text, sizeof date_text, _("%A, %d %B %Y"), tm);
	return strcmp(old, clock_text) != 0;
}

/* Reads the settings of the user in the user field and sets the colors. */
static void load_theme(void)
{
	struct passwd *pw = user[0] ? getpwnam(user) : NULL;
	unsigned r = 0, g = 0, b = 0;

	settings_load(&cfg, pw ? pw->pw_dir : "/root");
	sscanf(cfg.pal.bg + 1, "%2x%2x%2x", &r, &g, &b);
	bg_r = r; bg_g = g; bg_b = b;
	color(&c_text, cfg.pal.text);
	color(&c_dim, cfg.pal.dim);
	color(&c_accent, cfg.pal.accent);
	color(&c_field, cfg.pal.button);
	color(&c_field_on, cfg.pal.hover);
	color(&c_button, cfg.pal.accent);
	color(&c_button_text, cfg.pal.on_accent);
	color(&c_error, cfg.pal.dark ? "#ff9a8f" : "#b3261e");
	make_wallpaper();
	XSetWindowBackgroundPixmap(dpy, root, wall);   /* also behind the session */
	XClearWindow(dpy, root);
	update_clock();
}

/*
 * First start: before the first login screen, my-setup asks for the keyboard,
 * your own account and the computer's name. It writes /etc/my-distro/setup-done
 * at the end, so it runs only once (on the live ISO: once per boot).
 */
static void first_boot_setup(void)
{
	pid_t pid;

	if (access("/etc/my-distro/setup-done", F_OK) == 0)
		return;
	XSetInputFocus(dpy, PointerRoot, RevertToPointerRoot, CurrentTime);
	XSync(dpy, False);
	pid = fork();
	if (pid == 0) {
		clearenv();
		setenv("HOME", "/root", 1);
		setenv("DISPLAY", display_name, 1);
		if (auth_file[0])
			setenv("XAUTHORITY", auth_file, 1);      /* (1.18.0) root's */
		setenv("PATH", "/sbin:/bin:/usr/sbin:/usr/bin", 1);
		setenv("LANG", "en_US.UTF-8", 1);
		setenv("NO_AT_BRIDGE", "1", 1);
		execl("/usr/bin/my-setup", "my-setup", "--first-boot", (char *)NULL);
		_exit(127);
	}
	if (pid > 0)
		waitpid(pid, NULL, 0);
}

/* --- Who is logged in where (fast user switching) -------------------------- */

static void read_line(const char *path, char *buf, size_t len)
{
	FILE *f = fopen(path, "r");

	buf[0] = '\0';
	if (f) {
		if (!fgets(buf, len, f))
			buf[0] = '\0';
		fclose(f);
	}
	buf[strcspn(buf, "\n")] = '\0';
}

/* /run/my-login/N: "waiting", or the user whose session runs on :N */
static void set_state(const char *what)
{
	char path[64];
	FILE *f;

	mkdir("/run/my-login", 0755);
	snprintf(path, sizeof path, "/run/my-login/%d", display_no);
	if ((f = fopen(path, "w"))) {
		fprintf(f, "%s\n", what);
		fclose(f);
	}
}

/* The display on which `name` already has a session, or -1 */
static int session_of(const char *name)
{
	char path[64], state[64];

	for (int n = 0; n <= 9; n++) {
		if (n == display_no)
			continue;
		snprintf(path, sizeof path, "/run/my-login/%d", n);
		read_line(path, state, sizeof state);
		if (strcmp(state, name) == 0)
			return n;
	}
	return -1;
}

/* Brings console vt to the front (display :N runs on console 7 + N) */
static void show_console(int vt)
{
	char arg[8];
	pid_t pid = fork();

	snprintf(arg, sizeof arg, "%d", vt);
	if (pid == 0) {
		execl("/usr/bin/chvt", "chvt", arg, (char *)NULL);
		_exit(127);
	}
	if (pid > 0)
		waitpid(pid, NULL, 0);
}

/* --- Parental controls --------------------------------------------------------- */
/*
 * /etc/my-distro/parental, one line per user who has limits:
 *     NAME FROM-TO MINUTES      e.g.  lena 08:00-20:00 120
 * FROM-TO: when they may use the computer ("-" = any time; 22:00-06:00 goes
 * over midnight); MINUTES: per day (0 = no limit). Today's use is counted
 * in /var/lib/my-distro/usage/NAME ("2026-11-07 35"). Root has no limits.
 */
#define PARENTAL  "/etc/my-distro/parental"
#define USAGE_DIR "/var/lib/my-distro/usage"

struct limits { int from, to, minutes; };     /* from/to in minutes of the day, -1 = none */

static int get_limits(const char *name, struct limits *l)
{
	char line[256], u[64], hours[32];
	int minutes, h1, m1, h2, m2, found = 0;
	FILE *f = fopen(PARENTAL, "r");

	l->from = l->to = -1;
	l->minutes = 0;
	while (f && !found && fgets(line, sizeof line, f)) {
		if (line[0] == '#' || sscanf(line, "%63s %31s %d", u, hours, &minutes) != 3 ||
		    strcmp(u, name) != 0)
			continue;
		found = 1;
		if (sscanf(hours, "%d:%d-%d:%d", &h1, &m1, &h2, &m2) == 4) {
			l->from = h1 * 60 + m1;
			l->to = h2 * 60 + m2;
		}
		l->minutes = minutes > 0 ? minutes : 0;
	}
	if (f)
		fclose(f);
	return found;
}

static void today(char *buf, size_t len)
{
	time_t now = time(NULL);

	strftime(buf, len, "%Y-%m-%d", localtime(&now));
}

/* Minutes used today */
static int used_today(const char *name)
{
	char path[128], line[64], date[16], day[16];
	int used = 0;

	snprintf(path, sizeof path, USAGE_DIR "/%s", name);
	read_line(path, line, sizeof line);
	today(day, sizeof day);
	if (sscanf(line, "%15s %d", date, &used) != 2 || strcmp(date, day) != 0)
		used = 0;
	return used;
}

static void add_minute(const char *name)
{
	char path[128], day[16];
	int used = used_today(name) + 1;
	FILE *f;

	mkdir("/var/lib/my-distro", 0755);
	mkdir(USAGE_DIR, 0755);
	snprintf(path, sizeof path, USAGE_DIR "/%s", name);
	today(day, sizeof day);
	if ((f = fopen(path, "w"))) {
		fprintf(f, "%s %d\n", day, used);
		fclose(f);
	}
}

/* Minutes `name` may still use the computer now; -1 = no limit. With
 * why != NULL: when it is 0, the reason, for the login screen. */
static int minutes_left(const char *name, char *why, size_t len)
{
	struct limits l;
	time_t now = time(NULL);
	struct tm *tm = localtime(&now);
	int m = tm->tm_hour * 60 + tm->tm_min, left = -1;

	if (!get_limits(name, &l))
		return -1;
	if (l.from >= 0 && l.from != l.to) {
		int inside = l.from < l.to ? m >= l.from && m < l.to : m >= l.from || m < l.to;

		if (!inside) {
			if (why)
				snprintf(why, len, _("%s may use the computer from %02d:%02d to %02d:%02d."),
				         name, l.from / 60, l.from % 60, l.to / 60, l.to % 60);
			return 0;
		}
		left = (l.to - m + 24 * 60) % (24 * 60);
	}
	if (l.minutes > 0) {
		int rest = l.minutes - used_today(name);

		if (rest <= 0) {
			if (why)
				snprintf(why, len, _("Today's time on the computer (%d minutes) is used up."),
				         l.minutes);
			return 0;
		}
		if (left < 0 || rest < left)
			left = rest;
	}
	return left;
}

/* A box at the top of the screen, over the session, for a few seconds:
 * "5 minutes left" before parental controls end the session. */
static Window notice;
static time_t notice_until;

static void show_notice(const char *msg)
{
	int w = text_width(bold, msg) + 60, h = 56;
	XSetWindowAttributes a = { 0 };
	XftDraw *d;

	if (!notice) {
		a.override_redirect = True;
		notice = XCreateWindow(dpy, root, 0, 0, 10, 10, 0, CopyFromParent, InputOutput,
		                       CopyFromParent, CWOverrideRedirect, &a);
	}
	XMoveResizeWindow(dpy, notice, (sw - w) / 2, 40, w, h);
	XMapRaised(dpy, notice);
	XSync(dpy, False);
	d = XftDrawCreate(dpy, notice, vis, cmap);
	XftDrawRect(d, &c_accent, 0, 0, w, h);
	XftDrawStringUtf8(d, &c_button_text, bold, 30, (h + bold->ascent - bold->descent) / 2,
	                  (const FcChar8 *)msg, strlen(msg));
	XftDrawDestroy(d);
	XFlush(dpy);
	notice_until = time(NULL) + 15;
}

/* The first normal user (uid 1000 and up) is filled in for convenience. */
static void default_user(void)
{
	struct passwd *pw;

	setpwent();
	while ((pw = getpwent()))
		if (pw->pw_uid >= 1000 && pw->pw_uid < 60000) {
			snprintf(user, sizeof user, "%s", pw->pw_name);
			focus = F_PASS;
			break;
		}
	endpwent();
}

/* --- The user's keyboard layout (1.16.0) ------------------------------------- */


/* PATH with ARGV (SECS seconds at most; no shell); its output to OUT_FD
 * (-1: none); 1: it ended well */
static int run_prog(const char *path, const char **argv, int out_fd, unsigned secs)
{
	int st;
	pid_t pid;

	if (access(path, X_OK) != 0)
		return 0;
	pid = fork();
	if (pid == 0) {
		int null = open("/dev/null", O_RDWR);

		if (null < 0 || dup2(null, 0) != 0 || dup2(out_fd >= 0 ? out_fd : null, 1) != 1 ||
		    dup2(null, 2) != 2)
			_exit(1);
		signal(SIGALRM, SIG_DFL);
		alarm(secs);
		execv(path, (char *const *)argv);
		_exit(127);
	}
	if (pid < 0)
		return 0;
	return waitpid(pid, &st, 0) == pid && WIFEXITED(st) && WEXITSTATUS(st) == 0;
}

/* setxkbmap (3 seconds at most) */
static int run_setxkbmap(const char **argv, int out_fd)
{
	return run_prog(SETXKBMAP, argv, out_fd, 3);
}

/* The layout the X server has now (setxkbmap -query, the current group)
 * into K; 1: usable */
static int layout_now(struct kbd *k)
{
	const char *argv[] = { "setxkbmap", "-query", NULL };
	char text[KBD_FILE_MAX + 16];
	XkbStateRec st;
	int p[2], len = 0, group = 0;
	ssize_t r;

	if (pipe2(p, O_CLOEXEC) != 0)
		return 0;
	if (!run_setxkbmap(argv, p[1])) {
		close(p[0]);
		close(p[1]);
		return 0;
	}
	close(p[1]);
	while (len < KBD_FILE_MAX && (r = read(p[0], text + len, KBD_FILE_MAX - len)) > 0)
		len += (int)r;
	close(p[0]);
	if (XkbGetState(dpy, XkbUseCoreKbd, &st) == Success)
		group = st.group;
	text[len] = '\0';
	if (!kbd_parse(k, text))
		return 0;
	/* setxkbmap with fewer layouts leaves the group as it was ("de,us" on
	 * group 1, then "se": still 1); the server wraps it, so does this */
	k->group = group % kbd_groups(k);
	return 1;
}

/* The file of a user name: names as the system's are (no "/", no leading
 * ".") and an account that exists */
static int layout_path(const char *name, char *path, size_t len)
{
	if (!name[0] || strlen(name) > USER_MAX || name[0] == '.' || !getpwnam(name))
		return 0;
	for (const char *c = name; *c; c++)
		if (!isalnum((unsigned char)*c) && !strchr("_-.", *c))
			return 0;
	snprintf(path, len, LAYOUT_DIR "/%s", name);
	return 1;
}

/* NAME's layout into K; 1: there is one and it is usable */
static int load_layout(const char *name, struct kbd *k)
{
	char path[PATH_MAX], text[KBD_FILE_MAX + 1];
	struct stat sb;
	ssize_t n;
	int fd;

	if (!layout_path(name, path, sizeof path))
		return 0;
	fd = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
	if (fd < 0)
		return 0;
	n = fstat(fd, &sb) == 0 && S_ISREG(sb.st_mode) ? read(fd, text, KBD_FILE_MAX + 1) : -1;
	close(fd);
	if (n < 0 || n > KBD_FILE_MAX)
		return 0;
	text[n] = '\0';
	return kbd_parse(k, text);
}

/* Writes down the layout the X server has now as NAME's (at login, when it
 * changes in their session and when it ended) and puts it into K; not
 * usable now: an old one is taken away (0) */
static int save_layout(const char *name, struct kbd *k)
{
	char path[PATH_MAX], tmp[PATH_MAX + 8], text[KBD_FILE_MAX];
	int fd, ok = 0, now;

	kbd_clear(k);
	if (!layout_path(name, path, sizeof path))
		return 0;
	snprintf(tmp, sizeof tmp, "%s.new", path);
	unlink(tmp);
	now = layout_now(k);
	if (now && kbd_format(k, text, sizeof text) &&
	    (mkdir("/var/lib/my-distro", 0755) == 0 || errno == EEXIST) &&
	    (mkdir(LAYOUT_DIR, 0700) == 0 || errno == EEXIST)) {
		fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
		if (fd >= 0) {
			ok = write(fd, text, strlen(text)) == (ssize_t)strlen(text);
			ok = close(fd) == 0 && ok;
		}
	}
	if (ok && rename(tmp, path) == 0)
		return 1;
	unlink(tmp);
	unlink(path);
	return now;
}

/* (1.19.0) The console in front (7 + N: display :N's), or -1 when that can't
 * be read. The kernel tells poll() (POLLPRI) when it changes. */
static int vt_fd = -1;

static int active_vt(void)
{
	char text[16];
	ssize_t n;

	if (vt_fd < 0)
		vt_fd = open("/sys/class/tty/tty0/active", O_RDONLY | O_CLOEXEC);
	n = vt_fd >= 0 ? pread(vt_fd, text, sizeof text - 1, 0) : -1;
	if (n <= 0) {
		if (vt_fd >= 0)
			close(vt_fd);
		vt_fd = -1;
		return -1;
	}
	text[n] = '\0';
	return kbd_vt(text);
}

/* Is this display's console in front? (Not known: yes) */
static int in_front(void)
{
	int vt = active_vt();

	return vt < 0 || vt == 7 + display_no;
}

/* (1.17.0) The text consoles' layout. LAYOUT: what this display's session
 * wants now (checked: kbd_console), "": the system's (the consoles have no
 * keymap for its layout), NULL: there is no session. Then the consoles get
 * the wish of the session in front, or of the one that was last (1.19.0:
 * kbd_wish, kbd_wanted), or the system's; my-console-keymap runs only when
 * that is another one than is loaded. One my-login at a time (flock). */
static void console_follow(const char *layout)
{
	char best[KBD_CON_MAX], now[KBD_CON_MAX + 2];
	FILE *f;
	int lock;

	mkdir(LOGIN_RUN, 0755);
	lock = open(LOGIN_RUN "/console.lock", O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600);
	if (lock >= 0 && flock(lock, LOCK_EX) != 0) {
		close(lock);
		lock = -1;
	}
	kbd_wish(LOGIN_RUN, display_no, layout, in_front());
	kbd_wanted(LOGIN_RUN, CONSOLE_MAPS, best);
	read_line(LOGIN_RUN "/console-layout", now, sizeof now);
	if (strcmp(best, now)) {
		const char *argv[] = { "my-console-keymap", best[0] ? best : NULL, NULL };

		/* (the system's: no argument, it reads 00-keyboard.conf) */
		run_prog(CONSOLE_KEYMAP, argv, -1, 20);
		if ((f = fopen(LOGIN_RUN "/console-layout", "w"))) {
			fprintf(f, "%s\n", best);
			fclose(f);
		}
	}
	if (lock >= 0)
		close(lock);
}

static char con[KBD_CON_MAX];      /* what this display's session wants for the consoles */

/* (1.17.0) While NAME's session runs (once a second; START: at login): if
 * the layout or the group changed, it is written down and the consoles
 * follow it */
static void follow_session(const char *name, int start)
{
	static unsigned char names[KBD_FILE_MAX];
	static unsigned long names_len;
	static int group = -1;
	unsigned char *data = NULL;
	unsigned long n = 0, after = 0;
	Atom type, rules = XInternAtom(dpy, "_XKB_RULES_NAMES", False);
	XkbStateRec st;
	struct kbd k;
	char want[KBD_CON_MAX];
	int fmt, g = -1, changed = start;

	if (XkbGetState(dpy, XkbUseCoreKbd, &st) == Success)
		g = st.group;
	if (XGetWindowProperty(dpy, root, rules, 0, KBD_FILE_MAX / 4, False, AnyPropertyType, &type,
	                       &fmt, &n, &after, &data) != Success || fmt != 8)
		n = 0;
	if (n > sizeof names)
		n = sizeof names;
	if (g != group || n != names_len || (n && memcmp(names, data, n)))
		changed = 1;
	group = g;
	names_len = n;
	if (n)
		memcpy(names, data, n);
	if (data)
		XFree(data);
	if (!changed)
		return;
	if (save_layout(name, &k))
		kbd_console(&k, CONSOLE_MAPS, want, sizeof want);
	else
		want[0] = '\0';
	if (start || strcmp(want, con)) {
		snprintf(con, sizeof con, "%s", want);
		console_follow(con);
	}
}

/* (1.19.0) A second of the session: until it is over, or PIDFD's process
 * (the session) is. When this display comes to the front meanwhile, the
 * consoles get its session's layout. */
static void session_second(int pidfd)
{
	static int front = 1;
	struct timespec t0, t;

	clock_gettime(CLOCK_MONOTONIC, &t0);
	for (;;) {
		struct pollfd p[2] = { { pidfd, POLLIN, 0 }, { -1, POLLPRI, 0 } };
		int was = front;
		long left;

		front = in_front();          /* (read before every poll: it tells changes since) */
		if (front && !was)
			console_follow(con);
		p[1].fd = vt_fd;
		clock_gettime(CLOCK_MONOTONIC, &t);
		left = 1000 - (t.tv_sec - t0.tv_sec) * 1000 - (t.tv_nsec - t0.tv_nsec) / 1000000;
		if (left <= 0 || poll(p, 2, (int)left) == 0 || p[0].revents)
			return;
	}
}

/* (1.19.0) Does another process of UID run (one kill() of that user's would
 * hit)? */
static int runs_something(uid_t uid)
{
	DIR *d = opendir("/proc");
	struct dirent *e;
	int found = 0;

	while (d && !found && (e = readdir(d))) {
		char path[300], line[128];
		unsigned r, eff, saved;
		FILE *f;

		if (!isdigit((unsigned char)e->d_name[0]) || atoi(e->d_name) == (int)getpid())
			continue;
		snprintf(path, sizeof path, "/proc/%s/status", e->d_name);
		if (!(f = fopen(path, "r")))
			continue;
		while (fgets(line, sizeof line, f)) {
			if (!strncmp(line, "State:", 6) && strchr(line, 'Z'))
				break;                       /* ended already */
			if (sscanf(line, "Uid: %u %u %u", &r, &eff, &saved) == 3) {
				found = r == uid || saved == uid;
				break;
			}
		}
		fclose(f);
	}
	if (d)
		closedir(d);
	return found || !d;
}

/* K on the X server: setxkbmap, then the group */
static int set_layout(const struct kbd *k)
{
	const char *argv[16];
	char store[KBD_MAX];

	kbd_argv(k, "setxkbmap", argv, store, sizeof store);
	if (!run_setxkbmap(argv, -1))
		return 0;
	XkbLockGroup(dpy, XkbUseCoreKbd, k->group);
	XSync(dpy, False);
	return 1;
}

/* The layout of WHO: theirs, or the system's (no user, an unknown one,
 * none written down); a hint of it to say */
static void layout_for(const char *who)
{
	struct kbd k;
	const char *name = "";
	char label[KBD_MAX + 8];

	if (who[0] && load_layout(who, &k))
		name = who;
	else if (!sys_ok)
		return;                               /* (the system's: not known) */
	else
		k = sys_kbd;
	if (kbd_known && !strcmp(kbd_user, name))
		return;
	if (!set_layout(&k))
		return;
	snprintf(kbd_user, sizeof kbd_user, "%s", name);
	kbd_known = 1;
	kbd_label(&k, label, sizeof label);
	snprintf(kbd_text, sizeof kbd_text, "%s: %s", _("Keyboard layout"), label);
	snprintf(kbd_hint, sizeof kbd_hint, "%s", kbd_text);
}

/* The user name's layout (the focus goes to the password) */
static void layout_for_user(void)
{
	layout_for(user);
}

/* (1.17.0) The system's layout, for typing a user name (the focus goes to
 * that field): not the last user's */
static void layout_for_name_field(void)
{
	layout_for("");
}

/*
 * Password check. /etc/shadow holds a hash like "$5$salt$hash" (SHA-256).
 * crypt() hashes what was typed with the same salt; same result = correct.
 */
static struct passwd *check_password(void)
{
	struct passwd *pw = getpwnam(user);
	struct spwd *sp;
	const char *hash;
	char *typed;

	if (!pw)
		return NULL;
	hash = pw->pw_passwd;
	sp = getspnam(user);
	if (sp)
		hash = sp->sp_pwdp;
	if (!hash || hash[0] == '!' || hash[0] == '*')
		return NULL;                     /* locked account */
	if (hash[0] == '\0')
		return pw;                       /* no password set */
	typed = crypt(pass, hash);
	return typed && strcmp(typed, hash) == 0 ? pw : NULL;
}

/*
 * The on-screen keyboard (xvkbd): its keys are typed into the login screen
 * like real ones (XTEST). It runs as the user "nobody", not as root like this
 * program: xvkbd can run commands from its menus.
 */
static void stop_keyboard(void)
{
	if (keyboard_pid > 0) {
		kill(keyboard_pid, SIGTERM);
		waitpid(keyboard_pid, NULL, 0);
	}
	keyboard_pid = 0;
	if (kbd_auth[0])
		unlink(kbd_auth);
	kbd_auth[0] = '\0';
}

static void toggle_keyboard(void)
{
	char geo[64];
	int kw = sw * 2 / 3, kh = kw / 3;
	pid_t pid;

	if (keyboard_pid) {
		stop_keyboard();
		return;
	}
	snprintf(geo, sizeof geo, "%dx%d+%d+%d", kw, kh, (sw - kw) / 2, sh - kh - 60);
	/* (1.18.0) the cookie for it, in a file of its own: the server's is
	 * root's. It runs as an account of its own (KBD_UID), not as "nobody",
	 * which other programs may run as. */
	kbd_auth[0] = '\0';
	if (cookie_ok) {
		snprintf(kbd_auth, sizeof kbd_auth, "%s/xauth-%d-kbd", XAUTH_DIR, display_no);
		if (!xauth_write(kbd_auth, display_no, cookie, KBD_UID, KBD_UID, 0600))
			return;
	}
	pid = fork();
	if (pid == 0) {
		setsid();
		if (setgroups(0, NULL) != 0 || setgid(KBD_UID) != 0 || setuid(KBD_UID) != 0)
			_exit(1);
		clearenv();
		setenv("DISPLAY", display_name, 1);
		if (kbd_auth[0])
			setenv("XAUTHORITY", kbd_auth, 1);
		setenv("HOME", "/tmp", 1);
		setenv("PATH", "/usr/bin:/bin", 1);
		execl("/usr/bin/xvkbd", "xvkbd", "-compact", "-no-keypad", "-geometry", geo,
		      (char *)NULL);
		_exit(127);
	}
	if (pid > 0)
		keyboard_pid = pid;
}

static void grab_keyboard(void)
{
	for (int i = 0; i < 50; i++) {
		if (XGrabKeyboard(dpy, win, True, GrabModeAsync, GrabModeAsync,
		                  CurrentTime) == GrabSuccess)
			return;
		usleep(20000);
	}
}

/* --- Screen reader (1.3.0) --------------------------------------------------- */

static int reader_on(void)
{
	return access(LOGIN_READER, F_OK) == 0;
}

static void reader_enable(void)
{
	int fd;

	mkdir("/var/lib/my-distro", 0755);   /* not there before the first login */
	fd = open(LOGIN_READER, O_WRONLY | O_CREAT, 0644);
	if (fd >= 0)
		close(fd);
}

/* "User, anna" or "Password", after BEFORE ("Log in. User, anna") */
static void say_focus(const char *before)
{
	char said[512];

	if (!reader_on()) {
		kbd_hint[0] = '\0';
		return;
	}
	/* (1.16.0) a layout set since the last time: "Keyboard layout: de" */
	snprintf(said, sizeof said, "%s%s%s%s%s%s%s", before ? before : "", before ? ". " : "",
	         kbd_hint, kbd_hint[0] ? ". " : "",
	         focus == F_USER ? _("User") : _("Password"), focus == F_USER ? ", " : "",
	         focus == F_USER ? (user[0] ? user : _("empty")) : "");
	kbd_hint[0] = '\0';
	speech_say(said);
}

static void reader_setup(void)
{
	char lang[64] = "";
	FILE *f = fopen("/etc/my-distro/language", "r");

	if (f) {
		if (!fgets(lang, sizeof lang, f))
			lang[0] = '\0';
		fclose(f);
	}
	speech_language(lang[0] ? lang : getenv("LANG"));
	speech_device = "sysdefault";        /* no sound server before login */
	mkdir("/run/my-login", 0755);
	speech_log = "/run/my-login/speech.log";
	if (truncate(speech_log, 0) != 0) {
		/* not there yet */
	}
}

/* Super+Alt+S */
static void reader_toggle(void)
{
	if (reader_on()) {
		speech_say(_("Screen reader off"));
		unlink(LOGIN_READER);
	} else {
		reader_enable();
		say_focus(_("Screen reader on"));
	}
}

static void show(void)
{
	layout_for_user();                       /* (1.16.0) the name filled in: its layout */
	XMapRaised(dpy, win);
	XSync(dpy, False);
	grab_keyboard();
	XSetInputFocus(dpy, win, RevertToParent, CurrentTime);
	redraw();
	say_focus(_("Log in"));
}

static void hide(void)
{
	XUngrabKeyboard(dpy, CurrentTime);
	XUnmapWindow(dpy, win);
	XSync(dpy, False);
}

/* Runs the user's desktop and returns when they log out. */
static void run_session(struct passwd *pw)
{
	pid_t pid;
	uid_t uid = pw->pw_uid;
	gid_t gid = pw->pw_gid;
	char name[USER_MAX + 1], home[256], shell[256];

	/* getpwnam's buffer is reused; keep copies */
	snprintf(name, sizeof name, "%s", pw->pw_name);
	snprintf(home, sizeof home, "%s", pw->pw_dir);
	snprintf(shell, sizeof shell, "%s", pw->pw_shell);

	stop_keyboard();          /* the desktop has its own (Start menu) */
	hide();
	pid = fork();
	if (pid == 0) {
		char runtime[64];

		setsid();
		/* The session's private folder for sockets (XDG_RUNTIME_DIR): the
		 * sound server PipeWire (0.9.7) puts its socket there. Made here,
		 * as root, so nobody else can have made it first; a second login
		 * of the same user (Switch user) shares it. */
		snprintf(runtime, sizeof runtime, "/run/user/%u", (unsigned)uid);
		mkdir("/run/user", 0755);
		if (mkdir(runtime, 0700) == 0 || errno == EEXIST) {
			struct stat st;

			if (lstat(runtime, &st) != 0 || !S_ISDIR(st.st_mode) ||
			    (st.st_uid != uid && chown(runtime, uid, gid) != 0))
				runtime[0] = '\0';
			else if (chmod(runtime, 0700) != 0)
				runtime[0] = '\0';
		} else {
			runtime[0] = '\0';
		}
		/* 1.4.0: into the user's own control group (my-subids makes it),
		 * so their rootless containers can have limits: cgroup v2 moves a
		 * process only within a group its user owns */
		{
			char procs[96];
			FILE *f;

			snprintf(procs, sizeof procs, "/sys/fs/cgroup/my-users/%u/session/cgroup.procs",
			         (unsigned)uid);
			if ((f = fopen(procs, "w"))) {
				fprintf(f, "%d\n", (int)getpid());
				fclose(f);
			}
		}
		/* Drop root: groups first, then the group, then the user. */
		if (initgroups(name, gid) != 0 || setgid(gid) != 0 || setuid(uid) != 0)
			_exit(1);
		if (chdir(home) != 0 && chdir("/") != 0)
			_exit(1);
		clearenv();
		setenv("HOME", home, 1);
		setenv("USER", name, 1);
		setenv("LOGNAME", name, 1);
		setenv("SHELL", shell, 1);
		setenv("DISPLAY", display_name, 1);
		if (runtime[0])
			setenv("XDG_RUNTIME_DIR", runtime, 1);
		/* (1.18.0) the X server's cookie, in a file of the user's own
		 * (written as the user, so never through a link of theirs into
		 * root's files): ~/.Xauthority, where Xlib also looks without
		 * XAUTHORITY; /run/user/UID/Xauthority when the home folder can't
		 * be written. Only the session can then open this display.
		 * (1.19.0) Their other entries in ~/.Xauthority are kept, and the
		 * other file is taken away when it isn't needed (who looks for
		 * the cookie, my-perms-prompt, looks there first). */
		if (cookie_ok) {
			char xa[PATH_MAX], ra[PATH_MAX] = "";

			if (runtime[0])
				snprintf(ra, sizeof ra, "%s/Xauthority", runtime);
			snprintf(xa, sizeof xa, "%s/.Xauthority", home);
			if (xauth_merge(xa, display_no, cookie)) {
				if (ra[0])
					unlink(ra);
			} else {
				snprintf(xa, sizeof xa, "%s", ra);
				if (!ra[0] || !xauth_write(ra, display_no, cookie, XAUTH_NOBODY, 0, 0600))
					xa[0] = '\0';
			}
			if (xa[0])
				setenv("XAUTHORITY", xa, 1);
		}
		/* the language: ~/.xinitrc reads the user's choice
		 * (/usr/lib/my-distro/session-env) */
		setenv("LANG", "en_US.UTF-8", 1);
		setenv("PATH", uid == 0 ? "/sbin:/bin:/usr/sbin:/usr/bin"
		                        : "/usr/local/bin:/usr/bin:/bin", 1);
		execl("/bin/sh", "sh", "-c",
		      "if [ -x \"$HOME/.xinitrc\" ]; then exec \"$HOME/.xinitrc\"; "
		      "else exec openbox; fi", (char *)NULL);
		_exit(127);
	}
	set_state(name);
	if (pid > 0)
		follow_session(name, 1);  /* (1.17.0) their layout: written down, the consoles' */
	int pidfd = pid > 0 ? pidfd_open(pid, 0) : -1;   /* (1.19.0) seen at once */

	/* Wait for the logout. Every minute: count the time for parental
	 * controls; 5 and 1 minutes before the end a notice, then the
	 * session ends (TERM to all of its programs). */
	for (int sec = 0; pid > 0 && waitpid(pid, NULL, WNOHANG) == 0; sec++) {
		session_second(pidfd);
		follow_session(name, 0);         /* (1.17.0) a change of layout or group */
		if (notice && notice_until && time(NULL) > notice_until) {
			XUnmapWindow(dpy, notice);
			XFlush(dpy);
			notice_until = 0;
		}
		if (uid == 0 || sec % 60 != 59)
			continue;
		add_minute(name);
		int left = minutes_left(name, NULL, 0);
		char msg[128];

		if (left == 5 || left == 1) {
			snprintf(msg, sizeof msg, ngettext("%d minute left on the computer today",
			         "%d minutes left on the computer today", left), left);
			show_notice(msg);
		} else if (left == 0) {
			kill(-pid, SIGTERM);
		}
	}
	if (pid > 0)
		waitpid(pid, NULL, 0);
	if (pidfd >= 0)
		close(pidfd);
	set_state("waiting");

	/* The session's leftovers (taskbar, desktop icons, open apps): first
	 * everything in its process group, then everything the user still runs.
	 * They get a second to end by themselves (1.19.0: less when all did). */
	if (pid > 0)
		kill(-pid, SIGTERM);
	if (uid != 0) {
		pid_t killer = fork();

		if (killer == 0) {
			if (setuid(uid) == 0) {
				kill(-1, SIGTERM);   /* as that user: only hits their processes */
				for (int i = 0; i < 10 && runs_something(uid); i++)
					usleep(100000);
				kill(-1, SIGKILL);
			}
			_exit(0);
		}
		if (killer > 0)
			waitpid(killer, NULL, 0);
	}
	XSetInputFocus(dpy, PointerRoot, RevertToPointerRoot, CurrentTime);
	/* (1.16.0) the layout they left the X server with: theirs next time; for
	 * now it is not the system's (the next name chosen sets one) */
	{
		struct kbd k;

		save_layout(name, &k);
	}
	kbd_known = 0;
	console_follow(NULL);    /* (1.17.0) the consoles: the system's (or another session's) */
}

/* --- From one X server to the next (1.19.0) ---------------------------------- */
/*
 * After every session login-screen starts a new X server (a new cookie), and
 * the same display can't have two at once, so between them the console's
 * own picture shows: black, for some seconds in 1.18.0. cover() paints the
 * login screen's wallpaper there (/dev/fb0, what the text consoles draw
 * on), over the empty, cursorless text of console 7. It stays until the new X
 * server sets its picture; the console stays an ordinary text console (in
 * graphics mode Ctrl+Alt+F1 would be dead if no X server came). Nothing of
 * the session is in it: only the wallpaper the next login screen has.
 */
struct cover { unsigned char *pix; size_t len; off_t at; };

/* The picture for /dev/fb0 into C; 0: none (no such screen, odd colours) */
static int cover_make(struct cover *c)
{
	struct fb_var_screeninfo v;
	struct fb_fix_screeninfo f;
	struct settings s;
	struct passwd *pw;
	char file[512];
	unsigned r = 0, g = 0, b = 0, bytes;
	Imlib_Image img = NULL, big;
	const uint32_t *px = NULL;
	int ok, fd = open("/dev/fb0", O_RDWR | O_CLOEXEC);

	c->pix = NULL;
	if (fd < 0)
		return 0;
	ok = ioctl(fd, FBIOGET_VSCREENINFO, &v) == 0 && ioctl(fd, FBIOGET_FSCREENINFO, &f) == 0;
	close(fd);
	bytes = v.bits_per_pixel / 8;
	if (!ok || (bytes != 2 && bytes != 4) || !v.xres || !v.yres || v.xres > 16384 || v.yres > 16384 ||
	    f.line_length < v.xres * bytes || f.line_length > 16384 * 8 ||
	    v.red.length > 8 || v.green.length > 8 || v.blue.length > 8)
		return 0;
	c->len = (size_t)f.line_length * v.yres;
	c->at = (off_t)v.yoffset * f.line_length + v.xoffset * bytes;
	c->pix = calloc(1, c->len);
	if (!c->pix)
		return 0;
	/* the theme of the user name the next login screen fills in */
	user[0] = '\0';
	default_user();
	pw = user[0] ? getpwnam(user) : NULL;
	settings_load(&s, pw ? pw->pw_dir : "/root");
	sscanf(s.pal.bg + 1, "%2x%2x%2x", &r, &g, &b);
	settings_wallpaper_file(&s, file, sizeof file);
	if (file[0])
		img = imlib_load_image(file);
	if (img) {                               /* (cut to the screen's shape: make_wallpaper) */
		imlib_context_set_image(img);
		int iw = imlib_image_get_width(), ih = imlib_image_get_height();
		double sx = (double)v.xres / iw, sy = (double)v.yres / ih, k = sx > sy ? sx : sy;
		int cw = v.xres / k, ch = v.yres / k;

		imlib_context_set_anti_alias(1);
		big = imlib_create_cropped_scaled_image((iw - cw) / 2, (ih - ch) / 2, cw, ch,
		                                        v.xres, v.yres);
		imlib_free_image();
		if (big) {
			imlib_context_set_image(big);
			px = (const uint32_t *)imlib_image_get_data_for_reading_only();
		}
	}
	for (unsigned y = 0; y < v.yres; y++)
		for (unsigned x = 0; x < v.xres; x++) {
			uint32_t p = px ? px[(size_t)y * v.xres + x] : r << 16 | g << 8 | b, o;
			unsigned char *to = c->pix + (size_t)y * f.line_length + x * bytes;

			o = (p >> 16 & 255) >> (8 - v.red.length) << v.red.offset |
			    (p >> 8 & 255) >> (8 - v.green.length) << v.green.offset |
			    (p & 255) >> (8 - v.blue.length) << v.blue.offset;
			if (bytes == 4) {
				memcpy(to, &o, 4);
			} else {
				uint16_t o2 = (uint16_t)o;

				memcpy(to, &o2, 2);
			}
		}
	return 1;
}

/* Console VT's text: empty, without a cursor */
static void cover_text(int vt)
{
	static const char empty[] = "\033[2J\033[H\033[?25l";
	char path[32];
	int fd;

	snprintf(path, sizeof path, "/dev/tty%d", vt);
	fd = open(path, O_WRONLY | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
	if (fd < 0)
		return;
	if (write(fd, empty, sizeof empty - 1) < 0) {
		/* (a cursor over the picture, no more) */
	}
	close(fd);
}

static void cover_paint(const struct cover *c)
{
	int fd = open("/dev/fb0", O_RDWR | O_CLOEXEC);
	size_t done = 0;
	ssize_t n;

	while (fd >= 0 && done < c->len &&
	       (n = pwrite(fd, c->pix + done, c->len - done, c->at + (off_t)done)) > 0)
		done += (size_t)n;
	if (fd >= 0)
		close(fd);
}

/* This display's X server is stopped (not left to xinit, which looks for
 * its end only a second later) and, on :0, the wallpaper painted. Nothing
 * may use dpy afterwards. */
static void end_server(void)
{
	struct cover c = { NULL, 0, 0 };
	struct ucred peer;
	socklen_t len = sizeof peer;
	struct pollfd p = { -1, POLLIN, 0 };

	/* (the X server is who listens on the other end; xinit started it) */
	if (getsockopt(ConnectionNumber(dpy), SOL_SOCKET, SO_PEERCRED, &peer, &len) != 0 ||
	    peer.uid != 0 || peer.pid <= 1 || (p.fd = pidfd_open(peer.pid, 0)) < 0)
		return;
	signal(SIGHUP, SIG_IGN);                 /* xinit sends one when the X server ended */
	if (!once && in_front()) {
		cover_make(&c);
		cover_text(7 + display_no);
	}
	pidfd_send_signal(p.fd, SIGTERM, NULL, 0);
	if (poll(&p, 1, 5000) == 1 && c.pix && in_front())
		cover_paint(&c);
}

/* "my-login --wait-vt N": waits until console N is in front (login-screen,
 * when a session ended behind another console: a new X server would take the
 * screen from whoever uses that one), then the wallpaper on it */
static int wait_vt(const char *arg)
{
	struct cover c;
	int vt = arg ? atoi(arg) : 0;

	if (vt < 1 || vt > 63)
		return 2;
	prctl(PR_SET_PDEATHSIG, SIGTERM);        /* (not without login-screen) */
	if (active_vt() == vt)
		return 0;
	cover_make(&c);
	cover_text(vt);
	for (;;) {
		struct pollfd p = { -1, POLLPRI, 0 };
		int now = active_vt();

		if (now < 0)
			return 1;
		if (now == vt)
			break;
		p.fd = vt_fd;
		poll(&p, 1, -1);
	}
	if (c.pix)
		cover_paint(&c);
	return 0;
}

static void submit(void)
{
	struct passwd *pw;

	if (!user[0]) {
		focus = F_USER;
		return;
	}
	pw = check_password();
	memset(pass, 0, sizeof pass);           /* don't keep it around */
	if (!pw) {
		sleep(1);                            /* slows down guessing */
		snprintf(error, sizeof error, "%s", _("Wrong user name or password"));
		focus = F_PASS;
		return;
	}
	/* Logged in already, on another console: go there instead (the screen
	 * lock there asks for the password) */
	int other = session_of(pw->pw_name);

	if (other >= 0) {
		show_console(7 + other);
		if (once)
			exit(0);
		snprintf(error, sizeof error, _("%s is logged in on another screen (Ctrl+Alt+F%d)."),
		         pw->pw_name, 7 + other);
		return;
	}
	if (pw->pw_uid != 0 && minutes_left(pw->pw_name, error, sizeof error) == 0)
		return;                              /* parental controls: not now */
	error[0] = '\0';
	speech_hush();
	char home[PATH_MAX];

	snprintf(home, sizeof home, "%s", pw->pw_dir);
	run_session(pw);
	/* they use the screen reader: this screen speaks from now on, too */
	{
		struct settings s;

		settings_load(&s, home);
		if (s.screen_reader && !reader_on())
			reader_enable();
	}
	/* One session per X server (1.18.0; "Switch user" screens always):
	 * login-screen starts a new one, with a new cookie, for the next */
	end_server();
	exit(0);
}

static void type_into(char *dst, size_t max, const char *s)
{
	size_t len = strlen(dst);

	for (; *s; s++)
		if ((unsigned char)*s >= 0x20 && *s != 0x7f && len < max)
			dst[len++] = *s;
	dst[len] = '\0';
}

static void key(XKeyEvent *e)
{
	char typed[64];
	KeySym ks;
	int n = keys_lookup(e, typed, sizeof typed, &ks);   /* (1.15.0) UTF-8: utf8-keys.h */
	char *dst = focus == F_USER ? user : pass;
	size_t max = focus == F_USER ? USER_MAX : PASS_MAX;
	int was = focus, said_letter = 0;

	if ((ks == XK_s || ks == XK_S) && (e->state & Mod4Mask) && (e->state & Mod1Mask)) {
		reader_toggle();                     /* Super+Alt+S, as in the session */
		memset(typed, 0, sizeof typed);
		return;
	}
	error[0] = '\0';
	switch (ks) {
	case XK_Tab: case XK_Down: case XK_Up: case XK_ISO_Left_Tab:
		focus = focus == F_USER ? F_PASS : F_USER;
		break;
	case XK_Return: case XK_KP_Enter:
		if (focus == F_USER)
			focus = F_PASS;
		else
			submit();
		break;
	case XK_BackSpace:
		utf8_back(dst);                      /* (1.15.0) a whole character */
		break;
	case XK_Escape:
		dst[0] = '\0';
		break;
	default:
		if (focus == F_PASS) {
			/* (1.15.0) any character the layout types, as UTF-8 (control
			 * characters left out); until 1.14.0 plain ASCII only */
			utf8_type(pass, PASS_MAX, typed, n);
			memset(typed, 0, sizeof typed);
			break;
		}
		/* the user name: plain ASCII (as user names are) */
		for (int i = 0; i < n; i++)
			if ((unsigned char)typed[i] >= 0x80)
				typed[i] = '\0';
		type_into(dst, max, typed);
		/* the letter, in the user name only */
		said_letter = typed[0] >= 0x20 && typed[0] != 0x7f;
	}
	if (focus == F_PASS && was == F_USER)
		layout_for_user();                   /* (1.16.0) the user's layout, before the password */
	else if (focus == F_USER && was == F_PASS)
		layout_for_name_field();             /* (1.17.0) the name on the system's */
	redraw();
	if (error[0] && reader_on())
		speech_say(error);
	else if (focus != was || ks == XK_Escape)
		say_focus(NULL);
	else if (said_letter && reader_on())
		speech_say(typed);
}

static void click(int x, int y)
{
	int was = focus;

	error[0] = '\0';
	if (inside(&r_user, x, y))
		focus = F_USER;
	else if (inside(&r_pass, x, y))
		focus = F_PASS;
	else if (inside(&r_login, x, y))
		submit();
	else if (once && inside(&r_back, x, y))
		exit(0);                             /* second-login shows console 7 again */
	else if (inside(&r_reboot, x, y))
		kill(1, SIGTERM);                    /* our init: TERM = reboot */
	else if (inside(&r_power, x, y))
		kill(1, SIGUSR2);                    /* our init: USR2 = power off */
	else if (inside(&r_keyboard, x, y))
		toggle_keyboard();
	if (focus == F_PASS && was == F_USER)
		layout_for_user();                   /* (1.16.0) */
	else if (focus == F_USER && was == F_PASS)
		layout_for_name_field();             /* (1.17.0) */
	redraw();
	if (error[0] && reader_on())
		speech_say(error);
	else if (focus != was)
		say_focus(NULL);
}

/* (1.18.0) "my-login --new-auth :N": a new random cookie in the X server's
 * file /run/my-login/xauth-N (root's, 0600), for login-screen to start the
 * server with (-auth); display numbers 0 to 9 only */
static int new_auth(const char *d)
{
	unsigned char c[XAUTH_LEN];
	char path[64];
	int ok;

	if (!d || d[0] != ':' || d[1] < '0' || d[1] > '9' || d[2])
		return 2;
	if (mkdir(XAUTH_DIR, 0755) != 0 && errno != EEXIST)
		return 1;
	xauth_server_path(path, sizeof path, d[1] - '0');
	ok = xauth_new_cookie(c) && xauth_write(path, d[1] - '0', c, 0, 0, 0600);
	memset(c, 0, sizeof c);
	if (!ok)
		fprintf(stderr, "my-login: can't write %s\n", path);
	return ok ? 0 : 1;
}

int main(int argc, char **argv)
{
	XSetWindowAttributes a = { 0 };
	int fd;

	if (argc > 1 && strcmp(argv[1], "--new-auth") == 0)
		return new_auth(argc > 2 ? argv[2] : NULL);
	if (argc > 1 && strcmp(argv[1], "--wait-vt") == 0)
		return wait_vt(argc > 2 ? argv[2] : NULL);
	once = argc > 1 && strcmp(argv[1], "--once") == 0;
	i18n_init_system();                      /* the language set for the system */
	dpy = XOpenDisplay(NULL);
	if (!dpy) {
		fprintf(stderr, "my-login: can't open display\n");
		return 1;
	}
	/* ":1" or ":1.0": which display this is (its console is 7 + N) */
	snprintf(display_name, sizeof display_name, "%s", DisplayString(dpy));
	display_name[strcspn(display_name, ".")] = '\0';
	display_no = atoi(display_name + 1);
	/* (1.18.0) the server's cookie (we connected with it), for the session */
	if (getenv("XAUTHORITY") && strlen(getenv("XAUTHORITY")) < sizeof auth_file) {
		snprintf(auth_file, sizeof auth_file, "%s", getenv("XAUTHORITY"));
		cookie_ok = xauth_read(auth_file, display_no, cookie);
	}
	if (!cookie_ok)
		fprintf(stderr, "my-login: no cookie for %s: the session gets none\n", display_name);
	set_state("waiting");
	console_follow(NULL);    /* (1.17.0) a session of ours that crashed: its wish is gone */
	fd = ConnectionNumber(dpy);
	fcntl(fd, F_SETFD, FD_CLOEXEC);          /* the session doesn't inherit it */
	XSetErrorHandler(ignore_x_errors);

	scr = DefaultScreen(dpy);
	root = RootWindow(dpy, scr);
	vis = DefaultVisual(dpy, scr);
	cmap = DefaultColormap(dpy, scr);
	sw = DisplayWidth(dpy, scr);
	sh = DisplayHeight(dpy, scr);

	imlib_context_set_display(dpy);
	imlib_context_set_visual(vis);
	imlib_context_set_colormap(cmap);
	imlib_context_set_anti_alias(1);

	/* (1.19.0) the wallpaper before all else, so the screen isn't black
	 * longer than needed (the first start asks for the accounts first) */
	int themed = once || access("/etc/my-distro/setup-done", F_OK) == 0;

	if (themed) {
		default_user();
		load_theme();
		XSync(dpy, False);
	}

	font  = XftFontOpenName(dpy, scr, "DejaVu Sans:size=11");
	bold  = XftFontOpenName(dpy, scr, "DejaVu Sans:bold:size=13");
	small = XftFontOpenName(dpy, scr, "DejaVu Sans:size=9");
	huge  = XftFontOpenName(dpy, scr, "DejaVu Sans:style=ExtraLight:size=56");

	avatar = theme_icon("avatar-default");
	if (!avatar)
		avatar = theme_icon("system-users");
	icon_reboot = theme_icon("view-refresh");
	icon_power = theme_icon("system-shutdown");
	icon_keyboard = theme_icon("input-keyboard");

	buf = XCreatePixmap(dpy, root, sw, sh, DefaultDepth(dpy, scr));
	draw = XftDrawCreate(dpy, buf, vis, cmap);

	/* Full-screen window; no window manager runs yet, so nobody moves it. */
	a.override_redirect = True;
	a.event_mask = ExposureMask | KeyPressMask | ButtonPressMask;
	win = XCreateWindow(dpy, root, 0, 0, sw, sh, 0, CopyFromParent,
	                    InputOutput, CopyFromParent,
	                    CWOverrideRedirect | CWEventMask, &a);
	XDefineCursor(dpy, win, XCreateFontCursor(dpy, XC_left_ptr));
	XDefineCursor(dpy, root, XCreateFontCursor(dpy, XC_left_ptr));
	keys_setup(dpy, win, a.event_mask);      /* (1.15.0) UTF-8 passwords: utf8-keys.h */

	reader_setup();
	if (!once)
		first_boot_setup();
	{                                        /* (1.16.0) the system's layout, to come back to */
		char label[KBD_MAX + 8];

		sys_ok = layout_now(&sys_kbd);
		if (sys_ok) {
			kbd_label(&sys_kbd, label, sizeof label);
			snprintf(kbd_text, sizeof kbd_text, "%s: %s", _("Keyboard layout"), label);
		}
	}
	if (!themed) {
		default_user();
		load_theme();
	}
	show();

	for (;;) {
		fd_set fds;
		struct timeval tv = { 1, 0 };

		while (XPending(dpy)) {
			XEvent e;

			XNextEvent(dpy, &e);
			if (XFilterEvent(&e, None))
				continue;                    /* (1.15.0) the input method's: a dead key */
			if (e.type == MappingNotify)
				XRefreshKeyboardMapping(&e.xmapping);
			else if (e.type == Expose && e.xexpose.count == 0)
				redraw();
			else if (e.type == KeyPress)
				key(&e.xkey);
			else if (e.type == ButtonPress)
				click(e.xbutton.x, e.xbutton.y);
		}
		FD_ZERO(&fds);
		FD_SET(fd, &fds);
		select(fd + 1, &fds, NULL, NULL, &tv);
		if (update_clock())
			redraw();
	}
}
