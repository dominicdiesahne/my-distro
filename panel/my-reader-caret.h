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
 *
 * Any other key (typing, Backspace, Delete, Tab, Enter) moves it without a
 * word here: typed letters are said as they come, deleted ones too.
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
