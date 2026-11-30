/*
 * my-reader: a small screen reader for my-distro (0.9.7). Super+Alt+S, or
 * Settings, Accessibility, switches it on and off.
 *
 * It speaks (eSpeak, like my-speak):
 *   - the title of the window that comes to the front, for every program
 *     (the window manager names it in _NET_ACTIVE_WINDOW)
 *   - what gets the keyboard focus in GTK programs: buttons, check boxes
 *     (and whether they are ticked), text fields (and their text, except
 *     passwords), sliders (their value), list rows, tabs, menu items. GTK
 *     programs tell the accessibility bus (AT-SPI, at-spi2-core) about it;
 *     we listen there. That covers the file manager, the web browser's
 *     window and all of my-distro's own windows.
 *   - the letter you type into a text field
 *   - the highlighted entry of the Start menu (my-panel puts it into the
 *     root window's _MY_READER_TEXT property; the taskbar is not GTK)
 *   - (1.4.0) what programs write in a terminal (xterm), while it is the
 *     active window: the xterm wrapper runs them through my-term. 1.5.0:
 *     review keys there (Ctrl+Shift+Up/Down/End/Home/Page Up), and what a
 *     key changes in full-screen programs (panel/my-term.c)
 *   - (1.6.0) in Chromium, the links and fields Tab goes to. 1.7.0: the
 *     page's text too, with the same keys as in a terminal, while Chromium
 *     is the active window (see "Web pages" below), and the title of a
 *     page that has loaded. Turned on while Chromium is open, the reader
 *     starts Chromium again (with its tabs): only then does it show its
 *     pages to AT-SPI.
 * Outside terminals and web pages it has no "read the whole window" or
 * review commands like Orca. Something new interrupts what is being said.
 * (1.3.0: windows that run as root are read while it runs, my-admin then
 * leaves them on the accessibility bus; the login and lock screens speak
 * themselves, login/speech.h.)
 *
 *   my-reader             run (in the background of the session)
 *   my-reader --toggle    on/off (Super+Alt+S); remembered in the settings
 *   my-reader --autostart run if the settings say so (at login)
 *   my-reader --stop      switch it off
 *
 * The voice follows the session's language (eSpeak has all of
 * my-distro's); MY_SPEAK_VOICE=... picks another.
 */
#include <X11/XKBlib.h>
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/XInput2.h>
#include <X11/keysym.h>
#include <atspi/atspi.h>
#include <dbus/dbus.h>
#include <dirent.h>
#include <fcntl.h>
#include <glib-unix.h>
#include <glib.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "settings.h"
#include "i18n.h"

static Display *dpy;
static Window root;
static Atom a_active, a_name, a_utf8, a_reader, a_pid;
static Window last_active;
static pid_t speaker;            /* the running espeak | aplay, its own group */
static char voice[32] = "en";

/* The active window (1.7.0): its program's PID and title, and whether it is
 * Chromium (then the reading keys below are ours) */
static pid_t active_pid;
static char *active_title;
static int browser_active;

static void stop_sayall(void);

/* --- Speaking ------------------------------------------------------------------------ */

static void hush(void)
{
	if (speaker > 0) {
		kill(-speaker, SIGTERM);
		waitpid(speaker, NULL, 0);
	}
	speaker = 0;
}

/* Says text, interrupting what is being said (but not "read all", which
 * speaks one line after the other with it) */
static void speak(const char *text)
{
	pid_t pid;

	if (!text || !text[strspn(text, " \t\r\n")])
		return;
	/* MY_READER_LOG=FILE: also write it down (for tests, and to see why
	 * something sounds wrong) */
	if (getenv("MY_READER_LOG")) {
		FILE *log = fopen(getenv("MY_READER_LOG"), "a");

		if (log) {
			fprintf(log, "%s\n", text);
			fclose(log);
		}
	}
	hush();
	pid = fork();
	if (pid == 0) {
		FILE *p;
		char cmd[128];

		signal(SIGCHLD, SIG_DFL);         /* pclose waits for its own child */
		signal(SIGTERM, SIG_DFL);
		setsid();
		snprintf(cmd, sizeof cmd, "espeak --stdin --stdout -s 170 -v %s | aplay -q", voice);
		if ((p = popen(cmd, "w"))) {
			fputs(text, p);
			fputc('\n', p);
			pclose(p);
		}
		_exit(0);
	}
	speaker = pid;
}

/* Says text, interrupting what is being said, "read all" too */
static void say(const char *text)
{
	if (!text || !text[strspn(text, " \t\r\n")])
		return;
	stop_sayall();
	speak(text);
}

static void reap(int sig)
{
	(void)sig;
	while (waitpid(-1, NULL, WNOHANG) > 0)
		;
}

/* --- What GTK programs tell AT-SPI ------------------------------------------------------ */

static int has_state(AtspiAccessible *a, AtspiStateType s)
{
	AtspiStateSet *set = atspi_accessible_get_state_set(a);
	int r = set && atspi_state_set_contains(set, s);

	if (set)
		g_object_unref(set);
	return r;
}

/* "OK, push button", "Dark theme, check box, ticked", "Name, text, Anna" */
static GString *describe_text(AtspiAccessible *a)
{
	AtspiRole role = atspi_accessible_get_role(a, NULL);
	char *name = atspi_accessible_get_name(a, NULL);
	char *rname = atspi_accessible_get_localized_role_name(a, NULL);
	GString *s = g_string_new(NULL);

	if (name && *name)
		g_string_append_printf(s, "%s, ", name);
	if (rname)
		g_string_append(s, rname);
	switch (role) {
	case ATSPI_ROLE_CHECK_BOX:
	case ATSPI_ROLE_CHECK_MENU_ITEM:
	case ATSPI_ROLE_RADIO_BUTTON:
	case ATSPI_ROLE_RADIO_MENU_ITEM:
	case ATSPI_ROLE_TOGGLE_BUTTON:
		g_string_append_printf(s, ", %s", has_state(a, ATSPI_STATE_CHECKED) ?
		                       _("ticked") : _("not ticked"));
		break;
	case ATSPI_ROLE_SLIDER:
	case ATSPI_ROLE_SPIN_BUTTON:
	case ATSPI_ROLE_SCROLL_BAR: {
		AtspiValue *v = atspi_accessible_get_value_iface(a);

		if (v) {
			g_string_append_printf(s, ", %g", atspi_value_get_current_value(v, NULL));
			g_object_unref(v);
		}
		break;
	}
	case ATSPI_ROLE_PASSWORD_TEXT:
		break;                    /* never read a password */
	case ATSPI_ROLE_ENTRY:
	case ATSPI_ROLE_TEXT: {
		AtspiText *t = atspi_accessible_get_text_iface(a);

		if (t) {
			char *txt = atspi_text_get_text(t, 0, 200, NULL);

			if (txt && *txt)
				g_string_append_printf(s, ", %s", txt);
			g_free(txt);
			g_object_unref(t);
		}
		break;
	}
	default:
		break;
	}
	if (!has_state(a, ATSPI_STATE_ENABLED) && role != ATSPI_ROLE_LABEL)
		g_string_append_printf(s, ", %s", _("unavailable"));
	g_free(name);
	g_free(rname);
	return s;
}

