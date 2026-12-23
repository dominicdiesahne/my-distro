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
 *     key changes in full-screen programs (panel/my-term.c). 1.15.0: the
 *     line a click hits, what a drag selects (term_click tells my-term);
 *     1.16.0: in xterm's scrollback, with its scroll bar, the right button
 *     (term_click and term_key tell my-term the buttons, the wheel,
 *     Shift+Page Up / Down and xterm's resources)
 *   - (1.6.0) in Chromium, the links and fields Tab goes to. 1.7.0: the
 *     page's text too, with the same keys as in a terminal, while Chromium
 *     is the active window (see "Web pages" below), and the title of a
 *     page that has loaded. 1.8.0: keys that jump to the next heading,
 *     link, form field, landmark or table and move through a table's
 *     cells ("Jumping through a page"). 1.9.0: also to the next list,
 *     image, heading of a level, and a list of the page's headings or
 *     links ("A list of the page's headings or links"). Turned on while
 *     Chromium is open, the reader starts Chromium again (with its tabs):
 *     only then does it show its pages to AT-SPI. 1.9.0: a Chromium in a
 *     sandbox too, which comes back in the same sandbox. 1.10.0: a focus
 *     mode of its own (Ctrl+Shift+Space, "Browse mode and focus mode"), and
 *     the list of headings or links is shown in a small window too
 *     (my-reader-list)
 *   - (1.10.0) other GTK programs in a my-run sandbox that were open before
 *     the reader are started again too (their sandbox lacked the
 *     accessibility bus), see "Programs that were open before the reader".
 *     1.16.0: also scripts given as code or by a relative path; one drawn
 *     with a toolkit that has nothing for a screen reader is named once
 *   - (1.11.0) the text around the caret as it moves in a text field, by
 *     the key that moved it (a character, word, line; what got selected),
 *     see "Reading text as the caret moves"; and focus mode comes also when
 *     a Chromium window comes to the front with a text field focused
 *     ("The focus in a window that comes to the front"). 1.12.0: also the
 *     line a click put the caret on, what a drag selected; 1.13.0: the
 *     line (or selection) the program itself moved the caret to; 1.14.0:
 *     the line of the match a Find bar selects in another text while the
 *     focus stays in its field ("The match a Find bar moves to")
 *   - (1.12.0) announcements (AT-SPI's object:announcement): alerts a
 *     program shows that aren't a window of their own, e.g. the Settings
 *     app's warning that the keyboard couldn't be reserved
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
#include <X11/Xresource.h>
#include <X11/Xutil.h>
#include <X11/extensions/XInput2.h>
#include <X11/keysym.h>
#include <atspi/atspi.h>
#include <dbus/dbus.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <glib-unix.h>
#include <glib.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "settings.h"
#include "i18n.h"
#include "my-reader-caret.h"

static Display *dpy;
static Window root;
static Atom a_active, a_name, a_utf8, a_reader, a_pid, a_clients;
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
 * to Chromium (they select text there; 1.10.0: in focus mode, see "Browse
 * mode and focus mode"). The list is made again when the
 * page changed. (1.8.0: and keys that jump through the page, see "Jumping
 * through a page" below; a heading's line says its level. 1.9.0: more of
 * them, and a list of the headings or links.) */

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
static int ui_text;                  /* the focus is in a text field of Chromium's own
                                      * (the address bar), not in a page */
static int focus_mode;               /* (1.10.0) focus mode: the keys are the page's */
static int focus_auto;               /* it came by itself (a text field got the focus) */
static int line_fresh;               /* (1.8.0) the page is new: nothing read yet,
                                      * jumping starts before its first line */

/* (1.8.0) What the jump keys go to, in the order of the page: headings,
 * links, form fields, landmarks, tables (see "Jumping through a page");
 * (1.9.0) lists and images */
enum { NAV_HEADING, NAV_LINK, NAV_FIELD, NAV_LANDMARK, NAV_TABLE, NAV_LIST, NAV_IMAGE, NAV_KINDS };

struct item {
	int kind;
	int line;                       /* the line it is in (or the next one) */
	AtspiAccessible *at;
	int level;                      /* (1.9.0) a heading's level, or 0 */
};

static GArray *items;                /* of struct item */
static GHashTable *item_of;          /* those objects -> their item + 1 */
static int item_at = -1;             /* the item jumped to last, */
static int item_line = -1;           /* the reading line then (it counts while that is) */

#define LINE(i) ((struct line *)g_ptr_array_index(lines, (i)))
#define ITEM(i) (&g_array_index(items, struct item, (i)))

static void clear_item(gpointer p)
{
	g_object_unref(((struct item *)p)->at);
}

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

/* (1.8.0) ARIA landmarks: Chromium names them in the attribute
 * "xml-roles" (and gives most the role LANDMARK); what is said for them */
static const char *const landmarks[][2] = {
	{ "banner", N_("banner") }, { "complementary", N_("complementary") },
	{ "contentinfo", N_("content information") }, { "main", N_("main") },
	{ "navigation", N_("navigation") }, { "region", N_("region") },
	{ "search", N_("search") }, { "form", N_("form") },
};
#define LM_REGION 5
#define LM_FORM   7

/* The landmark in the attributes ATTRS (the first word of "xml-roles"), or -1 */
static int landmark_of(GHashTable *attrs)
{
	const char *x = attrs ? g_hash_table_lookup(attrs, "xml-roles") : NULL;
	size_t n;

	if (!x)
		return -1;
	n = strcspn(x, " ");
	for (size_t i = 0; i < G_N_ELEMENTS(landmarks); i++)
		if (strlen(landmarks[i][0]) == n && !strncmp(x, landmarks[i][0], n))
			return (int)i;
	return -1;
}

/* Does A start a line of its own? Chromium says how the page shows it
 * (the "display" attribute: block, inline, ...); without that, its role.
 * (1.8.0) *XROLE: the landmark its attributes name, or -1 (they are looked
 * at here anyway) */
static int is_block(AtspiAccessible *a, AtspiRole r, int *xrole)
{
	GHashTable *attrs;
	const char *display;
	int block = -1;

	*xrole = -1;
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
	case ATSPI_ROLE_COLUMN_HEADER:
	case ATSPI_ROLE_ROW_HEADER:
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
		*xrole = landmark_of(attrs);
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

/* (1.8.0) A heading's level (Chromium's attribute "level", or the tag h1
 * to h6), or 0 */
static int heading_level(AtspiAccessible *a)
{
	GHashTable *attrs = atspi_accessible_get_attributes(a, NULL);
	const char *v;
	int level = 0;

	if (attrs) {
		if ((v = g_hash_table_lookup(attrs, "level")))
			level = atoi(v);
		else if ((v = g_hash_table_lookup(attrs, "tag")) && (v[0] == 'h' || v[0] == 'H') &&
		         v[1] >= '1' && v[1] <= '6' && !v[2])
			level = v[1] - '0';
		g_hash_table_unref(attrs);
	}
	return level > 0 && level < 10 ? level : 0;
}

/* "Prices, heading, level 2" (1.8.0: with the level) */
static char *heading_text(const char *text, AtspiAccessible *h)
{
	char *rname = atspi_accessible_get_localized_role_name(h, NULL);
	int level = heading_level(h);
	GString *s = g_string_new(text);

	if (rname && *rname)
		g_string_append_printf(s, "%s%s", s->len ? ", " : "", rname);
	if (level) {
		char *lv = g_strdup_printf(_("level %d"), level);

		g_string_append_printf(s, "%s%s", s->len ? ", " : "", lv);
		g_free(lv);
	}
	g_free(rname);
	return g_string_free(s, FALSE);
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
	/* "Prices, heading, level 2" */
	if (atspi_accessible_get_role(at, NULL) == ATSPI_ROLE_HEADING) {
		char *h = heading_text(t, at);

		g_free(t);
		t = h;
	}
	{
		struct line *l = g_new(struct line, 1);

		l->text = t;
		l->at = g_object_ref(at);
		g_ptr_array_add(lines, l);
	}
}

/* (1.8.0) Is table A only there to lay the page out (Chromium guesses so:
 * "layout-guess")? Those are no tables for the reader. */
static int is_layout_table(AtspiAccessible *a)
{
	GHashTable *attrs = atspi_accessible_get_attributes(a, NULL);
	const char *v;
	int r = 0;

	if (attrs) {
		r = (v = g_hash_table_lookup(attrs, "layout-guess")) && !strcmp(v, "true");
		g_hash_table_unref(attrs);
	}
	return r;
}

static int has_name(AtspiAccessible *a)
{
	char *name = atspi_accessible_get_name(a, NULL);
	int r = name && name[strspn(name, " \t\r\n")];

	g_free(name);
	return r;
}

/* (1.8.0) What A is for the jump keys (NAV_...), or -1; XROLE: the landmark
 * its attributes name (is_block). Regions and forms are landmarks only with
 * a name, as in ARIA. (1.9.0: lists, ul, ol and role="list", and images;
 * an image with alt="" is not on Chromium's AT-SPI tree at all.) */
static int item_kind(AtspiAccessible *a, AtspiRole r, int xrole)
{
	switch (r) {
	case ATSPI_ROLE_HEADING:
		return NAV_HEADING;
	case ATSPI_ROLE_LINK:
		return NAV_LINK;
	case ATSPI_ROLE_TABLE:
		return is_layout_table(a) ? -1 : NAV_TABLE;
	case ATSPI_ROLE_LIST:
		return NAV_LIST;
	case ATSPI_ROLE_IMAGE:
		return NAV_IMAGE;
	default:
		break;
	}
	if (is_control(r))
		return NAV_FIELD;
	if (r == ATSPI_ROLE_FORM && xrole < 0)
		xrole = LM_FORM;
	if (xrole == LM_REGION || xrole == LM_FORM)
		return has_name(a) ? NAV_LANDMARK : -1;
	if (xrole >= 0 || r == ATSPI_ROLE_LANDMARK)
		return NAV_LANDMARK;
	return -1;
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
	int blk, xrole;

	if (!a || depth > 60 || ++nodes > MAX_NODES || lines->len >= MAX_LINES)
		return;
	role = atspi_accessible_get_role(a, NULL);
	blk = is_block(a, role, &xrole);
	if (blk) {
		flush(cur, block);
		block = a;
	}
	if (!g_hash_table_contains(line_of, a)) {
		int kind = item_kind(a, role, xrole);

		g_hash_table_insert(line_of, g_object_ref(a), GINT_TO_POINTER(lines->len + 1));
		if (kind >= 0) {
			struct item it = { kind, (int)lines->len, g_object_ref(a),
			                   kind == NAV_HEADING ? heading_level(a) : 0 };

			g_array_append_val(items, it);
			g_hash_table_insert(item_of, g_object_ref(a), GINT_TO_POINTER(items->len));
		}
	}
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
static AtspiAccessible *tab_table;   /* (1.8.0) the table cell moved to last, see table_move */

static void make_lines(AtspiAccessible *doc)
{
	AtspiAccessible *keep = NULL, *keep_item = NULL;
	GString *cur = g_string_new(NULL);
	int i;

	if (doc == lines_doc && line_at < (int)lines->len)
		keep = g_object_ref(LINE(line_at)->at);
	if (doc == lines_doc && item_at >= 0 && item_at < (int)items->len && item_line == line_at)
		keep_item = g_object_ref(ITEM(item_at)->at);
	if (doc != lines_doc) {
		set_object(&lines_doc, doc);
		line_at = 0;
		line_fresh = 1;
		set_object(&tab_table, NULL);
	}
	g_ptr_array_set_size(lines, 0);
	g_hash_table_remove_all(line_of);
	g_array_set_size(items, 0);
	g_hash_table_remove_all(item_of);
	item_at = -1;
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
	/* (an item with no text of its own: the line after it; none at the end) */
	for (guint k = 0; k < items->len; k++)
		if (ITEM(k)->line >= (int)lines->len)
			ITEM(k)->line = lines->len ? (int)lines->len - 1 : 0;
	if (keep_item) {
		gpointer v = g_hash_table_lookup(item_of, keep_item);

		item_at = v ? GPOINTER_TO_INT(v) - 1 : -1;
		item_line = line_at;
		g_object_unref(keep_item);
	}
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

/* The PID that process PID has in its own PID namespace (a sandbox's): the
 * last number of NSpid in /proc/PID/status; 0: it has none of its own */
static int inner_pid(guint pid)
{
	char path[64], *status = NULL, *p;
	int r = 0;

	snprintf(path, sizeof path, "/proc/%u/status", pid);
	if (g_file_get_contents(path, &status, NULL, NULL) && (p = strstr(status, "\nNSpid:"))) {
		char *end = strchr(p + 1, '\n'), **w;
		int n = 0, last = 0;

		if (end)
			*end = '\0';
		w = g_strsplit_set(p + strlen("\nNSpid:"), " \t", -1);
		for (int i = 0; w[i]; i++)
			if (*w[i]) {
				last = atoi(w[i]);
				n++;
			}
		g_strfreev(w);
		r = n > 1 ? last : 0;
	}
	g_free(status);
	return r;
}

static pid_t parent_of(pid_t pid);
static char *program_name(pid_t pid);

/* (1.19.0) A program in a sandbox of my-run's or my-sandbox's reaches the
 * accessibility bus through a filter (xdg-dbus-proxy, a11y-start), so the bus
 * names the filter's PID. The filter is a child of the sandbox's bubblewrap:
 * its PID, or 0 if PID is no such filter */
static pid_t filter_box(pid_t pid)
{
	char *name = program_name(pid);
	pid_t box = 0;

	if (name && !strcmp(name, "xdg-dbus-proxy")) {
		g_free(name);
		box = parent_of(pid);
		name = box > 1 ? program_name(box) : NULL;
		if (!name || strcmp(name, "bwrap"))
			box = 0;
	}
	g_free(name);
	return box;
}

/* (1.19.0) Is process PID below BOX (in the sandbox of that bubblewrap)? */
static int in_box(pid_t pid, pid_t box)
{
	for (int depth = 0; depth < 24 && pid > 1; depth++)
		if ((pid = parent_of(pid)) == box)
			return 1;
	return 0;
}

/* (1.19.0) Has the sandbox of bubblewrap BOX a process with the PID INNER in
 * there? */
static int box_has(pid_t box, int inner)
{
	DIR *d = opendir("/proc");
	struct dirent *de;
	int r = 0;

	while (d && !r && (de = readdir(d))) {
		int pid = atoi(de->d_name);

		r = pid > 0 && inner_pid((guint)pid) == inner && in_box(pid, box);
	}
	if (d)
		closedir(d);
	return r;
}

/* (1.9.0) Is the program AT-SPI says is PID (the bus knows the PID as the
 * system sees it) the active window's? A program in a sandbox (bubblewrap
 * gives it a PID namespace of its own) names its window with its PID in
 * there (inner_pid). (1.19.0) PID may be a sandbox's filter: then a program
 * in that sandbox has the window's PID in there (looked for once for each
 * filter and active window: this is asked for every key in a text) */
static int is_active_program(guint pid)
{
	static struct { guint pid; pid_t active; Window win; int yes; } known[8];
	static unsigned int next;
	pid_t box;

	if (active_pid <= 0 || pid == 0 || pid == (guint)-1)
		return 0;
	if (pid == (guint)active_pid)
		return 1;
	for (size_t i = 0; i < G_N_ELEMENTS(known); i++)
		if (known[i].pid == pid && known[i].active == active_pid && known[i].win == last_active)
			return known[i].yes;
	if ((box = filter_box((pid_t)pid))) {
		int yes = box_has(box, (int)active_pid);
		unsigned int i = next++ % G_N_ELEMENTS(known);

		known[i].pid = pid;
		known[i].active = active_pid;
		known[i].win = last_active;
		known[i].yes = yes;
		return yes;
	}
	return inner_pid(pid) == (int)active_pid;
}

/* The active window on AT-SPI: its program's "frame" named like the window
 * (or else one that is active), or NULL. (1.9.0: two programs in sandboxes
 * may have the same PID in theirs: the one with a window of that name
 * wins.) (1.11.0: out of find_doc, for the focus in a window that comes to
 * the front.) */
static AtspiAccessible *active_frame(void)
{
	AtspiAccessible *desk = atspi_get_desktop(0), *frame = NULL;
	int n, named = 0;

	if (!desk)
		return NULL;
	n = atspi_accessible_get_child_count(desk, NULL);
	for (int i = 0; i < n && !named; i++) {
		AtspiAccessible *app = atspi_accessible_get_child_at_index(desk, i, NULL);
		int m;

		if (!app)
			continue;
		if (!is_active_program(atspi_accessible_get_process_id(app, NULL))) {
			g_object_unref(app);
			continue;
		}
		m = atspi_accessible_get_child_count(app, NULL);
		for (int j = 0; j < m && !named; j++) {
			AtspiAccessible *c = atspi_accessible_get_child_at_index(app, j, NULL);
			char *name = c ? atspi_accessible_get_name(c, NULL) : NULL;

			if (c && name && active_title && !strcmp(name, active_title)) {
				set_object(&frame, c);
				named = 1;
			} else if (c && !frame && has_state(c, ATSPI_STATE_ACTIVE)) {
				set_object(&frame, c);
			}
			g_free(name);
			if (c)
				g_object_unref(c);
		}
		g_object_unref(app);
	}
	g_object_unref(desk);
	return frame;
}

/* The page that the active window shows: Chromium's window (a "frame"
 * named like the window) has it a few levels down, the one that is showing
 * (the other tabs' pages aren't) */
static AtspiAccessible *find_doc(void)
{
	AtspiAccessible *frame = active_frame(), *found = NULL;
	GQueue todo = G_QUEUE_INIT;
	int n, looked = 0;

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
	if (last_doc && is_active_program(atspi_accessible_get_process_id(last_doc, NULL)) &&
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
		gpointer it = g_hash_table_lookup(item_of, moved_to);

		/* (1.8.0) a link or field that got the focus is where jumping
		 * goes on from; the caret moving in the reading line keeps the
		 * item jumped to */
		if (i >= 0 && i != line_at) {
			line_at = i;
			line_fresh = 0;
			item_at = -1;
		}
		if (it) {
			item_at = GPOINTER_TO_INT(it) - 1;
			item_line = line_at;
			line_fresh = 0;
		}
		set_object(&moved_to, NULL);
	}
	return lines->len > 0;
}

/* "Read all": the lines one after the other, from the reading line on,
 * until the page ends or a key is pressed. Keys: XInput 2's raw key
 * events, which come for every key without taking it from the program.
 * (1.11.0: they are on all the time: the key that moved a text's caret
 * says what is read, see "Reading text as the caret moves".) */
static int sayall_on;
static guint sayall_timer;
static Time sayall_since;            /* the key that started it */
static int xi_opcode = -1;

/* (1.12.0) also the mouse buttons: a click that moves a text's caret reads
 * the line there */
static void raw_keys(int on)
{
	unsigned char bits[XIMaskLen(XI_LASTEVENT)] = { 0 };
	XIEventMask m;

	if (xi_opcode < 0 || !dpy)
		return;
	if (on) {
		XISetMask(bits, XI_RawKeyPress);
		XISetMask(bits, XI_RawKeyRelease);
		XISetMask(bits, XI_RawButtonPress);
		XISetMask(bits, XI_RawButtonRelease);
	}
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

/* --- Jumping through a page (1.8.0) ---------------------------------------------------- */

/* While Chromium is the active window, besides the reading keys:
 *
 *   Ctrl+Shift+H / L / F      the next heading (and its level) / link / form
 *                             field (text field, button, check box, list...)
 *   Ctrl+Shift+S              the next landmark ("section": navigation, main,
 *                             banner, a named region...)
 *   Ctrl+Shift+X              the next table: its size, caption, first cell
 *   the same with Alt too     the previous one (Ctrl+Alt+Shift+H ...)
 *   Ctrl+Alt+Shift+arrows     in a table, the cell left / right / above /
 *                             below: its text, with the column's header when
 *                             the column changes and the row's when the row does
 *
 * "No next heading" and so on at the end; the reading line stays then. A
 * jump moves the reading line there (Ctrl+Shift+Down goes on from it); a
 * link or field gets the keyboard focus too (Enter follows the link). The
 * reading line coming into a table (any key) says the table's size first.
 *
 * The keys: Ctrl+Shift plus a letter, like the reading keys; Alt added goes
 * back (Shift already being taken). Chromium's own Ctrl+Shift keys are T,
 * N, W, Q, B, I, J, O, M, A, R, C, D, G (find the previous match), P, V, Z,
 * Delete, Tab, Page Up/Down; H, L, F, S and X are free, also with a German
 * keyboard (Y and Z swap places there). Openbox has Ctrl+Alt+arrows and
 * Shift+Alt+arrows (the desktops), not Ctrl+Alt+Shift+arrows. The letters
 * are taken also while a text field has the focus (a field jumped to gets
 * it; Ctrl+Shift+F must go on from there), the arrows only outside text
 * fields, like the reading keys (they select text in one).
 *
 * The page's objects that the keys go to are noted while its lines are made
 * (flat: items, in the order of the page, each with its line). The item
 * jumped to last (or a link or field that got the focus) counts while the
 * reading line is still where that put it: the next one is after it. Else
 * jumping starts at the reading line, which was read: the
 * next heading, landmark or table is in a line below it; a link or field in
 * the reading line itself can be the next one (it wasn't jumped to).
 *
 * 1.9.0, the same way:
 *
 *   Ctrl+Shift+K              the next list: "List, 3 items" and its first line
 *   Ctrl+Shift+E              the next image: its name (alt text) and "image"
 *   Ctrl+Shift+1 ... 6        the next heading of that level
 *   the same with Alt too     the previous one
 *   Ctrl+Shift+F7             a list of the page's headings or links, see
 *                             "A list of the page's headings or links"
 *
 * The letters left over: Chromium has G (graphics) and I (image), the
 * reader L (link), and U is GTK's and IBus' Unicode input (Ctrl+Shift+U
 * and the code) in text fields; Y is where Z is on a German keyboard. K
 * and E are free in Chromium 156 and in Openbox, K for lists, E for images.
 * Chromium has no Ctrl+Shift+digit (Ctrl+1...9 are its tabs, without
 * Shift), Openbox none with digits; with a German keyboard Shift+1 is "!",
 * but the key is still the 1 (the grab is by key). Ctrl+Shift+F7 is like
 * NVDA's elements list (NVDA+F7); Chromium has only F7 (caret browsing),
 * Ctrl+Alt+F7 is the X server's console switch, so no Alt there. */
static const char *const no_item[NAV_KINDS][2] = {
	{ N_("No previous heading"), N_("No next heading") },
	{ N_("No previous link"), N_("No next link") },
	{ N_("No previous form field"), N_("No next form field") },
	{ N_("No previous landmark"), N_("No next landmark") },
	{ N_("No previous table"), N_("No next table") },
	{ N_("No previous list"), N_("No next list") },
	{ N_("No previous image"), N_("No next image") },
};
/* (1.9.0) for the headings of one level */
static const char *const no_level[2] = {
	N_("No previous heading at level %d"), N_("No next heading at level %d")
};

static AtspiAccessible *jumped_to;   /* the link or field given the focus by a jump */
static gint64 jumped_when;

static AtspiAccessible *tab_cell;    /* the table cell moved to last: in tab_table, */
static int tab_row, tab_col, tab_line = -1;   /* there (in the cells it spans), reading line */

/* Is A (or a parent of it, a few levels up) BOX? */
static int inside(AtspiAccessible *a, AtspiAccessible *box)
{
	AtspiAccessible *p = a ? g_object_ref(a) : NULL;
	int r = 0;

	for (int depth = 0; p && depth < 12; depth++) {
		AtspiAccessible *up;

		if (p == box) {
			r = 1;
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
	return r;
}

/* The first line in A (a table cell), or -1 (it has no text) */
static int first_line_in(AtspiAccessible *a)
{
	gpointer v = a ? g_hash_table_lookup(line_of, a) : NULL;
	int i = v ? GPOINTER_TO_INT(v) - 1 : -1;

	return i >= 0 && i < (int)lines->len && inside(LINE(i)->at, a) ? i : -1;
}

/* The text of the lines in A (a table cell, a caption), else its name;
 * NULL: none */
static char *text_in(AtspiAccessible *a)
{
	GString *s = g_string_new(NULL);
	int i = first_line_in(a);

	for (int n = 0; i >= 0 && i < (int)lines->len && n < 10 && inside(LINE(i)->at, a); i++, n++)
		g_string_append_printf(s, "%s%s", s->len ? " " : "", LINE(i)->text);
	if (!s->len && a) {
		char *name = atspi_accessible_get_name(a, NULL);
		char *sq = name ? squeeze(name) : NULL;

		if (sq)
			g_string_append(s, sq);
		g_free(sq);
		g_free(name);
	}
	if (!s->len) {
		g_string_free(s, TRUE);
		return NULL;
	}
	return g_string_free(s, FALSE);
}

static int is_cell(AtspiRole r)
{
	return r == ATSPI_ROLE_TABLE_CELL || r == ATSPI_ROLE_TABLE_COLUMN_HEADER ||
	       r == ATSPI_ROLE_TABLE_ROW_HEADER || r == ATSPI_ROLE_COLUMN_HEADER ||
	       r == ATSPI_ROLE_ROW_HEADER;
}

/* The table line I is in (not one for the layout), or NULL; *CELL (if not
 * NULL): its cell there, or NULL */
static AtspiAccessible *table_at_line(int i, AtspiAccessible **cell)
{
	AtspiAccessible *p, *table = NULL, *c = NULL;

	if (cell)
		*cell = NULL;
	if (i < 0 || i >= (int)lines->len)
		return NULL;
	p = g_object_ref(LINE(i)->at);
	for (int depth = 0; p && depth < 12 && p != lines_doc; depth++) {
		AtspiRole r = atspi_accessible_get_role(p, NULL);
		AtspiAccessible *up;

		if (!c && is_cell(r))
			c = g_object_ref(p);
		if (r == ATSPI_ROLE_TABLE) {
			if (!is_layout_table(p))
				table = g_object_ref(p);
			break;
		}
		up = atspi_accessible_get_parent(p, NULL);
		g_object_unref(p);
		p = up;
	}
	if (p)
		g_object_unref(p);
	if (cell && table)
		*cell = c;
	else if (c)
		g_object_unref(c);
	return table;
}

/* "Table, 3 rows, 2 columns, Prices" */
static char *table_intro(AtspiAccessible *table)
{
	AtspiTable *t = atspi_accessible_get_table_iface(table);
	int rows = t ? atspi_table_get_n_rows(t, NULL) : 0, cols = t ? atspi_table_get_n_columns(t, NULL) : 0;
	AtspiAccessible *cap = t ? atspi_table_get_caption(t, NULL) : NULL;
	char *caption = cap ? text_in(cap) : NULL, *rs, *cs, *r;

	rows = MAX(rows, 0);
	cols = MAX(cols, 0);
	if (!caption) {
		char *name = atspi_accessible_get_name(table, NULL);

		if (name && *name)
			caption = squeeze(name);
		g_free(name);
	}
	rs = g_strdup_printf(ngettext("%d row", "%d rows", rows), rows);
	cs = g_strdup_printf(ngettext("%d column", "%d columns", cols), cols);
	r = g_strdup_printf(_("Table, %s, %s"), rs, cs);
	if (caption && *caption) {
		char *rc = g_strdup_printf("%s, %s", r, caption);

		g_free(r);
		r = rc;
	}
	g_free(rs);
	g_free(cs);
	g_free(caption);
	if (cap)
		g_object_unref(cap);
	if (t)
		g_object_unref(t);
	return r;
}

/* The reading line went from line OLD to line_at: "Table, ... rows, ..."
 * before TEXT if it came into a table; said */
static void say_moved(int old, const char *text)
{
	AtspiAccessible *now = old != line_at ? table_at_line(line_at, NULL) : NULL;
	AtspiAccessible *before = now ? table_at_line(old, NULL) : NULL;

	if (now && now != before) {
		char *intro = table_intro(now), *s = g_strdup_printf("%s. %s", intro, text);

		say(s);
		g_free(s);
		g_free(intro);
	} else {
		say(text);
	}
	if (now)
		g_object_unref(now);
	if (before)
		g_object_unref(before);
}

/* Where CELL is in table T (its first row and column), 1 if found */
static int cell_position(AtspiTable *t, AtspiAccessible *cell, int *row, int *col)
{
	AtspiTableCell *tc = atspi_accessible_get_table_cell(cell);
	int rows, cols;

	if (tc) {
		gint r = -1, c = -1;
		AtspiAccessible *check;

		atspi_table_cell_get_position(tc, &r, &c, NULL);
		g_object_unref(tc);
		/* (older libatspi got the position wrong: checked) */
		if (r >= 0 && c >= 0 && (check = atspi_table_get_accessible_at(t, r, c, NULL))) {
			int same = check == cell;

			g_object_unref(check);
			if (same) {
				*row = r;
				*col = c;
				return 1;
			}
		}
	}
	/* else look at each cell (row by row: the first place of one that
	 * spans several) */
	rows = atspi_table_get_n_rows(t, NULL);
	cols = atspi_table_get_n_columns(t, NULL);
	if (rows <= 0 || cols <= 0 || rows * cols > 4000)
		return 0;
	for (int r = 0; r < rows; r++)
		for (int c = 0; c < cols; c++) {
			AtspiAccessible *a = atspi_table_get_accessible_at(t, r, c, NULL);
			int same = a == cell;

			if (a)
				g_object_unref(a);
			if (same) {
				*row = r;
				*col = c;
				return 1;
			}
		}
	return 0;
}

static void set_table_cell(AtspiAccessible *table, AtspiAccessible *cell, int row, int col)
{
	int i = first_line_in(cell);

	if (i >= 0)
		line_at = i;              /* (an empty cell has no line: it stays) */
	set_object(&tab_table, table);
	set_object(&tab_cell, cell);
	tab_row = row;
	tab_col = col;
	tab_line = line_at;
	line_fresh = 0;
}

static void table_jump(AtspiAccessible *table);

/* Ctrl+Alt+Shift+arrows: to the cell DR rows down, DC columns right (one
 * of them is 0) */
static void table_move(int dr, int dc)
{
	AtspiAccessible *table, *cell = NULL, *next = NULL, *h;
	AtspiTable *t = NULL;
	int r, c, r0, c0, rows, cols, nr, nc;
	const char *edge = NULL;
	char *txt;
	GString *s;

	if (tab_table && tab_cell && line_at == tab_line) {
		/* (where the last move went: a cell spanning several rows or
		 * columns, an empty cell, which has no line) */
		table = g_object_ref(tab_table);
		cell = g_object_ref(tab_cell);
		r = tab_row;
		c = tab_col;
	} else {
		table = table_at_line(line_at, &cell);
		r = c = -1;
	}
	if (table)
		t = atspi_accessible_get_table_iface(table);
	if (t && !cell) {
		table_jump(table);        /* (in its caption: to its first cell) */
		goto out;
	}
	if (!t || !cell_position(t, cell, &r0, &c0)) {
		say(_("Not in a table"));
		goto out;
	}
	if (r < r0 || c < c0) {
		r = r0;
		c = c0;
	}
	rows = atspi_table_get_n_rows(t, NULL);
	cols = atspi_table_get_n_columns(t, NULL);
	nr = r;
	nc = c;
	if (dc > 0 && (nc = c0 + MAX(1, atspi_table_get_column_extent_at(t, r0, c0, NULL))) >= cols)
		edge = _("End of row");
	else if (dc < 0 && (nc = c0 - 1) < 0)
		edge = _("Beginning of row");
	else if (dr > 0 && (nr = r0 + MAX(1, atspi_table_get_row_extent_at(t, r0, c0, NULL))) >= rows)
		edge = _("Bottom of column");
	else if (dr < 0 && (nr = r0 - 1) < 0)
		edge = _("Top of column");
	if (edge) {
		say(edge);
		goto out;
	}
	next = atspi_table_get_accessible_at(t, nr, nc, NULL);
	s = g_string_new(NULL);
	/* the headers (not when it is the header itself) */
	for (int k = 0; k < 2; k++) {
		if (k == 0 ? nr == r : nc == c)
			continue;
		h = k == 0 ? atspi_table_get_row_header(t, nr, NULL) : atspi_table_get_column_header(t, nc, NULL);
		if (!h)
			continue;
		if (h != next && (txt = text_in(h))) {
			g_string_append_printf(s, "%s%s", s->len ? ", " : "", txt);
			g_free(txt);
		}
		g_object_unref(h);
	}
	txt = next ? text_in(next) : NULL;
	g_string_append_printf(s, "%s%s", s->len ? ", " : "", txt ? txt : _("blank"));
	g_free(txt);
	item_at = -1;
	if (next)
		set_table_cell(table, next, nr, nc);
	say(s->str);
	g_string_free(s, TRUE);
out:
	if (next)
		g_object_unref(next);
	if (t)
		g_object_unref(t);
	if (cell)
		g_object_unref(cell);
	if (table)
		g_object_unref(table);
}

/* A table jumped to: its size and caption, and its first cell, where the
 * reading line goes */
static void table_jump(AtspiAccessible *table)
{
	AtspiTable *t = atspi_accessible_get_table_iface(table);
	AtspiAccessible *first = t ? atspi_table_get_accessible_at(t, 0, 0, NULL) : NULL;
	char *intro = table_intro(table), *txt, *s;

	if (first) {
		set_table_cell(table, first, 0, 0);
		txt = text_in(first);
	} else {
		txt = g_strdup(LINE(line_at)->text);
	}
	s = g_strdup_printf("%s. %s", intro, txt ? txt : _("blank"));
	say(s);
	g_free(s);
	g_free(txt);
	g_free(intro);
	if (first)
		g_object_unref(first);
	if (t)
		g_object_unref(t);
}

/* "Site, navigation landmark" */
static char *landmark_text(AtspiAccessible *a)
{
	GHashTable *attrs = atspi_accessible_get_attributes(a, NULL);
	int x = landmark_of(attrs);
	char *name = atspi_accessible_get_name(a, NULL), *what, *r;

	if (attrs)
		g_hash_table_unref(attrs);
	if (x < 0 && atspi_accessible_get_role(a, NULL) == ATSPI_ROLE_FORM)
		x = LM_FORM;
	if (x >= 0)
		what = g_strdup_printf(_("%s landmark"), _(landmarks[x][1]));
	else
		what = atspi_accessible_get_localized_role_name(a, NULL);
	r = name && *name ? g_strdup_printf("%s, %s", name, what ? what : "") : g_strdup(what ? what : "");
	g_free(name);
	g_free(what);
	return r;
}

/* A link's text without the U+FFFC of what is in it (a picture without a
 * name: nothing) */
static char *link_text(AtspiAccessible *a)
{
	AtspiText *t = atspi_accessible_get_text_iface(a);
	char *txt = t ? atspi_text_get_text(t, 0, 500, NULL) : NULL, *r;
	GString *s = g_string_new(NULL);

	for (const char *p = txt ? txt : ""; *p; p = g_utf8_next_char(p))
		if (g_utf8_get_char(p) != 0xfffc)
			g_string_append_unichar(s, g_utf8_get_char(p));
	r = squeeze(s->str);
	g_string_free(s, TRUE);
	g_free(txt);
	if (t)
		g_object_unref(t);
	return r;
}

/* What is said for item IT jumped to */
static char *item_text(struct item *it)
{
	switch (it->kind) {
	case NAV_HEADING:
		if (LINE(it->line)->at == it->at)
			return g_strdup(LINE(it->line)->text);   /* "Prices, heading, level 2" */
		return heading_text("", it->at);
	case NAV_LINK: {
		char *name = atspi_accessible_get_name(it->at, NULL);
		char *rname = atspi_accessible_get_localized_role_name(it->at, NULL), *r;

		if (!name || !name[strspn(name, " \t\r\n")]) {
			g_free(name);
			name = link_text(it->at);
		}
		r = g_strdup_printf("%s%s%s", name ? name : "", name && *name ? ", " : "", rname ? rname : "");
		g_free(name);
		g_free(rname);
		return r;
	}
	case NAV_LANDMARK: {
		char *what = landmark_text(it->at);
		char *r = g_strdup_printf("%s. %s", what, LINE(it->line)->text);

		g_free(what);
		return r;
	}
	case NAV_LIST: {                  /* (1.9.0) "List, 3 items. Apple" */
		int n = atspi_accessible_get_child_count(it->at, NULL), items_in = 0;
		char *count, *what, *r;

		for (int i = 0; i < n && i < 1000; i++) {
			AtspiAccessible *c = atspi_accessible_get_child_at_index(it->at, i, NULL);

			if (c && atspi_accessible_get_role(c, NULL) == ATSPI_ROLE_LIST_ITEM)
				items_in++;
			if (c)
				g_object_unref(c);
		}
		count = g_strdup_printf(ngettext("%d item", "%d items", items_in), items_in);
		what = g_strdup_printf(_("List, %s"), count);
		r = g_strdup_printf("%s. %s", what, LINE(it->line)->text);
		g_free(count);
		g_free(what);
		return r;
	}
	case NAV_IMAGE: {                 /* (1.9.0) "Red square, image" */
		char *name = atspi_accessible_get_name(it->at, NULL);
		char *rname = atspi_accessible_get_localized_role_name(it->at, NULL);
		char *sq = name ? squeeze(name) : g_strdup(""), *r;

		r = g_strdup_printf("%s%s%s", sq, *sq ? ", " : "", rname && *rname ? rname : _("image"));
		g_free(sq);
		g_free(name);
		g_free(rname);
		return r;
	}
	default: {                        /* a field: "Name, entry, Anna" */
		GString *s = describe_text(it->at);

		return g_string_free(s, FALSE);
	}
	}
}

/* Gives A (a link, a field) the keyboard focus, if it can have it */
static void focus_item(AtspiAccessible *a)
{
	AtspiComponent *c;

	if (!has_state(a, ATSPI_STATE_FOCUSABLE) || has_state(a, ATSPI_STATE_FOCUSED) ||
	    !(c = atspi_accessible_get_component_iface(a)))
		return;
	/* (what it is was said: on_focus doesn't say it again) */
	set_object(&jumped_to, a);
	jumped_when = g_get_monotonic_time();
	atspi_component_grab_focus(c, NULL);
	g_object_unref(c);
}

/* To item FOUND: the reading line goes there, it is said, a link or field
 * gets the focus (1.9.0: also from the list of headings or links) */
static void go_item(int found)
{
	struct item *it = ITEM(found);
	int old = line_at;
	char *text;

	item_at = found;
	line_at = item_line = it->line;
	line_fresh = 0;
	if (it->kind == NAV_TABLE) {
		table_jump(it->at);       /* (the reading line: its first cell) */
		item_line = line_at;
		return;
	}
	text = item_text(it);
	say_moved(old, text);
	g_free(text);
	if (it->kind == NAV_LINK || it->kind == NAV_FIELD)
		focus_item(it->at);
}

/* To the next (DIR 1) or previous (-1) item of kind KIND; (1.9.0) LEVEL: a
 * heading of that level only (0: any) */
static void jump(int kind, int dir, int level)
{
	int n = (int)items->len, cur = -1, found = -1;
	int at = line_fresh ? -1 : line_at;     /* (a new page: before its first line) */
	int inline_kind = kind == NAV_LINK || kind == NAV_FIELD || kind == NAV_IMAGE;

	if (!line_fresh && item_at >= 0 && item_at < n && item_line == line_at)
		cur = item_at;
	if (dir > 0) {
		for (int i = cur >= 0 ? cur + 1 : 0; i < n && found < 0; i++)
			if (ITEM(i)->kind == kind && (!level || ITEM(i)->level == level) &&
			    (cur >= 0 || ITEM(i)->line > at || (ITEM(i)->line == at && inline_kind)))
				found = i;
	} else {
		for (int i = cur >= 0 ? cur - 1 : n - 1; i >= 0 && found < 0; i--)
			if (ITEM(i)->kind == kind && (!level || ITEM(i)->level == level) &&
			    (cur >= 0 || ITEM(i)->line < at))
				found = i;
	}
	if (found < 0) {
		if (level) {
			char *s = g_strdup_printf(_(no_level[dir > 0]), level);

			say(s);
			g_free(s);
		} else {
			say(_(no_item[kind][dir > 0]));
		}
		return;
	}
	go_item(found);
}

/* --- A list of the page's headings or links (1.9.0) ------------------------------------ */

/* Ctrl+Shift+F7 (while Chromium is active) opens a list of the page's
 * headings (each with its level), Left and Right switch between it and the
 * list of its links. The list is spoken (1.9.0: not shown: my-reader is no
 * GTK program, it links Xlib, AT-SPI and GLib only, and a window of its own
 * would take the keyboard focus from Chromium, whose page the list jumps
 * into; 1.10.0: shown by a helper, see below). While it is open the
 * reader takes these keys (a passive grab, like the reading keys):
 *
 *   Up / Down              the entry above / below ("Prices, heading,
 *                          level 2, 3 of 7"); "Top of list", "Bottom of list"
 *   Home / End             the first / last entry
 *   Left / Right           the list of headings / of links
 *   Enter                  goes there like a jump: the reading line moves
 *                          there, a link gets the keyboard focus (so the
 *                          next Enter, Chromium's again, follows it)
 *   Escape                 closes it ("List closed")
 *
 * The other keys stay Chromium's; the list closes when the focus moves in
 * Chromium, another window comes to the front, a page loads or a reading
 * key is pressed. It starts at the last entry at or before the reading line
 * (on a new page: the first).
 *
 * 1.10.0: it is shown on the screen too, by my-reader-list (settings/
 * my-reader-list.c, a small GTK program; the reader itself has none): a
 * window that never takes the keyboard (the keys above stay the reader's,
 * the others Chromium's), started when the list opens and closed with it.
 * It shows the entries and follows the one picked here; a click on an
 * entry picks it (and it is said), a double click or its "Go there" button
 * goes there like Enter, its "Close" button (or closing the window) closes
 * the list like Escape. It is no GTK program on the accessibility bus
 * (NO_AT_BRIDGE): the reader says the entries itself. The two talk over a
 * socket on its stdin and stdout, a line each, a tab between the words:
 *   to it     "title\tTEXT" (a new list: empty), "item\tTEXT" (each entry),
 *             "show\tN" (the list is complete, entry N picked), "select\tN"
 *   from it   "select\tN", "go\tN", "close"
 * (tabs and line ends in the texts become spaces). It closes when the
 * socket does. */
struct entry {
	char *text;
	AtspiAccessible *at;
};

static GArray *list;                 /* of struct entry; NULL: closed */
static int list_kind, list_at;

static void clear_entry(gpointer p)
{
	struct entry *e = p;

	g_free(e->text);
	g_object_unref(e->at);
}

#define ENTRY(i) (&g_array_index(list, struct entry, (i)))

static const KeySym list_syms[] = {
	XK_Up, XK_Down, XK_Home, XK_End, XK_Left, XK_Right, XK_Return, XK_KP_Enter, XK_Escape,
};

static void list_grab(int on)
{
	static const unsigned int locks[] = { 0, LockMask, Mod2Mask, LockMask | Mod2Mask };

	if (!dpy)
		return;
	for (size_t k = 0; k < G_N_ELEMENTS(list_syms); k++) {
		KeyCode code = XKeysymToKeycode(dpy, list_syms[k]);

		if (!code)
			continue;
		for (size_t l = 0; l < G_N_ELEMENTS(locks); l++) {
			if (on)
				XGrabKey(dpy, code, locks[l], root, False, GrabModeAsync, GrabModeAsync);
			else
				XUngrabKey(dpy, code, locks[l], root);
		}
	}
	XFlush(dpy);
}

/* (1.10.0) The window that shows the list: my-reader-list */
#ifndef LIST_HELPER
#define LIST_HELPER "/usr/bin/my-reader-list"
#endif

static int helper_fd = -1;           /* the socket to it, or -1 */
static pid_t helper_pid;
static guint helper_watch;
static GString *helper_in;           /* what it said that has no line end yet */

static void helper_stop(void)
{
	if (helper_watch)
		g_source_remove(helper_watch);
	helper_watch = 0;
	if (helper_fd >= 0)
		close(helper_fd);         /* (it ends at the end of its input) */
	helper_fd = -1;
	helper_pid = 0;               /* (reap() waits for it) */
	if (helper_in)
		g_string_truncate(helper_in, 0);
}

/* Tells it "WORD<tab>TEXT" (TEXT NULL: only WORD) */
static void helper_line(const char *word, const char *text)
{
	GString *s;
	gsize done = 0;

	if (helper_fd < 0)
		return;
	s = g_string_new(word);
	if (text) {
		g_string_append_c(s, '\t');
		for (const char *p = text; *p; p++)
			g_string_append_c(s, *p == '\t' || *p == '\n' || *p == '\r' ? ' ' : *p);
	}
	g_string_append_c(s, '\n');
	while (done < s->len) {
		/* (MSG_NOSIGNAL: a helper that is gone is no SIGPIPE) */
		ssize_t n = send(helper_fd, s->str + done, s->len - done, MSG_NOSIGNAL);

		if (n <= 0) {
			helper_stop();
			break;
		}
		done += (gsize)n;
	}
	g_string_free(s, TRUE);
}

static void helper_number(const char *word, int n)
{
	char num[16];

	snprintf(num, sizeof num, "%d", n);
	helper_line(word, num);
}

static void close_list(void);
static void say_entry(const char *before);
static void list_key(KeySym sym);

/* What it says: a click picked an entry, a double click goes there, the
 * window was closed */
static gboolean on_helper(GIOChannel *ch, GIOCondition c, gpointer d)
{
	char buf[1024];
	ssize_t n;
	char *nl;

	(void)ch; (void)c; (void)d;
	n = read(helper_fd, buf, sizeof buf);
	if (n <= 0) {
		helper_watch = 0;         /* (gone: the list stays, spoken) */
		helper_stop();
		return G_SOURCE_REMOVE;
	}
	g_string_append_len(helper_in, buf, n);
	while (helper_fd >= 0 && (nl = memchr(helper_in->str, '\n', helper_in->len))) {
		char *line = g_strndup(helper_in->str, nl - helper_in->str), *tab = strchr(line, '\t');
		int i = tab ? atoi(tab + 1) : -1;

		g_string_erase(helper_in, 0, nl - helper_in->str + 1);
		if (tab)
			*tab = '\0';
		if (!list) {
			/* (closed already) */
		} else if (!strcmp(line, "close")) {
			close_list();
			say(_("List closed"));
		} else if (i >= 0 && i < (int)list->len && !strcmp(line, "select")) {
			if (i != list_at) {
				list_at = i;
				say_entry(NULL);
			}
		} else if (i >= 0 && i < (int)list->len && !strcmp(line, "go")) {
			list_at = i;
			list_key(XK_Return);
		}
		g_free(line);
	}
	if (helper_fd < 0) {
		helper_watch = 0;         /* (helper_stop removed it: we are in it) */
		return G_SOURCE_REMOVE;
	}
	return G_SOURCE_CONTINUE;
}

/* Starts it, if it isn't running; 0: it can't be */
static int helper_start(void)
{
	int sv[2];
	pid_t pid;
	GIOChannel *ch;

	if (helper_fd >= 0)
		return 1;
	if (!dpy || access(LIST_HELPER, X_OK) != 0 ||
	    socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv) != 0)
		return 0;
	pid = fork();
	if (pid < 0) {
		close(sv[0]);
		close(sv[1]);
		return 0;
	}
	if (pid == 0) {
		signal(SIGCHLD, SIG_DFL);
		signal(SIGTERM, SIG_DFL);
		dup2(sv[1], 0);           /* (dup2: without close-on-exec) */
		dup2(sv[1], 1);
		execl(LIST_HELPER, LIST_HELPER, (char *)NULL);
		_exit(127);
	}
	close(sv[1]);
	helper_fd = sv[0];
	helper_pid = pid;
	if (!helper_in)
		helper_in = g_string_new(NULL);
	ch = g_io_channel_unix_new(helper_fd);
	helper_watch = g_io_add_watch(ch, G_IO_IN | G_IO_HUP | G_IO_ERR, on_helper, NULL);
	g_io_channel_unref(ch);
	return 1;
}

static void close_list(void)
{
	if (!list)
		return;
	list_grab(0);
	g_array_free(list, TRUE);
	list = NULL;
	helper_stop();                    /* (1.10.0: its window closes) */
}

/* "Prices, heading, level 2, 3 of 7", after BEFORE (if not NULL) */
static void say_entry(const char *before)
{
	char *pos = g_strdup_printf(_("%d of %d"), list_at + 1, (int)list->len);
	char *s = g_strdup_printf("%s%s%s, %s", before ? before : "", before ? ". " : "",
	                          ENTRY(list_at)->text, pos);

	say(s);
	g_free(s);
	g_free(pos);
}

/* The list becomes the page's items of kind KIND (headings or links), and
 * is said; 0: there are none (it stays as it was, "No links") */
static int fill_list(int kind)
{
	static const char *const none[2] = { N_("No headings"), N_("No links") };
	static const char *const title[2] = { N_("List of headings"), N_("List of links") };
	int k = kind == NAV_LINK, at = 0;
	GArray *l = g_array_new(FALSE, FALSE, sizeof(struct entry));
	char *count, *intro;

	g_array_set_clear_func(l, clear_entry);
	for (guint i = 0; i < items->len; i++) {
		struct entry e;

		if (ITEM(i)->kind != kind)
			continue;
		e.text = item_text(ITEM(i));
		e.at = g_object_ref(ITEM(i)->at);
		if (!line_fresh && ITEM(i)->line <= line_at)
			at = (int)l->len;
		g_array_append_val(l, e);
	}
	if (!l->len) {
		g_array_free(l, TRUE);
		say(_(none[k]));
		return 0;
	}
	if (list)
		g_array_free(list, TRUE);
	list = l;
	list_kind = kind;
	list_at = at;
	count = g_strdup_printf(ngettext("%d item", "%d items", (int)list->len), (int)list->len);
	intro = g_strdup_printf("%s, %s", _(title[k]), count);
	/* (1.10.0) and on the screen */
	if (helper_start()) {
		helper_line("title", _(title[k]));
		for (guint i = 0; i < list->len; i++)
			helper_line("item", ENTRY(i)->text);
		helper_number("show", list_at);
	}
	say_entry(intro);
	g_free(intro);
	g_free(count);
	return 1;
}

/* Ctrl+Shift+F7: the list of headings (the lines are ready, the list is
 * closed: reading_key closes it) */
static void open_list(void)
{
	if (fill_list(NAV_HEADING))
		list_grab(1);
}

/* A key while the list is open */
static void list_key(KeySym sym)
{
	int n = (int)list->len;

	switch (sym) {
	case XK_Escape:
		close_list();
		say(_("List closed"));
		return;
	case XK_Left:
	case XK_Right: {
		int kind = sym == XK_Right ? NAV_LINK : NAV_HEADING;

		if (kind == list_kind)
			say_entry(NULL);
		else if (!lines_ready())  /* (the page may have changed: made again) */
			say(_("Nothing to read"));
		else
			fill_list(kind);
		return;
	}
	case XK_Return:
	case XK_KP_Enter: {
		AtspiAccessible *at = g_object_ref(ENTRY(list_at)->at);
		gpointer v;

		close_list();             /* (first: Chromium gets Enter again) */
		if (lines_ready() && (v = g_hash_table_lookup(item_of, at)))
			go_item(GPOINTER_TO_INT(v) - 1);
		else
			say(_("It is no longer on the page"));
		g_object_unref(at);
		return;
	}
	case XK_Up:
		if (list_at == 0) {
			say(_("Top of list"));
			return;
		}
		list_at--;
		break;
	case XK_Down:
		if (list_at >= n - 1) {
			say(_("Bottom of list"));
			return;
		}
		list_at++;
		break;
	case XK_Home:
		list_at = 0;
		break;
	case XK_End:
		list_at = n - 1;
		break;
	default:
		return;
	}
	helper_number("select", list_at);  /* (1.10.0: the window follows) */
	say_entry(NULL);
}

/* --- Browse mode and focus mode (1.10.0) ---------------------------------------------- */

/* Like NVDA's: in browse mode (the start) the reader's keys above are its
 * own, while Chromium is the active window, in a text field too; in focus
 * mode all keys go to the page (a text field, a web app with keys of its
 * own), and the reader only says what gets the focus and what is typed.
 *
 *   Ctrl+Shift+Space        browse mode / focus mode ("Browse mode",
 *                           "Focus mode")
 *
 * Focus mode comes by itself when the focus goes into a text field or a
 * combo box (Tab, a click; not a jump with Ctrl+Shift+F, which stays in
 * browse mode, so Ctrl+Shift+F goes on from there), and browse mode comes
 * back when it leaves it; "Focus mode" or "Browse mode" is said before what
 * got the focus. Focus mode chosen with the key stays until the key again,
 * a page that loads or another window. (1.11.0: a Chromium window that
 * comes to the front goes by the same rule, with the focus it has, see "The
 * focus in a window that comes to the front".) In Chromium's own text fields (the
 * address bar) the reader's keys are left out too, without a word.
 *
 * The key: Chromium has no Ctrl+Shift+Space, nor GTK's text fields, nor
 * Openbox (Super+Space is the Start menu); IBus' is Super+Space (old
 * versions: Ctrl+Space). Space is the same key on a German keyboard. It is
 * the reader's in both modes (grabbed while Chromium is active). */

/* Does the focus at A belong into focus mode: a text field (anything
 * editable, a contenteditable page too) or a combo box? */
static int wants_focus_mode(AtspiAccessible *a)
{
	switch (atspi_accessible_get_role(a, NULL)) {
	case ATSPI_ROLE_ENTRY:
	case ATSPI_ROLE_PASSWORD_TEXT:
	case ATSPI_ROLE_COMBO_BOX:
	case ATSPI_ROLE_SPIN_BUTTON:
		return 1;
	default:
		return has_state(a, ATSPI_STATE_EDITABLE);
	}
}

static void update_grab(void);

/* Into focus mode (ON 1) or browse mode; AUTO: by itself. Returns what is
 * to be said ("Focus mode"), or NULL: nothing changed */
static const char *set_focus_mode(int on, int automatic)
{
	if (focus_mode == on)
		return NULL;              /* (focus mode chosen with the key stays so) */
	focus_mode = on;
	focus_auto = on && automatic;
	if (on) {
		close_list();
		stop_sayall();
	}
	update_grab();
	return on ? _("Focus mode") : _("Browse mode");
}

/* One of the reading keys (Ctrl+Shift+..., Ctrl+Alt+Shift+...) while
 * Chromium is active; STATE: the modifiers */
static void reading_key(KeySym sym, unsigned int state, Time t)
{
	int back = (state & Mod1Mask) != 0, old;

	/* (1.9.0) the list's keys (no Ctrl, Shift, Alt) while it is open; a
	 * reading key closes it */
	if (!(state & (ControlMask | ShiftMask | Mod1Mask))) {
		if (list)
			list_key(sym);
		return;
	}
	close_list();
	stop_sayall();
	/* (1.10.0) Ctrl+Shift+Space: browse mode / focus mode */
	if (sym == XK_space) {
		say(set_focus_mode(!focus_mode, 0));
		return;
	}
	if (focus_mode)
		return;                   /* (a key grabbed a moment ago) */
	if (!lines_ready()) {
		say(_("Nothing to read"));
		return;
	}
	old = line_at;
	switch (sym) {
	case XK_h:
		jump(NAV_HEADING, back ? -1 : 1, 0);
		return;
	case XK_l:
		jump(NAV_LINK, back ? -1 : 1, 0);
		return;
	case XK_f:
		jump(NAV_FIELD, back ? -1 : 1, 0);
		return;
	case XK_s:
		jump(NAV_LANDMARK, back ? -1 : 1, 0);
		return;
	case XK_x:
		jump(NAV_TABLE, back ? -1 : 1, 0);
		return;
	case XK_k:                        /* (1.9.0) */
		jump(NAV_LIST, back ? -1 : 1, 0);
		return;
	case XK_e:
		jump(NAV_IMAGE, back ? -1 : 1, 0);
		return;
	case XK_1: case XK_2: case XK_3: case XK_4: case XK_5: case XK_6:
		jump(NAV_HEADING, back ? -1 : 1, (int)(sym - XK_0));
		return;
	case XK_F7:
		open_list();
		return;
	case XK_Left:
	case XK_Right:
		table_move(0, sym == XK_Right ? 1 : -1);
		return;
	case XK_Up:
		if (back) {
			table_move(-1, 0);
			return;
		}
		if (line_at > 0)
			line_at--;
		break;
	case XK_Down:
		if (back) {
			table_move(1, 0);
			return;
		}
		if (line_at < (int)lines->len - 1)
			line_at++;
		break;
	case XK_Home:
		line_fresh = 0;
		item_at = -1;
		start_sayall(t);
		return;
	default:                          /* End: the reading line again */
		break;
	}
	line_fresh = 0;
	if (line_at != old)
		item_at = -1;
	say_moved(old, LINE(line_at)->text);
}

/* The reading keys are taken from the programs (a passive grab on the root
 * window) only while Chromium is the active window: terminals have the
 * same keys (my-term). (1.10.0) In browse mode all of them, in a text field
 * too; in focus mode (and in Chromium's own text fields) only the key that
 * switches the mode (FOCUS 1). (Until 1.9.0 the keys that select text were
 * left to a text field, the jump letters taken there too.) */
#define CS  (ControlMask | ShiftMask)
#define CAS (ControlMask | ShiftMask | Mod1Mask)
static const struct {
	KeySym sym;
	unsigned int mods;
	int focus;
} reading_keys[] = {
	{ XK_Up, CS, 0 }, { XK_Down, CS, 0 }, { XK_End, CS, 0 }, { XK_Home, CS, 0 },
	{ XK_h, CS, 0 }, { XK_h, CAS, 0 }, { XK_l, CS, 0 }, { XK_l, CAS, 0 },
	{ XK_f, CS, 0 }, { XK_f, CAS, 0 }, { XK_s, CS, 0 }, { XK_s, CAS, 0 },
	{ XK_x, CS, 0 }, { XK_x, CAS, 0 },
	{ XK_k, CS, 0 }, { XK_k, CAS, 0 }, { XK_e, CS, 0 }, { XK_e, CAS, 0 },
	{ XK_1, CS, 0 }, { XK_1, CAS, 0 }, { XK_2, CS, 0 }, { XK_2, CAS, 0 },
	{ XK_3, CS, 0 }, { XK_3, CAS, 0 }, { XK_4, CS, 0 }, { XK_4, CAS, 0 },
	{ XK_5, CS, 0 }, { XK_5, CAS, 0 }, { XK_6, CS, 0 }, { XK_6, CAS, 0 },
	{ XK_F7, CS, 0 },
	{ XK_Left, CAS, 0 }, { XK_Right, CAS, 0 }, { XK_Up, CAS, 0 }, { XK_Down, CAS, 0 },
	{ XK_space, CS, 1 },              /* (1.10.0) browse mode / focus mode */
};
static int grabbed;                  /* 0: none, 1: the mode key only, 2: all */

static int ignore_x_error(Display *d, XErrorEvent *e)
{
	(void)d; (void)e;                 /* a window that is gone, a key someone else took */
	return 0;
}

static void update_grab(void)
{
	static const unsigned int locks[] = { 0, LockMask, Mod2Mask, LockMask | Mod2Mask };
	int want = !browser_active ? 0 : focus_mode || ui_text ? 1 : 2;

	if (want == grabbed || !dpy)
		return;
	for (size_t k = 0; k < G_N_ELEMENTS(reading_keys); k++) {
		KeyCode code = XKeysymToKeycode(dpy, reading_keys[k].sym);
		int should = want == 2 || (want == 1 && reading_keys[k].focus);
		int was = grabbed == 2 || (grabbed == 1 && reading_keys[k].focus);

		if (!code || should == was)
			continue;
		for (size_t l = 0; l < G_N_ELEMENTS(locks); l++) {
			if (should)
				XGrabKey(dpy, code, reading_keys[k].mods | locks[l], root, False,
				         GrabModeAsync, GrabModeAsync);
			else
				XUngrabKey(dpy, code, reading_keys[k].mods | locks[l], root);
		}
	}
	XFlush(dpy);
	grabbed = want;
}

/* The page's title, once (it comes both when the page has loaded and when
 * its document gets the focus); (1.10.0) after BEFORE ("Browse mode"), if
 * not NULL, which is said in any case */
static void say_title(AtspiAccessible *doc, const char *before)
{
	static AtspiAccessible *last;
	static char *last_name;
	static gint64 when;
	char *name = atspi_accessible_get_name(doc, NULL);
	gint64 now = g_get_monotonic_time();

	if (name && *name && !(doc == last && last_name && !strcmp(name, last_name) &&
	                       now - when < 5 * G_USEC_PER_SEC)) {
		char *s = g_strdup_printf("%s%s%s", before ? before : "", before ? ". " : "", name);

		say(s);
		g_free(s);
		set_object(&last, doc);
		g_free(last_name);
		last_name = g_strdup(name);
		when = now;
	} else {
		say(before);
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
	    is_active_program(atspi_accessible_get_process_id(e->source, NULL)) &&
	    has_state(e->source, ATSPI_STATE_SHOWING)) {
		set_object(&last_doc, e->source);
		set_object(&lines_doc, NULL);       /* (a page loaded again starts at the top too) */
		set_object(&moved_to, NULL);
		close_list();                       /* (1.9.0: its entries were the old page's) */
		/* (1.10.0) a new page starts in browse mode (focus mode that came
		 * by itself stays: its text field may have the focus already) */
		say_title(e->source, focus_mode && !focus_auto ? set_focus_mode(0, 0) : NULL);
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

/* --- Reading text as the caret moves (1.11.0) ------------------------------------------ */

/* In a text that has the focus (GTK's text fields and views, Chromium's
 * fields in focus mode, its address bar) the caret moving is read like NVDA
 * does it, by the key that moved it (my-reader-caret.h):
 *
 *   Left / Right               the character at the caret ("space", "blank"
 *                              at the end of a line or of the text)
 *   Ctrl+Left / Right          the word moved over
 *   Up / Down, Page Up / Down  the line ("blank": an empty one)
 *   Ctrl+Up / Down             the paragraph
 *   Home / End                 the character at the caret
 *   Ctrl+Home / End            the line
 *   with Shift, Ctrl+A         what got selected or unselected ("abc
 *                              selected", "c unselected")
 *
 * (1.12.0) A click (the left button) reads the line it put the caret on;
 * a drag, a double click or Shift+click what it selected, once the button
 * is let go. A click that also gave the text the focus says nothing more:
 * the focus is said, with the text (only what it selected, if anything).
 *
 * The key: XInput 2's raw key and button events (the program gets them as
 * always); of a key and a click the later one counts (caret_cause). A caret
 * moved by typing, Backspace, Delete, Enter isn't read: typed letters are
 * said as they come (on_insert), Backspace says what it deleted and Delete
 * the character now at the caret (on_delete). Moves close together (a key
 * held down) are read once, when they stop.
 *
 * (1.13.0) A move the program makes itself (no key nor click just before),
 * or one a command key brought (Ctrl+Z, F3: caret_key_command), reads the
 * line at the caret or what is selected, once the moves have stopped
 * (CARET_PROGRAM_QUIET_MS apart: a program updating its text again and
 * again is read once, when it stops). Not when the focus moved just before
 * (the focus is said), and without a command key not when the caret only
 * went along with the text: the burst's inserts and deletes (detail1: where,
 * detail2: how much) say where they carried the caret (burst_lo..burst_hi,
 * caret_text_moved); a caret found there didn't jump (a log appended to at
 * the caret, a typed letter whose key was too long ago), one elsewhere did
 * (caret_program_unit). (1.16.0) A jump is looked at once more
 * CARET_QUIET_MS later: the caret the program tells may be newer than its
 * events read so far (burst_looked).
 * Not in password fields, not in browse mode on a page (the reader has its
 * own reading line there), not in Up / Down of spin buttons and combo
 * boxes (their value or entry is said; nor the line a click put the caret
 * on there), and not in terminals: xterm isn't on AT-SPI, my-term says
 * what a key changed and (1.13.0) reads the caret on a command line the
 * same way from its copy of the screen ((1.15.0) and a click's line or
 * selection: term_click). */
#define CARET_QUIET_MS 100            /* caret moves closer together are one burst */
#define KEY_RECENT_US  (700 * 1000)   /* a move this long after the key is the key's */

static KeySym key_sym = NoSymbol;    /* the last key pressed (level 0: without Shift), */
static unsigned int key_mods;        /* the modifiers held with it, */
static int key_code, key_held;       /* its key code, whether it is still down, */
static gint64 key_when;              /* and when it went down or up */
static int button_known, button_held; /* (1.12.0) the left button: pressed at all, held now, */
static gint64 button_when;           /* when it went down or up, */
static gint64 button_down_when;      /* when it went down last */
static gint64 follow_when;           /* when the focus last moved (caret_follow) */
static int caret_wait;               /* moves wait for the button to be let go */

static AtspiAccessible *focused;     /* what got the focus last (any program) */
static AtspiAccessible *caret_obj;   /* the text whose caret is followed, */
static int caret_at = -1;            /* its caret as last seen (-1: not known), */
static int sel_start, sel_end;       /* its selection then (start == end: none) */
static int burst_from = -1;          /* the caret before the moves not read yet */
static int burst_lo = -1, burst_hi = -1; /* (1.13.0) where their text changes carried it, */
static gint64 burst_when;            /* when they began, */
static int burst_free, burst_command; /* with no key nor click then / with a command key */
static int burst_looked;             /* (1.16.0) a jump of the program's looked at once */
static guint caret_timer;

/* (1.14.0) a Find bar (see "The match a Find bar moves to") */
static int find_field;               /* the focus is a field a Find bar may have */
static AtspiAccessible *match_obj;   /* the other text whose caret moves, */
static int match_at = -1;            /* its caret as last seen (-1: not known), */
static int match_ss, match_se;       /* its selection then, */
static int match_from = -1, match_os, match_oe; /* both before the moves not read yet, */
static int match_lo = -1, match_hi = -1; /* where their text changes carried it, */
static int match_burst, match_changed; /* moves not read yet, with text changes, */
static int match_key, match_next;    /* just after a key, one that finds the next */
static int match_hint = -1;          /* the caret a caret event of theirs named */
static AtspiAccessible *match_field; /* the focus when they began */
static AtspiAccessible *match_said;  /* the paragraph of a page whose match was read last */
static guint match_timer;

/* A raw key press: noted with the modifiers (still down now, the raw event
 * comes at once) */
static void key_pressed(int keycode)
{
	KeySym s = XkbKeycodeToKeysym(dpy, (KeyCode)keycode, 0, 0);
	XkbStateRec st;

	if (s == NoSymbol || IsModifierKey(s))
		return;
	key_sym = s;
	key_code = keycode;
	key_held = 1;
	key_when = g_get_monotonic_time();
	key_mods = XkbGetState(dpy, XkbUseCoreKbd, &st) == Success ? st.mods : 0;
}

static void key_released(int keycode)
{
	if (keycode == key_code && key_held) {
		key_held = 0;
		key_when = g_get_monotonic_time();
	}
}

/* (1.12.0) The left mouse button (raw: the device's own number, before a
 * left-handed mapping) */
static void button_event(int button, int down)
{
	if (button != 1)
		return;
	button_known = 1;
	button_held = down;
	button_when = g_get_monotonic_time();
	if (down)
		button_down_when = button_when;
}

/* Was the caret (or text) just changed by the last key? (held: also while
 * it repeats; a release that got lost counts no longer than a minute) */
static int key_recent(void)
{
	gint64 ago = g_get_monotonic_time() - key_when;

	return key_sym != NoSymbol && (ago < KEY_RECENT_US || (key_held && ago < 60 * G_USEC_PER_SEC));
}

/* T's text from S to E (500 characters at most), or NULL */
static char *text_part(AtspiText *t, int s, int e)
{
	if (e > s + 500)
		e = s + 500;
	return s < e ? atspi_text_get_text(t, s, e, NULL) : NULL;
}

/* T's selection now: *S .. *E (*S == *E: none; CARET: the caret) */
static void text_selection(AtspiText *t, int caret, int *s, int *e)
{
	*s = *e = caret;
	if (atspi_text_get_n_selections(t, NULL) > 0) {
		AtspiRange *r = atspi_text_get_selection(t, 0, NULL);

		if (r) {
			*s = r->start_offset;
			*e = r->end_offset;
			g_free(r);
		}
	}
}

/* (1.14.0) Is A, with the focus, a field a Find bar may have: an editable
 * text of one line (caret_match_texts)? */
static int is_find_field(AtspiAccessible *a)
{
	AtspiRole r = atspi_accessible_get_role(a, NULL);
	int one_line = !has_state(a, ATSPI_STATE_MULTI_LINE) &&
	               (has_state(a, ATSPI_STATE_SINGLE_LINE) || r == ATSPI_ROLE_ENTRY || r == ATSPI_ROLE_TEXT);

	return caret_match_texts(has_state(a, ATSPI_STATE_EDITABLE), one_line,
	                         r == ATSPI_ROLE_PASSWORD_TEXT || r == ATSPI_ROLE_TERMINAL, 0, 0, 1);
}

/* (1.14.0) The focus moved: no text followed for a Find bar (its caret is
 * not known any more) */
static void match_forget(void)
{
	if (match_timer)
		g_source_remove(match_timer);
	match_timer = 0;
	match_burst = 0;
	set_object(&match_obj, NULL);
	set_object(&match_said, NULL);
	match_at = -1;
	match_hint = -1;
}

/* The focus went to A: its caret and selection are where moves start */
static void caret_follow(AtspiAccessible *a)
{
	AtspiText *t = a ? atspi_accessible_get_text_iface(a) : NULL;

	if (caret_timer)                  /* (moves in the text before: not read now) */
		g_source_remove(caret_timer);
	caret_timer = 0;
	caret_wait = 0;
	follow_when = g_get_monotonic_time();
	set_object(&caret_obj, t ? a : NULL);
	caret_at = -1;
	sel_start = sel_end = 0;
	burst_from = burst_lo = burst_hi = -1;
	match_forget();                   /* (1.14.0) */
	find_field = t && is_find_field(a);
	if (t) {
		caret_at = atspi_text_get_caret_offset(t, NULL);
		text_selection(t, caret_at, &sel_start, &sel_end);
		g_object_unref(t);
	}
}

/* Is A the focus, or (an editable page: the caret is in a paragraph of it)
 * in it? Not a password field. */
static int in_focus(AtspiAccessible *a)
{
	AtspiRole r = atspi_accessible_get_role(a, NULL);

	if (r == ATSPI_ROLE_PASSWORD_TEXT || r == ATSPI_ROLE_TERMINAL || !focused)
		return 0;
	if (a == focused)
		return 1;
	return inside(a, focused) && has_state(focused, ATSPI_STATE_EDITABLE) &&
	       atspi_accessible_get_role(focused, NULL) != ATSPI_ROLE_PASSWORD_TEXT;
}

/* Is the caret of A (a text) to be read? LINE_MOVE: Up / Down and the like */
static int caret_reads(AtspiAccessible *a, int line_move)
{
	AtspiRole r = atspi_accessible_get_role(a, NULL);

	if (!in_focus(a) || !has_state(a, ATSPI_STATE_EDITABLE))
		return 0;
	if (line_move) {
		AtspiAccessible *p = atspi_accessible_get_parent(a, NULL);
		int value = r == ATSPI_ROLE_SPIN_BUTTON || r == ATSPI_ROLE_COMBO_BOX ||
		            (p && atspi_accessible_get_role(p, NULL) == ATSPI_ROLE_COMBO_BOX);

		if (p)
			g_object_unref(p);
		if (value)
			return 0;
	}
	if (browser_active && !focus_mode) {
		AtspiAccessible *doc = doc_of(a);

		if (doc) {
			g_object_unref(doc);
			return 0;         /* (browse mode on a page) */
		}
	}
	return 1;
}

/* The character at AT: "b", "space", "blank" */
static void say_char(AtspiText *t, int at)
{
	char *c = at >= 0 ? atspi_text_get_text(t, at, at + 1, NULL) : NULL;
	const char *name = caret_char_name(c);

	say(name ? _(name) : c);
	g_free(c);
}

/* The line or paragraph (GRAN) at AT; "blank" if it is empty */
static void say_unit(AtspiText *t, int at, AtspiTextGranularity gran)
{
	AtspiTextRange *r = atspi_text_get_string_at_offset(t, at, gran, NULL);
	char *s = r && r->content ? g_strstrip(g_strdup(r->content)) : NULL;

	/* At the very end of the text (Ctrl+End) Chromium gives no line: it is
	 * the line of the last character, unless that is a newline (as Orca) */
	if (!(s && *s) && at > 0 && at == atspi_text_get_character_count(t, NULL)) {
		char *c = atspi_text_get_text(t, at - 1, at, NULL);

		if (c && strcmp(c, "\n") != 0) {
			if (r) {
				g_free(r->content);
				g_free(r);
			}
			g_free(s);
			r = atspi_text_get_string_at_offset(t, at - 1, gran, NULL);
			s = r && r->content ? g_strstrip(g_strdup(r->content)) : NULL;
		}
		g_free(c);
	}
	say(s && *s ? s : _("blank"));
	g_free(s);
	if (r) {
		g_free(r->content);
		g_free(r);
	}
}

/* The moves have stopped: read what the key moved to or over (1.12.0: or
 * what a click moved it to, or selected) */
static gboolean caret_say(gpointer d)
{
	AtspiAccessible *a = caret_obj;
	AtspiText *t;
	int from, at, os = sel_start, oe = sel_end, s, e, how, lo, hi, program = 0, command = 0;
	enum caret_unit unit;
	enum caret_cause cause = caret_cause(g_get_monotonic_time(), key_sym != NoSymbol, key_when, key_held,
	                                     button_known, button_when, button_held);

	(void)d;
	caret_timer = 0;
	if (cause == CAUSE_CLICK && button_held) {
		caret_wait = 1;           /* (a drag: read when the button is let go) */
		return G_SOURCE_REMOVE;
	}
	caret_wait = 0;
	from = burst_from;
	lo = burst_lo;
	hi = burst_hi;
	burst_from = burst_lo = burst_hi = -1;
	/* (1.13.0) the program's move: a command key's, or one with no key
	 * nor click (nor one when the moves began: a key's moves that went on
	 * longer stay the key's) */
	if (cause == CAUSE_KEY && caret_key_command(key_sym, key_mods))
		program = command = 1;
	else if (cause == CAUSE_NONE && burst_free)
		program = 1, command = burst_command;
	if (!a || !(t = atspi_accessible_get_text_iface(a)))
		return G_SOURCE_REMOVE;
	at = atspi_text_get_caret_offset(t, NULL);
	text_selection(t, at, &s, &e);
	/* (1.16.0) the program's caret off where its text changes carried it:
	 * the answer may be newer than the events read so far (a log appended
	 * to again while asked: its insert waits in the queue). Looked at once
	 * more a little later, the burst kept, with the events that came */
	if (program && !command && !burst_looked &&
	    caret_program_unit(0, burst_when - follow_when, from, at, os, oe, s, e, lo, hi) != CARET_NONE) {
		burst_looked = 1;
		burst_from = from;
		burst_lo = lo;
		burst_hi = hi;
		caret_timer = g_timeout_add(CARET_QUIET_MS, caret_say, NULL);
		g_object_unref(t);
		return G_SOURCE_REMOVE;
	}
	burst_looked = 0;
	caret_at = at;
	sel_start = s;
	sel_end = e;
	if (program)
		unit = caret_program_unit(command, burst_when - follow_when, from, at, os, oe, sel_start, sel_end,
		                          lo, hi);
	else if (cause == CAUSE_KEY)
		unit = caret_unit(key_sym, key_mods);
	else if (cause == CAUSE_CLICK)
		/* (did this click give the text the focus? the focus event may
		 * come a little before the raw button event) */
		unit = caret_click_unit(follow_when > button_down_when - 300 * 1000, sel_start, sel_end);
	else
		unit = CARET_NONE;
	/* (no move: the caret a text has when it gets the focus, a selection
	 * event that changed nothing) */
	if (from >= 0 && at == from && os == sel_start && oe == sel_end)
		unit = CARET_NONE;
	if (unit == CARET_NONE || at < 0 ||
	    !caret_reads(a, unit == CARET_LINE || unit == CARET_PARAGRAPH)) {
		g_object_unref(t);
		return G_SOURCE_REMOVE;
	}
	if ((cause == CAUSE_KEY && !program && (key_mods & ShiftMask)) || unit == CARET_ALL) {
		if (program)
			os = oe = at;     /* (1.13.0: all that is selected now) */
		how = caret_selection_change(os, oe, sel_start, sel_end, &s, &e);
		if (how) {
			char *part = text_part(t, s, e);
			const char *name = part && g_utf8_strlen(part, -1) == 1 ? caret_char_name(part) : NULL;
			char *msg = g_strdup_printf(how > 0 ? _("%s selected") : _("%s unselected"),
			                            name ? _(name) : part ? part : "");

			say(msg);
			g_free(msg);
			g_free(part);
		}
	} else if (unit == CARET_WORD) {
		char *w = NULL;

		if (from >= 0 && from != at) {
			w = text_part(t, MIN(from, at), MAX(from, at));
		} else {
			AtspiTextRange *r = atspi_text_get_string_at_offset(t, at, ATSPI_TEXT_GRANULARITY_WORD, NULL);

			if (r) {
				w = r->content;
				g_free(r);
			}
		}
		if (w && *g_strstrip(w))
			say(w);
		else
			say_char(t, at);
		g_free(w);
	} else if (unit == CARET_LINE || unit == CARET_PARAGRAPH) {
		say_unit(t, at, unit == CARET_LINE ? ATSPI_TEXT_GRANULARITY_LINE : ATSPI_TEXT_GRANULARITY_PARAGRAPH);
	} else {
		say_char(t, at);
	}
	g_object_unref(t);
	return G_SOURCE_REMOVE;
}

/* The caret of A moved or its selection changed: read it once the moves
 * stop (only the focus' text is followed) */
static void caret_event(AtspiAccessible *a)
{
	gint64 now = g_get_monotonic_time();
	enum caret_cause cause;
	int program;

	if (!a || !focused)
		return;
	if (a != caret_obj) {
		if (!in_focus(a))
			return;
		set_object(&caret_obj, a);  /* (a paragraph of an editable page) */
		caret_at = -1;
		sel_start = sel_end = 0;
		burst_from = burst_lo = burst_hi = -1;
	}
	cause = caret_cause(now, key_sym != NoSymbol, key_when, key_held, button_known, button_when, button_held);
	program = cause == CAUSE_NONE || (cause == CAUSE_KEY && caret_key_command(key_sym, key_mods));
	if (burst_from < 0) {
		burst_from = burst_lo = burst_hi = caret_at;
		burst_when = now;
		burst_free = program;
		burst_command = cause == CAUSE_KEY;
	}
	burst_looked = 0;                    /* (1.16.0: the next answer is looked at anew) */
	if (caret_timer)
		g_source_remove(caret_timer);
	caret_timer = g_timeout_add(program ? CARET_PROGRAM_QUIET_MS : CARET_QUIET_MS, caret_say, NULL);
}

/* (1.13.0) Text inserted (INSERTED) or deleted in A: where it carries the
 * caret, for a move of the program's (caret_say); in the focus' text it
 * begins or lengthens a burst of moves like a caret event (text inserted
 * after the caret doesn't move it: nothing to read then) */
static void match_event(AtspiAccessible *a, int hint, int pos, int len, int inserted);

static void caret_text_event(AtspiEvent *e, int inserted)
{
	caret_event(e->source);
	if (e->source && e->source == caret_obj)
		caret_text_moved(&burst_lo, &burst_hi, e->detail1, e->detail2, inserted);
	else                              /* (1.14.0: in the text a Find bar searches) */
		match_event(e->source, -1, e->detail1, e->detail2 > 0 ? e->detail2 : 1, inserted);
}

/* (1.12.0) The button was let go: a drag's moves are read now */
static void caret_released(void)
{
	if (!caret_wait)
		return;
	caret_wait = 0;
	if (caret_timer)
		g_source_remove(caret_timer);
	caret_timer = g_timeout_add(CARET_QUIET_MS, caret_say, NULL);
}

/* --- The match a Find bar moves to (1.14.0) -------------------------------------------- */

/* A Find bar keeps the focus in its own field (GTK's search entries,
 * Chromium's Ctrl+F bar, a page's search field) while the program moves the
 * caret or the selection of the text searched (a text view, a text area, a
 * page) to the match. That text isn't the focus, so its caret isn't read
 * above; like NVDA and Orca the reader reads the line of the match:
 *
 *   - the focus is an editable text of one line (find_field, worked out
 *     when the focus moves), the text whose caret moved or whose selection
 *     changed another one, not of one line, no password field nor
 *     terminal, in the same window (the same top-level object; or of the
 *     same program, in its active window: a find bar of its own);
 *   - the moves began just after a key (in the field: a letter typed,
 *     Backspace, Enter, F3; one that finds the next match: caret_match_next)
 *     and have been still for CARET_PROGRAM_QUIET_MS; the focus is still
 *     the field then (Escape that closes the bar and gives the text the
 *     focus: the focus is said);
 *   - read: the line at the start of what is selected (the match), else at
 *     the caret, with say_unit, once; the letter typed was said as it came
 *     (on_insert), so the line comes after it. Not read (caret_match_at):
 *     no change, the same match made longer by the next letter (its start
 *     stays; Enter for the next one is read), a caret that only went along
 *     with text the program put in (a filter like System logs' search,
 *     which shows only the lines found: the whole text put in anew), no
 *     match (nothing moves; what the program says or shows about it, if
 *     it is a label that changes, is read as before).
 *
 * A page's paragraph (a page in Chromium, not editable): Chromium says
 * where Find (Ctrl+F) went with a caret event on the paragraph of the match
 * (its "scrolled to anchor"; the offset it names isn't the match's), so
 * each burst counts as a jump; there the reader's reading line goes to it
 * (Ctrl+Shift+Down goes on from there) and is read, as Ctrl+Shift+End
 * would; the next letter typed (no Enter) doesn't read the same paragraph
 * again. */

/* The top-level object A is in (a window: the child of its application) */
static AtspiAccessible *top_of(AtspiAccessible *a)
{
	AtspiAccessible *p = a ? g_object_ref(a) : NULL;

	for (int depth = 0; p && depth < 100; depth++) {
		AtspiAccessible *up = atspi_accessible_get_parent(p, NULL);
		AtspiRole r = up ? atspi_accessible_get_role(up, NULL) : ATSPI_ROLE_INVALID;

		if (!up || r == ATSPI_ROLE_APPLICATION || r == ATSPI_ROLE_DESKTOP_FRAME || r == ATSPI_ROLE_INVALID) {
			if (up)
				g_object_unref(up);
			return p;
		}
		g_object_unref(p);
		p = up;
	}
	return p;
}

/* Are A and B in the same window (or of the same program, A in its active
 * window)? */
static int same_window(AtspiAccessible *a, AtspiAccessible *b)
{
	AtspiAccessible *ta = top_of(a), *tb = top_of(b);
	int r = ta && ta == tb;

	if (!r && ta && tb) {
		AtspiAccessible *pa = atspi_accessible_get_parent(ta, NULL), *pb = atspi_accessible_get_parent(tb, NULL);

		r = pa && pa == pb && has_state(ta, ATSPI_STATE_ACTIVE);
		if (pa)
			g_object_unref(pa);
		if (pb)
			g_object_unref(pb);
	}
	if (ta)
		g_object_unref(ta);
	if (tb)
		g_object_unref(tb);
	return r;
}

/* Is A (not the focus) a text a Find bar in the focus moves the caret of? */
static int match_text(AtspiAccessible *a)
{
	AtspiRole r;
	AtspiText *t;

	if (!find_field || !a || !focused || a == focused || a == caret_obj)
		return 0;
	r = atspi_accessible_get_role(a, NULL);
	if (!caret_match_texts(1, 1, 0, has_state(a, ATSPI_STATE_SINGLE_LINE),
	                       r == ATSPI_ROLE_PASSWORD_TEXT || r == ATSPI_ROLE_TERMINAL, 1))
		return 0;
	if (!(t = atspi_accessible_get_text_iface(a)))
		return 0;
	g_object_unref(t);
	return same_window(a, focused);
}

/* Is A a page's paragraph (in Chromium's page, not editable)? */
static int page_text(AtspiAccessible *a)
{
	AtspiAccessible *doc;

	if (has_state(a, ATSPI_STATE_EDITABLE) || !(doc = doc_of(a)))
		return 0;
	g_object_unref(doc);
	return 1;
}

/* The moves have stopped: read the line of the match */
static gboolean match_say(gpointer d)
{
	AtspiAccessible *a = match_obj;
	AtspiText *t;
	int at, ss, se, pos, page;

	(void)d;
	match_timer = 0;
	match_burst = 0;
	if (!a || !(t = atspi_accessible_get_text_iface(a)))
		return G_SOURCE_REMOVE;
	page = page_text(a);
	at = atspi_text_get_caret_offset(t, NULL);
	if (at < 0)                       /* (Chromium: a paragraph it went to, a text */
		at = match_hint;          /* field without the focus may not tell) */
	text_selection(t, at, &ss, &se);
	pos = caret_match_at(match_key, match_next, page && a == match_said, match_from, at,
	                     match_os, match_oe, ss, se, match_changed, match_lo, match_hi);
	match_at = at;
	match_ss = ss;
	match_se = se;
	if (pos < 0 || !focused || focused != match_field || !match_text(a)) {
		g_object_unref(t);
		return G_SOURCE_REMOVE;
	}
	if (page) {
		set_object(&match_said, a);
		set_object(&moved_to, a); /* (the reading line goes there) */
		if (browser_active && lines_ready() && line_index(a) >= 0) {
			line_fresh = 0;
			item_at = -1;
			say(LINE(line_at)->text);
			g_object_unref(t);
			return G_SOURCE_REMOVE;
		}
	}
	say_unit(t, pos, ATSPI_TEXT_GRANULARITY_LINE);
	g_object_unref(t);
	return G_SOURCE_REMOVE;
}

/* A's caret moved (HINT: to there, -1: not said), its selection changed or
 * (LEN > 0) text was inserted (INSERTED) or deleted at POS: if it is the
 * text a Find bar searches, its moves are read once they stop */
static void match_event(AtspiAccessible *a, int hint, int pos, int len, int inserted)
{
	/* (1.18.0) the key is looked at first: match_text asks the program a
	 * lot, which took up to a second on a busy machine, and the key was
	 * too long ago then (the match wasn't read) */
	enum caret_cause cause = caret_cause(g_get_monotonic_time(), key_sym != NoSymbol, key_when, key_held,
	                                     button_known, button_when, button_held);

	/* (text changes matter in moves that are read: after a key; a page
	 * that loads while the address bar has the focus has many) */
	if (!find_field || (len > 0 && !match_burst && !key_recent()) || !match_text(a))
		return;
	if (a != match_obj) {             /* (the latest text counts) */
		set_object(&match_obj, a);
		match_at = -1;
		match_ss = match_se = 0;
		match_burst = 0;
	}
	if (!match_burst) {
		match_burst = 1;
		match_key = match_next = 0;
		set_object(&match_field, focused);
		if (page_text(a))
			match_at = -1;    /* (Chromium doesn't tell a paragraph's caret) */
		match_from = match_lo = match_hi = match_at;
		match_os = match_ss;
		match_oe = match_se;
		match_changed = 0;
		match_hint = -1;
	}
	/* (1.18.0) moves that go on with the next letters typed are the keys'
	 * too, also when the first one came late */
	if (!match_key && cause == CAUSE_KEY) {
		match_key = 1;
		match_next = caret_match_next(key_sym, key_mods);
	}
	if (len > 0) {
		match_changed = 1;
		caret_text_moved(&match_lo, &match_hi, pos, len, inserted);
	}
	if (hint >= 0)
		match_hint = hint;
	if (match_timer)
		g_source_remove(match_timer);
	match_timer = g_timeout_add(CARET_PROGRAM_QUIET_MS, match_say, NULL);
}

/* The caret moved (a click into the text, caret browsing): reading goes on
 * from there; (1.11.0) in the focus' text it is read (1.12.0: after a click
 * too; 1.14.0: in the text a Find bar searches) */
static void on_caret(AtspiEvent *e, void *d)
{
	(void)d;
	if (browser_active && e->source)
		set_object(&moved_to, e->source);
	caret_event(e->source);
	match_event(e->source, e->detail1, 0, 0, 0);
}

/* (1.11.0) The selection changed (Ctrl+A doesn't always move the caret) */
static void on_text_selection(AtspiEvent *e, void *d)
{
	(void)d;
	caret_event(e->source);
	match_event(e->source, -1, 0, 0, 0);
}

/* (1.11.0) Text GONE deleted in A (the focus) by the key SYM: by Backspace,
 * what it deleted; by Delete, the character now at the caret */
static void delete_say(AtspiAccessible *a, KeySym sym, const char *gone)
{
	if (sym == XK_BackSpace) {
		if (gone && *gone && g_utf8_strlen(gone, -1) <= 200) {
			const char *name = g_utf8_strlen(gone, -1) == 1 ? caret_char_name(gone) : NULL;

			say(name ? _(name) : gone);
		}
	} else if (sym == XK_Delete || sym == XK_KP_Delete) {
		AtspiText *t = atspi_accessible_get_text_iface(a);

		if (t) {
			say_char(t, atspi_text_get_caret_offset(t, NULL));
			g_object_unref(t);
		}
	}
}

/* (1.15.0) A field the program fills anew (see caret_refill in
 * my-reader-caret.h): a delete at 0 in the focus just after a key waits
 * CARET_REFILL_MS for the insert at 0 that puts the text in again */
static AtspiAccessible *refill_obj;  /* the text it was deleted in, */
static char *refill_old;             /* what was deleted, */
static KeySym refill_sym;            /* the key then */
static guint refill_timer;

/* The delete waiting is forgotten; said as a delete first unless SAID (no
 * insert came, or one that isn't the text again) */
static void refill_end(int said)
{
	if (refill_timer)
		g_source_remove(refill_timer);
	refill_timer = 0;
	if (!said && refill_obj)
		delete_say(refill_obj, refill_sym, refill_old);
	set_object(&refill_obj, NULL);
	g_free(refill_old);
	refill_old = NULL;
}

static gboolean refill_late(gpointer d)
{
	(void)d;
	refill_timer = 0;
	refill_end(0);
	return G_SOURCE_REMOVE;
}

/* Is NEW all of A's text now? (Not a letter typed over a selection at the
 * start: GTK deletes the selection, then inserts the letter at 0.) */
static int whole_text(AtspiAccessible *a, const char *new)
{
	AtspiText *t = atspi_accessible_get_text_iface(a);
	int r = t && atspi_text_get_character_count(t, NULL) == g_utf8_strlen(new, -1);

	if (t)
		g_object_unref(t);
	return r;
}

/* Text inserted at 0 (NEW) in A: if it puts in again what the delete
 * waiting took out, what changed is said as for typing; returns 1 then */
static int refill_insert(AtspiAccessible *a, int pos, const char *new)
{
	int at, del, ins;
	enum caret_refill_say how;

	if (!refill_obj || a != refill_obj)
		return 0;                 /* (another text: the timer still waits) */
	if (pos != 0 || !new || g_utf8_strlen(new, -1) > CARET_REFILL_MAX || !whole_text(a, new) ||
	    !caret_refill(refill_old, new, &at, &del, &ins)) {
		refill_end(0);            /* (as before: the delete, then the insert) */
		return 0;
	}
	how = caret_refill_says(refill_sym, del, ins);
	if (how == CARET_REFILL_DELETED) {
		const char *s = g_utf8_offset_to_pointer(refill_old, at);
		char *gone = g_strndup(s, g_utf8_offset_to_pointer(s, del) - s);

		delete_say(a, XK_BackSpace, gone);
		g_free(gone);
	} else if (how == CARET_REFILL_AT_CARET) {
		delete_say(a, XK_Delete, NULL);
	} else if (how == CARET_REFILL_INSERTED) {
		const char *s = g_utf8_offset_to_pointer(new, at);
		char *put = g_strndup(s, g_utf8_offset_to_pointer(s, ins) - s);

		say(strcmp(put, " ") == 0 ? _("space") : put);
		g_free(put);
	}
	refill_end(1);
	return 1;
}

/* (1.11.0) Text deleted in the focus: by Backspace, what it deleted; by
 * Delete, the character now at the caret (not in password fields) */
static void on_delete(AtspiEvent *e, void *d)
{
	AtspiAccessible *a = e->source;
	const char *gone = NULL;

	(void)d;
	lines_stale = 1;                  /* (a page's text may have changed) */
	caret_text_event(e, 0);           /* (1.13.0) */
	if (!a || !key_recent() || !in_focus(a))
		return;
	if (G_VALUE_HOLDS_STRING(&e->any_data))
		gone = g_value_get_string(&e->any_data);
	/* (1.15.0) at 0 after a key: maybe the program takes all of the text
	 * out to put it in again (refill_insert) */
	if (e->detail1 == 0 && gone && *gone && has_state(a, ATSPI_STATE_EDITABLE) &&
	    g_utf8_strlen(gone, -1) <= CARET_REFILL_MAX) {
		refill_end(0);            /* (one waiting before: said now) */
		set_object(&refill_obj, a);
		refill_old = g_strdup(gone);
		refill_sym = key_sym;
		refill_timer = g_timeout_add(CARET_REFILL_MS, refill_late, NULL);
		return;
	}
	delete_say(a, key_sym, gone);
}

/* --- The focus in a window that comes to the front (1.11.0) --------------------------- */

/* Focus mode comes by itself when the focus moves (a focus event). A window
 * that comes to the front (Alt+Tab back to Chromium) doesn't always say
 * so: Chromium may tell where its focus is before the window manager names
 * its window the active one (the reader didn't know yet it was Chromium's
 * then), or not at all. So when a Chromium window comes to the front
 * (_NET_ACTIVE_WINDOW, or AT-SPI's window:activate) the reader asks it
 * where its focus is and goes by the rule of a focus change: a text field
 * or combo box on a page brings focus mode, anything else browse mode if
 * focus mode came by itself (focus mode chosen with the key ends with the
 * window). "Focus mode" or "Browse mode" is said only if the mode changes,
 * then with what has the focus (after the window's title). Chromium may
 * not know its focus at once: it is asked again a few times. */
#define WINDOW_TRIES  4
#define WINDOW_TRY_MS 250

static guint window_timer;
static int window_tries;
static AtspiAccessible *announced;   /* the focus said with the mode, */
static gint64 announced_when;        /* when (its focus event then says it no more) */

static void window_stop(void)
{
	if (window_timer)
		g_source_remove(window_timer);
	window_timer = 0;
	window_tries = 0;
}

/* The window (frame) A is in, or NULL */
static AtspiAccessible *frame_of(AtspiAccessible *a)
{
	AtspiAccessible *p = a ? g_object_ref(a) : NULL;

	for (int depth = 0; p && depth < 100; depth++) {
		AtspiAccessible *up;
		AtspiRole r = atspi_accessible_get_role(p, NULL);

		if (r == ATSPI_ROLE_FRAME || r == ATSPI_ROLE_DIALOG || r == ATSPI_ROLE_WINDOW)
			return p;
		if (r == ATSPI_ROLE_APPLICATION || r == ATSPI_ROLE_INVALID)
			break;
		up = atspi_accessible_get_parent(p, NULL);
		g_object_unref(p);
		p = up;
	}
	if (p)
		g_object_unref(p);
	return NULL;
}

/* What has the focus in the active window, or NULL: the last focus if it is
 * there and still has it, else asked (AT-SPI's Collection: the first object
 * with the state "focused") */
static AtspiAccessible *focus_in_window(void)
{
	AtspiAccessible *frame = active_frame(), *found = NULL;
	AtspiCollection *c;

	if (!frame)
		return NULL;
	if (focused && has_state(focused, ATSPI_STATE_FOCUSED)) {
		AtspiAccessible *f = frame_of(focused);

		if (f == frame)
			found = g_object_ref(focused);
		if (f)
			g_object_unref(f);
	}
	if (!found && (c = atspi_accessible_get_collection_iface(frame))) {
		GArray *states = g_array_new(FALSE, FALSE, sizeof(AtspiStateType));
		AtspiStateType st = ATSPI_STATE_FOCUSED;
		AtspiStateSet *set;
		AtspiMatchRule *rule;
		GArray *got;

		g_array_append_val(states, st);
		set = atspi_state_set_new(states);
		rule = atspi_match_rule_new(set, ATSPI_Collection_MATCH_ALL, NULL, ATSPI_Collection_MATCH_ANY,
		                            NULL, ATSPI_Collection_MATCH_ANY, NULL, ATSPI_Collection_MATCH_ALL,
		                            FALSE);
		got = atspi_collection_get_matches(c, rule, ATSPI_Collection_SORT_ORDER_CANONICAL, 1, TRUE, NULL);
		if (got) {
			for (guint i = 0; i < got->len; i++) {
				AtspiAccessible *m = g_array_index(got, AtspiAccessible *, i);

				if (m && !found)
					found = g_object_ref(m);
				if (m)
					g_object_unref(m);
			}
			g_array_free(got, TRUE);
		}
		g_object_unref(rule);
		g_object_unref(set);
		g_array_free(states, TRUE);
		g_object_unref(c);
	}
	g_object_unref(frame);
	return found;
}

/* A has the focus in the window that came to the front: the rule of a
 * focus change (on_focus). Returns what to say ("Focus mode. Name, entry"),
 * or NULL: the mode stays */
static char *window_focus(AtspiAccessible *a)
{
	AtspiAccessible *doc = doc_of(a);
	const char *mode = NULL;
	int field = wants_focus_mode(a);
	GString *s;

	ui_text = 0;
	if (doc) {
		set_object(&last_doc, doc);
		set_object(&moved_to, a);
		g_object_unref(doc);
		if (field)
			mode = set_focus_mode(1, 1);
		else if (focus_auto)
			mode = set_focus_mode(0, 0);
	} else {
		ui_text = field;          /* (the address bar) */
	}
	update_grab();
	if (a != focused) {
		set_object(&focused, a);
		caret_follow(a);
	}
	if (!mode)
		return NULL;
	if (atspi_accessible_get_role(a, NULL) == ATSPI_ROLE_DOCUMENT_WEB)
		return g_strdup(mode);    /* (the page: its title is the window's) */
	s = describe_text(a);
	g_string_prepend(s, ". ");
	g_string_prepend(s, mode);
	set_object(&announced, a);
	announced_when = g_get_monotonic_time();
	return g_string_free(s, FALSE);
}

/* Asks the active Chromium window where its focus is (again, if it didn't
 * know); says the mode if it changed */
static gboolean window_try(gpointer d)
{
	AtspiAccessible *a;

	(void)d;
	window_timer = 0;
	if (!browser_active)
		return G_SOURCE_REMOVE;
	if ((a = focus_in_window())) {
		char *s = window_focus(a);

		say(s);
		g_free(s);
		g_object_unref(a);
		window_tries = 0;
	} else if (++window_tries < WINDOW_TRIES) {
		window_timer = g_timeout_add(WINDOW_TRY_MS, window_try, NULL);
	} else {
		window_tries = 0;
	}
	return G_SOURCE_REMOVE;
}

/* AT-SPI: a window of the active program came to the front */
static void on_window_activate(AtspiEvent *e, void *d)
{
	(void)d;
	if (!browser_active || !e->source ||
	    !is_active_program(atspi_accessible_get_process_id(e->source, NULL)))
		return;
	window_stop();
	window_try(NULL);
}

/* --- What GTK programs tell AT-SPI: the events ------------------------------------------ */

static void on_focus(AtspiEvent *e, void *d)
{
	const char *mode = NULL;          /* (1.10.0) "Focus mode", "Browse mode" */
	int jumped = 0;

	AtspiAccessible *found = NULL;    /* (1.14.0) the match a Find bar left */

	(void)d;
	if (!e->detail1 || !e->source)
		return;
	/* (1.14.0) a Find bar that closes (Escape) gives the page the focus;
	 * Chromium puts its caret at the match only after that, and the match
	 * is forgotten with the focus change (caret_follow): keep the
	 * paragraph whose match was read last, for the reading line below */
	if (find_field && match_said)
		found = g_object_ref(match_said);
	/* (1.11.0) where caret moves start; a window that came to the front
	 * needn't be asked for its focus any more */
	set_object(&focused, e->source);
	caret_follow(e->source);
	if (browser_active)
		window_stop();
	if (jumped_to) {
		/* (1.8.0) a jump gave it the focus and said it already */
		int fresh = g_get_monotonic_time() - jumped_when < 3 * G_USEC_PER_SEC;
		int same = e->source == jumped_to;

		if (same || !fresh)
			set_object(&jumped_to, NULL);
		jumped = same && fresh;
	}
	ui_text = 0;
	if (browser_active) {
		AtspiAccessible *doc = doc_of(e->source);
		int field = wants_focus_mode(e->source);

		close_list();             /* (1.9.0: Tab, a click; Enter closed it first) */
		if (doc) {
			AtspiAccessible *fdoc = found ? doc_of(found) : NULL;

			set_object(&last_doc, doc);
			/* (1.14.0) the page itself got the focus from a Find bar
			 * whose match was read in it: the reading line goes to
			 * the match, as with NVDA and Orca, not to the top */
			if (fdoc == doc && atspi_accessible_get_role(e->source, NULL) == ATSPI_ROLE_DOCUMENT_WEB)
				set_object(&moved_to, found);
			else
				set_object(&moved_to, e->source);
			if (fdoc)
				g_object_unref(fdoc);
			g_object_unref(doc);
			/* (1.10.0) focus mode in a text field or combo box (not
			 * one jumped to), browse mode again after it */
			if (field && !jumped)
				mode = set_focus_mode(1, 1);
			else if (!field && focus_auto)
				mode = set_focus_mode(0, 0);
		} else {
			ui_text = field;  /* (the address bar: its keys) */
		}
	}
	if (found)
		g_object_unref(found);
	update_grab();
	if (jumped)
		return;
	if (announced) {
		/* (1.11.0) the window that came to the front said it with the
		 * mode a moment ago */
		int said = e->source == announced &&
		           g_get_monotonic_time() - announced_when < 2 * G_USEC_PER_SEC;

		set_object(&announced, NULL);
		if (said && !mode)
			return;
	}
	if (atspi_accessible_get_role(e->source, NULL) == ATSPI_ROLE_DOCUMENT_WEB) {
		say_title(e->source, mode);
	} else {
		GString *s = describe_text(e->source);

		if (mode) {
			g_string_prepend(s, ". ");
			g_string_prepend(s, mode);
		}
		say(s->str);
		g_string_free(s, TRUE);
	}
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
	caret_text_event(e, 1);           /* (1.13.0: where it carries the caret) */
	t = G_VALUE_HOLDS_STRING(&e->any_data) ? g_value_get_string(&e->any_data) : NULL;
	/* (1.15.0) the text a key's delete took out put in again: what changed
	 * (a field the program fills anew; refill_obj is the focus, no
	 * password field) */
	if (e->source && refill_insert(e->source, e->detail1, t))
		return;
	if (!e->source || !has_state(e->source, ATSPI_STATE_FOCUSED))
		return;
	r = atspi_accessible_get_role(e->source, NULL);
	if (r == ATSPI_ROLE_PASSWORD_TEXT)
		return;
	if (t && g_utf8_strlen(t, -1) <= 2)
		say(strcmp(t, " ") == 0 ? _("space") : t);
}

/* (1.12.0) An announcement: a program has something to say that has no
 * focus of its own, e.g. a warning that shows up in a dialog (the Settings
 * app's password dialog when the keyboard couldn't be reserved). ATK's
 * "notification" and "announcement" signals both come as
 * object:announcement, the text in any_data, detail1 how urgent it is
 * (polite or assertive). Said at once either way: the reader has no queue,
 * and something new interrupts what is being said. The same text from the
 * same object twice within a second is said once. */
static void on_announcement(AtspiEvent *e, void *d)
{
	static AtspiAccessible *last;
	static char *last_text;
	static gint64 last_when;
	const char *t;
	gint64 now = g_get_monotonic_time();

	(void)d;
	if (!G_VALUE_HOLDS_STRING(&e->any_data) || !(t = g_value_get_string(&e->any_data)) || !*t)
		return;
	if (e->source == last && last_text && !strcmp(t, last_text) && now - last_when < G_USEC_PER_SEC)
		return;
	set_object(&last, e->source);
	g_free(last_text);
	last_text = g_strdup(t);
	last_when = now;
	say(t);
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

static void windows_changed(void);

static void active_window_changed(void)
{
	Atom type;
	int format;
	unsigned long n, left;
	unsigned char *data = NULL;
	Window w = None;
	char *extra = NULL;               /* (1.11.0) "Focus mode. Name, entry" */

	if (XGetWindowProperty(dpy, root, a_active, 0, 1, False, XA_WINDOW, &type, &format,
	                       &n, &left, &data) == Success && data && n == 1)
		w = *(Window *)data;
	if (data)
		XFree(data);
	if (w == None || w == last_active)
		return;
	/* (1.10.0) the window of the list (my-reader-list) doesn't take the
	 * keyboard; should the window manager still make it the active one,
	 * Chromium stays the window the reader reads */
	if (helper_pid > 0) {
		pid_t wpid = 0;

		data = NULL;
		if (XGetWindowProperty(dpy, w, a_pid, 0, 1, False, XA_CARDINAL, &type, &format,
		                       &n, &left, &data) == Success && data && n == 1 && format == 32)
			wpid = (pid_t)*(unsigned long *)data;
		if (data)
			XFree(data);
		if (wpid == helper_pid)
			return;
	}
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
		/* (said at the end: 1.11.0, with the mode the focus brings) */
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
	ui_text = 0;
	/* (1.10.0) another program: browse mode when Chromium comes back (a
	 * text field that gets the focus then brings focus mode again). Not
	 * when Chromium comes to the front: its focus event may come first. */
	if (!browser_active)
		focus_mode = focus_auto = 0;
	close_list();                     /* (1.9.0) */
	update_grab();
	/* (1.11.0) a Chromium window: where is its focus? A text field brings
	 * focus mode (its focus event may have come before the window was
	 * known to be Chromium's, or not at all); focus mode chosen with the
	 * key ends with the window */
	window_stop();
	if (browser_active) {
		AtspiAccessible *a;

		if (focus_mode)
			focus_auto = 1;
		if ((a = focus_in_window())) {
			extra = window_focus(a);
			g_object_unref(a);
		} else {
			window_timer = g_timeout_add(WINDOW_TRY_MS, window_try, NULL);
		}
	}
	if (extra && active_title) {
		char *s = g_strdup_printf("%s. %s", active_title, extra);

		say(s);
		g_free(s);
	} else {
		say(extra ? extra : active_title);
	}
	g_free(extra);
}

static void term_click(int button, int down, Time t);
static void term_key(int keycode);

static gboolean on_x(GIOChannel *ch, GIOCondition c, gpointer d)
{
	(void)ch; (void)c; (void)d;
	while (XPending(dpy)) {
		XEvent e;

		XNextEvent(dpy, &e);
		if (e.type == KeyPress) {
			reading_key(XkbKeycodeToKeysym(dpy, e.xkey.keycode, 0, 0), e.xkey.state, e.xkey.time);
			continue;
		}
		if (e.type == GenericEvent && e.xcookie.extension == xi_opcode &&
		    XGetEventData(dpy, &e.xcookie)) {
			if (e.xcookie.evtype == XI_RawKeyPress) {
				XIRawEvent *r = e.xcookie.data;

				key_pressed(r->detail);    /* (1.11.0) */
				raw_key(r->detail, r->time);
				term_key(r->detail);       /* (1.16.0) */
			} else if (e.xcookie.evtype == XI_RawKeyRelease) {
				key_released(((XIRawEvent *)e.xcookie.data)->detail);
			} else if (e.xcookie.evtype == XI_RawButtonPress) {
				XIRawEvent *r = e.xcookie.data;

				button_event(r->detail, 1);   /* (1.12.0) */
				term_click(r->detail, 1, r->time);   /* (1.15.0) */
			} else if (e.xcookie.evtype == XI_RawButtonRelease) {
				XIRawEvent *r = e.xcookie.data;

				button_event(r->detail, 0);
				caret_released();
				term_click(r->detail, 0, r->time);
			}
			XFreeEventData(dpy, &e.xcookie);
			continue;
		}
		if (e.type != PropertyNotify || e.xproperty.window != root)
			continue;
		if (e.xproperty.atom == a_active) {
			active_window_changed();
		} else if (e.xproperty.atom == a_clients) {
			windows_changed();         /* (1.19.0) */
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
			const char *kind, *text = tab + 1;

			*tab = '\0';
			/* (1.13.0) "WINDOWID:c": a character alone (the caret in a
			 * terminal), a space as "space" */
			kind = strchr(line, ':');
			if (kind && (!strcmp(kind, ":c") || !strcmp(kind, ":s")) && !strcmp(text, "space"))
				text = _("space");
			/* (1.5.0: an empty line comes from the review keys) */
			if (in_active((Window)strtoul(line, NULL, 10)) && g_utf8_validate(text, -1, NULL)) {
				if (kind && !strcmp(kind, ":s")) {
					/* (1.15.0) "WINDOWID:s": what a click selected */
					char *msg = g_strdup_printf(_("%s selected"),
					                            text[strspn(text, " ")] ? text : _("blank"));

					say(msg);
					g_free(msg);
				} else {
					say(text[strspn(text, " ")] ? text : _("blank"));
				}
			}
		}
		g_free(line);
		line = NULL;
	}
	return G_SOURCE_CONTINUE;
}

/* (1.15.0) A click in a terminal: the left button's press and release go
 * to the my-term of the window under the pointer (or one it is in), which
 * reads the line clicked or what got selected from its copy of the screen
 * (panel/my-term.c, "Clicks"). my-term listens on the fifo
 * $XDG_RUNTIME_DIR/my-term.WINDOWID; it is told
 *     "P|R X Y W H TIME STATE BUTTON SBX SBY SBW SBH"
 * the pointer at X, Y in xterm's text window (W x H), the button event's
 * time and the modifiers held. (1.16.0) All buttons (the right one extends
 * xterm's selection, the wheel and clicks on the scroll bar scroll its
 * scrollback), and xterm's scroll bar if it shows one: a window in the
 * text window, narrow and about as tall (on it the text window is its
 * parent; SBX, SBW: its left edge and width with its border, SBY, SBH: its
 * inside's top and height; 0 without one). Before each press, the
 * resources of that xterm my-term needs (term_config_line: its
 * internalBorder, saveLines, scrollTtyOutput, scrollKey, multiClickTime,
 * charClass), as xrdb set them for its name (WM_CLASS); and Shift+Page Up
 * / Down in the active xterm as "K U|D STATE" (term_key). */

/* the my-term fifo of window W or of a window it is in, open for writing
 * (-1: none); *WHO the window it is for */
static int term_fifo(Window w, Window *who)
{
	const char *rt = getenv("XDG_RUNTIME_DIR");

	for (int depth = 0; w && w != root && depth < 16 && rt && *rt; depth++) {
		char path[300];
		Window r, parent, *kids = NULL;
		unsigned int n;
		struct stat st;
		int fd;

		snprintf(path, sizeof path, "%s/my-term.%lu", rt, (unsigned long)w);
		fd = open(path, O_WRONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
		if (fd >= 0) {
			if (fstat(fd, &st) == 0 && S_ISFIFO(st.st_mode)) {
				*who = w;
				return fd;
			}
			close(fd);
			return -1;
		}
		if (!XQueryTree(dpy, w, &r, &parent, &kids, &n))
			return -1;
		if (kids)
			XFree(kids);
		w = parent;
	}
	return -1;
}

/* resource NAME (class CLASS) of xterm's text widget (INSTANCE.vt100) */
static const char *term_resource(XrmDatabase db, const char *instance, const char *app_class,
                                 const char *name, const char *class)
{
	char n[200], c[200], *type = NULL;
	XrmValue v = { 0, NULL };

	if (!db)
		return NULL;
	snprintf(n, sizeof n, "%s.vt100.%s", instance, name);
	snprintf(c, sizeof c, "%s.VT100.%s", app_class, class);
	if (!XrmGetResource(db, n, c, &type, &v) || !v.addr || (type && strcmp(type, "String")))
		return NULL;
	return v.addr;
}

/* the "C ..." line of xterm W's resources (RESOURCE_MANAGER, what xrdb
 * loaded; its name and class from WM_CLASS) */
static void term_config(Window w, char *out, size_t size)
{
	XrmDatabase db = NULL;
	XClassHint h = { NULL, NULL };
	Atom type;
	int format;
	unsigned long n = 0, after;
	unsigned char *rm = NULL;
	const char *inst, *cls;

	XrmInitialize();
	if (XGetWindowProperty(dpy, root, XA_RESOURCE_MANAGER, 0, 1 << 20, False, XA_STRING, &type, &format,
	                       &n, &after, &rm) == Success && rm && format == 8)
		db = XrmGetStringDatabase((char *)rm);
	XGetClassHint(dpy, w, &h);
	inst = h.res_name && *h.res_name ? h.res_name : "xterm";
	cls = h.res_class && *h.res_class ? h.res_class : "XTerm";
	term_config_line(out, size,
	                 term_resource_int(term_resource(db, inst, cls, "internalBorder", "BorderWidth"), 2, 200),
	                 term_resource_int(term_resource(db, inst, cls, "saveLines", "SaveLines"), 1024, 1 << 24),
	                 term_resource_bool(term_resource(db, inst, cls, "scrollTtyOutput", "ScrollCond"), 1),
	                 term_resource_bool(term_resource(db, inst, cls, "scrollKey", "ScrollCond"), 0),
	                 term_resource_int(term_resource(db, inst, cls, "multiClickTime", "MultiClickTime"), 250, 9999),
	                 term_resource(db, inst, cls, "charClass", "CharClass"));
	if (db)
		XrmDestroyDatabase(db);
	if (rm)
		XFree(rm);
	if (h.res_name)
		XFree(h.res_name);
	if (h.res_class)
		XFree(h.res_class);
}

static void term_click(int button, int down, Time t)
{
	Window w = root, r, child, path[16], who = None, text, *kids = NULL;
	int rx = 0, ry = 0, x = 0, y = 0, depth = 0, fd, len = 0, sbx = 0, sby = 0, sbw = 0, sbh = 0, gx, gy;
	unsigned int mask = 0, ww, wh, bw, d, n;
	char line[1024];

	if (button < 1 || button > 5 || !say_fifo[0] || !dpy)
		return;
	for (int i = 0; i < 16; i++) {       /* the windows under the pointer, the deepest last */
		if (!XQueryPointer(dpy, w, &r, &child, &rx, &ry, &x, &y, &mask))
			return;
		if (child == None)
			break;
		w = path[depth++] = child;
	}
	if (!depth || (fd = term_fifo(w, &who)) < 0)
		return;
	/* the text window: the deepest, or its parent if it is the scroll bar */
	text = w;
	if (depth >= 2 && w != who && XGetGeometry(dpy, w, &r, &gx, &gy, &ww, &wh, &bw, &d)) {
		unsigned int pw, ph;

		if (XGetGeometry(dpy, path[depth - 2], &r, &gx, &gy, &pw, &ph, &bw, &d) &&
		    term_is_scroll_bar((int)ww, (int)wh, (int)pw, (int)ph))
			text = path[depth - 2];
	}
	if (!XGetGeometry(dpy, text, &r, &gx, &gy, &ww, &wh, &bw, &d) ||
	    !XTranslateCoordinates(dpy, root, text, rx, ry, &x, &y, &child)) {
		close(fd);
		return;
	}
	if (XQueryTree(dpy, text, &r, &child, &kids, &n)) {   /* its scroll bar, if shown */
		for (unsigned int i = 0; i < n && !sbw; i++) {
			XWindowAttributes a;

			if (XGetWindowAttributes(dpy, kids[i], &a) && a.map_state == IsViewable &&
			    term_is_scroll_bar(a.width + 2 * a.border_width, a.height, (int)ww, (int)wh)) {
				sbx = a.x;
				sbw = a.width + 2 * a.border_width;
				sby = a.y + a.border_width;
				sbh = a.height;
			}
		}
		if (kids)
			XFree(kids);
	}
	if (down) {
		term_config(who, line, sizeof line);
		len = (int)strlen(line);
	}
	snprintf(line + len, sizeof line - len, "%c %d %d %u %u %lu %u %d %d %d %d %d\n", down ? 'P' : 'R', x, y, ww,
	         wh, (unsigned long)t, mask, button, sbx, sby, sbw, sbh);
	if (write(fd, line, strlen(line)) < 0) {
		/* my-term is busy or gone: never mind */
	}
	close(fd);
}

/* (1.16.0) Shift+Page Up / Down scroll the active xterm's scrollback:
 * my-term follows (it is told "K U|D STATE") */
static void term_key(int keycode)
{
	KeySym s;
	XkbStateRec st;
	Window f = None, who;
	int revert, fd;
	char d, line[64];

	if (!say_fifo[0] || !dpy)
		return;
	s = XkbKeycodeToKeysym(dpy, (KeyCode)keycode, 0, 0);
	if (s != XK_Prior && s != XK_Next)
		return;
	if (XkbGetState(dpy, XkbUseCoreKbd, &st) != Success || !(d = term_page_key(s, st.mods)))
		return;
	XGetInputFocus(dpy, &f, &revert);
	if (f == None || f == PointerRoot || (fd = term_fifo(f, &who)) < 0)
		return;
	snprintf(line, sizeof line, "K %c %u\n", d, (unsigned int)st.mods);
	if (write(fd, line, strlen(line)) < 0) {
		/* never mind */
	}
	close(fd);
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
 * wasn't, until 1.8.0: it is in a mount namespace of its own, which the
 * reader took for "would come back without its sandbox". The reader asked
 * you to start it again, and even then its pages stayed silent: the
 * sandbox has a /run of its own, so the starter in it didn't see the
 * reader's PID file (nor its PID: a PID namespace of its own) and the
 * accessibility bus' socket ($XDG_RUNTIME_DIR/at-spi) wasn't in it.
 * 1.9.0: my-run puts the socket into its sandboxes while the reader runs,
 * and MY_READER_RUNS=1 for the starter, and marks each sandbox in
 * bubblewrap's command line (--setenv MY_RUN_SANDBOX permissions, or
 * my-sandbox's options). The reader finds that mark in the parents of a
 * Chromium in another mount namespace and starts it again the same way:
 * /usr/bin/chromium (the guard, my-run: your permissions put it back in
 * its sandbox) or my-sandbox with its options. A sandbox without the mark
 * (another program's) still isn't: the reader asks you to start it again.
 * 1.19.0: only for a Chromium that isn't on the bus or doesn't give its
 * pages when asked: see "Chromium and Electron programs that need no
 * restart". */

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
#ifndef SANDBOX_START
#define SANDBOX_START  "/usr/bin/my-sandbox"            /* (1.9.0) "Web browser (sandbox)" */
#endif

/* The parent of process PID, or 0 */
static pid_t parent_of(pid_t pid)
{
	char path[64], *data = NULL, *p;
	int parent = 0;

	snprintf(path, sizeof path, "/proc/%d/stat", (int)pid);
	if (!g_file_get_contents(path, &data, NULL, NULL))
		return 0;
	if (!(p = strrchr(data, ')')) || sscanf(p + 1, " %*c %d", &parent) != 1)
		parent = 0;
	g_free(data);
	return (pid_t)parent;
}

/* The words of process PID's command line, each ending in NUL, and their
 * length; NULL: none */
static char *cmdline_of(pid_t pid, gsize *len)
{
	char path[64], *data = NULL;

	snprintf(path, sizeof path, "/proc/%d/cmdline", (int)pid);
	if (!g_file_get_contents(path, &data, len, NULL) || !*len) {
		g_free(data);
		return NULL;
	}
	return data;
}

/* The name of the program process PID runs (its argv[0] without the
 * folder), or NULL */
static char *program_name(pid_t pid)
{
	gsize len = 0;
	char *data = cmdline_of(pid, &len), *b, *r;

	if (!data)
		return NULL;
	b = strrchr(data, '/');
	r = g_strdup(b ? b + 1 : data);
	g_free(data);
	return r;
}

/* (1.9.0) The mark of the my-run sandbox PID is in: the value of
 * "--setenv MY_RUN_SANDBOX VALUE" in the command line of bubblewrap, one of
 * its parents ("permissions", or my-sandbox's "yes", "no-net", "home",
 * "no-net,home"); NULL: none (not my-run's). Bubblewrap doesn't change its
 * command line; the processes of a sandbox are its children, bubblewrap's
 * own init in its PID namespace and the bubblewrap my-run started.
 * (1.10.0) *READS (if not NULL): 1 if the sandbox was made while the reader
 * ran ("--setenv MY_READER_RUNS 1": it has the accessibility bus' socket),
 * (1.19.0) or has the bus anyway (MY_A11Y_BUS: a11y-start).
 * (1.16.0) bwrap_setenv: the same for another KEY (MY_RUN_PROGRAM) */
static char *bwrap_setenv(pid_t pid, const char *key, int *reads);

static char *sandbox_mark(pid_t pid, int *reads)
{
	return bwrap_setenv(pid, "MY_RUN_SANDBOX", reads);
}

static char *bwrap_setenv(pid_t pid, const char *key, int *reads)
{
	char *mark = NULL;

	if (reads)
		*reads = 0;
	for (int depth = 0; depth < 8 && pid > 1 && !mark; depth++) {
		char *data, *p;
		gsize len = 0;

		pid = parent_of(pid);
		if (pid <= 1)
			break;
		if (!(data = cmdline_of(pid, &len)))
			continue;
		p = strrchr(data, '/');
		if (!strcmp(p ? p + 1 : data, "bwrap")) {
			/* (the words: NUL after each) */
			for (gsize i = 0; i < len; i += strlen(data + i) + 1) {
				const char *w = data + i, *k, *v;
				gsize kn, vn;

				if (strcmp(w, "--setenv"))
					continue;
				k = w + strlen(w) + 1;
				kn = (gsize)(k - data) < len ? strlen(k) : 0;
				if (!kn)
					continue;
				v = k + kn + 1;
				vn = (gsize)(v - data) < len ? strlen(v) : 0;
				if (!strcmp(k, "MY_READER_RUNS") || !strcmp(k, "MY_A11Y_BUS")) {
					if (reads && vn)
						*reads = 1;
					continue;
				}
				if (strcmp(k, key))
					continue;
				if (vn && !mark)
					mark = g_strdup(v);
			}
		}
		g_free(data);
	}
	return mark;
}

struct restart {
	pid_t pid;
	char **argv, **envp, *cwd;
	int waited;
};

/* The command line of process PID, as a list. Chromium writes its own
 * there (its "process title"): the whole command line in one string with
 * spaces between the words; that is split at the spaces (SPLIT 1; 1.10.0:
 * not for other programs, whose words may have spaces). */
static char **command_line(pid_t pid, int split)
{
	char *data;
	gsize len = 0;
	GPtrArray *a;

	if (!(data = cmdline_of(pid, &len)))
		return NULL;
	a = g_ptr_array_new();
	for (gsize i = 0; i < len; i += strlen(data + i) + 1) {
		if (data[i] || !split)
			g_ptr_array_add(a, g_strdup(data + i));   /* (1.10.0: "" stays an argument) */
	}
	if (split && a->len == 1 && strchr(a->pdata[0], ' ')) {
		char **words = g_strsplit(a->pdata[0], " ", -1);

		g_free(a->pdata[0]);
		g_ptr_array_set_size(a, 0);
		for (int i = 0; words[i]; i++)
			if (*words[i])
				g_ptr_array_add(a, g_strdup(words[i]));
		g_strfreev(words);
	}
	if (!a->len) {
		g_ptr_array_free(a, TRUE);
		g_free(data);
		return NULL;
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

static void free_restart(struct restart *r)
{
	g_strfreev(r->argv);
	g_strfreev(r->envp);
	g_free(r->cwd);
	g_free(r);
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
		execve(r->argv[0], r->argv, r->envp);   /* (1.9.0: or my-sandbox; 1.10.0: or my-run) */
		_exit(127);
	}
	free_restart(r);
	return G_SOURCE_REMOVE;
}

/* SIGTERM to PID, and ARGV started once it is gone (with the session's
 * environment: the reader's; in CWD, or "/"); ARGV, CWD are taken. 1: done.
 * (1.11.0) With Qt's accessibility switched on (QT_LINUX_ACCESSIBILITY_ALWAYS_ON;
 * QT_ACCESSIBILITY for older Qt 5): a Qt program talks to the accessibility
 * bus only so, or when org.a11y.Status says so as it starts. my-run sets the
 * same in the sandboxes it makes while the reader runs; other programs
 * don't mind them. (1.16.0) And GTK 2's: GTK2_MODULES=gail:atk-bridge (see
 * gtk2_bridge). (1.19.0) ACCESSIBILITY_ENABLED as the session has it (Chromium
 * and Electron programs then can be asked, see ask_chromiums). ENVP (taken; NULL: the reader's): the environment to start
 * it with, the process' own for a script (process_environ) */
static int restart(pid_t pid, char **argv, char *cwd, char **envp)
{
	struct restart *r = g_new0(struct restart, 1);

	r->pid = pid;
	r->argv = argv;
	r->cwd = cwd;
	r->envp = g_environ_setenv(envp ? envp : g_get_environ(), "ACCESSIBILITY_ENABLED", "1", TRUE);
	r->envp = g_environ_setenv(r->envp, "QT_LINUX_ACCESSIBILITY_ALWAYS_ON", "1", TRUE);
	r->envp = g_environ_setenv(r->envp, "QT_ACCESSIBILITY", "1", TRUE);
	r->envp = g_environ_setenv(r->envp, "GTK2_MODULES", "gail:atk-bridge", TRUE);
	if (kill(pid, SIGTERM) != 0) {
		free_restart(r);
		return 0;
	}
	g_timeout_add(200, restart_step, r);
	return 1;
}

/* --- Programs that were open before the reader (1.10.0) ------------------------------- */

/* (1.19.0: a sandbox has the accessibility bus from its start, through a
 * filter: usr/lib/my-distro/a11y-start, MY_A11Y_BUS in bubblewrap's command
 * line. What follows is for those without it: from before the update, or
 * whose filter didn't start.)
 * Other programs in a sandbox of my-run's (Settings, Permissions) or
 * my-sandbox's had the same trouble as Chromium until now: a sandbox made
 * before the reader runs lacks the accessibility bus' socket, so a GTK
 * program in it can't tell the reader anything, not even after the reader
 * starts (GTK connects once, when it starts). The reader starts them again
 * too, back in the same sandbox, like Chromium: through my-run with the
 * program's command line (a guarded program by its guard's path, which
 * bubblewrap gave it as its argv[0]: my-guard-exec, my-run and your
 * permissions put it back into the same sandbox), or through my-sandbox
 * with the sandbox's options. Only:
 *   - a program in a sandbox with my-run's mark (sandbox_mark), made while
 *     the reader didn't run (no MY_READER_RUNS in bubblewrap's command line)
 *   - the sandbox's own program: bubblewrap's child (or a shell's between
 *     them, my-run --menu's sh -c), not what that one started
 *   - one that talks to the accessibility bus: GTK 3 or 4 or at-spi in its
 *     libraries (/proc/PID/maps); (1.11.0) or Qt 5 or 6 (maps_talk_at_spi).
 *     A guarded program can't be read by its user, nor its maps (the
 *     kernel makes it "not dumpable"): for those my-guard notes the guarded
 *     programs that name those libraries in /var/lib/my-guard/accessible
 *   - one that comes back in the same sandbox: for my-run's, a program with
 *     a line of its own name in the permissions file (my-run looks it up so;
 *     1.11.0: a script by its own name, see "Programs under an
 *     interpreter"), for my-sandbox's a guarded one (only those get the mark)
 *   - not a terminal (its shell and what runs in it would be lost; VTE in
 *     its libraries, or a terminal's name), nor Chromium (above). 1.16.0:
 *     VTE alone no more, but one that holds a terminal's master side
 *     (holds_pty; my-power libs for a guarded one): left, and said
 *   - (1.16.0) a program drawn with a toolkit that tells a screen reader
 *     nothing (SDL, FLTK, Tk, Xaw, Motif, plain X11, GTK 2 without its
 *     at-spi module) isn't helped by a restart: the reader names it once,
 *     with its toolkit ("dillo (FLTK)")
 *   - one with a window on the screen, none of whose titles has a "*" (the
 *     usual sign of unsaved changes: "*Untitled 1 - Mousepad"). Such a one
 *     is left, and the reader asks you to save, close and open it again.
 *     Unsaved changes that a program doesn't show in its title are lost.
 * SIGTERM closes it; it starts again once it has gone. The reader says which
 * ones ("Restarting mousepad for the screen reader"); (1.11.0) and which
 * scripts it can't start again (an interpreter's, see below). */

#ifndef RUN_START
#define RUN_START "/usr/bin/my-run"
#endif
#ifndef GUARD_ACCESSIBLE
#define GUARD_ACCESSIBLE "/var/lib/my-guard/accessible"
#endif

static int is_terminal(const char *name)
{
	static const char *const terms[] = {
		"xterm", "uxterm", "my-term", "urxvt", "rxvt", "st", "alacritty", "kitty", "foot",
		"gnome-terminal", "gnome-terminal-server", "xfce4-terminal", "lxterminal", "sakura",
		"terminator", "tilix", "konsole", "mate-terminal", "qterminal", "terminology",
		"x-terminal-emulator", "guake", "tilda", "roxterm", "termite", "wezterm", "wezterm-gui",
	};

	for (size_t i = 0; i < G_N_ELEMENTS(terms); i++)
		if (!strcmp(name, terms[i]))
			return 1;
	return 0;
}

static int is_shell(const char *name)
{
	return !strcmp(name, "sh") || !strcmp(name, "ash") || !strcmp(name, "bash") ||
	       !strcmp(name, "dash") || !strcmp(name, "busybox") || !strcmp(name, "env");
}

/* Is PID a sandbox's own program: bubblewrap's child, or a shell's between? */
static int sandbox_top(pid_t pid)
{
	for (int depth = 0; depth < 6; depth++) {
		pid_t parent = parent_of(pid);
		char *name;
		int bwrap, shell;

		if (parent <= 1 || !(name = program_name(parent)))
			return 0;
		bwrap = !strcmp(name, "bwrap");
		shell = is_shell(name);
		g_free(name);
		if (bwrap)
			return 1;
		if (!shell)
			return 0;
		pid = parent;
	}
	return 0;
}

/* (1.16.0) Has ROOT ("" for the reader's own, or /proc/PID/root) GTK 2's
 * module of the at-spi bridge (gtk-2.0/modules/libatk-bridge.so; at-spi2-core
 * builds it, the image has it)? GTK 2 has no bridge of its own: it loads that
 * module (and gail) when GTK2_MODULES names them, which restart() and my-run
 * do while the reader runs. The image has no GTK 2 itself; a program may bring
 * its own */
static int gtk2_bridge(const char *root)
{
	static const char *const dirs[] = { "/usr/lib", "/lib", "/usr/lib64", "/lib64" };

	for (size_t i = 0; i < G_N_ELEMENTS(dirs); i++) {
		char *p = g_strconcat(root, dirs[i], "/gtk-2.0/modules/libatk-bridge.so", NULL);
		int ok = access(p, F_OK) == 0;

		g_free(p);
		if (ok)
			return 1;
	}
	return 0;
}

/* (1.11.0) Do the libraries in MAPS (a process' /proc/PID/maps) talk to the
 * accessibility bus? GTK 3 or 4, at-spi; Qt 5 or 6 (QtGui has Qt's AT-SPI
 * part; it talks only when accessibility is on: restart() and my-run switch
 * it on, QT_LINUX_ACCESSIBILITY_ALWAYS_ON).
 * 1.16.0: also EFL (Elementary has a bridge of its own and talks when
 * org.a11y.Status says a reader is on), Java with java-atk-wrapper (it loads
 * the at-spi bridge too), Chromium-based programs (Electron: the at-spi bridge
 * is among their libraries) and GTK 2 if ROOT has GTK 2's bridge module
 * (gtk2_bridge). *TERMINAL: 1 if a terminal's library is there (VTE, Qt's
 * qtermwidget); until 1.16.0 such a program didn't count at all, now the
 * reader leaves only one that runs a terminal (holds_pty). For one that
 * doesn't talk, *TOOLKIT names what it is drawn with, if that is known to
 * have nothing for a screen reader (GTK 2 without the module, FLTK, SDL, Tk,
 * Motif, Xaw, Java without the wrapper, plain X11), else NULL */
static int maps_talk_at_spi(const char *maps, const char *root, const char **toolkit, int *terminal)
{
	static const struct { const char *lib, *name; } silent[] = {
		{ "/libgtk-x11-2.0.so", "GTK 2" }, { "/libfltk", "FLTK" }, { "/libSDL", "SDL" },
		{ "/libtk8", "Tk" }, { "/libXm.so", "Motif" }, { "/libXaw", "Xaw" },
		{ "/libawt_xawt.so", "Java" }, { "/libX11.so", "X11" },
	};

	*toolkit = NULL;
	*terminal = strstr(maps, "/libvte") || strstr(maps, "/libqtermwidget");
	if (strstr(maps, "/libgtk-3.so") || strstr(maps, "/libgtk-4.so") ||
	    strstr(maps, "/libatk-bridge") || strstr(maps, "/libatspi.so") ||
	    strstr(maps, "/libQt5Gui.so") || strstr(maps, "/libQt6Gui.so") ||
	    strstr(maps, "/libelementary.so") || strstr(maps, "/libatk-wrapper.so"))
		return 1;
	if (strstr(maps, "/libgtk-x11-2.0.so") && gtk2_bridge(root))
		return 1;
	for (size_t i = 0; i < G_N_ELEMENTS(silent); i++)
		if (strstr(maps, silent[i].lib)) {
			*toolkit = silent[i].name;
			break;
		}
	return 0;
}

/* (1.16.0) Does process PID hold a terminal's master side (/dev/ptmx, or
 * /dev/pts/ptmx in a sandbox's own /dev)? Then a terminal runs in it, whose
 * shell and programs a restart would end. 1: yes, 0: no, -1: can't be read */
static int holds_pty(pid_t pid)
{
	char path[64];
	DIR *d;
	struct dirent *de;
	int r = 0;

	snprintf(path, sizeof path, "/proc/%d/fd", (int)pid);
	if (!(d = opendir(path)))
		return -1;
	while (!r && (de = readdir(d))) {
		char p[384], t[64];
		ssize_t n;

		if (de->d_name[0] == '.')
			continue;
		snprintf(p, sizeof p, "%s/%s", path, de->d_name);
		if ((n = readlink(p, t, sizeof t - 1)) <= 0)
			continue;
		t[n] = '\0';
		r = !strcmp(t, "/dev/ptmx") || !strcmp(t, "/dev/pts/ptmx");
	}
	closedir(d);
	return r;
}

#ifndef POWER_HELPER
#define POWER_HELPER "/usr/bin/my-power"
#endif

/* (1.16.0) What "my-power libs PID" (setuid root) says about process PID,
 * whose /proc/PID/maps its user can't read (a guarded program): its toolkit
 * libraries, one "/NAME" per line, which maps_talk_at_spi reads like maps;
 * *PTY: 1 if it holds a terminal (holds_pty). NULL: no answer. (SIGCHLD is
 * held meanwhile: reap() would take the helper's exit status) */
static char *helper_libs(pid_t pid, int *pty)
{
	char num[16];
	int fds[2], status = 0;
	pid_t child;
	sigset_t block, old;
	GString *out;
	ssize_t n;
	char buf[1024];

	*pty = -1;
	if (access(POWER_HELPER, X_OK) != 0 || pipe(fds) != 0)
		return NULL;
	snprintf(num, sizeof num, "%d", (int)pid);
	sigemptyset(&block);
	sigaddset(&block, SIGCHLD);
	sigprocmask(SIG_BLOCK, &block, &old);
	if ((child = fork()) == 0) {
		int null = open("/dev/null", O_RDWR);

		sigprocmask(SIG_SETMASK, &old, NULL);
		dup2(fds[1], 1);
		if (null >= 0) {
			dup2(null, 0);
			dup2(null, 2);
		}
		close(fds[0]);
		close(fds[1]);
		execl(POWER_HELPER, POWER_HELPER, "libs", num, (char *)NULL);
		_exit(127);
	}
	close(fds[1]);
	out = g_string_new(NULL);
	while (child > 0 && out->len < 65536 && (n = read(fds[0], buf, sizeof buf)) != 0) {
		if (n < 0) {
			if (errno == EINTR)
				continue;
			break;
		}
		g_string_append_len(out, buf, n);
	}
	close(fds[0]);
	if (child > 0)
		while (waitpid(child, &status, 0) < 0 && errno == EINTR)
			;
	sigprocmask(SIG_SETMASK, &old, NULL);
	if (child <= 0 || !WIFEXITED(status) || WEXITSTATUS(status) != 0) {
		g_string_free(out, TRUE);
		return NULL;
	}
	g_string_prepend_c(out, '\n');
	*pty = strstr(out->str, "\npty\n") != NULL;
	return g_string_free(out, FALSE);
}

/* Does PID (started as ARGV0) talk to the accessibility bus? 1: yes, 0: no.
 * (1.16.0) *TOOLKIT, *TERMINAL as maps_talk_at_spi's; *PTY as holds_pty's.
 * The running process' libraries count (/proc/PID/maps: also those it opened
 * by a name it put together at run time); a guarded program's, which its user
 * can't read, through my-power libs; only without an answer from either
 * my-guard's list (what the program names on disk; a line "PATH terminal" for
 * one with a terminal's library) */
static int talks_at_spi(pid_t pid, const char *argv0, const char **toolkit, int *terminal, int *pty)
{
	char path[64], root[64], *maps = NULL, *list = NULL;
	int r = 0;

	*toolkit = NULL;
	*terminal = 0;
	*pty = -1;
	snprintf(path, sizeof path, "/proc/%d/maps", (int)pid);
	snprintf(root, sizeof root, "/proc/%d/root", (int)pid);
	if (g_file_get_contents(path, &maps, NULL, NULL) && *maps) {
		r = maps_talk_at_spi(maps, access(root, X_OK) == 0 ? root : "", toolkit, terminal);
		*pty = holds_pty(pid);
		g_free(maps);
		return r;
	}
	g_free(maps);
	/* (not readable: a guarded program; 1.16.0: the root helper; the sandbox
	 * has the system's /usr, so GTK 2's module is looked for here) */
	if ((maps = helper_libs(pid, pty))) {
		r = maps_talk_at_spi(maps, "", toolkit, terminal);
		g_free(maps);
		return r;
	}
	/* (my-guard's list of them) */
	if (argv0[0] == '/' && g_file_get_contents(GUARD_ACCESSIBLE, &list, NULL, NULL)) {
		char **lines = g_strsplit(list, "\n", -1);

		for (int i = 0; lines[i] && !r; i++) {
			char **w = g_strsplit_set(g_strstrip(lines[i]), " \t", -1);

			if (w[0] && !strcmp(w[0], argv0)) {
				r = 1;
				*terminal = w[1] && !strcmp(w[1], "terminal");
			}
			g_strfreev(w);
		}
		g_strfreev(lines);
	}
	g_free(list);
	return r;
}

/* The title of window W, or NULL */
static char *window_title(Window w)
{
	char *title = x_text(w, a_name);

	if (!title) {
		XTextProperty tp;

		if (XGetWMName(dpy, w, &tp) && tp.value) {
			title = g_strndup((char *)tp.value, tp.nitems);
			XFree(tp.value);
		}
	}
	return title;
}

/* How many windows on the screen process PID (named NAME) has; *DIRTY: 1 if
 * one's title has a "*" ((1.17.0) or a "●", VS Code's and other Electron
 * programs' sign of unsaved changes). A program in a sandbox names its windows with the
 * PID it has in there (_NET_WM_PID), which programs in other sandboxes may
 * have too (the first program in each is 2): then its window must be named
 * like it (WM_CLASS, as GTK does: "mousepad", "Mousepad") */
static int program_windows(pid_t pid, const char *name, int *dirty)
{
	Atom a_list = XInternAtom(dpy, "_NET_CLIENT_LIST", False), type;
	int format, inner = inner_pid((guint)pid), count = 0;
	unsigned long n = 0, left;
	unsigned char *data = NULL;

	*dirty = 0;
	if (XGetWindowProperty(dpy, root, a_list, 0, 4096, False, XA_WINDOW, &type, &format,
	                       &n, &left, &data) != Success || !data || format != 32) {
		if (data)
			XFree(data);
		return 0;
	}
	for (unsigned long i = 0; i < n; i++) {
		Window w = ((Window *)data)[i];
		unsigned char *pd = NULL;
		unsigned long pn, pl;
		int pf, wpid = 0, ok;
		Atom pt;
		char *title;

		if (XGetWindowProperty(dpy, w, a_pid, 0, 1, False, XA_CARDINAL, &pt, &pf,
		                       &pn, &pl, &pd) == Success && pd && pn == 1 && pf == 32)
			wpid = (int)*(unsigned long *)pd;
		if (pd)
			XFree(pd);
		if (wpid <= 0 || (wpid != (int)pid && wpid != inner))
			continue;
		ok = wpid == (int)pid;
		if (!ok) {
			XClassHint ch = { NULL, NULL };

			if (XGetClassHint(dpy, w, &ch)) {
				ok = (ch.res_name && !g_ascii_strcasecmp(ch.res_name, name)) ||
				     (ch.res_class && !g_ascii_strcasecmp(ch.res_class, name));
				if (ch.res_name)
					XFree(ch.res_name);
				if (ch.res_class)
					XFree(ch.res_class);
			}
		}
		if (!ok)
			continue;
		count++;
		if ((title = window_title(w)) && (strchr(title, '*') || strstr(title, "\xe2\x97\x8f")))
			*dirty = 1;
		g_free(title);
	}
	XFree(data);
	return count;
}

/* (1.16.0) How many windows on the screen name no PID at all (no
 * _NET_WM_PID: Xt, so Xaw and Motif programs like xcalc, doesn't set it) and
 * are named like NAME (WM_CLASS). Only for saying that the reader can't read
 * such a program: no window of it tells which process it is, so it isn't
 * restarted by this */
static int unnamed_windows(const char *name)
{
	Atom a_list = XInternAtom(dpy, "_NET_CLIENT_LIST", False), type;
	int format, count = 0;
	unsigned long n = 0, left;
	unsigned char *data = NULL;

	if (XGetWindowProperty(dpy, root, a_list, 0, 4096, False, XA_WINDOW, &type, &format,
	                       &n, &left, &data) != Success || !data || format != 32) {
		if (data)
			XFree(data);
		return 0;
	}
	for (unsigned long i = 0; i < n; i++) {
		Window w = ((Window *)data)[i];
		unsigned char *pd = NULL;
		unsigned long pn = 0, pl;
		int pf;
		Atom pt = None;
		XClassHint ch = { NULL, NULL };

		XGetWindowProperty(dpy, w, a_pid, 0, 1, False, AnyPropertyType, &pt, &pf, &pn, &pl, &pd);
		if (pd)
			XFree(pd);
		if (pt != None)
			continue;
		if (XGetClassHint(dpy, w, &ch)) {
			if ((ch.res_name && !g_ascii_strcasecmp(ch.res_name, name)) ||
			    (ch.res_class && !g_ascii_strcasecmp(ch.res_class, name)))
				count++;
			if (ch.res_name)
				XFree(ch.res_name);
			if (ch.res_class)
				XFree(ch.res_class);
		}
	}
	XFree(data);
	return count;
}

/* Has PROGRAM a line in the permissions file (Settings, Permissions)? Only
 * then does my-run put it into a sandbox again (it looks the program up by
 * its name: a program that a script or an interpreter runs has another one,
 * and would come back without its sandbox) */
static int has_permissions(const char *program)
{
	/* (1.10.0: root's file, as my-run reads it) */
	char *path = g_build_filename("/var/lib/my-distro/permissions", g_get_user_name(), NULL);
	char *data = NULL, **lines;
	int r = 0;

	if (g_file_get_contents(path, &data, NULL, NULL)) {
		lines = g_strsplit(data, "\n", -1);
		for (int i = 0; lines[i] && !r; i++) {
			char **w = g_strsplit_set(g_strstrip(lines[i]), " \t", -1);

			r = w[0] && w[0][0] != '#' && !strcmp(w[0], program) && w[1];
			g_strfreev(w);
		}
		g_strfreev(lines);
	}
	g_free(data);
	g_free(path);
	return r;
}

/* Is PATH one of my-guard's guards ("# my-run guard" in its second line)? A
 * my-sandbox mark comes only with one: my-sandbox hands a guarded program
 * to my-guard-exec, and it to my-run (else it makes its sandbox itself,
 * without the mark) */
static int is_guard(const char *path)
{
	char buf[128] = "";
	FILE *f = path[0] == '/' ? fopen(path, "r") : NULL;
	size_t n;

	if (!f)
		return 0;
	n = fread(buf, 1, sizeof buf - 1, f);
	buf[n] = '\0';
	fclose(f);
	return strstr(buf, "\n# my-run guard") != NULL;
}

/* Process PID's real user */
static uid_t user_of(pid_t pid)
{
	char path[64], *status = NULL, *p;
	uid_t uid = (uid_t)-1;
	unsigned int u;

	snprintf(path, sizeof path, "/proc/%d/status", (int)pid);
	if (g_file_get_contents(path, &status, NULL, NULL) && (p = strstr(status, "\nUid:")) &&
	    sscanf(p + strlen("\nUid:"), "%u", &u) == 1)
		uid = (uid_t)u;
	g_free(status);
	return uid;
}

/* --- Programs under an interpreter (1.11.0) --------------------------------------------- */

/* A script's program is its interpreter: the kernel starts a script
 * ("#!/usr/bin/python3" in its first line) as "/usr/bin/python3 SCRIPT
 * ARGS", and that is the command line the reader finds. Until 1.10.0 such
 * a program wasn't started again: by the interpreter's name my-run finds
 * no permissions line (yours names the script), so it would have come back
 * without its sandbox. Now the reader starts the script itself again, the
 * way it was started (the kernel puts the interpreter back in front):
 *   - only if the script's path is a full one (it must name the same file
 *     in the sandbox that comes back), without "..", the file there (as
 *     the sandbox sees it: /proc/PID/root) begins with "#!" and names the
 *     same interpreter, directly (with the same option, if any) or through
 *     env. Its name is the script's: my-run finds your permissions line by
 *     it, as when you started it
 *   - a guarded script (a Start menu program) runs from the open file
 *     my-guard-exec handed over (/proc/self/fd/N), which is gone: it is
 *     started again by its guard's path, which my-run gave bubblewrap as
 *     the program's name (--argv0 GUARD) and which the kernel drops from a
 *     script's command line; the reader takes it from bubblewrap's
 *   - an interpreter you started yourself with a permissions line of its
 *     own ("my-run python3 /path/tool.py") comes back as before, with its
 *     whole command line
 * Its window names it after its script (GTK takes the program's name from
 * the script's path). Code given on the command line (-c, -e, -m), a
 * relative path or a script that doesn't name its interpreter can't be
 * started again: the reader says so and asks you to close it and open it
 * again.
 * 1.16.0: a relative path (or one with "..") is made full with the folder
 * the process is in, if that names the same file (script_path). And the
 * others come back as they were: the same command line (the code is in
 * it), folder and environment (/proc/PID/environ), with the permissions of
 * the program the sandbox was made for, which my-run now notes in
 * bubblewrap's command line (--setenv MY_RUN_PROGRAM NAME) and takes with
 * "my-run --as NAME --cwd DIR".
 * 1.17.0: code read from standard input or from an open file (python3 <
 * tool.py, python3 /dev/fd/3) comes back when that is a regular file still
 * there under its name, in a place a new sandbox has too (fd_code_argv): a
 * shell opens it on the same descriptor again. A my-sandbox sandbox's
 * scripts come back in it: a guarded program's sandbox (my-run --as NAME
 * --sandbox=OPTS: its permissions and my-sandbox's limits, as my-guard-exec
 * gave them), my-sandbox's own (it names itself now: MY_SANDBOX_PROGRAM;
 * my-sandbox --as NAME --cwd DIR). A sandbox of my-run's from before 1.16.0
 * (no MY_RUN_PROGRAM) by the program found in bubblewrap's command line
 * (bwrap_program). Still left (and said): code from a pipe (python3 <(...)),
 * a terminal or a deleted file. */

static int is_interpreter(const char *name)
{
	static const char *const names[] = {
		"python", "perl", "ruby", "php", "node", "nodejs", "lua", "luajit", "gjs",
		"tclsh", "wish", "guile",
	};

	for (size_t i = 0; i < G_N_ELEMENTS(names); i++) {
		size_t n = strlen(names[i]);

		/* (with a version: python3, python3.12, lua5.4) */
		if (!strncmp(name, names[i], n) && !name[n + strspn(name + n, "0123456789.")])
			return 1;
	}
	return 0;
}

static const char *base_name(const char *path)
{
	const char *b = strrchr(path, '/');

	return b ? b + 1 : path;
}

/* Does the first line LINE of a script ("#!...", without the newline) start
 * it with interpreter INTERP (a name, no folder) and OPTS (the words
 * between the interpreter and the script in its command line, NOPTS of
 * them)? Directly ("#!/usr/bin/python3", the kernel passes the rest of the
 * line as one word: it must be OPTS), or through env ("#!/usr/bin/env
 * python3"; "env -S" splits options itself: any) */
static int shebang_starts(const char *line, const char *interp, char **opts, int nopts)
{
	char **w;
	int r = 0;

	if (strncmp(line, "#!", 2))
		return 0;
	line += 2;
	line += strspn(line, " \t");
	w = g_strsplit_set(line, " \t", 2);
	if (!w[0] || !*w[0]) {
		g_strfreev(w);
		return 0;
	}
	if (!strcmp(base_name(w[0]), "env")) {
		char **e = g_strsplit_set(w[1] ? w[1] : "", " \t", -1);

		for (int i = 0; e[i]; i++) {
			if (!*e[i] || e[i][0] == '-' || strchr(e[i], '='))
				continue;                     /* (env's options, VAR=VALUE) */
			r = !strcmp(base_name(e[i]), interp);
			break;
		}
		g_strfreev(e);
	} else if (!strcmp(base_name(w[0]), interp)) {
		char *opt = w[1] ? g_strstrip(w[1]) : NULL;

		r = (opt && *opt) ? (nopts == 1 && !strcmp(opts[0], opt)) : nopts == 0;
	}
	g_strfreev(w);
	return r;
}

/* The value of "--argv0 NAME" in the command line of bubblewrap, one of
 * PID's parents (my-run names a guarded program after its guard so), or NULL */
static char *bwrap_argv0(pid_t pid)
{
	char *found = NULL;

	for (int depth = 0; depth < 8 && pid > 1 && !found; depth++) {
		char *data;
		gsize len = 0;

		pid = parent_of(pid);
		if (pid <= 1 || !(data = cmdline_of(pid, &len)))
			continue;
		if (!strcmp(base_name(data), "bwrap"))
			for (gsize i = 0; i < len && !found; i += strlen(data + i) + 1)
				if (!strcmp(data + i, "--argv0")) {
					gsize v = i + strlen(data + i) + 1;

					if (v < len && data[v])
						found = g_strdup(data + v);
				}
		g_free(data);
	}
	return found;
}

/* (1.16.0) The full path of script PATH that process PID runs, as its
 * sandbox sees it, or NULL. A full one without ".." as it is (until 1.16.0
 * the only kind). A relative one is made full with the folder the process
 * is in now (/proc/PID/cwd, as the sandbox names it), and ".." taken out by
 * the words (so is one in a full path); such a path is taken only if it is
 * the same file as the one PATH names from there (/proc/PID/cwd/PATH, or
 * /proc/PID/root/PATH: the same device and inode), so a link before a "..",
 * a folder that was deleted or one outside the sandbox's root doesn't lead
 * to another file */
static char *script_path(pid_t pid, const char *path)
{
	char link[4096], *joined, *full, *via, *as;
	char **words;
	GPtrArray *keep;
	struct stat a, b;
	ssize_t n;
	int ok;

	if (!*path || strchr(path, '\n'))
		return NULL;
	if (path[0] == '/' && !strstr(path, "/../") && !g_str_has_suffix(path, "/..") &&
	    !strstr(path, "/./") && !g_str_has_suffix(path, "/."))
		return g_strdup(path);
	if (path[0] == '/') {
		joined = g_strdup(path);
		via = g_strdup_printf("/proc/%d/root%s", (int)pid, path);
	} else {
		char cwd[64];

		snprintf(cwd, sizeof cwd, "/proc/%d/cwd", (int)pid);
		if ((n = readlink(cwd, link, sizeof link - 1)) <= 0)
			return NULL;
		link[n] = '\0';
		if (link[0] != '/' || g_str_has_suffix(link, " (deleted)"))
			return NULL;
		joined = g_strconcat(link, "/", path, NULL);
		via = g_strdup_printf("/proc/%d/cwd/%s", (int)pid, path);
	}
	words = g_strsplit(joined, "/", -1);
	keep = g_ptr_array_new();
	for (int i = 0; words[i]; i++) {
		if (!*words[i] || !strcmp(words[i], "."))
			continue;
		if (!strcmp(words[i], "..")) {
			if (keep->len)
				g_ptr_array_remove_index(keep, keep->len - 1);
			continue;
		}
		g_ptr_array_add(keep, words[i]);
	}
	g_ptr_array_add(keep, NULL);
	full = g_strjoinv("/", (char **)keep->pdata);
	g_ptr_array_free(keep, TRUE);
	g_strfreev(words);
	g_free(joined);
	joined = g_strconcat("/", full, NULL);
	g_free(full);
	full = joined;
	as = g_strdup_printf("/proc/%d/root%s", (int)pid, full);
	ok = stat(via, &a) == 0 && stat(as, &b) == 0 && a.st_dev == b.st_dev && a.st_ino == b.st_ino;
	g_free(via);
	g_free(as);
	if (!ok) {
		g_free(full);
		return NULL;
	}
	return full;
}

/* Interpreter process PID's script (ARGS: its command line, the
 * interpreter first), to start again by itself (see above): its path (or
 * its guard's); *AT: the script's place in ARGS (its arguments follow).
 * NULL: it can't be. (1.16.0) A relative path or one with "..": made full,
 * script_path */
static char *interpreted_script(pid_t pid, char **args, int *at)
{
	char *path, line[512] = "", *script = NULL, *full;
	FILE *f;
	int k;

	for (k = 1; args[k] && args[k][0] == '-'; k++)
		if (!strcmp(args[k], "-c") || !strcmp(args[k], "-e") || !strcmp(args[k], "-E") ||
		    !strcmp(args[k], "-m") || !strcmp(args[k], "-") || !strcmp(args[k], "-r"))
			return NULL;                      /* (code, a module or stdin, no script) */
	if (!args[k])
		return NULL;
	*at = k;
	if (g_str_has_prefix(args[k], "/proc/self/fd/") || g_str_has_prefix(args[k], "/dev/fd/")) {
		char *guard = bwrap_argv0(pid);

		if (guard && is_guard(guard))
			return guard;
		g_free(guard);
		return NULL;
	}
	if (!(full = script_path(pid, args[k])))
		return NULL;
	/* (the file the sandbox has at that path; 1.16.0: one that may be
	 * started, as my-run starts it by its path) */
	path = g_strdup_printf("/proc/%d/root%s", (int)pid, full);
	if (access(path, X_OK) == 0 && (f = fopen(path, "r"))) {
		struct stat st;

		if (fstat(fileno(f), &st) == 0 && S_ISREG(st.st_mode) && fgets(line, sizeof line, f)) {
			line[strcspn(line, "\r\n")] = '\0';
			if (shebang_starts(line, base_name(args[0]), args + 1, k - 1))
				script = g_strdup(full);
		}
		fclose(f);
	}
	g_free(path);
	g_free(full);
	return script;
}

/* (1.16.0) An interpreter's command line ARGS that can run again as it is:
 * the code is in it (-c CODE; -e, -E for Perl, Ruby, Node.js; -r for PHP;
 * -m MODULE) or it names a script file (by any path: it starts in the same
 * folder). Not one that read its code from standard input ("-", or nothing
 * named) or from an open file (/proc/self/fd/N), which are gone. Its option
 * word, if any, in *CODE ("-c"; NULL else) */
static int argv_runs_again(char **args, const char **code)
{
	int k;

	*code = NULL;
	for (k = 1; args[k] && args[k][0] == '-' && args[k][1]; k++)
		if (!strcmp(args[k], "-c") || !strcmp(args[k], "-e") || !strcmp(args[k], "-E") ||
		    !strcmp(args[k], "-m") || !strcmp(args[k], "-r")) {
			*code = args[k];
			return args[k + 1] != NULL;
		}
	if (!args[k] || !strcmp(args[k], "-"))
		return 0;
	return !g_str_has_prefix(args[k], "/proc/") && !g_str_has_prefix(args[k], "/dev/fd/");
}

/* (1.16.0) Process PID's environment (/proc/PID/environ) to start it again
 * with, without what its sandbox put there (my-run sets that again), or
 * NULL if it can't be read. (1.18.0) XAUTHORITY is the reader's own (the
 * session's cookie file): a sandbox's names its copy in the sandbox's /tmp,
 * which isn't there outside it, and my-run would find no cookie to bind */
static char **process_environ(pid_t pid)
{
	static const char *const drop[] = {
		"MY_RUN_SANDBOX=", "MY_RUN_PROGRAM=", "MY_READER_RUNS=", "AT_SPI_BUS_ADDRESS=", "MY_GUARD_ALSO=",
		"MY_SANDBOX_PROGRAM=", "XAUTHORITY=", "MY_A11Y_BUS=",
	};
	const char *xa = getenv("XAUTHORITY");
	char path[64], *data = NULL;
	gsize len = 0;
	GPtrArray *a;

	snprintf(path, sizeof path, "/proc/%d/environ", (int)pid);
	if (!g_file_get_contents(path, &data, &len, NULL) || !len) {
		g_free(data);
		return NULL;
	}
	a = g_ptr_array_new();
	for (gsize i = 0; i < len; i += strlen(data + i) + 1) {
		const char *e = data + i;
		size_t d;

		if (!strchr(e, '=') || e[0] == '=')
			continue;
		for (d = 0; d < G_N_ELEMENTS(drop); d++)
			if (g_str_has_prefix(e, drop[d]))
				break;
		if (d == G_N_ELEMENTS(drop))
			g_ptr_array_add(a, g_strdup(e));
	}
	g_free(data);
	if (xa && *xa)
		g_ptr_array_add(a, g_strconcat("XAUTHORITY=", xa, NULL));
	g_ptr_array_add(a, NULL);
	return (char **)g_ptr_array_free(a, FALSE);
}

/* (1.17.0) Is PATH (as a sandbox names it) in a place that a new sandbox of
 * the same kind has too: the home folder (or the folder shown there, and
 * Downloads) and the system's folders bound into it (/usr, /etc, /var, /bin,
 * /sbin, /lib)? Not the sandbox's own /tmp, /run or another folder of its
 * own, which a new sandbox has empty */
static int lasting_place(const char *path)
{
	static const char *const dirs[] = { "/usr/", "/etc/", "/var/", "/bin/", "/sbin/", "/lib/" };
	const char *home = g_get_home_dir();
	size_t n = home ? strlen(home) : 0;

	if (path[0] != '/' || strstr(path, "/../") || strstr(path, "/./") || strstr(path, "//"))
		return 0;
	if (n > 1 && home[0] == '/' && !strncmp(path, home, n) && path[n] == '/' && path[n + 1])
		return 1;
	for (size_t i = 0; i < G_N_ELEMENTS(dirs); i++)
		if (g_str_has_prefix(path, dirs[i]) && path[strlen(dirs[i])])
			return 1;
	return 0;
}

/* (1.17.0) An interpreter's command line ARGS (process PID's) that reads its
 * code from standard input (nothing named, "-", /dev/stdin) or from an open
 * file (/dev/fd/N, /proc/self/fd/N; N 0 to 9): the same command line again,
 * with a shell that opens that file on the same descriptor first
 *     /bin/sh -c 'exec "$@" 3<"$0"' FILE python3 /dev/fd/3 ARGS...
 * if the descriptor (/proc/PID/fd/N) is a regular file still there under its
 * name (not " (deleted)"; that path in the process' root is the same device
 * and inode) and, for a sandbox (SANDBOXED), in a place a new one has too
 * (lasting_place). NULL: not such a command line, or its code can't be had
 * again (a pipe: python3 <(...), a terminal, a deleted file, /tmp in a
 * sandbox) */
static char **fd_code_argv(pid_t pid, char **args, int sandboxed)
{
	char p[64], target[4096], *in_root;
	struct stat a, b;
	ssize_t n;
	int k, fd = -1, same;
	GPtrArray *v;

	for (k = 1; args[k] && args[k][0] == '-' && args[k][1]; k++)
		if (!strcmp(args[k], "-c") || !strcmp(args[k], "-e") || !strcmp(args[k], "-E") ||
		    !strcmp(args[k], "-m") || !strcmp(args[k], "-r"))
			return NULL;                      /* (code in the command line) */
	if (!args[k] || !strcmp(args[k], "-") || !strcmp(args[k], "/dev/stdin")) {
		fd = 0;
	} else {
		const char *d = g_str_has_prefix(args[k], "/dev/fd/") ? args[k] + strlen("/dev/fd/") :
		                g_str_has_prefix(args[k], "/proc/self/fd/") ? args[k] + strlen("/proc/self/fd/") :
		                NULL;

		if (d && d[0] >= '0' && d[0] <= '9' && !d[1])
			fd = d[0] - '0';
	}
	if (fd < 0)
		return NULL;
	snprintf(p, sizeof p, "/proc/%d/fd/%d", (int)pid, fd);
	if ((n = readlink(p, target, sizeof target - 1)) <= 0)
		return NULL;
	target[n] = '\0';
	if (target[0] != '/' || strchr(target, '\n') || g_str_has_suffix(target, " (deleted)"))
		return NULL;
	if (sandboxed && !lasting_place(target))
		return NULL;
	in_root = g_strdup_printf("/proc/%d/root%s", (int)pid, target);
	same = stat(p, &a) == 0 && S_ISREG(a.st_mode) && stat(in_root, &b) == 0 &&
	       a.st_dev == b.st_dev && a.st_ino == b.st_ino;
	g_free(in_root);
	if (!same)
		return NULL;
	v = g_ptr_array_new();
	g_ptr_array_add(v, g_strdup("/bin/sh"));
	g_ptr_array_add(v, g_strdup("-c"));
	g_ptr_array_add(v, fd ? g_strdup_printf("exec \"$@\" %d<\"$0\"", fd) : g_strdup("exec \"$@\" <\"$0\""));
	g_ptr_array_add(v, g_strdup(target));
	for (int i = 0; args[i]; i++)
		g_ptr_array_add(v, g_strdup(args[i]));
	g_ptr_array_add(v, NULL);
	return (char **)g_ptr_array_free(v, FALSE);
}

/* (1.17.0) Is NAME one that my-run and my-sandbox give a sandbox's program
 * (MY_RUN_PROGRAM's rule: letters, digits, . _ + -, not starting with .)? */
static int program_name_ok(const char *name)
{
	if (!name || !*name || name[0] == '.')
		return 0;
	for (const char *c = name; *c; c++)
		if (!g_ascii_isalnum(*c) && !strchr("._+-", *c))
			return 0;
	return 1;
}

/* (1.17.0) The program a sandbox of my-run's (one of PID's parents is its
 * bubblewrap, with my-run's mark) was made for, from bubblewrap's command
 * line, for a sandbox from before 1.16.0 that doesn't name it
 * (MY_RUN_PROGRAM). The way my-run found it (since 1.9.0 its options end
 * with "--chdir HOME" and the command follows): the command's first word,
 * without its folder; a Start menu command (my-run --menu: "sh -c
 * COMMAND", sh without a folder) by COMMAND's first word; a guarded program
 * (/proc/self/fd/N) by its guard (--argv0 GUARD). NULL if there is none or
 * it isn't a name my-run would give */
static char *bwrap_program(pid_t pid)
{
	char *found = NULL;

	for (int depth = 0; depth < 8 && pid > 1; depth++) {
		char *data;
		gsize len = 0;
		GPtrArray *w;
		const char *argv0 = NULL, *first = NULL;
		int marked = 0, cmd = -1;

		pid = parent_of(pid);
		if (pid <= 1 || !(data = cmdline_of(pid, &len)))
			continue;
		if (strcmp(base_name(data), "bwrap")) {
			g_free(data);
			continue;
		}
		w = g_ptr_array_new();
		for (gsize i = 0; i < len; i += strlen(data + i) + 1)
			g_ptr_array_add(w, data + i);
		for (guint i = 1; i < w->len && cmd < 0; i++) {
			const char *x = w->pdata[i];

			if (!strcmp(x, "--setenv") && i + 1 < w->len && !strcmp(w->pdata[i + 1], "MY_RUN_SANDBOX"))
				marked = 1;
			else if (!strcmp(x, "--argv0") && i + 1 < w->len)
				argv0 = w->pdata[i + 1];
			else if (!strcmp(x, "--chdir"))
				cmd = (int)i + 2;
		}
		if (marked && cmd > 0 && (guint)cmd < w->len) {
			const char *c = w->pdata[cmd];

			if (g_str_has_prefix(c, "/proc/self/fd/")) {
				first = argv0;
			} else if (!strcmp(c, "sh") && (guint)cmd + 2 < w->len && !strcmp(w->pdata[cmd + 1], "-c")) {
				/* (the menu's command: its first word, up to a space) */
				char *word = g_strndup(w->pdata[cmd + 2], strcspn(w->pdata[cmd + 2], " "));

				found = g_strdup(base_name(word));
				g_free(word);
			} else {
				first = c;
			}
			if (first)
				found = g_strdup(base_name(first));
		}
		g_ptr_array_free(w, TRUE);
		g_free(data);
		if (marked)
			break;                            /* (the sandbox's own bubblewrap) */
	}
	if (found && !program_name_ok(found)) {
		g_free(found);
		found = NULL;
	}
	return found;
}

/* (1.17.0) Does my-guard's list (GUARD_ACCESSIBLE) give the guarded program
 * ARGV0 the word WORD after its name ("terminal", "electron")? */
static int guard_list_says(const char *argv0, const char *word)
{
	char *list = NULL;
	int r = 0;

	if (argv0[0] != '/' || !g_file_get_contents(GUARD_ACCESSIBLE, &list, NULL, NULL))
		return 0;
	{
		char **lines = g_strsplit(list, "\n", -1);

		for (int i = 0; lines[i] && !r; i++) {
			char **w = g_strsplit_set(g_strstrip(lines[i]), " \t", -1);

			if (w[0] && !strcmp(w[0], argv0))
				for (int j = 1; w[j] && !r; j++)
					r = !strcmp(w[j], word);
			g_strfreev(w);
		}
		g_strfreev(lines);
	}
	g_free(list);
	return r;
}

/* (1.17.0) Is process PID (its program EXE, "" if that can't be read;
 * started as ARGV0) an Electron program? Electron's resources are next to its
 * program: resources/app.asar (a packed program), default_app.asar (Electron
 * itself, which runs the app named on its command line), electron.asar
 * (older ones) or resources/app/package.json (one not packed); looked for in
 * the process' root (a sandbox's). A guarded one (its EXE is root's) by
 * my-guard's list, which notes "electron" for those. Chromium itself is
 * known by its program (is_chromium_exe), before this */
static int is_electron(pid_t pid, const char *exe, const char *argv0)
{
	static const char *const marks[] = {
		"resources/app.asar", "resources/default_app.asar", "resources/electron.asar",
		"resources/app/package.json",
	};
	int r = 0;

	if (exe && exe[0] == '/') {
		char *dir = g_strdup(exe), *slash;

		if (g_str_has_suffix(dir, " (deleted)"))
			dir[strlen(dir) - strlen(" (deleted)")] = '\0';
		if ((slash = strrchr(dir, '/')))
			*slash = '\0';
		for (size_t i = 0; i < G_N_ELEMENTS(marks) && !r; i++) {
			char *p = g_strdup_printf("/proc/%d/root%s/%s", (int)pid, dir, marks[i]);
			struct stat st;

			r = stat(p, &st) == 0 && S_ISREG(st.st_mode);
			g_free(p);
		}
		g_free(dir);
	}
	return r || guard_list_says(argv0, "electron");
}

/* (1.17.0) Chromium's accessibility switch in ARGS (taken), after the
 * program; a new list. Chromium's switches count anywhere before "--" */
static char **with_accessibility(char **args)
{
	GPtrArray *a = g_ptr_array_new();

	for (int i = 0; args[i]; i++)
		if (!strcmp(args[i], "--force-renderer-accessibility"))
			return args;
	g_ptr_array_add(a, g_strdup(args[0]));
	g_ptr_array_add(a, g_strdup("--force-renderer-accessibility"));
	for (int i = 1; args[i]; i++)
		g_ptr_array_add(a, g_strdup(args[i]));
	g_ptr_array_add(a, NULL);
	g_strfreev(args);
	return (char **)g_ptr_array_free(a, FALSE);
}

/* (1.17.0) Does a process below PID (its children, theirs, ...) hold a
 * terminal (holds_pty)? An Electron program runs its terminals in a helper
 * of its own (VS Code's pty host), which its restart ends too */
static int tree_holds_pty(pid_t pid)
{
	DIR *d = opendir("/proc");
	struct dirent *de;
	int r = 0;

	if (!d)
		return -1;
	while (!r && (de = readdir(d))) {
		pid_t q = (pid_t)atoi(de->d_name), up = q;

		if (q <= 0 || q == pid)
			continue;
		for (int depth = 0; depth < 16 && up > 1; depth++)
			if ((up = parent_of(up)) == pid) {
				r = holds_pty(q) == 1;
				break;
			}
	}
	closedir(d);
	return r;
}

/* (1.17.0) Is PID in a sandbox, when its mount namespace can't be read (a
 * guarded program's /proc/PID/ns is root's)? Then one of its parents is
 * bubblewrap */
static int under_bwrap(pid_t pid)
{
	for (int depth = 0; depth < 8 && pid > 1; depth++) {
		char *name;
		int b;

		if ((pid = parent_of(pid)) <= 1 || !(name = program_name(pid)))
			return 0;
		b = !strcmp(name, "bwrap");
		g_free(name);
		if (b)
			return 1;
	}
	return 0;
}

/* --- Chromium and Electron programs that need no restart (1.19.0) ------------------------ */

/* Chromium, and what is made with it (Electron), decides as it starts whether
 * it goes to the accessibility bus at all: with ACCESSIBILITY_ENABLED=1
 * (atk_util_auralinux.cc, ShouldEnableAccessibility; Electron uses the same
 * code) it does. Its windows are on the bus then, but not yet its pages: it
 * makes those only for a program that asks for what a screen reader asks
 * for, a window's attributes or relations (ax_platform_node_auralinux.cc,
 * AtkGetAttributes: "Enables AX mode ... Orca does, which is why it's a good
 * signal"). The reader never did, so until 1.18.0 it took Chromium for a
 * program that has to be started again. Now the session has that variable
 * from its start (session-env; my-run's and my-sandbox's sandboxes too), and
 * the reader asks each such program: as it is switched on, and later as
 * windows open. The pages come a moment later, nothing is lost. Only one
 * that isn't on the bus (started without the variable), or whose pages don't
 * come within PAGE_TRIES looks, 4 s apart, is started again as before.
 * Newer ones (tried: Chromium 156) describe the pages without their lines
 * then (a wrapped paragraph or text field is read as one line), except for
 * the one screen reader they know: they look for a process of the user with
 * the word "orca" in its command line (DiscoverOrca in browser_accessibility_
 * state_impl_auralinux.cc). So the reader runs as "my-reader orca" (main),
 * and bubblewrap, which is all of it that a sandbox sees, has the word in its
 * command line (a11y-start). */
#define PAGE_TRIES 8

enum { WAITS = 1, READS, NO_PAGES };    /* a program that was asked */
static GHashTable *asked;               /* its PID on the bus -> one of those, looks << 4 */

/* The looks of restart_browsers at the programs: as the reader is switched
 * on; only at those that were asked and show no pages; only at Electron
 * programs, as windows open */
enum { AT_START, AFTER_ASKING, NEW_WINDOWS };
static gboolean restart_browsers(gpointer pass);

/* Does APP show a page (a web document)? */
static int has_page(AtspiAccessible *app)
{
	GQueue todo = G_QUEUE_INIT;
	int found = 0, looked = 0;

	g_queue_push_tail(&todo, g_object_ref(app));
	while (!g_queue_is_empty(&todo)) {
		AtspiAccessible *a = g_queue_pop_head(&todo);

		if (!found && ++looked < 1500) {
			if (atspi_accessible_get_role(a, NULL) == ATSPI_ROLE_DOCUMENT_WEB) {
				found = 1;
			} else {
				int n = atspi_accessible_get_child_count(a, NULL);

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

/* Those that were asked: are their pages there? */
static gboolean look_for_pages(gpointer d);

/* Asks the programs on the bus that are Chromium's (their toolkit's name) and
 * weren't asked yet. Whatever program it is: also one made with Chromium
 * another way than Electron's */
static void ask_chromiums(void)
{
	static guint timer;
	AtspiAccessible *desk = atspi_get_desktop(0);
	int n = desk ? atspi_accessible_get_child_count(desk, NULL) : 0, new = 0;

	if (!asked)
		asked = g_hash_table_new(g_direct_hash, g_direct_equal);
	for (int i = 0; i < n; i++) {
		AtspiAccessible *app = atspi_accessible_get_child_at_index(desk, i, NULL);
		guint pid = app ? atspi_accessible_get_process_id(app, NULL) : 0;
		char *kit = NULL;

		if (app && pid && pid != (guint)-1 && !g_hash_table_contains(asked, GUINT_TO_POINTER(pid)) &&
		    (kit = atspi_accessible_get_toolkit_name(app, NULL)) && !strcmp(kit, "Chromium")) {
			int m = atspi_accessible_get_child_count(app, NULL);

			for (int j = 0; j < m; j++) {
				AtspiAccessible *w = atspi_accessible_get_child_at_index(app, j, NULL);
				GHashTable *at = w ? atspi_accessible_get_attributes(w, NULL) : NULL;

				if (at)
					g_hash_table_unref(at);
				if (w)
					g_object_unref(w);
			}
			/* (no window yet: the next time) */
			if (m > 0) {
				g_hash_table_insert(asked, GUINT_TO_POINTER(pid), GINT_TO_POINTER(WAITS));
				new = 1;
			}
		}
		g_free(kit);
		if (app)
			g_object_unref(app);
	}
	if (desk)
		g_object_unref(desk);
	if (new) {
		if (timer)
			g_source_remove(timer);
		timer = g_timeout_add_seconds(4, look_for_pages, &timer);
	}
}

static gboolean look_for_pages(gpointer d)
{
	AtspiAccessible *desk = atspi_get_desktop(0);
	int n = desk ? atspi_accessible_get_child_count(desk, NULL) : 0, waits = 0, none = 0;
	GHashTableIter it;
	gpointer key, val;

	for (int i = 0; i < n; i++) {
		AtspiAccessible *app = atspi_accessible_get_child_at_index(desk, i, NULL);
		guint pid = app ? atspi_accessible_get_process_id(app, NULL) : 0;
		int v = pid ? GPOINTER_TO_INT(g_hash_table_lookup(asked, GUINT_TO_POINTER(pid))) : 0;

		if ((v & 15) == WAITS) {
			int looks = (v >> 4) + 1;

			if (has_page(app)) {
				g_hash_table_insert(asked, GUINT_TO_POINTER(pid), GINT_TO_POINTER(READS));
				/* (its window in front is said again, now with what has
				 * the focus) */
				if (is_active_program(pid)) {
					last_active = None;
					active_window_changed();
				}
			} else if (looks < PAGE_TRIES) {
				g_hash_table_insert(asked, GUINT_TO_POINTER(pid), GINT_TO_POINTER(WAITS | looks << 4));
				waits = 1;
			} else {
				g_hash_table_insert(asked, GUINT_TO_POINTER(pid), GINT_TO_POINTER(NO_PAGES));
				none = 1;
			}
		}
		if (app)
			g_object_unref(app);
	}
	if (desk)
		g_object_unref(desk);
	/* (those that ended: their PIDs may be used again) */
	g_hash_table_iter_init(&it, asked);
	while (g_hash_table_iter_next(&it, &key, &val))
		if (!alive((pid_t)GPOINTER_TO_UINT(key)))
			g_hash_table_iter_remove(&it);
	if (none)
		restart_browsers(GINT_TO_POINTER(AFTER_ASKING));
	if (waits)
		return G_SOURCE_CONTINUE;
	*(guint *)d = 0;
	return G_SOURCE_REMOVE;
}

/* What became of asking process PID (its own PID on the bus, or its sandbox's
 * filter's): one of the above; 0: not asked, it isn't on the bus */
static int asked_state(pid_t pid)
{
	GHashTableIter it;
	gpointer key, val;

	if (!asked)
		return 0;
	if ((val = g_hash_table_lookup(asked, GUINT_TO_POINTER((guint)pid))))
		return GPOINTER_TO_INT(val) & 15;
	g_hash_table_iter_init(&it, asked);
	while (g_hash_table_iter_next(&it, &key, &val)) {
		pid_t box = filter_box((pid_t)GPOINTER_TO_UINT(key));

		if (box && in_box(pid, box))
			return GPOINTER_TO_INT(val) & 15;
	}
	return 0;
}

/* Is a Chromium or Electron process PID left as it is in this look (PASS)? */
static int left_running(pid_t pid, int pass)
{
	int state = asked_state(pid);

	return pass == AFTER_ASKING ? state != NO_PAGES : state != 0;
}

/* Is process PID itself on the accessibility bus (not through a filter)? */
static int on_bus(pid_t pid)
{
	AtspiAccessible *desk = atspi_get_desktop(0);
	int n = desk ? atspi_accessible_get_child_count(desk, NULL) : 0, r = 0;

	for (int i = 0; i < n && !r; i++) {
		AtspiAccessible *app = atspi_accessible_get_child_at_index(desk, i, NULL);

		r = app && atspi_accessible_get_process_id(app, NULL) == (guint)pid;
		if (app)
			g_object_unref(app);
	}
	if (desk)
		g_object_unref(desk);
	return r;
}

/* A window opened or closed: Chromium's and Electron's programs are looked at
 * a moment later (once for several windows) */
static gboolean new_windows(gpointer timer)
{
	*(guint *)timer = 0;
	ask_chromiums();
	restart_browsers(GINT_TO_POINTER(NEW_WINDOWS));
	return G_SOURCE_REMOVE;
}

static int started;                     /* (the look as the reader is switched on is done) */

static void windows_changed(void)
{
	static guint timer;

	if (started && !timer)
		timer = g_timeout_add_seconds(3, new_windows, &timer);
}

/* An Electron program is looked at once with a window (what was said about
 * it, or that it was left, stays so): 1 the first time for this process
 * (its PID and when it started) */
static int first_look(pid_t pid)
{
	static GHashTable *seen;
	char path[64], *stat = NULL, *p, *key;
	unsigned long long start = 0;

	if (!seen)
		seen = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	snprintf(path, sizeof path, "/proc/%d/stat", (int)pid);
	if (g_file_get_contents(path, &stat, NULL, NULL) && (p = strrchr(stat, ')')))
		sscanf(p + 1, " %*c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %*u %*u %*d %*d %*d %*d %*d %*d %llu", &start);
	g_free(stat);
	key = g_strdup_printf("%d %llu", (int)pid, start);
	return g_hash_table_add(seen, key);
}

/* Never in a circle: a program that comes back without the switch (its own
 * starter drops it) isn't started again a second time. PROGRAM (its path):
 * SWITCHED 1 when a process of it with the switch was seen, 0 as it is about
 * to be started again. 1: it may be */
static int may_restart(const char *program, int switched)
{
	static GHashTable *tried;

	if (!tried)
		tried = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	if (switched)
		return g_hash_table_remove(tried, program);
	return g_hash_table_add(tried, g_strdup(program));
}

/* (1.16.0) What restart_browsers says about the other programs: lists of
 * names, ", " between them */
struct told {
	int pass;                           /* (1.19.0) which look this is */
	GString *close;                     /* (1.19.0) to be closed and opened again by hand */
	GString *noswitch;                  /* (1.19.0) Electron that comes back without its switch */
	GString *restarted, *unsaved, *refused;
	GString *silent;                    /* drawn with a toolkit that tells a reader nothing */
	GString *terminals;                 /* a terminal runs in them */
	GString *unknown;                   /* (1.17.0) drawn with a toolkit it doesn't know */
};

/* NAME added to LIST; (1.17.0) once */
static void tell(GString *list, const char *name)
{
	char **had = g_strsplit(list->str, ", ", -1);
	int dup = 0;

	for (int i = 0; had[i] && !dup; i++)
		dup = !strcmp(had[i], name);
	g_strfreev(had);
	if (!dup)
		g_string_append_printf(list, "%s%s", list->len ? ", " : "", name);
}

/* Process PID (not Chromium; EXE: its program, "" if that can't be read) is
 * started again if it is one of those above: its name is added to RESTARTED,
 * or to UNSAVED if it may have unsaved work; (1.11.0) to REFUSED if it runs
 * under an interpreter and can't be started again. (1.16.0) To SILENT, with
 * its toolkit, if a restart wouldn't help: it doesn't talk to the
 * accessibility bus at all ("dillo (FLTK)"), and to TERMINALS if a terminal
 * runs in it. A script given as code (python3 -c CODE) or by a path that
 * can't be made full is started again as it was (the same command line,
 * folder and environment) with the permissions of the sandbox's program
 * (my-run --as; bubblewrap's MY_RUN_PROGRAM). MINE: the reader's mount
 * namespace.
 * 1.17.0: a program outside a sandbox too: named in SILENT the same way, or
 * in UNKNOWN if it doesn't talk to the bus and the reader doesn't know what
 * it is drawn with (in a sandbox too); an Electron program (is_electron)
 * there is started again like Chromium, with its accessibility switch
 * (--force-renderer-accessibility, which it needs as Chromium does; in a
 * sandbox too), unless its title shows unsaved work or a terminal runs in it
 * or below it (VS Code's terminals). Code read from standard input or a file
 * (fd_code_argv), scripts in a my-sandbox sandbox, a sandbox of my-run's
 * from before 1.16.0 (bwrap_program) */
static void restart_other(pid_t pid, const char *exe, const char *mine, struct told *t)
{
	char path[64], link[512], *mark = NULL, *name, **args = NULL, *cwd = NULL, *script = NULL;
	char *seen = NULL, *shown = NULL, *owner = NULL, *own = NULL, **envp = NULL, **fdargs = NULL;
	const char *toolkit = NULL, *code = NULL, *names[5];
	int reads = 0, dirty = 0, my_sandbox = 0, interp, at = 0, back = 0, windows = 0, again = 0;
	int talks = -1, terminal = 0, pty = -1, nn = 0, inside, electron, ns;
	GPtrArray *argv;
	ssize_t n;

	if (user_of(pid) != getuid())
		return;
	snprintf(path, sizeof path, "/proc/%d/ns/mnt", (int)pid);
	ns = (n = readlink(path, link, sizeof link - 1)) > 0;
	if (ns)
		link[n] = '\0';
	/* (1.17.0: outside a sandbox too; one whose namespace can't be read is
	 * in one if bubblewrap is among its parents) */
	inside = ns ? strcmp(link, mine) != 0 : under_bwrap(pid);
	if (inside && !sandbox_top(pid))
		return;
	if (!(args = command_line(pid, 0)))
		return;
	name = (char *)base_name(args[0]);
	if (!*name || is_terminal(name) || is_shell(name) || !strcmp(name, "bwrap") ||
	    !g_ascii_strncasecmp(name, "chromium", 8) || g_str_has_prefix(name, "my-reader") ||
	    (*exe && is_chromium_exe(exe)))
		goto out;
	/* (1.17.0) outside a sandbox not my-distro's own tools (the panel tells
	 * the reader what it shows itself) */
	if (!inside && g_str_has_prefix(name, "my-"))
		goto out;
	/* (1.17.0) an Electron program writes its command line as Chromium does
	 * (one string, spaces between the words); its helpers have --type=, and
	 * one with the switch reads already */
	if ((electron = is_electron(pid, exe, args[0]))) {
		char **words = command_line(pid, 1);

		if (!words)
			goto out;
		g_strfreev(args);
		args = words;
		name = (char *)base_name(args[0]);
		for (int i = 1; args[i]; i++) {
			if (!strcmp(args[i], "--force-renderer-accessibility"))
				may_restart(*exe ? exe : args[0], 1);
			if (g_str_has_prefix(args[i], "--type=") || g_str_has_prefix(args[i], "--headless") ||
			    !strcmp(args[i], "--force-renderer-accessibility"))
				goto out;
		}
		/* (1.19.0) one that was asked for its pages needs no restart */
		if (left_running(pid, t->pass))
			goto out;
	}
	/* (1.19.0) later looks are for Electron programs only */
	if (t->pass != AT_START && !electron)
		goto out;
	if (inside && (mark = sandbox_mark(pid, &reads))) {
		my_sandbox = strcmp(mark, "permissions") != 0;
		/* (1.17.0) my-sandbox's own sandbox (not a guarded program's):
		 * it comes back through my-sandbox --as NAME, any program by its
		 * full path */
		if (my_sandbox && (own = bwrap_setenv(pid, "MY_SANDBOX_PROGRAM", NULL)) && !program_name_ok(own)) {
			g_free(own);
			own = NULL;
		}
		if (own)
			back = args[0][0] == '/';
		else
			back = my_sandbox ? is_guard(args[0]) : has_permissions(name);
	}
	/* (1.11.0) a script: started again by itself (unless the interpreter
	 * has a permissions line of its own: then as before). SEEN: what its
	 * window is named after (GTK: the script's path as the interpreter
	 * got it); SHOWN: what the reader calls it */
	interp = !electron && is_interpreter(name);
	/* (1.17.0) an interpreter with a permissions line of its own ("my-run
	 * python3 < tool.py") whose code isn't in its command line: not as
	 * before (it would come back without its code), but as below, with its
	 * code's file opened again */
	if (interp && back && !own && !argv_runs_again(args, &code))
		back = 0;
	code = NULL;
	if (interp) {
		int i;

		argv_runs_again(args, &code);
		for (i = 1; args[i] && args[i][0] == '-'; i++)
			;
		if (!code && args[i] && *base_name(args[i]) && !g_str_has_prefix(args[i], "/dev/") &&
		    !g_str_has_prefix(args[i], "/proc/"))
			seen = g_strdup(base_name(args[i]));
	}
	if (inside && interp && own) {
		/* (1.17.0) in my-sandbox's own sandbox: the same command line in
		 * the same folder (it has the code or names the script), or the
		 * code's file opened again */
		owner = g_strdup(own);
		if (!argv_runs_again(args, &code) && !(fdargs = fd_code_argv(pid, args, 1)))
			back = 0;
	} else if (inside && interp && !back) {
		int i;

		owner = bwrap_setenv(pid, "MY_RUN_PROGRAM", NULL);
		/* (1.17.0) a sandbox from before 1.16.0 doesn't name it */
		if (!owner && mark)
			owner = bwrap_program(pid);
		if ((script = interpreted_script(pid, args, &at))) {
			GPtrArray *a = g_ptr_array_new();

			g_ptr_array_add(a, script);
			for (i = at + 1; args[i]; i++)
				g_ptr_array_add(a, g_strdup(args[i]));
			g_ptr_array_add(a, NULL);
			g_strfreev(args);
			args = (char **)g_ptr_array_free(a, FALSE);
			name = (char *)base_name(args[0]);
			back = mark && (my_sandbox ? is_guard(args[0]) : has_permissions(name));
		} else if (!argv_runs_again(args, &code)) {
			/* (1.17.0) its code from standard input or an open file */
			fdargs = fd_code_argv(pid, args, 1);
		}
	}
	shown = g_strdup(script ? name : (code || fdargs || !seen) && owner ? owner : seen ? seen : name);
	/* (its windows: named after the program, the script, the option a
	 * script given as code has as its name, the sandbox's program) */
	names[nn++] = name;
	if (seen && strcmp(seen, name))
		names[nn++] = seen;
	if (code)
		names[nn++] = code;
	if (owner && !script)
		names[nn++] = owner;
	for (int i = 0; i < nn && !windows; i++)
		windows = program_windows(pid, names[i], &dirty);
	/* (1.16.0) one a restart wouldn't help, whose windows name no PID
	 * (xcalc: Xt sets no _NET_WM_PID): a window named like it counts, as
	 * it is only said, not restarted. (1.17.0: also one whose toolkit the
	 * reader doesn't know; the libraries only then, the windows first) */
	if (!windows) {
		int unnamed = 0;

		for (int i = 0; i < nn && !unnamed; i++)
			unnamed = unnamed_windows(names[i]);
		if (!unnamed)
			goto out;
		talks = talks_at_spi(pid, args[0], &toolkit, &terminal, &pty);
		if (talks)
			goto out;
		windows = unnamed;
	}
	if (electron && !first_look(pid) && t->pass == NEW_WINDOWS)
		goto out;
	if (talks < 0)
		talks = talks_at_spi(pid, args[0], &toolkit, &terminal, &pty);
	if (!talks && !electron) {
		/* (1.16.0) a restart wouldn't help: said once, with its toolkit;
		 * (1.17.0) one it doesn't know: that it may not be readable */
		if (toolkit) {
			char *s = g_strdup_printf("%s (%s)", shown, toolkit);

			tell(t->silent, s);
			g_free(s);
		} else {
			tell(t->unknown, shown);
		}
		goto out;
	}
	/* (1.17.0) a terminal in an Electron program's helpers counts as one in
	 * it */
	if (electron && pty != 1 && tree_holds_pty(pid) == 1)
		pty = 1;
	if (!inside) {
		/* (1.17.0) outside a sandbox only an Electron program: the others
		 * talk to the bus already. By its guard (its own permissions), else
		 * by its program */
		char *prog = NULL;

		if (!electron)
			goto out;
		if (pty == 1 || (pty < 0 && terminal)) {
			tell(t->terminals, shown);
			goto out;
		}
		if (dirty) {
			tell(t->unsaved, shown);
			goto out;
		}
		if (is_guard(args[0]))
			prog = g_strdup(args[0]);
		else if (exe[0] == '/' && !g_str_has_suffix(exe, " (deleted)"))
			prog = g_strdup(exe);
		else if (args[0][0] == '/')
			prog = g_strdup(args[0]);
		if (!prog || access(prog, X_OK) != 0) {
			g_free(prog);
			goto out;
		}
		if (!may_restart(*exe ? exe : args[0], 0)) {
			g_free(prog);
			tell(t->noswitch, shown);
			goto out;
		}
		g_free(args[0]);
		args[0] = prog;
		args = with_accessibility(args);
		snprintf(path, sizeof path, "/proc/%d/cwd", (int)pid);
		if ((n = readlink(path, link, sizeof link - 1)) > 0 && link[0] == '/') {
			link[n] = '\0';
			cwd = g_strdup(link);
		} else {
			cwd = g_strdup(g_get_home_dir());
		}
		/* (the session's environment: Chromium's process title is written
		 * over its own) */
		if (restart(pid, g_strdupv(args), cwd, NULL))
			tell(t->restarted, shown);
		cwd = NULL;                       /* (taken) */
		goto out;
	}
	/* (1.19.0) a sandbox that isn't my-run's nor my-sandbox's, or one of
	 * my-sandbox's own from before 1.17.0: it has no mark, so the reader
	 * doesn't know how to make it again; said, if the program isn't on the
	 * bus. An Electron program needs its switch in a sandbox with the bus too */
	if (!mark) {
		if (!on_bus(pid))
			tell(t->close, shown);
		goto out;
	}
	if (reads && !electron)
		goto out;
	/* (1.16.0) a terminal in it (or a terminal's library, and the reader
	 * can't see whether one runs): left, and said */
	if (pty == 1 || (pty < 0 && terminal)) {
		tell(t->terminals, shown);
		goto out;
	}
	/* (1.16.0) a script that can't be started by itself: as it was, with
	 * the permissions of the program the sandbox was made for (1.17.0: also
	 * in a guarded program's my-sandbox sandbox, with its limits; also code
	 * from a file) */
	if (interp && !back && !own && owner && (my_sandbox || has_permissions(owner)) &&
	    (script || fdargs || argv_runs_again(args, &code)))
		back = again = 1;
	if (!back) {
		/* (an interpreter whose script can't be started again is named,
		 * not left silently; other programs too since 1.19.0) */
		tell(interp ? t->refused : t->close, shown);
		goto out;
	}
	if (dirty) {
		tell(t->unsaved, shown);
		goto out;
	}
	/* (my-sandbox's options in its mark: only those words) */
	if (my_sandbox && strspn(mark, "abcdefghijklmnopqrstuvwxyz,-") != strlen(mark))
		goto out;
	if (access(own || (my_sandbox && !again) ? SANDBOX_START : RUN_START, X_OK) != 0)
		goto out;
	/* its folder, if it may be read (my-run's sandbox starts in the home
	 * folder; 1.16.0: my-run --as in this one) */
	snprintf(path, sizeof path, "/proc/%d/cwd", (int)pid);
	if ((n = readlink(path, link, sizeof link - 1)) > 0 && link[0] == '/') {
		link[n] = '\0';
		cwd = g_strdup(link);
	} else {
		cwd = g_strdup(g_get_home_dir());
	}
	/* through my-sandbox with its options, or my-run (the guard's path:
	 * my-guard-exec; else my-run's permissions for the program) */
	if (electron && !may_restart(*exe ? exe : args[0], 0)) {
		tell(t->noswitch, shown);
		goto out;
	}
	if (electron)
		args = with_accessibility(args);
	argv = g_ptr_array_new();
	if (my_sandbox && (own || !again)) {
		char **o = g_strsplit(mark, ",", -1);

		g_ptr_array_add(argv, g_strdup(SANDBOX_START));
		for (int i = 0; o[i]; i++)
			if (!strcmp(o[i], "no-net") || !strcmp(o[i], "home"))
				g_ptr_array_add(argv, g_strconcat("--", o[i], NULL));
		g_strfreev(o);
		if (own) {
			/* (1.17.0) my-sandbox's own: the sandbox of its program, in
			 * the same folder */
			g_ptr_array_add(argv, g_strdup("--as"));
			g_ptr_array_add(argv, g_strdup(own));
			g_ptr_array_add(argv, g_strdup("--cwd"));
			g_ptr_array_add(argv, g_strdup(cwd));
		}
		g_ptr_array_add(argv, g_strdup("--"));
	} else {
		g_ptr_array_add(argv, g_strdup(RUN_START));
		if (again) {
			g_ptr_array_add(argv, g_strdup("--as"));
			g_ptr_array_add(argv, g_strdup(owner));
			/* (1.17.0) a guarded program's my-sandbox sandbox: its
			 * limits too, as my-guard-exec gave them */
			if (my_sandbox)
				g_ptr_array_add(argv, g_strconcat("--sandbox=", mark, NULL));
			g_ptr_array_add(argv, g_strdup("--cwd"));
			g_ptr_array_add(argv, g_strdup(cwd));
		}
	}
	for (char **a = fdargs ? fdargs : args; *a; a++)
		g_ptr_array_add(argv, g_strdup(*a));
	g_ptr_array_add(argv, NULL);
	/* (1.16.0) a script with the environment it had (its own settings,
	 * PYTHONPATH, ...) */
	if (interp)
		envp = process_environ(pid);
	if (restart(pid, (char **)g_ptr_array_free(argv, FALSE), cwd, envp))
		tell(t->restarted, shown);
	cwd = NULL;                               /* (taken) */
out:
	g_strfreev(args);
	g_strfreev(fdargs);
	g_free(mark);
	g_free(seen);
	g_free(shown);
	g_free(owner);
	g_free(own);
	g_free(cwd);
}

/* (1.19.0) PASS: which look (AT_START, AFTER_ASKING, NEW_WINDOWS) */
static gboolean restart_browsers(gpointer pass)
{
	DIR *dir = opendir("/proc");
	struct dirent *de;
	char path[64], link[512], mine[128] = "";
	int restarted = 0, sandboxed = 0, chromium_ok;
	struct told t;
	GString *said;
	ssize_t n;

	if (!dir)
		return G_SOURCE_REMOVE;
	t.pass = GPOINTER_TO_INT(pass);
	if (t.pass == AT_START) {
		ask_chromiums();                  /* (1.19.0) */
		started = 1;
	}
	t.close = g_string_new(NULL);
	t.noswitch = g_string_new(NULL);
	t.restarted = g_string_new(NULL);
	t.unsaved = g_string_new(NULL);
	t.refused = g_string_new(NULL);
	t.silent = g_string_new(NULL);
	t.terminals = g_string_new(NULL);
	t.unknown = g_string_new(NULL);
	/* (nothing to start Chromium again with: it is left; 1.10.0: the
	 * others not) */
	chromium_ok = access(CHROMIUM_START, X_OK) == 0;
	if ((n = readlink("/proc/self/ns/mnt", mine, sizeof mine - 1)) > 0)
		mine[n] = '\0';
	while ((de = readdir(dir))) {
		pid_t pid = (pid_t)atoi(de->d_name);
		char **args;
		struct stat st;
		GPtrArray *argv;
		char *mark = NULL, *cwd = NULL;
		int skip = 0;

		if (pid <= 0 || pid == getpid())
			continue;
		snprintf(path, sizeof path, "/proc/%d/exe", (int)pid);
		if ((n = readlink(path, link, sizeof link - 1)) > 0)
			link[n] = '\0';
		else
			link[0] = '\0';
		/* (1.10.0) not Chromium: another program in a sandbox? */
		if (!link[0] || !is_chromium_exe(link)) {
			restart_other(pid, link, mine, &t);
			continue;
		}
		snprintf(path, sizeof path, "/proc/%d", (int)pid);
		if (!chromium_ok || stat(path, &st) != 0 || st.st_uid != getuid())
			continue;
		if (!(args = command_line(pid, 1)))
			continue;
		/* the browser itself (not its helpers), on screen, not reading already */
		for (int i = 1; args[i]; i++)
			if (g_str_has_prefix(args[i], "--type=") || g_str_has_prefix(args[i], "--headless") ||
			    !strcmp(args[i], "--force-renderer-accessibility"))
				skip = 1;
		/* (1.19.0) one that was asked for its pages isn't started again;
		 * one that opens later has the switch from its starter */
		if (skip || t.pass == NEW_WINDOWS || left_running(pid, t.pass)) {
			g_strfreev(args);
			continue;
		}
		snprintf(path, sizeof path, "/proc/%d/ns/mnt", (int)pid);
		if ((n = readlink(path, link, sizeof link - 1)) <= 0 || (link[n] = '\0', strcmp(link, mine))) {
			/* (another mount namespace: a sandbox; 1.9.0: my-run's
			 * comes back the same way, another isn't restarted) */
			if (!(mark = sandbox_mark(pid, NULL)) ||
			    (strcmp(mark, "permissions") && access(SANDBOX_START, X_OK) != 0)) {
				sandboxed = 1;
				g_free(mark);
				g_strfreev(args);
				continue;
			}
		}
		/* the same options again (the wrapper adds its own), without the
		 * pages it was started with: its tabs come back instead. (1.9.0)
		 * One that my-sandbox started: through my-sandbox, with its
		 * options ("no-net", "home"; "yes": none) */
		argv = g_ptr_array_new();
		if (mark && strcmp(mark, "permissions")) {
			char **o = g_strsplit(mark, ",", -1);

			g_ptr_array_add(argv, g_strdup(SANDBOX_START));
			for (int i = 0; o[i]; i++)
				if (!strcmp(o[i], "no-net") || !strcmp(o[i], "home"))
					g_ptr_array_add(argv, g_strconcat("--", o[i], NULL));
			g_strfreev(o);
		}
		g_free(mark);
		g_ptr_array_add(argv, g_strdup(CHROMIUM_START));
		for (int i = 1; args[i]; i++)
			if (args[i][0] == '-' && strcmp(args[i], "--password-store=basic") &&
			    strcmp(args[i], "--no-default-browser-check") && strcmp(args[i], "--restore-last-session"))
				g_ptr_array_add(argv, g_strdup(args[i]));
		g_ptr_array_add(argv, g_strdup("--restore-last-session"));
		g_ptr_array_add(argv, NULL);
		g_strfreev(args);
		/* the session's environment (the reader's: Chromium's own in
		 * /proc/PID/environ is gone, its process title is written over it) */
		snprintf(path, sizeof path, "/proc/%d/cwd", (int)pid);
		if ((n = readlink(path, link, sizeof link - 1)) > 0) {
			link[n] = '\0';
			cwd = g_strdup(link);
		}
		if (restart(pid, (char **)g_ptr_array_free(argv, FALSE), cwd, NULL))
			restarted = 1;
	}
	closedir(dir);
	/* (1.10.0: one sentence after the other, said together) */
	said = g_string_new(NULL);
	if (restarted)
		g_string_append(said, _("Restarting the web browser for the screen reader"));
	else if (sandboxed)
		g_string_append(said, _("Close the web browser and open it again, so that the screen reader can read it"));
	if (t.restarted->len) {
		char *s = g_strdup_printf(_("Restarting %s for the screen reader"), t.restarted->str);

		g_string_append_printf(said, "%s%s", said->len ? ". " : "", s);
		g_free(s);
	}
	if (t.unsaved->len) {
		char *s = g_strdup_printf(_("%s may have unsaved work: save it, close it and open it again, "
		                            "so that the screen reader can read it"), t.unsaved->str);

		g_string_append_printf(said, "%s%s", said->len ? ". " : "", s);
		g_free(s);
	}
	if (t.refused->len) {
		/* (1.11.0) */
		char *s = g_strdup_printf(_("%s runs under an interpreter, which the screen reader can't start again: "
		                            "close it and open it again, so that the screen reader can read it"),
		                          t.refused->str);

		g_string_append_printf(said, "%s%s", said->len ? ". " : "", s);
		g_free(s);
	}
	if (t.terminals->len) {
		/* (1.16.0) */
		char *s = g_strdup_printf(_("A terminal runs in %s: close it when its work is done and open it again, "
		                            "so that the screen reader can read it"), t.terminals->str);

		g_string_append_printf(said, "%s%s", said->len ? ". " : "", s);
		g_free(s);
	}
	if (t.silent->len) {
		/* (1.16.0) once, at the start: a restart wouldn't help these */
		char *s = g_strdup_printf(_("The screen reader can't read %s: drawn with a toolkit that tells it nothing"),
		                          t.silent->str);

		g_string_append_printf(said, "%s%s", said->len ? ". " : "", s);
		g_free(s);
	}
	if (t.unknown->len) {
		/* (1.17.0) once, at the start: drawn with what it doesn't know */
		char *s = g_strdup_printf(_("%s may not be readable: the screen reader doesn't know what it is drawn with"),
		                          t.unknown->str);

		g_string_append_printf(said, "%s%s", said->len ? ". " : "", s);
		g_free(s);
	}
	if (t.close->len) {
		/* (1.19.0) */
		char *s = g_strdup_printf(_("Close %s and open it again, so that the screen reader can read it"),
		                          t.close->str);

		g_string_append_printf(said, "%s%s", said->len ? ". " : "", s);
		g_free(s);
	}
	if (t.noswitch->len) {
		/* (1.19.0) */
		char *s = g_strdup_printf(_("The screen reader can't read %s: it starts without its accessibility switch"),
		                          t.noswitch->str);

		g_string_append_printf(said, "%s%s", said->len ? ". " : "", s);
		g_free(s);
	}
	if (said->len)
		say(said->str);
	g_string_free(said, TRUE);
	g_string_free(t.close, TRUE);
	g_string_free(t.noswitch, TRUE);
	g_string_free(t.restarted, TRUE);
	g_string_free(t.unsaved, TRUE);
	g_string_free(t.refused, TRUE);
	g_string_free(t.silent, TRUE);
	g_string_free(t.terminals, TRUE);
	g_string_free(t.unknown, TRUE);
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
	a_clients = XInternAtom(dpy, "_NET_CLIENT_LIST", False);
	XSelectInput(dpy, root, PropertyChangeMask);
	/* (1.7.0) XInput 2, for the keys that stop "read all" */
	if (!XQueryExtension(dpy, "XInputExtension", &xi_opcode, &ev, &err) ||
	    XIQueryVersion(dpy, &major, &minor) != Success)
		xi_opcode = -1;
	raw_keys(1);                      /* (1.11.0: all the time) */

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
	items = g_array_new(FALSE, FALSE, sizeof(struct item));
	g_array_set_clear_func(items, clear_item);
	item_of = g_hash_table_new_full(g_direct_hash, g_direct_equal, g_object_unref, NULL);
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
	/* (1.11.0) reading text as the caret moves, the focus in a window that
	 * comes to the front */
	atspi_event_listener_register(atspi_event_listener_new(on_text_selection, NULL, NULL),
	                              "object:text-selection-changed", NULL);
	atspi_event_listener_register(atspi_event_listener_new(on_delete, NULL, NULL),
	                              "object:text-changed:delete", NULL);
	atspi_event_listener_register(atspi_event_listener_new(on_window_activate, NULL, NULL),
	                              "window:activate", NULL);
	atspi_event_listener_register(atspi_event_listener_new(on_announcement, NULL, NULL),
	                              "object:announcement", NULL);   /* (1.12.0) */

	ch = g_io_channel_unix_new(ConnectionNumber(dpy));
	g_io_add_watch(ch, G_IO_IN, on_x, NULL);
	listen_terminals();
	say(_("Screen reader on"));
	active_window_changed();
	/* (after "Screen reader on" has been heard) */
	g_timeout_add_seconds(2, restart_browsers, GINT_TO_POINTER(AT_START));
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
	} else if (mode[0] && strcmp(mode, "orca") != 0) {
		fprintf(stderr, "usage: my-reader [--toggle | --autostart | --stop]\n");
		return 2;
	}
	/* on its own, in the background */
	if (strcmp(mode, "") != 0 && strcmp(mode, "orca") != 0 && fork() > 0)
		return 0;
	setsid();
	/* (1.19.0) as "my-reader orca": Chromium looks for that word (see
	 * "Chromium and Electron programs that need no restart") */
	if (strcmp(mode, "orca") != 0) {
		char self[512];
		ssize_t n = readlink("/proc/self/exe", self, sizeof self - 1);

		if (n > 0) {
			self[n] = '\0';
			execl(self, argv[0], "orca", (char *)NULL);
		}
	}
	return run();
}
