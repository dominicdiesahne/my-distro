/*
 * my-reader-caret.h: (1.11.0) what my-reader says as the caret moves in a
 * text, the parts without X or AT-SPI (tests/t_reader_caret.sh tests them
 * on the host). See "Reading text as the caret moves" in my-reader.c.
 *
 * Like NVDA: the key that moved the caret says what is read.
 *
 *   Left / Right                  the character at the caret
 *   Ctrl+Left / Right             the word moved over
 *   Up / Down, Page Up / Down     the line
 *   Ctrl+Up / Down                the paragraph
 *   Home / End                    the character at the caret
 *   Ctrl+Home / End               the line
 *   with Shift (and Ctrl+A)       what got selected or unselected
 *   (1.12.0) a click              the line at the caret
 *   a drag, a double click,       what got selected
 *     Shift+click
 *   a click that also gave the    nothing more: the focus is said, with
 *     text the focus                the text (a selection still is)
 *
 * Any other key (typing, Backspace, Delete, Tab, Enter) moves it without a
 * word here: typed letters are said as they come, deleted ones too. A move
 * neither a key nor a click came just before (the program itself) isn't
 * read; of a key and a click, the later one counts (caret_cause).
 */
#ifndef MY_READER_CARET_H
#define MY_READER_CARET_H

#include <X11/X.h>
#include <X11/keysym.h>
#include <glib.h>
#include <string.h>

#ifndef N_
#define N_(s) (s)
#endif

enum caret_unit { CARET_NONE, CARET_CHAR, CARET_WORD, CARET_LINE, CARET_PARAGRAPH, CARET_ALL };

/* What a key (its keysym without Shift, the modifiers MODS as X has them)
 * reads when it moves the caret; CARET_ALL: Ctrl+A, only the selection.
 * The keypad's keys count only without Num Lock (with it they type). */
static inline enum caret_unit caret_unit(KeySym sym, unsigned int mods)
{
	int ctrl = (mods & ControlMask) != 0;

	if (mods & Mod2Mask) {
		switch (sym) {
		case XK_KP_Left: case XK_KP_Right: case XK_KP_Up: case XK_KP_Down:
		case XK_KP_Home: case XK_KP_End: case XK_KP_Prior: case XK_KP_Next:
			return CARET_NONE;
		default:
			break;
		}
	}
	switch (sym) {
	case XK_Left: case XK_Right: case XK_KP_Left: case XK_KP_Right:
		return ctrl ? CARET_WORD : CARET_CHAR;
	case XK_Up: case XK_Down: case XK_KP_Up: case XK_KP_Down:
		return ctrl ? CARET_PARAGRAPH : CARET_LINE;
	case XK_Prior: case XK_Next: case XK_KP_Prior: case XK_KP_Next:
		return CARET_LINE;
	case XK_Home: case XK_End: case XK_KP_Home: case XK_KP_End:
		return ctrl ? CARET_LINE : CARET_CHAR;
	case XK_a: case XK_A:
		return ctrl && !(mods & (ShiftMask | Mod1Mask)) ? CARET_ALL : CARET_NONE;
	default:
		return CARET_NONE;
	}
}

/* (1.12.0) What moved the caret: the key or the left mouse button that was
 * pressed or let go last, if that was less than RECENT_US ago (or it is
 * still held, for at most HELD_US: a key that repeats, a drag), else
 * nothing (the program itself). *_KNOWN: there was one at all; *_WHEN: when
 * it went down or up (microseconds, NOW's clock). */
enum caret_cause { CAUSE_NONE, CAUSE_KEY, CAUSE_CLICK };

#define CARET_RECENT_US (700 * (gint64)1000)
#define CARET_HELD_US   (60 * (gint64)G_USEC_PER_SEC)

static inline int caret_recent(gint64 now, int known, gint64 when, int held)
{
	gint64 ago = now - when;

	return known && (ago < CARET_RECENT_US || (held && ago < CARET_HELD_US));
}

static inline enum caret_cause caret_cause(gint64 now, int key_known, gint64 key_when, int key_held,
                                           int button_known, gint64 button_when, int button_held)
{
	int key = caret_recent(now, key_known, key_when, key_held);
	int button = caret_recent(now, button_known, button_when, button_held);

	if (key && button)
		return button_when > key_when ? CAUSE_CLICK : CAUSE_KEY;
	return key ? CAUSE_KEY : button ? CAUSE_CLICK : CAUSE_NONE;
}

/* (1.12.0) What a click reads once the caret has stopped (the button let
 * go): what is selected now (NS..NE; CARET_ALL: say what got selected, as
 * with Shift), else the line at the caret; nothing if the click also gave
 * the text the focus (FOCUS_MOVED): the focus is said then, with the text,
 * and the line would be said twice. */
static inline enum caret_unit caret_click_unit(int focus_moved, int ns, int ne)
{
	if (ns != ne)
		return CARET_ALL;
	return focus_moved ? CARET_NONE : CARET_LINE;
}

/* The selection went from OS..OE to NS..NE (character offsets, end not
 * included; start == end: nothing selected). Returns 1 if *S..*E got
 * selected, -1 if it got unselected, 0 if nothing changed. Shift+arrows
 * move one end of it; should a move go past the other end (or the selection
 * be new), the new selection counts as selected. */
static inline int caret_selection_change(int os, int oe, int ns, int ne, int *s, int *e)
{
	if (os > oe) { int x = os; os = oe; oe = x; }
	if (ns > ne) { int x = ns; ns = ne; ne = x; }
	if (os == oe && ns == ne)
		return 0;
	if (os == ns && oe == ne)
		return 0;
	if (os == oe) {
		*s = ns; *e = ne;
		return 1;
	}
	if (ns == ne) {
		*s = os; *e = oe;
		return -1;
	}
	if (os == ns) {
		if (ne > oe) { *s = oe; *e = ne; return 1; }
		*s = ne; *e = oe;
		return -1;
	}
	if (oe == ne) {
		if (ns < os) { *s = ns; *e = os; return 1; }
		*s = os; *e = ns;
		return -1;
	}
	*s = ns; *e = ne;
	return 1;
}

/* The name to say for the character C (UTF-8, one character; "" is the end
 * of the text) when it is said alone, or NULL: eSpeak says it itself (it
 * names a lone punctuation mark). Not translated here (N_). */
static inline const char *caret_char_name(const char *c)
{
	if (!c || !*c || !strcmp(c, "\n") || !strcmp(c, "\r") || !strcmp(c, "\r\n") ||
	    !strcmp(c, "\xe2\x80\xa8") || !strcmp(c, "\xe2\x80\xa9"))
		return N_("blank");              /* the end of a line or of the text, like NVDA */
	if (!strcmp(c, " ") || !strcmp(c, "\xc2\xa0"))
		return N_("space");
	if (!strcmp(c, "\t"))
		return N_("tab");
	return NULL;
}

#endif