static void describe(AtspiAccessible *a)
{
	GString *s = describe_text(a);

	say(s->str);
	g_string_free(s, TRUE);
}

/* --- Web pages (1.7.0) ------------------------------------------------------------------ */

/* Chromium shows a page to AT-SPI as a tree: a "document web" with
 * paragraphs, headings, lists, links in them... Each block's text has the
 * character U+FFFC where something else sits in it (a link, a picture, a
 * nested block); the Hypertext interface says what is at that place.
 *
 * For reading, the page is made flat: a list of lines, one per paragraph,
 * heading, list item, table cell and so on, with the links and fields
 * inside them read in their place ("Read the manual, link, first."). One
 * of them is the reading line. While Chromium is the active window:
 *
 *   Ctrl+Shift+Up / Down    the line above / below
 *   Ctrl+Shift+End          the reading line again
 *   Ctrl+Shift+Home         read all from the reading line on; any key stops
 *
 * (the same keys as the review keys in a terminal, panel/my-term.c). The
 * focus moving (Tab, a click) moves the reading line to where it went; a
 * newly loaded page starts at its top. In a text field the keys are left
 * to Chromium (they select text there). The list is made again when the
 * page changed. */

#define MAX_NODES 20000          /* objects looked at per page (a big page is slow) */
#define MAX_LINES 5000

struct line {
	char *text;
	AtspiAccessible *at;            /* the block it comes from */
};

static GPtrArray *lines;             /* of struct line */
static GHashTable *line_of;          /* every object of the page -> its line + 1 */
static AtspiAccessible *lines_doc;   /* the page they come from */
static int line_at;                  /* the reading line */
static int lines_stale = 1;          /* the page changed since */
static int nodes;
static AtspiAccessible *last_doc;    /* the page the focus was in last */
static AtspiAccessible *moved_to;    /* where the focus went since the last key */
static int focus_editable;           /* the focus is in a text field */

#define LINE(i) ((struct line *)g_ptr_array_index(lines, (i)))

static void free_line(gpointer p)
{
	struct line *l = p;

	g_free(l->text);
	g_object_unref(l->at);
	g_free(l);
}

static void set_object(AtspiAccessible **where, AtspiAccessible *a)
{
	if (a)
		g_object_ref(a);
	if (*where)
		g_object_unref(*where);
	*where = a;
}

/* Things on a page that are read as "name, role, value" (like the focus) */
static int is_control(AtspiRole r)
{
	switch (r) {
	case ATSPI_ROLE_PUSH_BUTTON:
	case ATSPI_ROLE_TOGGLE_BUTTON:
	case ATSPI_ROLE_CHECK_BOX:
	case ATSPI_ROLE_RADIO_BUTTON:
	case ATSPI_ROLE_COMBO_BOX:
	case ATSPI_ROLE_ENTRY:
	case ATSPI_ROLE_PASSWORD_TEXT:
	case ATSPI_ROLE_SPIN_BUTTON:
	case ATSPI_ROLE_SLIDER:
	case ATSPI_ROLE_LIST_BOX:
		return 1;
	default:
		return 0;
	}
}

/* Does A start a line of its own? Chromium says how the page shows it
 * (the "display" attribute: block, inline, ...); without that, its role. */
static int is_block(AtspiAccessible *a, AtspiRole r)
{
	GHashTable *attrs;
	const char *display;
	int block = -1;

	switch (r) {
	case ATSPI_ROLE_LINK:
	case ATSPI_ROLE_IMAGE:
	case ATSPI_ROLE_STATIC:
		return 0;
	case ATSPI_ROLE_PARAGRAPH:
	case ATSPI_ROLE_HEADING:
	case ATSPI_ROLE_LIST:
	case ATSPI_ROLE_LIST_ITEM:
	case ATSPI_ROLE_TABLE:
	case ATSPI_ROLE_TABLE_ROW:
	case ATSPI_ROLE_TABLE_CELL:
	case ATSPI_ROLE_TABLE_COLUMN_HEADER:
	case ATSPI_ROLE_TABLE_ROW_HEADER:
	case ATSPI_ROLE_DOCUMENT_WEB:
	case ATSPI_ROLE_DOCUMENT_FRAME:
	case ATSPI_ROLE_INTERNAL_FRAME:
	case ATSPI_ROLE_SEPARATOR:
	case ATSPI_ROLE_CAPTION:
	case ATSPI_ROLE_BLOCK_QUOTE:
		return 1;
	default:
		if (is_control(r))
			return 0;
		break;
	}
	attrs = atspi_accessible_get_attributes(a, NULL);
	if (attrs) {
		if ((display = g_hash_table_lookup(attrs, "display")))
			block = strncmp(display, "inline", 6) != 0 && strcmp(display, "contents") != 0;
		g_hash_table_unref(attrs);
	}
	return block >= 0 ? block : 1;
}

/* The text with its white space made single spaces, without any at the ends */
static char *squeeze(const char *s)
{
	GString *r = g_string_new(NULL);
	int space = 0;

	for (const char *p = s; *p; p = g_utf8_next_char(p)) {
		gunichar c = g_utf8_get_char(p);

		if (g_unichar_isspace(c) || c == 0xa0) {
			space = 1;
			continue;
		}
		if (space && r->len)
			g_string_append_c(r, ' ');
		space = 0;
		g_string_append_unichar(r, c);
	}
	return g_string_free(r, FALSE);
}

/* The text collected so far becomes a line (of block AT) */
static void flush(GString *cur, AtspiAccessible *at)
{
	char *t = squeeze(cur->str);
	size_t n = strlen(t);

	while (n && (t[n - 1] == ',' || t[n - 1] == ' '))
		t[--n] = '\0';                /* (", link," at the end) */
	g_string_truncate(cur, 0);
	if (!*t || lines->len >= MAX_LINES) {
		g_free(t);
		return;
	}
	/* "Prices, heading" */
	if (atspi_accessible_get_role(at, NULL) == ATSPI_ROLE_HEADING) {
		char *rname = atspi_accessible_get_localized_role_name(at, NULL), *h;

		if (rname && *rname) {
			h = g_strdup_printf("%s, %s", t, rname);
			g_free(t);
			t = h;
		}
		g_free(rname);
	}
	{
		struct line *l = g_new(struct line, 1);

		l->text = t;
		l->at = g_object_ref(at);
		g_ptr_array_add(lines, l);
	}
}

static void flat(AtspiAccessible *a, AtspiAccessible *block, GString *cur, int depth);

