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
 * Any other key that types or edits (letters, Backspace, Delete, Tab,
 * Enter, Escape, Ctrl+V / X) moves it without a word here: typed letters
 * are said as they come, deleted ones too (caret_key_edits). Of a key and a
 * click, the later one counts (caret_cause).
 *
 * (1.13.0) A move the program makes itself (no key nor click just before:
 * a page's script, a program putting the caret elsewhere), or that came
 * with a command key (Ctrl+Z, Ctrl+Y, F3 / Ctrl+G Find next, any key that
 * neither moves the caret itself nor edits), reads the line at the caret,
 * or what is selected ("... selected"), once the moves have stopped
 * (caret_program_unit). Not when the focus moved just before (it is said),
 * and without a command key not when the caret only went along with text
 * the program inserted or deleted (a log appended to at the caret): the
 * caret is read when it jumps, not when the text carries it
 * (caret_text_moved).
 *
 * (1.14.0) A Find bar: the focus stays in its field (a one-line text) and
 * the program moves the caret or selection of another text in the same
 * window (the match). The line of the match is read once the moves stop,
 * after the letter typed in the field (caret_match_texts, caret_match_at):
 * only after a key in the field, not when that text only went along with
 * text put into it, not again for the same match made longer by the next
 * letter; Enter, F3, Ctrl+G (caret_match_next) read each new match.
 *
 * (1.15.0) A field the program fills anew after each key (the whole text
 * deleted and inserted again): what changed is said as for typing
 * (caret_refill, caret_refill_says).
 *
 * (1.16.0) Not the caret, but what the reader tells my-term about xterm:
 * its scroll bar, Shift+Page Up / Down, its resources (term_*).
 */
#ifndef MY_READER_CARET_H
#define MY_READER_CARET_H

#include <X11/X.h>
#include <X11/keysym.h>
#include <glib.h>
#include <stdio.h>
#include <stdlib.h>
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

/* (1.13.0) Does the key SYM (without Shift; MODS as X has them) type or edit
 * at the caret? A caret it moves isn't read: letters (also with AltGr, or
 * Ctrl+Alt standing for it), the keypad with Num Lock, Space, Backspace,
 * Delete (also with Ctrl), Enter, Tab, Escape, Insert, Ctrl+V and Ctrl+X.
 * Call it only for a key caret_unit gives CARET_NONE. */
static inline int caret_key_edits(KeySym sym, unsigned int mods)
{
	int ctrl = (mods & ControlMask) != 0, alt = (mods & Mod1Mask) != 0;

	switch (sym) {
	case XK_BackSpace: case XK_Delete: case XK_KP_Delete: case XK_Return: case XK_KP_Enter:
	case XK_Linefeed: case XK_Tab: case XK_ISO_Left_Tab: case XK_KP_Tab: case XK_Escape:
	case XK_Insert: case XK_KP_Insert:
		return 1;
	default:
		break;
	}
	if (sym >= XK_KP_Space && sym <= XK_KP_9)
		return 1;                 /* (the keypad: digits with Num Lock, its 5 without) */
	if (sym < 0x2000 || (sym & 0xff000000) == 0x01000000 || (sym >= XK_dead_grave && sym <= 0xfe8f)) {
		/* a character: typed, unless with Ctrl or Alt (a command) */
		if (!ctrl && !alt)
			return 1;
		if (ctrl && alt)
			return 1;         /* (AltGr as Ctrl+Alt) */
		return ctrl && (sym == XK_v || sym == XK_V || sym == XK_x || sym == XK_X);
	}
	return 0;
}

/* (1.13.0) A command key: one that neither moves the caret by itself
 * (caret_unit) nor edits (Ctrl+Z, Ctrl+Y, F3, Ctrl+G, Alt+...): a move it
 * brings is the program's (undo, Find next), read as such */
static inline int caret_key_command(KeySym sym, unsigned int mods)
{
	return sym != NoSymbol && caret_unit(sym, mods) == CARET_NONE && !caret_key_edits(sym, mods);
}

/* (1.13.0) Moves closer together than this are one burst when the program
 * makes them (a key's: CARET_QUIET_MS in my-reader.c); a move this soon
 * after the focus moved isn't the program's to read (the focus is said) */
#define CARET_PROGRAM_QUIET_MS 400
#define CARET_FOCUS_US (1000 * (gint64)1000)

/* (1.13.0) Where text inserted (INSERTED) or deleted at POS, LEN characters,
 * carries a caret that was somewhere in *LO..*HI (both -1: not known). Text
 * before the caret pushes it on or pulls it back; text inserted right at it
 * may leave it before or put it after the text (GTK and Chromium do
 * either), so the range grows; text deleted around it brings it to POS. */
static inline void caret_text_moved(int *lo, int *hi, int pos, int len, int inserted)
{
	if (*lo < 0 || *hi < 0 || pos < 0 || len <= 0)
		return;
	if (inserted) {
		if (*lo > pos)
			*lo += len;
		if (*hi >= pos)
			*hi += len;
	} else {
		if (*lo >= pos + len)
			*lo -= len;
		else if (*lo > pos)
			*lo = pos;
		if (*hi >= pos + len)
			*hi -= len;
		else if (*hi > pos)
			*hi = pos;
	}
}

/* (1.13.0) What a move of the program's reads once the moves have stopped
 * (or one a command key brought, COMMAND): the caret went from FROM to AT
 * (-1: not known), the selection from OS..OE to NS..NE; the text changes
 * of the moves would have carried the caret to LO..HI (FROM..FROM if there
 * were none); the focus moved FOCUS_AGO microseconds before the moves
 * began. Returns
 *   CARET_NONE  nothing: the focus moved just before (it is said with its
 *               text), nothing changed, only a selection went away, or
 *               (no command key) the caret only went along with the text
 *               (a log appended to at the caret, a text put in anew), or
 *               what got selected is just what was inserted (completion)
 *   CARET_ALL   what is selected now, all of it ("... selected")
 *   CARET_LINE  the line at the caret */
static inline enum caret_unit caret_program_unit(int command, gint64 focus_ago, int from, int at,
                                                 int os, int oe, int ns, int ne, int lo, int hi)
{
	if (focus_ago < CARET_FOCUS_US || from < 0 || at < 0)
		return CARET_NONE;
	if (os > oe) { int x = os; os = oe; oe = x; }
	if (ns > ne) { int x = ns; ns = ne; ne = x; }
	if (ns != ne) {
		if (ns == os && ne == oe && at == from)
			return CARET_NONE;
		if (!command && lo < hi && lo <= ns && ne <= hi)
			return CARET_NONE;
		return CARET_ALL;
	}
	if (at == from)
		return CARET_NONE;
	if (!command && lo <= at && at <= hi)
		return CARET_NONE;
	return CARET_LINE;
}

/* (1.14.0) A Find bar: is the focus a find field and the text OTHER (not
 * the focus) one whose caret it moves? The focus: an editable text of one
 * line (FOCUS_EDITABLE, FOCUS_ONE_LINE: not multi-line; GTK's entries,
 * Chromium's fields and its own find bar), no password field nor terminal
 * (FOCUS_SECRET); the other text: not of one line (a text view, a text
 * area, a page's paragraph: OTHER_ONE_LINE), no password field nor terminal
 * (OTHER_SECRET), in the same window (SAME_WINDOW) */
static inline int caret_match_texts(int focus_editable, int focus_one_line, int focus_secret,
                                    int other_one_line, int other_secret, int same_window)
{
	return focus_editable && focus_one_line && !focus_secret && !other_one_line && !other_secret &&
	       same_window;
}

/* (1.14.0) Is the key SYM (MODS) one that finds the next match (Enter,
 * Shift+Enter: the previous one; F3, Ctrl+G, any command key)? Then a match
 * in the same paragraph of a page is read again (caret_match_at's SAME) */
static inline int caret_match_next(KeySym sym, unsigned int mods)
{
	return sym == XK_Return || sym == XK_KP_Enter || caret_key_command(sym, mods);
}

/* (1.14.0) Where the match a Find bar moved to is (the offset whose line is
 * read), or -1: nothing to read. KEY: the moves began just after a key (in
 * the find field; else they are the program's own, in a text that isn't
 * the focus: not read); NEXT: that key finds the next match
 * (caret_match_next); the other text's caret went from FROM to AT (FROM -1:
 * not known, the text is new or a page's paragraph, whose caret Chromium
 * doesn't tell), its selection from OS..OE to NS..NE; CHANGED: its text
 * changed in these moves, which would have carried the caret to LO..HI;
 * SAME: (FROM not known) the match is in the paragraph read last. Read:
 * the start of what is selected now (the match), else the caret. Not read:
 * nothing changed, only the selection went away, the same match made longer
 * or shorter (its start stays: the next letter typed), the caret only went
 * along with the text (a filter that puts in only the lines found, a log)
 * or what got selected was just inserted; with FROM not known, a text that
 * changed (it can't be told) or (without NEXT) the paragraph read last. */
static inline int caret_match_at(int key, int next, int same, int from, int at,
                                 int os, int oe, int ns, int ne, int changed, int lo, int hi)
{
	int pos;

	if (!key)
		return -1;
	if (os > oe) { int x = os; os = oe; oe = x; }
	if (ns > ne) { int x = ns; ns = ne; ne = x; }
	pos = ns != ne ? ns : at;
	if (pos < 0)
		return -1;
	if (from < 0) {
		if (changed || (same && !next))
			return -1;
		return pos;
	}
	if (!changed)
		lo = hi = from;
	if (ns != ne) {
		if (ns == os && ne == oe && at == from)
			return -1;
		if (os != oe && ns == os)
			return -1;
		if (changed && lo < hi && lo <= ns && ne <= hi)
			return -1;
		return ns;
	}
	if (at == from || (lo <= at && at <= hi))
		return -1;
	return at;
}

/* (1.15.0) A field the program fills anew: some programs put the whole text
 * of a text field in again after each key (a filter that tidies what is
 * typed, a page's script that sets the field's value): AT-SPI then reports
 * all of the old text deleted at 0 and all of the new one inserted at 0,
 * and the letter typed was not said (only a text of up to 2 characters is)
 * or Backspace said the whole old text. Within CARET_REFILL_MS after such a
 * delete, after a key, in the focus (no password field), an insert at 0 in
 * the same text is taken as the second half: the two texts are compared
 * (caret_refill) and what changed is said as for typing
 * (caret_refill_says). Longer texts than CARET_REFILL_MAX characters are
 * left as they are. */
#define CARET_REFILL_MS  80
#define CARET_REFILL_MAX 5000

/* Where OLD and NEW (UTF-8) differ: the one edit that makes NEW of OLD, at
 * *AT (characters), *DEL characters of OLD taken out there and *INS of NEW
 * put in (the text they have in common at the start, then at the end, is
 * kept: "abc" to "abxc" is 'x' inserted at 2). Returns 1 if NEW is OLD with
 * that edit, as typing makes it: they have text in common and it is at
 * least half of the longer one; else 0, read as before: a text put in for
 * another, or the same text again (a letter typed over all of the same
 * letter selected: that letter is said). */
static inline int caret_refill(const char *old, const char *new, int *at, int *del, int *ins)
{
	glong ol = 0, nl = 0, p = 0, s = 0;
	gunichar *o = g_utf8_to_ucs4_fast(old ? old : "", -1, &ol);
	gunichar *n = g_utf8_to_ucs4_fast(new ? new : "", -1, &nl);
	int ok;

	while (p < ol && p < nl && o[p] == n[p])
		p++;
	while (s < ol - p && s < nl - p && o[ol - 1 - s] == n[nl - 1 - s])
		s++;
	*at = (int)p;
	*del = (int)(ol - p - s);
	*ins = (int)(nl - p - s);
	ok = ol > 0 && p + s > 0 && 2 * (p + s) >= MAX(ol, nl) && (*del > 0 || *ins > 0);
	g_free(o);
	g_free(n);
	return ok;
}

/* What is said for such a refill (caret_refill) after the key SYM: what
 * Backspace deleted (CARET_REFILL_DELETED), the character Delete brought to
 * the caret (CARET_REFILL_AT_CARET), the 1 or 2 characters typed
 * (CARET_REFILL_INSERTED: on_insert's rule), else nothing (a longer
 * paste, as without the refill). */
enum caret_refill_say { CARET_REFILL_NOTHING, CARET_REFILL_DELETED, CARET_REFILL_AT_CARET, CARET_REFILL_INSERTED };

static inline enum caret_refill_say caret_refill_says(KeySym sym, int del, int ins)
{
	if (del > 0 && sym == XK_BackSpace)
		return CARET_REFILL_DELETED;
	if (del > 0 && (sym == XK_Delete || sym == XK_KP_Delete))
		return CARET_REFILL_AT_CARET;
	if (ins > 0 && ins <= 2)
		return CARET_REFILL_INSERTED;
	return CARET_REFILL_NOTHING;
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

/* --- (1.16.0) Clicks and scrolling in xterm, for my-term (term_click) --------------------- */

/* Is a window W x H inside a window PW x PH xterm's scroll bar (narrow,
 * about as tall)? The pointer on it: the text window is its parent. */
static inline int term_is_scroll_bar(int w, int h, int pw, int ph)
{
	return w > 0 && h > 0 && pw > 0 && w * 4 < pw && h * 2 >= ph;
}

/* Shift+Page Up / Down: xterm scrolls back / forward half a screen
 * (its translations "Shift <KeyPress> Prior: scroll-back(1,halfpage)":
 * other modifiers don't matter); 'U', 'D' or 0 */
static inline char term_page_key(KeySym sym, unsigned int mods)
{
	if (!(mods & ShiftMask))
		return 0;
	return sym == XK_Prior ? 'U' : sym == XK_Next ? 'D' : 0;
}

/* An Xt boolean resource ("true", "on", "yes", "1"; "false", "off",
 * "no", "0", any case); DEF when not set or not one of them */
static inline int term_resource_bool(const char *v, int def)
{
	static const char *const yes[] = { "true", "on", "yes", "1" }, *const no[] = { "false", "off", "no", "0" };

	for (int i = 0; v && i < 4; i++) {
		if (!g_ascii_strcasecmp(v, yes[i]))
			return 1;
		if (!g_ascii_strcasecmp(v, no[i]))
			return 0;
	}
	return def;
}

/* An integer resource (DEF when not set or not a number from 0 to MAX) */
static inline int term_resource_int(const char *v, int def, int max)
{
	char *end;
	long n;

	if (!v || !*v)
		return def;
	n = strtol(v, &end, 10);
	while (*end == ' ' || *end == '\t')
		end++;
	return *end || n < 0 || n > max ? def : (int)n;
}

/* The line my-term is told xterm's resources by:
 * "C BORDER SAVELINES SCROLLTTYOUTPUT SCROLLKEY MULTICLICKTIME CHARCLASS"
 * (CHARCLASS without blanks; "-" when not set or with other characters
 * than xterm's "low-high:class," and numbers have); its length */
static inline int term_config_line(char *out, size_t size, int border, int save_lines, int tty_output,
                                   int key, int multi_click, const char *char_class)
{
	char cc[512];
	size_t n = 0;
	int ok = char_class != NULL;

	for (const char *c = char_class; ok && *c; c++) {
		if (*c == ' ' || *c == '\t')
			continue;
		if (!strchr("0123456789abcdefABCDEFxX-:,", *c) || n == sizeof cc - 1)
			ok = 0;
		else
			cc[n++] = *c;
	}
	cc[n] = '\0';
	return snprintf(out, size, "C %d %d %d %d %d %s\n", border, save_lines, tty_output ? 1 : 0, key ? 1 : 0,
	                multi_click, ok && n ? cc : "-");
}

#endif