/* A's text, with what sits at each U+FFFC put in its place */
static void flat_text(AtspiAccessible *a, AtspiText *t, AtspiAccessible *block, GString *cur, int depth)
{
	char *txt = atspi_text_get_text(t, 0, -1, NULL);
	AtspiHypertext *h = atspi_accessible_get_hypertext_iface(a);
	int n = h ? atspi_hypertext_get_n_links(h, NULL) : 0, next = 0, offset = 0;

	for (const char *p = txt ? txt : ""; *p; p = g_utf8_next_char(p), offset++) {
		gunichar c = g_utf8_get_char(p);

		if (c != 0xfffc) {
			g_string_append_unichar(cur, c);
			continue;
		}
		/* the links are in the order of the text */
		while (next < n) {
			AtspiHyperlink *link = atspi_hypertext_get_link(h, next, NULL);
			int start = link ? atspi_hyperlink_get_start_index(link, NULL) : -1;

			if (start > offset) {
				if (link)
					g_object_unref(link);
				break;
			}
			next++;
			if (start == offset) {
				AtspiAccessible *o = atspi_hyperlink_get_object(link, 0, NULL);

				g_string_append_c(cur, ' ');
				flat(o, block, cur, depth + 1);
				g_string_append_c(cur, ' ');
				if (o)
					g_object_unref(o);
				g_object_unref(link);
				break;
			}
			if (link)
				g_object_unref(link);
		}
	}
	g_free(txt);
	if (h)
		g_object_unref(h);
}

/* Adds A (and what is in it) to the lines; BLOCK: the block the text in CUR
 * belongs to */
static void flat(AtspiAccessible *a, AtspiAccessible *block, GString *cur, int depth)
{
	AtspiRole role;
	AtspiText *t;
	int blk;

	if (!a || depth > 60 || ++nodes > MAX_NODES || lines->len >= MAX_LINES)
		return;
	role = atspi_accessible_get_role(a, NULL);
	blk = is_block(a, role);
	if (blk) {
		flush(cur, block);
		block = a;
	}
	if (!g_hash_table_contains(line_of, a))
		g_hash_table_insert(line_of, g_object_ref(a), GINT_TO_POINTER(lines->len + 1));
	if (is_control(role)) {
		GString *s = describe_text(a);

		g_string_append_printf(cur, " %s, ", s->str);
		g_string_free(s, TRUE);
	} else if (role == ATSPI_ROLE_IMAGE) {
		char *name = atspi_accessible_get_name(a, NULL);

		if (name && *name)
			g_string_append_printf(cur, " %s ", name);
		g_free(name);
	} else if ((t = atspi_accessible_get_text_iface(a))) {
		flat_text(a, t, block, cur, depth);
		g_object_unref(t);
		if (role == ATSPI_ROLE_LINK) {
			char *rname = atspi_accessible_get_localized_role_name(a, NULL);

			if (rname && *rname)
				g_string_append_printf(cur, ", %s, ", rname);
			g_free(rname);
		}
	} else {
		int n = atspi_accessible_get_child_count(a, NULL);

		for (int i = 0; i < n && nodes <= MAX_NODES; i++) {
			AtspiAccessible *c = atspi_accessible_get_child_at_index(a, i, NULL);

			if (c) {
				flat(c, block, cur, depth + 1);
				g_object_unref(c);
			}
		}
	}
	if (blk)
		flush(cur, a);
}

/* The line A is in (or the one its nearest parent is in), or -1 */
static int line_index(AtspiAccessible *a)
{
	AtspiAccessible *p = a ? g_object_ref(a) : NULL;
	int r = -1;

	for (int depth = 0; p && depth < 60; depth++) {
		AtspiAccessible *up;
		gpointer v = g_hash_table_lookup(line_of, p);

		if (v) {
			r = GPOINTER_TO_INT(v) - 1;
			break;
		}
		if (p == lines_doc)
			break;
		up = atspi_accessible_get_parent(p, NULL);
		g_object_unref(p);
		p = up;
	}
	if (p)
		g_object_unref(p);
	if (r >= (int)lines->len)
		r = lines->len - 1;
	return r;
}

/* Makes the lines of page DOC (again), keeping the reading line */
static void make_lines(AtspiAccessible *doc)
{
	AtspiAccessible *keep = NULL;
	GString *cur = g_string_new(NULL);
	int i;

	if (doc == lines_doc && line_at < (int)lines->len)
		keep = g_object_ref(LINE(line_at)->at);
	if (doc != lines_doc) {
		set_object(&lines_doc, doc);
		line_at = 0;
	}
	g_ptr_array_set_size(lines, 0);
	g_hash_table_remove_all(line_of);
	nodes = 0;
	flat(doc, doc, cur, 0);
	flush(cur, doc);
	g_string_free(cur, TRUE);
	if (keep) {
		if ((i = line_index(keep)) >= 0)
			line_at = i;
		g_object_unref(keep);
	}
	if (line_at >= (int)lines->len)
		line_at = lines->len ? (int)lines->len - 1 : 0;
	lines_stale = 0;
}

/* The outermost page A is in, or NULL (a page in a page, an iframe, is a
 * document too) */
static AtspiAccessible *doc_of(AtspiAccessible *a)
{
	AtspiAccessible *doc = NULL, *p = a ? g_object_ref(a) : NULL;

	for (int depth = 0; p && depth < 100; depth++) {
		AtspiAccessible *up;
		AtspiRole r = atspi_accessible_get_role(p, NULL);

		if (r == ATSPI_ROLE_DOCUMENT_WEB)
			set_object(&doc, p);
		if (r == ATSPI_ROLE_FRAME || r == ATSPI_ROLE_APPLICATION || r == ATSPI_ROLE_INVALID)
			break;
		up = atspi_accessible_get_parent(p, NULL);
		g_object_unref(p);
		p = up;
	}
	if (p)
		g_object_unref(p);
	return doc;
}

/* The page that the active window shows: Chromium's window (a "frame"
 * named like the window) has it a few levels down, the one that is showing
 * (the other tabs' pages aren't) */
static AtspiAccessible *find_doc(void)
{
	AtspiAccessible *desk = atspi_get_desktop(0), *app = NULL, *frame = NULL, *found = NULL;
	GQueue todo = G_QUEUE_INIT;
	int n, looked = 0;

	if (!desk)
		return NULL;
	n = atspi_accessible_get_child_count(desk, NULL);
	for (int i = 0; i < n && !app; i++) {
		AtspiAccessible *c = atspi_accessible_get_child_at_index(desk, i, NULL);

		if (c && atspi_accessible_get_process_id(c, NULL) == (guint)active_pid)
			app = c;
		else if (c)
			g_object_unref(c);
	}
	g_object_unref(desk);
	if (!app)
		return NULL;
	n = atspi_accessible_get_child_count(app, NULL);
	for (int i = 0; i < n; i++) {
		AtspiAccessible *c = atspi_accessible_get_child_at_index(app, i, NULL);
		char *name = c ? atspi_accessible_get_name(c, NULL) : NULL;

		if (c && ((name && active_title && !strcmp(name, active_title)) ||
		          (!frame && has_state(c, ATSPI_STATE_ACTIVE))))
			set_object(&frame, c);
		g_free(name);
		if (c)
			g_object_unref(c);
	}
	g_object_unref(app);
	if (!frame)
		return NULL;
	g_queue_push_tail(&todo, frame);
	while (!g_queue_is_empty(&todo)) {
		AtspiAccessible *a = g_queue_pop_head(&todo);

		if (!found && ++looked < 3000) {
			if (atspi_accessible_get_role(a, NULL) == ATSPI_ROLE_DOCUMENT_WEB) {
				if (has_state(a, ATSPI_STATE_SHOWING))
					found = g_object_ref(a);
			} else {
				n = atspi_accessible_get_child_count(a, NULL);
				for (int i = 0; i < n; i++) {
					AtspiAccessible *c = atspi_accessible_get_child_at_index(a, i, NULL);

					if (c)
						g_queue_push_tail(&todo, c);
				}
			}
		}
		g_object_unref(a);
	}
	return found;
}

/* The page to read: the one the focus was in last, if it is still the
 * active window's and showing; else looked for */
static AtspiAccessible *current_doc(void)
{
	if (last_doc && (pid_t)atspi_accessible_get_process_id(last_doc, NULL) == active_pid &&
	    has_state(last_doc, ATSPI_STATE_SHOWING))
		return last_doc;
	{
		AtspiAccessible *d = find_doc();

		set_object(&last_doc, d);
		if (d)
			g_object_unref(d);
	}
	return last_doc;
}

/* The lines of the active window's page are ready (made again if needed)
 * and the reading line is where the focus went */
static int lines_ready(void)
{
	AtspiAccessible *doc = current_doc();

	if (!doc)
		return 0;
	if (doc != lines_doc || lines_stale)
		make_lines(doc);
	if (moved_to) {
		int i = line_index(moved_to);

		if (i >= 0)
			line_at = i;
		set_object(&moved_to, NULL);
	}
	return lines->len > 0;
}

/* "Read all": the lines one after the other, from the reading line on,
 * until the page ends or a key is pressed. Keys: XInput 2's raw key
 * events, which come for every key without taking it from the program. */
static int sayall_on;
static guint sayall_timer;
static Time sayall_since;            /* the key that started it */
static int xi_opcode = -1;

static void raw_keys(int on)
{
	unsigned char bits[XIMaskLen(XI_LASTEVENT)] = { 0 };
	XIEventMask m;

	if (xi_opcode < 0 || !dpy)
		return;
	if (on)
		XISetMask(bits, XI_RawKeyPress);
	m.deviceid = XIAllMasterDevices;
	m.mask_len = sizeof bits;
	m.mask = bits;
	XISelectEvents(dpy, root, &m, 1);
	XFlush(dpy);
}

static void stop_sayall(void)
{
	if (!sayall_on)
		return;
	sayall_on = 0;
	if (sayall_timer)
		g_source_remove(sayall_timer);
	sayall_timer = 0;
	raw_keys(0);
}

/* The keys down as "read all" started (Ctrl, Shift, Home): a key that is
 * down now and wasn't then stops it. This looks at the keyboard itself, as
 * well as the XInput 2 raw events (which an active grab can keep away). */
static char sayall_keys[32];

static int new_key_down(void)
{
	char now[32];
	int hit = 0;

	if (!dpy)
		return 0;
	XQueryKeymap(dpy, now);
	for (int i = 0; i < 32; i++) {
		unsigned char fresh = (unsigned char)(now[i] & ~sayall_keys[i]);

		for (int b = 0; b < 8 && fresh; b++)
			if (fresh & (1 << b)) {
				KeySym s = XkbKeycodeToKeysym(dpy, (KeyCode)(i * 8 + b), 0, 0);

				if (s != NoSymbol && !IsModifierKey(s))
					hit = 1;
			}
		sayall_keys[i] &= now[i];   /* (a key let go counts when pressed again) */
	}
	return hit;
}

static gboolean on_x(GIOChannel *ch, GIOCondition c, gpointer d);

static gboolean sayall_next(gpointer d)
{
	guint me = sayall_timer;

	(void)d;
	/* X events Xlib has already read (XQueryKeymap and other requests read
	 * what is waiting): the X socket's watch doesn't see those, so look at
	 * them here (the raw key that stops reading may be one of them) */
	sayall_timer = 0;
	if (dpy && XPending(dpy))
		on_x(NULL, 0, NULL);
	if (!sayall_on || sayall_timer)   /* stopped, or started again (a new timer) */
		return G_SOURCE_REMOVE;
	sayall_timer = me;
	if (new_key_down()) {
		sayall_timer = 0;
		stop_sayall();
		hush();
		return G_SOURCE_REMOVE;
	}
	if (speaker > 0) {
		/* still speaking? (reap() may have waited for it already) */
		if (waitpid(speaker, NULL, WNOHANG) == 0)
			return G_SOURCE_CONTINUE;
		speaker = 0;
	}
	if (line_at + 1 >= (int)lines->len) {
		sayall_timer = 0;
		stop_sayall();
		return G_SOURCE_REMOVE;
	}
	line_at++;
	speak(LINE(line_at)->text);
	return G_SOURCE_CONTINUE;
}

static void start_sayall(Time t)
{
	sayall_on = 1;
	sayall_since = t;
	raw_keys(1);
	if (dpy)
		XQueryKeymap(dpy, sayall_keys);
	speak(LINE(line_at)->text);
	sayall_timer = g_timeout_add(30, sayall_next, NULL);
}

/* A raw key press: stops "read all" (not the key that started it, not
 * Shift, Ctrl and the like alone) */
static void raw_key(int keycode, Time t)
{
	if (!sayall_on || t <= sayall_since || IsModifierKey(XkbKeycodeToKeysym(dpy, keycode, 0, 0)))
		return;
	stop_sayall();
	hush();
}

/* One of the reading keys (Ctrl+Shift+...) while Chromium is active */
static void reading_key(KeySym sym, Time t)
{
	stop_sayall();
	if (!lines_ready()) {
		say(_("Nothing to read"));
		return;
	}
	switch (sym) {
	case XK_Up:
		if (line_at > 0)
			line_at--;
		break;
	case XK_Down:
		if (line_at < (int)lines->len - 1)
			line_at++;
		break;
	case XK_Home:
		start_sayall(t);
		return;
	default:                          /* End: the reading line again */
		break;
	}
	say(LINE(line_at)->text);
}

/* The reading keys are taken from the programs (a passive grab on the root
 * window) only while Chromium is the active window and the focus is not in
 * a text field: terminals have the same keys (my-term) */
static KeySym reading_syms[] = { XK_Up, XK_Down, XK_End, XK_Home };
static int grabbed;

static int ignore_x_error(Display *d, XErrorEvent *e)
{
	(void)d; (void)e;                 /* a window that is gone, a key someone else took */
	return 0;
}

static void update_grab(void)
{
	static const unsigned int locks[] = { 0, LockMask, Mod2Mask, LockMask | Mod2Mask };
	int want = browser_active && !focus_editable;

	if (want == grabbed || !dpy)
		return;
	for (size_t k = 0; k < G_N_ELEMENTS(reading_syms); k++) {
		KeyCode code = XKeysymToKeycode(dpy, reading_syms[k]);

		if (!code)
			continue;
		for (size_t l = 0; l < G_N_ELEMENTS(locks); l++) {
			if (want)
				XGrabKey(dpy, code, ControlMask | ShiftMask | locks[l], root, False,
				         GrabModeAsync, GrabModeAsync);
			else
				XUngrabKey(dpy, code, ControlMask | ShiftMask | locks[l], root);
		}
	}
	XFlush(dpy);
	grabbed = want;
}

/* The page's title, once (it comes both when the page has loaded and when
 * its document gets the focus) */
static void say_title(AtspiAccessible *doc)
{
	static AtspiAccessible *last;
	static char *last_name;
	static gint64 when;
	char *name = atspi_accessible_get_name(doc, NULL);
	gint64 now = g_get_monotonic_time();

	if (name && *name && !(doc == last && last_name && !strcmp(name, last_name) &&
	                       now - when < 5 * G_USEC_PER_SEC)) {
		say(name);
		set_object(&last, doc);
		g_free(last_name);
		last_name = g_strdup(name);
		when = now;
	}
	g_free(name);
}

/* A page has loaded: its title, and reading starts at its top */
static void on_load(AtspiEvent *e, void *d)
{
	AtspiAccessible *top;

	(void)d;
	lines_stale = 1;
	if (!e->source || atspi_accessible_get_role(e->source, NULL) != ATSPI_ROLE_DOCUMENT_WEB)
		return;
	top = doc_of(e->source);
	if (top == e->source && browser_active &&
	    (pid_t)atspi_accessible_get_process_id(e->source, NULL) == active_pid &&
	    has_state(e->source, ATSPI_STATE_SHOWING)) {
		set_object(&last_doc, e->source);
		set_object(&lines_doc, NULL);       /* (a page loaded again starts at the top too) */
		set_object(&moved_to, NULL);
		say_title(e->source);
	}
	if (top)
		g_object_unref(top);
}

/* Something on a page changed: make the lines again before the next key */
static void on_changed(AtspiEvent *e, void *d)
{
	(void)e; (void)d;
	lines_stale = 1;
}

/* The caret moved (a click into the text, caret browsing): reading goes on
 * from there */
static void on_caret(AtspiEvent *e, void *d)
{
	(void)d;
	if (browser_active && e->source)
		set_object(&moved_to, e->source);
}

/* --- What GTK programs tell AT-SPI: the events ------------------------------------------ */

static void on_focus(AtspiEvent *e, void *d)
{
	(void)d;
	if (!e->detail1 || !e->source)
		return;
	focus_editable = has_state(e->source, ATSPI_STATE_EDITABLE);
	update_grab();
	if (browser_active) {
		AtspiAccessible *doc = doc_of(e->source);

		if (doc) {
			set_object(&last_doc, doc);
			set_object(&moved_to, e->source);
			g_object_unref(doc);
		}
	}
	if (atspi_accessible_get_role(e->source, NULL) == ATSPI_ROLE_DOCUMENT_WEB)
		say_title(e->source);
	else
		describe(e->source);
}

/* Menu items, list rows and tabs get "selected" rather than the focus */
static void on_selected(AtspiEvent *e, void *d)
{
	AtspiRole r;

	(void)d;
	if (!e->detail1 || !e->source)
		return;
	r = atspi_accessible_get_role(e->source, NULL);
	if (r == ATSPI_ROLE_MENU_ITEM || r == ATSPI_ROLE_CHECK_MENU_ITEM ||
	    r == ATSPI_ROLE_RADIO_MENU_ITEM || r == ATSPI_ROLE_MENU ||
	    r == ATSPI_ROLE_LIST_ITEM || r == ATSPI_ROLE_TABLE_CELL || r == ATSPI_ROLE_PAGE_TAB)
		describe(e->source);
}

/* Typing into a text field: the letter (not in password fields) */
static void on_insert(AtspiEvent *e, void *d)
{
	AtspiRole r;
	const char *t;

	(void)d;
	lines_stale = 1;                  /* (a page's text may have changed) */
	if (!e->source || !has_state(e->source, ATSPI_STATE_FOCUSED))
		return;
	r = atspi_accessible_get_role(e->source, NULL);
	if (r == ATSPI_ROLE_PASSWORD_TEXT)
		return;
	if (G_VALUE_HOLDS_STRING(&e->any_data) && (t = g_value_get_string(&e->any_data)) &&
	    g_utf8_strlen(t, -1) <= 2)
		say(strcmp(t, " ") == 0 ? _("space") : t);
}

/* --- Window titles and the Start menu (X11) -------------------------------------------- */

static char *x_text(Window w, Atom prop)
{
	Atom type;
	int format;
	unsigned long n, left;
	unsigned char *data = NULL;
	char *r = NULL;

	if (XGetWindowProperty(dpy, w, prop, 0, 1024, False, AnyPropertyType, &type, &format,
	                       &n, &left, &data) == Success && data && format == 8)
		r = g_strndup((char *)data, n);
	if (data)
		XFree(data);
	return r;
}

/* Is W a Chromium window? (WM_CLASS "chromium", "Chromium"; with a profile
 * folder of its own "chromium (/folder)") */
static int is_browser(Window w)
{
	XClassHint ch = { NULL, NULL };
	int r = 0;

	if (XGetClassHint(dpy, w, &ch)) {
		r = (ch.res_name && !g_ascii_strncasecmp(ch.res_name, "chromium", 8)) ||
		    (ch.res_class && !g_ascii_strncasecmp(ch.res_class, "chromium", 8));
		if (ch.res_name)
			XFree(ch.res_name);
		if (ch.res_class)
			XFree(ch.res_class);
	}
	return r;
}

static void active_window_changed(void)
{
	Atom type;
	int format;
	unsigned long n, left;
	unsigned char *data = NULL;
	Window w = None;

	if (XGetWindowProperty(dpy, root, a_active, 0, 1, False, XA_WINDOW, &type, &format,
	                       &n, &left, &data) == Success && data && n == 1)
		w = *(Window *)data;
	if (data)
		XFree(data);
	if (w == None || w == last_active)
		return;
	last_active = w;
	{
		char *title = x_text(w, a_name);

		if (!title) {
			XTextProperty tp;

			if (XGetWMName(dpy, w, &tp) && tp.value) {
				title = g_strndup((char *)tp.value, tp.nitems);
				XFree(tp.value);
			}
		}
		say(title);
		g_free(active_title);
		active_title = title;
	}
	/* (1.7.0) whose window, and is it Chromium's */
	data = NULL;
	active_pid = 0;
	if (XGetWindowProperty(dpy, w, a_pid, 0, 1, False, XA_CARDINAL, &type, &format,
	                       &n, &left, &data) == Success && data && n == 1 && format == 32)
		active_pid = (pid_t)*(unsigned long *)data;
	if (data)
		XFree(data);
	browser_active = is_browser(w);
	focus_editable = 0;
	update_grab();
}

static gboolean on_x(GIOChannel *ch, GIOCondition c, gpointer d)
{
	(void)ch; (void)c; (void)d;
	while (XPending(dpy)) {
		XEvent e;

		XNextEvent(dpy, &e);
		if (e.type == KeyPress) {
			reading_key(XkbKeycodeToKeysym(dpy, e.xkey.keycode, 0, 0), e.xkey.time);
			continue;
		}
		if (e.type == GenericEvent && e.xcookie.extension == xi_opcode &&
		    XGetEventData(dpy, &e.xcookie)) {
			if (e.xcookie.evtype == XI_RawKeyPress) {
				XIRawEvent *r = e.xcookie.data;

				raw_key(r->detail, r->time);
			}
			XFreeEventData(dpy, &e.xcookie);
			continue;
		}
		if (e.type != PropertyNotify || e.xproperty.window != root)
			continue;
		if (e.xproperty.atom == a_active) {
			active_window_changed();
		} else if (e.xproperty.atom == a_reader) {
			char *t = x_text(root, a_reader);

			say(t);
			g_free(t);
		}
	}
	return G_SOURCE_CONTINUE;
}

/* --- Terminals (1.4.0) ------------------------------------------------------------------ */

/* xterm has no accessibility: while the reader runs, the xterm wrapper runs
 * the program through my-term (panel/my-term.c), which sends what it writes
 * here as "WINDOWID<tab>TEXT"; it is said while that xterm is active. */
static char say_fifo[256];

/* Is window W the active window or inside it (xterm's WINDOWID is its inner
 * window)? */
static int in_active(Window w)
{
	for (int depth = 0; w && w != root && depth < 16; depth++) {
		Window r, parent, *kids = NULL;
		unsigned int n;

		if (w == last_active)
			return 1;
		if (!XQueryTree(dpy, w, &r, &parent, &kids, &n))
			return 0;
		if (kids)
			XFree(kids);
		w = parent;
	}
	return 0;
}

static gboolean on_term(GIOChannel *ch, GIOCondition c, gpointer d)
{
	char *line = NULL;
	gsize len;

	(void)c; (void)d;
	while (g_io_channel_read_line(ch, &line, &len, NULL, NULL) == G_IO_STATUS_NORMAL && line) {
		char *tab = strchr(line, '\t');

		g_strchomp(line);
		if (tab) {
			*tab = '\0';
			/* (1.5.0: an empty line comes from the review keys) */
			if (in_active((Window)strtoul(line, NULL, 10)) && g_utf8_validate(tab + 1, -1, NULL))
				say(tab[1 + strspn(tab + 1, " ")] ? tab + 1 : _("blank"));
		}
		g_free(line);
		line = NULL;
	}
	return G_SOURCE_CONTINUE;
}

static void listen_terminals(void)
{
	const char *rt = getenv("XDG_RUNTIME_DIR");
	GIOChannel *ch;
	int fd;

	if (!rt || !*rt)
		return;
	snprintf(say_fifo, sizeof say_fifo, "%s/my-reader.say", rt);
	unlink(say_fifo);
	if (mkfifo(say_fifo, 0600) != 0 || (fd = open(say_fifo, O_RDWR | O_NONBLOCK | O_CLOEXEC)) < 0) {
		say_fifo[0] = '\0';               /* (O_RDWR: never an end of file) */
		return;
	}
	ch = g_io_channel_unix_new(fd);
	g_io_channel_set_encoding(ch, NULL, NULL);
	g_io_channel_set_flags(ch, G_IO_FLAG_NONBLOCK, NULL);
	g_io_add_watch(ch, G_IO_IN, on_term, NULL);
}

/* --- Telling programs that a screen reader runs (1.7.0) --------------------------------- */

/* at-spi2-core's bus launcher has org.a11y.Status on the session bus:
 * IsEnabled (GTK 4 and Qt programs switch their accessibility on by it,
 * Chromium looks at it when it starts) and, in older at-spi2-core
 * versions, ScreenReaderEnabled. They are on while the reader runs;
 * IsEnabled goes back to what it was. Returns the property's old value
 * (-1: none). VALUE -1: only read it. (libdbus, which libatspi uses too;
 * a connection of its own each time, closed again.) */
static int a11y_status(const char *prop, int value)
{
	DBusConnection *bus = dbus_bus_get_private(DBUS_BUS_SESSION, NULL);
	DBusMessage *m, *reply;
	DBusMessageIter it, v;
	const char *iface = "org.a11y.Status";
	int old = -1;

	if (!bus)
		return -1;
	dbus_connection_set_exit_on_disconnect(bus, FALSE);
	m = dbus_message_new_method_call("org.a11y.Bus", "/org/a11y/bus",
	                                 "org.freedesktop.DBus.Properties", "Get");
	dbus_message_append_args(m, DBUS_TYPE_STRING, &iface, DBUS_TYPE_STRING, &prop, DBUS_TYPE_INVALID);
	reply = dbus_connection_send_with_reply_and_block(bus, m, 3000, NULL);
	dbus_message_unref(m);
	if (reply) {
		if (dbus_message_iter_init(reply, &it) && dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_VARIANT) {
			dbus_message_iter_recurse(&it, &v);
			if (dbus_message_iter_get_arg_type(&v) == DBUS_TYPE_BOOLEAN) {
				dbus_bool_t b;

				dbus_message_iter_get_basic(&v, &b);
				old = b ? 1 : 0;
			}
		}
		dbus_message_unref(reply);
	}
	if (value >= 0 && old >= 0 && old != value) {
		dbus_bool_t b = value ? TRUE : FALSE;

		m = dbus_message_new_method_call("org.a11y.Bus", "/org/a11y/bus",
		                                 "org.freedesktop.DBus.Properties", "Set");
		dbus_message_iter_init_append(m, &it);
		dbus_message_iter_append_basic(&it, DBUS_TYPE_STRING, &iface);
		dbus_message_iter_append_basic(&it, DBUS_TYPE_STRING, &prop);
		dbus_message_iter_open_container(&it, DBUS_TYPE_VARIANT, "b", &v);
		dbus_message_iter_append_basic(&v, DBUS_TYPE_BOOLEAN, &b);
		dbus_message_iter_close_container(&it, &v);
		reply = dbus_connection_send_with_reply_and_block(bus, m, 3000, NULL);
		dbus_message_unref(m);
		if (reply)
			dbus_message_unref(reply);
	}
	dbus_connection_close(bus);
	dbus_connection_unref(bus);
	return old;
}

static int was_enabled = -1;

/* --- Chromium windows that were open before the reader (1.7.0) ------------------------- */

/* Chromium shows its pages to AT-SPI only when it was started so: the
 * chromium wrapper does it while the reader runs (ACCESSIBILITY_ENABLED,
 * --force-renderer-accessibility). It doesn't switch that on later, not
 * when org.a11y.Status changes, not when a reader listens (tried with
 * Chromium 156). So a Chromium that was open already is started again:
 * SIGTERM makes it save its tabs and close, --restore-last-session brings
 * them back, with the same options and folder as before.
 * One in a sandbox (my-sandbox, or Settings' Permissions through my-run)
 * isn't: it would come back without its sandbox. The reader asks you to
 * start that one again. */

#ifndef CHROMIUM_EXE                    /* (other paths: for trying it outside my-distro) */
#define CHROMIUM_EXE   "/usr/lib/chromium/chromium"     /* the program */
#endif
/* 1.7.0: /usr/lib/chromium/chromium is a starter that runs chromium.bin,
 * the image's (/usr/lib/chromium/) or a Chromium update's
 * (/usr/lib/chromium-update/VERSION/); " (deleted)" follows after an update */
static int is_chromium_exe(const char *link)
{
	static const char *dirs[] = { "/usr/lib/chromium/", "/usr/lib/chromium-update/" };
	const char *b = strrchr(link, '/');
	size_t n;

	if (!b)
		return 0;
	b++;
	n = strlen("chromium.bin");
	if (strncmp(b, "chromium.bin", n) != 0 || (b[n] && b[n] != ' '))
		return !strcmp(link, CHROMIUM_EXE);   /* (an older layout) */
	for (size_t i = 0; i < sizeof dirs / sizeof *dirs; i++)
		if (!strncmp(link, dirs[i], strlen(dirs[i])))
			return 1;
	return 0;
}

#ifndef CHROMIUM_START
#define CHROMIUM_START "/usr/bin/chromium"              /* what starts it (guard, wrapper) */
#endif

struct restart {
	pid_t pid;
	char **argv, **envp, *cwd;
	int waited;
};

/* The command line of process PID, as a list. Chromium writes its own
 * there (its "process title"): the whole command line in one string with
 * spaces between the words; that is split at the spaces. */
static char **command_line(pid_t pid)
{
	char path[64], *data = NULL;
	gsize len = 0;
	GPtrArray *a;

	snprintf(path, sizeof path, "/proc/%d/cmdline", (int)pid);
	if (!g_file_get_contents(path, &data, &len, NULL) || !len) {
		g_free(data);
		return NULL;
	}
	a = g_ptr_array_new();
	for (gsize i = 0; i < len; i += strlen(data + i) + 1) {
		if (data[i])
			g_ptr_array_add(a, g_strdup(data + i));
	}
	if (a->len == 1 && strchr(a->pdata[0], ' ')) {
		char **words = g_strsplit(a->pdata[0], " ", -1);

		g_free(a->pdata[0]);
		g_ptr_array_set_size(a, 0);
		for (int i = 0; words[i]; i++)
			if (*words[i])
				g_ptr_array_add(a, g_strdup(words[i]));
		g_strfreev(words);
	}
	g_ptr_array_add(a, NULL);
	g_free(data);
	return (char **)g_ptr_array_free(a, FALSE);
}

static int alive(pid_t pid)
{
	char path[64], *stat = NULL, *p;
	int r;

	snprintf(path, sizeof path, "/proc/%d/stat", (int)pid);
	if (!g_file_get_contents(path, &stat, NULL, NULL))
		return 0;
	p = strrchr(stat, ')');
	r = !(p && p[1] == ' ' && (p[2] == 'Z' || p[2] == 'X'));   /* a zombie is gone */
	g_free(stat);
	return r;
}

static gboolean restart_step(gpointer data)
{
	struct restart *r = data;

	if (alive(r->pid)) {
		if (++r->waited < 100)            /* up to 20 s to save its tabs */
			return G_SOURCE_CONTINUE;
	} else if (fork() == 0) {
		int fd = open("/dev/null", O_RDWR);

		setsid();
		signal(SIGCHLD, SIG_DFL);
		signal(SIGTERM, SIG_DFL);
		if (fd >= 0) {
			dup2(fd, 0);
			dup2(fd, 1);
			dup2(fd, 2);
		}
		if (!r->cwd || chdir(r->cwd) != 0)
			(void)chdir("/");
		execve(CHROMIUM_START, r->argv, r->envp);
		_exit(127);
	}
	g_strfreev(r->argv);
	g_strfreev(r->envp);
	g_free(r->cwd);
	g_free(r);
	return G_SOURCE_REMOVE;
}

static gboolean restart_browsers(gpointer d)
{
	DIR *dir = opendir("/proc");
	struct dirent *de;
	char path[64], link[512], mine[128] = "";
	int restarted = 0, sandboxed = 0;
	ssize_t n;

	(void)d;
	if (!dir)
		return G_SOURCE_REMOVE;
	if (access(CHROMIUM_START, X_OK) != 0) {
		closedir(dir);                    /* (nothing to start it again with) */
		return G_SOURCE_REMOVE;
	}
	if ((n = readlink("/proc/self/ns/mnt", mine, sizeof mine - 1)) > 0)
		mine[n] = '\0';
	while ((de = readdir(dir))) {
		pid_t pid = (pid_t)atoi(de->d_name);
		char **args;
		struct stat st;
		struct restart *r;
		GPtrArray *argv;
		int skip = 0;

		if (pid <= 0)
			continue;
		snprintf(path, sizeof path, "/proc/%d", (int)pid);
		if (stat(path, &st) != 0 || st.st_uid != getuid())
			continue;
		snprintf(path, sizeof path, "/proc/%d/exe", (int)pid);
		if ((n = readlink(path, link, sizeof link - 1)) <= 0)
			continue;
		link[n] = '\0';
		if (!is_chromium_exe(link))
			continue;
		if (!(args = command_line(pid)))
			continue;
		/* the browser itself (not its helpers), on screen, not reading already */
		for (int i = 1; args[i]; i++)
			if (g_str_has_prefix(args[i], "--type=") || g_str_has_prefix(args[i], "--headless") ||
			    !strcmp(args[i], "--force-renderer-accessibility"))
				skip = 1;
		if (skip) {
			g_strfreev(args);
			continue;
		}
		snprintf(path, sizeof path, "/proc/%d/ns/mnt", (int)pid);
		if ((n = readlink(path, link, sizeof link - 1)) <= 0 || (link[n] = '\0', strcmp(link, mine))) {
			sandboxed = 1;            /* (another mount namespace: a sandbox) */
			g_strfreev(args);
			continue;
		}
		/* the same options again (the wrapper adds its own), without the
		 * pages it was started with: its tabs come back instead */
		argv = g_ptr_array_new();
		g_ptr_array_add(argv, g_strdup(CHROMIUM_START));
		for (int i = 1; args[i]; i++)
			if (args[i][0] == '-' && strcmp(args[i], "--password-store=basic") &&
			    strcmp(args[i], "--no-default-browser-check") && strcmp(args[i], "--restore-last-session"))
				g_ptr_array_add(argv, g_strdup(args[i]));
		g_ptr_array_add(argv, g_strdup("--restore-last-session"));
		g_ptr_array_add(argv, NULL);
		g_strfreev(args);
		r = g_new0(struct restart, 1);
		r->pid = pid;
		r->argv = (char **)g_ptr_array_free(argv, FALSE);
		/* the session's environment (the reader's: Chromium's own in
		 * /proc/PID/environ is gone, its process title is written over it) */
		r->envp = g_environ_unsetenv(g_get_environ(), "ACCESSIBILITY_ENABLED");
		snprintf(path, sizeof path, "/proc/%d/cwd", (int)pid);
		if ((n = readlink(path, link, sizeof link - 1)) > 0) {
			link[n] = '\0';
			r->cwd = g_strdup(link);
		}
		if (kill(pid, SIGTERM) == 0) {
			g_timeout_add(200, restart_step, r);
			restarted = 1;
		} else {
			g_strfreev(r->argv);
			g_strfreev(r->envp);
			g_free(r->cwd);
			g_free(r);
		}
	}
	closedir(dir);
	if (restarted)
		say(_("Restarting the web browser for the screen reader"));
	else if (sandboxed)
		say(_("Close the web browser and open it again, so that the screen reader can read it"));
	return G_SOURCE_REMOVE;
}

/* --- On, off, remembered ---------------------------------------------------------------- */

static void pid_path(char *buf, size_t len)
{
	const char *rt = getenv("XDG_RUNTIME_DIR");

	if (rt && *rt)
		snprintf(buf, len, "%s/my-reader.pid", rt);
	else
		snprintf(buf, len, "/tmp/my-reader.%d", (int)getuid());
}

/* The running reader's PID, or 0 */
static pid_t running(void)
{
	char path[256], exe[64], link[256];
	FILE *f;
	int pid = 0;
	ssize_t n;

	pid_path(path, sizeof path);
	if (!(f = fopen(path, "r")))
		return 0;
	if (fscanf(f, "%d", &pid) != 1)
		pid = 0;
	fclose(f);
	snprintf(exe, sizeof exe, "/proc/%d/exe", pid);
	n = readlink(exe, link, sizeof link - 1);
	if (pid <= 0 || n <= 0)
		return 0;
	link[n] = '\0';
	return strstr(link, "my-reader") ? pid : 0;
}

static void remember(int on)
{
	struct settings s;

	settings_load(&s, NULL);
	if (s.screen_reader != on) {
		s.screen_reader = on;
		settings_save(&s);
	}
}

/* SIGTERM, SIGINT (from the main loop, so it may use D-Bus) */
static gboolean quit(gpointer d)
{
	char path[256];

	(void)d;
	hush();
	if (was_enabled == 0)
		a11y_status("IsEnabled", 0);
	a11y_status("ScreenReaderEnabled", 0);
	pid_path(path, sizeof path);
	unlink(path);
	if (say_fifo[0])
		unlink(say_fifo);
	_exit(0);
	return G_SOURCE_REMOVE;
}

static void pick_voice(void)
{
	const char *v = getenv("MY_SPEAK_VOICE"), *lang = getenv("LANGUAGE");

	if (v && *v && strspn(v, "abcdefghijklmnopqrstuvwxyz-+0123456789") == strlen(v))
		snprintf(voice, sizeof voice, "%s", v);
	else if (lang && strlen(lang) >= 2 && g_ascii_isalpha(lang[0]) && g_ascii_isalpha(lang[1]))
		snprintf(voice, sizeof voice, "%c%c", g_ascii_tolower(lang[0]), g_ascii_tolower(lang[1]));
}

static int run(void)
{
	char path[256];
	FILE *f;
	GMainLoop *loop;
	GIOChannel *ch;
	int ev, err, major = 2, minor = 2;   /* (2.1+: raw events despite grabs) */

	if (!(dpy = XOpenDisplay(NULL))) {
		fprintf(stderr, "my-reader: no X display\n");
		return 1;
	}
	XSetErrorHandler(ignore_x_error);
	root = DefaultRootWindow(dpy);
	a_active = XInternAtom(dpy, "_NET_ACTIVE_WINDOW", False);
	a_name = XInternAtom(dpy, "_NET_WM_NAME", False);
	a_utf8 = XInternAtom(dpy, "UTF8_STRING", False);
	a_reader = XInternAtom(dpy, "_MY_READER_TEXT", False);
	a_pid = XInternAtom(dpy, "_NET_WM_PID", False);
	XSelectInput(dpy, root, PropertyChangeMask);
	/* (1.7.0) XInput 2, for the keys that stop "read all" */
	if (!XQueryExtension(dpy, "XInputExtension", &xi_opcode, &ev, &err) ||
	    XIQueryVersion(dpy, &major, &minor) != Success)
		xi_opcode = -1;

	pid_path(path, sizeof path);
	if ((f = fopen(path, "w"))) {
		fprintf(f, "%d\n", (int)getpid());
		fclose(f);
	}
	g_unix_signal_add(SIGTERM, quit, NULL);
	g_unix_signal_add(SIGINT, quit, NULL);
	signal(SIGCHLD, reap);
	pick_voice();

	/* (1.7.0) a screen reader runs: tell the programs that ask */
	was_enabled = a11y_status("IsEnabled", 1);
	a11y_status("ScreenReaderEnabled", 1);

	lines = g_ptr_array_new_with_free_func(free_line);
	line_of = g_hash_table_new_full(g_direct_hash, g_direct_equal, g_object_unref, NULL);
	if (atspi_init() < 0)
		fprintf(stderr, "my-reader: no accessibility bus: only window titles\n");
	atspi_event_listener_register(atspi_event_listener_new(on_focus, NULL, NULL),
	                              "object:state-changed:focused", NULL);
	atspi_event_listener_register(atspi_event_listener_new(on_selected, NULL, NULL),
	                              "object:state-changed:selected", NULL);
	atspi_event_listener_register(atspi_event_listener_new(on_insert, NULL, NULL),
	                              "object:text-changed:insert", NULL);
	atspi_event_listener_register(atspi_event_listener_new(on_load, NULL, NULL),
	                              "document:load-complete", NULL);
	atspi_event_listener_register(atspi_event_listener_new(on_changed, NULL, NULL),
	                              "object:children-changed", NULL);
	atspi_event_listener_register(atspi_event_listener_new(on_caret, NULL, NULL),
	                              "object:text-caret-moved", NULL);

	ch = g_io_channel_unix_new(ConnectionNumber(dpy));
	g_io_add_watch(ch, G_IO_IN, on_x, NULL);
	listen_terminals();
	say(_("Screen reader on"));
	active_window_changed();
	/* (after "Screen reader on" has been heard) */
	g_timeout_add_seconds(2, restart_browsers, NULL);
	loop = g_main_loop_new(NULL, FALSE);
	g_main_loop_run(loop);
	return 0;
}

int main(int argc, char **argv)
{
	const char *mode = argc > 1 ? argv[1] : "";
	pid_t pid = running();

	i18n_init();
	if (!strcmp(mode, "--stop") || (!strcmp(mode, "--toggle") && pid)) {
		if (pid) {
			kill(pid, SIGTERM);
			/* (1.7.0) until it has put org.a11y.Status back: a reader
			 * started right after it finds it as it was */
			for (int i = 0; i < 30 && kill(pid, 0) == 0; i++)
				usleep(100000);
		}
		remember(0);
		if (!strcmp(mode, "--toggle")) {
			pick_voice();
			say(_("Screen reader off"));
			if (speaker > 0)
				waitpid(speaker, NULL, 0);
		}
		return 0;
	}
	if (pid)
		return 0;                         /* runs already */
	if (!strcmp(mode, "--autostart")) {
		struct settings s;

		settings_load(&s, NULL);
		if (!s.screen_reader)
			return 0;
	} else if (!strcmp(mode, "--toggle")) {
		remember(1);
	} else if (mode[0]) {
		fprintf(stderr, "usage: my-reader [--toggle | --autostart | --stop]\n");
		return 2;
	}
	/* on its own, in the background */
	if (strcmp(mode, "") != 0 && fork() > 0)
		return 0;
	setsid();
	return run();
}
