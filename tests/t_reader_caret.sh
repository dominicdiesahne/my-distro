#!/bin/bash
# The screen reader's caret reading (1.11.0) without a VM: what each key
# reads (panel/my-reader-caret.h: the character, word, line, paragraph,
# the selection), which part of a selection got selected or unselected,
# the names said for a character alone, and (1.12.0) whether a key or a
# click moved the caret and what a click reads, (1.13.0) which keys edit or
# are commands, where text changes carry the caret and what a move of the
# program's reads, (1.14.0) when and where the match a Find bar moved to
# in another text is read, (1.15.0) what a field the program fills anew
# after a key (all of its text deleted and inserted again) says, (1.16.0)
# what it tells my-term about xterm (its scroll bar, Shift+Page Up / Down,
# its resources as a line). Needs
# gcc and the X11 and GLib headers (and GLib): bash tests/t_reader_caret.sh
# What AT-SPI programs (GTK, Chromium) report and what the reader then says
# is checked on the live system (tests/t_live.py).
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
SRC=$HERE/..
W=$(mktemp -d)
trap 'rm -rf "$W"' EXIT
cat > "$W/t.c" <<'EOF'
#include <stdio.h>
#include "my-reader-caret.h"

static int fails;

static void is(const char *name, long got, long want)
{
	printf("%s %s", got == want ? "PASS" : "FAIL", name);
	if (got != want)
		printf(" (got %ld, want %ld)", got, want);
	printf("\n");
	fails += got != want;
}

static void str(const char *name, const char *got, const char *want)
{
	int ok = (!got && !want) || (got && want && !strcmp(got, want));

	printf("%s %s", ok ? "PASS" : "FAIL", name);
	if (!ok)
		printf(" (got '%s', want '%s')", got ? got : "NULL", want ? want : "NULL");
	printf("\n");
	fails += !ok;
}

static void sel(const char *name, int os, int oe, int ns, int ne, int want, int ws, int we)
{
	int s = -1, e = -1, how = caret_selection_change(os, oe, ns, ne, &s, &e);
	char buf[256];

	snprintf(buf, sizeof buf, "%s: how", name);
	is(buf, how, want);
	if (want) {
		snprintf(buf, sizeof buf, "%s: from", name);
		is(buf, s, ws);
		snprintf(buf, sizeof buf, "%s: to", name);
		is(buf, e, we);
	}
}

/* (1.15.0) caret_refill: whether it takes OLD to NEW as typing (OK) and
 * the edit it finds (only checked when it does) */
static void refill(const char *name, const char *old, const char *new, int ok, int at, int del, int ins)
{
	int a = -1, d = -1, i = -1, got = caret_refill(old, new, &a, &d, &i);
	char buf[256];

	snprintf(buf, sizeof buf, "refill %s: typing", name);
	is(buf, got, ok);
	snprintf(buf, sizeof buf, "refill %s: at", name);
	is(buf, a, at);
	snprintf(buf, sizeof buf, "refill %s: deleted", name);
	is(buf, d, del);
	snprintf(buf, sizeof buf, "refill %s: inserted", name);
	is(buf, i, ins);
}

int main(void)
{
	is("Left: the character", caret_unit(XK_Left, 0), CARET_CHAR);
	is("Right with Shift: the character (selection)", caret_unit(XK_Right, ShiftMask), CARET_CHAR);
	is("Ctrl+Right: the word", caret_unit(XK_Right, ControlMask), CARET_WORD);
	is("Ctrl+Shift+Left: the word", caret_unit(XK_Left, ControlMask | ShiftMask), CARET_WORD);
	is("Up: the line", caret_unit(XK_Up, 0), CARET_LINE);
	is("Down with Caps Lock: the line", caret_unit(XK_Down, LockMask), CARET_LINE);
	is("Page Down: the line", caret_unit(XK_Next, 0), CARET_LINE);
	is("Ctrl+Up: the paragraph", caret_unit(XK_Up, ControlMask), CARET_PARAGRAPH);
	is("Home: the character", caret_unit(XK_Home, 0), CARET_CHAR);
	is("End: the character", caret_unit(XK_End, 0), CARET_CHAR);
	is("Ctrl+Home: the line", caret_unit(XK_Home, ControlMask), CARET_LINE);
	is("Ctrl+End: the line", caret_unit(XK_End, ControlMask), CARET_LINE);
	is("keypad Left without Num Lock: the character", caret_unit(XK_KP_Left, 0), CARET_CHAR);
	is("keypad Left with Num Lock types (4): nothing", caret_unit(XK_KP_Left, Mod2Mask), CARET_NONE);
	is("Left with Num Lock: the character", caret_unit(XK_Left, Mod2Mask), CARET_CHAR);
	is("Ctrl+A: the selection", caret_unit(XK_a, ControlMask), CARET_ALL);
	is("Ctrl+Shift+A: nothing", caret_unit(XK_a, ControlMask | ShiftMask), CARET_NONE);
	is("a typed letter: nothing", caret_unit(XK_a, 0), CARET_NONE);
	is("Backspace: nothing (it says what it deleted)", caret_unit(XK_BackSpace, 0), CARET_NONE);
	is("Delete: nothing", caret_unit(XK_Delete, 0), CARET_NONE);
	is("Return: nothing", caret_unit(XK_Return, 0), CARET_NONE);
	is("Tab: nothing", caret_unit(XK_Tab, 0), CARET_NONE);

	sel("no selection before or after", 3, 3, 4, 4, 0, 0, 0);
	sel("the same selection", 2, 5, 2, 5, 0, 0, 0);
	sel("Shift+Right from nothing", 3, 3, 3, 4, 1, 3, 4);
	sel("Shift+Right again", 3, 4, 3, 5, 1, 4, 5);
	sel("Shift+Left back", 3, 5, 3, 4, -1, 4, 5);
	sel("Shift+Left from nothing", 3, 3, 2, 3, 1, 2, 3);
	sel("Shift+Left again", 2, 3, 1, 3, 1, 1, 2);
	sel("Shift+Right back", 1, 3, 2, 3, -1, 1, 2);
	sel("the selection gone", 1, 3, 3, 3, -1, 1, 3);
	sel("Ctrl+A", 5, 5, 0, 9, 1, 0, 9);
	sel("past the anchor: the new selection", 3, 5, 1, 3, 1, 1, 3);
	sel("start and end the other way round", 5, 3, 3, 6, 1, 5, 6);

	str("the end of the text: blank", caret_char_name(""), "blank");
	str("no text: blank", caret_char_name(NULL), "blank");
	str("a new line: blank", caret_char_name("\n"), "blank");
	str("a space", caret_char_name(" "), "space");
	str("a no-break space", caret_char_name("\xc2\xa0"), "space");
	str("a tab", caret_char_name("\t"), "tab");
	str("a letter: eSpeak says it", caret_char_name("b"), NULL);
	str("a full stop: eSpeak says it", caret_char_name("."), NULL);

	/* (1.12.0) a key or a click (times in microseconds; 700 ms: recent) */
#define MS 1000
	is("nothing pressed yet: the program moved it", caret_cause(5000 * MS, 0, 0, 0, 0, 0, 0), CAUSE_NONE);
	is("a key just now", caret_cause(5000 * MS, 1, 4900 * MS, 0, 0, 0, 0), CAUSE_KEY);
	is("a key a second ago: the program", caret_cause(5000 * MS, 1, 4000 * MS, 0, 0, 0, 0), CAUSE_NONE);
	is("a key held for 10 s (repeats)", caret_cause(15000 * MS, 1, 5000 * MS, 1, 0, 0, 0), CAUSE_KEY);
	is("a key held for over a minute (a lost release): the program",
	   caret_cause(70000 * MS, 1, 5000 * MS, 1, 0, 0, 0), CAUSE_NONE);
	is("a click just now", caret_cause(5000 * MS, 0, 0, 0, 1, 4950 * MS, 0), CAUSE_CLICK);
	is("a click a second ago: the program", caret_cause(5000 * MS, 0, 0, 0, 1, 4000 * MS, 0), CAUSE_NONE);
	is("a drag (the button held 5 s)", caret_cause(10000 * MS, 0, 0, 0, 1, 5000 * MS, 1), CAUSE_CLICK);
	is("a click after a key: the click", caret_cause(5000 * MS, 1, 4700 * MS, 0, 1, 4900 * MS, 0), CAUSE_CLICK);
	is("a key after a click: the key", caret_cause(5000 * MS, 1, 4900 * MS, 0, 1, 4700 * MS, 0), CAUSE_KEY);
	is("a click long after a key", caret_cause(5000 * MS, 1, 1000 * MS, 0, 1, 4900 * MS, 0), CAUSE_CLICK);
	is("a key long after a click", caret_cause(5000 * MS, 1, 4900 * MS, 0, 1, 1000 * MS, 0), CAUSE_KEY);
	is("a click: the line", caret_click_unit(0, 7, 7), CARET_LINE);
	is("a click that gave the text the focus: nothing more", caret_click_unit(1, 7, 7), CARET_NONE);
	is("a drag or double click: what got selected", caret_click_unit(0, 3, 7), CARET_ALL);
	is("... also if it gave the text the focus", caret_click_unit(1, 3, 7), CARET_ALL);

	/* (1.13.0) keys that edit (their move isn't read) and command keys
	 * (their move is the program's, read) */
	is("a typed letter edits", caret_key_edits(XK_e, 0), 1);
	is("a capital letter (Shift) edits", caret_key_edits(XK_e, ShiftMask), 1);
	is("AltGr+Q (@) edits", caret_key_edits(XK_q, Mod5Mask), 1);
	is("Ctrl+Alt+Q (AltGr) edits", caret_key_edits(XK_q, ControlMask | Mod1Mask), 1);
	is("an umlaut edits", caret_key_edits(XK_adiaeresis, 0), 1);
	is("a dead key edits", caret_key_edits(XK_dead_circumflex, 0), 1);
	is("a Unicode keysym edits", caret_key_edits(0x10020ac, 0), 1);
	is("Space edits", caret_key_edits(XK_space, 0), 1);
	is("Enter edits", caret_key_edits(XK_Return, 0), 1);
	is("Shift+Enter edits", caret_key_edits(XK_Return, ShiftMask), 1);
	is("keypad Enter edits", caret_key_edits(XK_KP_Enter, 0), 1);
	is("Backspace edits", caret_key_edits(XK_BackSpace, 0), 1);
	is("Ctrl+Backspace edits", caret_key_edits(XK_BackSpace, ControlMask), 1);
	is("Delete edits", caret_key_edits(XK_Delete, 0), 1);
	is("Tab edits (or moves the focus)", caret_key_edits(XK_Tab, 0), 1);
	is("Escape: not read", caret_key_edits(XK_Escape, 0), 1);
	is("keypad 4 with Num Lock (KP_Left) edits", caret_key_edits(XK_KP_Left, Mod2Mask), 1);
	is("Ctrl+V edits", caret_key_edits(XK_v, ControlMask), 1);
	is("Ctrl+Shift+V edits", caret_key_edits(XK_v, ControlMask | ShiftMask), 1);
	is("Ctrl+X edits", caret_key_edits(XK_x, ControlMask), 1);
	is("Ctrl+Z doesn't (undo)", caret_key_edits(XK_z, ControlMask), 0);
	is("Ctrl+Z: a command key", caret_key_command(XK_z, ControlMask), 1);
	is("Ctrl+Shift+Z: a command key (redo)", caret_key_command(XK_z, ControlMask | ShiftMask), 1);
	is("Ctrl+Y: a command key", caret_key_command(XK_y, ControlMask), 1);
	is("F3: a command key (Find next)", caret_key_command(XK_F3, 0), 1);
	is("Ctrl+G: a command key", caret_key_command(XK_g, ControlMask), 1);
	is("Alt+N: a command key", caret_key_command(XK_n, Mod1Mask), 1);
	is("a letter: no command key", caret_key_command(XK_e, 0), 0);
	is("Enter: no command key", caret_key_command(XK_Return, 0), 0);
	is("Left: no command key (it is read itself)", caret_key_command(XK_Left, 0), 0);
	is("Ctrl+A: no command key", caret_key_command(XK_a, ControlMask), 0);
	is("Shift+Down: no command key", caret_key_command(XK_Down, ShiftMask), 0);
	is("no key: no command key", caret_key_command(NoSymbol, 0), 0);

	/* (1.13.0) where text changes carry the caret: LO..HI */
	{
		int lo = 10, hi = 10;

		caret_text_moved(&lo, &hi, 20, 5, 1);
		is("insert after the caret: it stays (lo)", lo, 10);
		is("... (hi)", hi, 10);
		caret_text_moved(&lo, &hi, 2, 3, 1);
		is("insert before the caret pushes it on (lo)", lo, 13);
		is("... (hi)", hi, 13);
		caret_text_moved(&lo, &hi, 13, 4, 1);
		is("insert right at the caret: before it (lo)", lo, 13);
		is("... or after it (hi)", hi, 17);
		caret_text_moved(&lo, &hi, 0, 2, 0);
		is("delete before the caret pulls it back (lo)", lo, 11);
		is("... (hi)", hi, 15);
		caret_text_moved(&lo, &hi, 12, 10, 0);
		is("delete around it brings it to the start (lo)", lo, 11);
		is("... (hi)", hi, 12);
		lo = hi = 30;
		caret_text_moved(&lo, &hi, 0, 30, 0);
		caret_text_moved(&lo, &hi, 0, 42, 1);
		is("the whole text put in anew: anywhere in it (lo)", lo, 0);
		is("... (hi)", hi, 42);
		lo = hi = -1;
		caret_text_moved(&lo, &hi, 0, 5, 1);
		is("a caret not known stays so", lo, -1);
	}

	/* (1.13.0) what a move of the program's reads (focus 5 s before) */
#define FAR (5000 * (gint64)MS)
	is("the program moves the caret to another line: the line",
	   caret_program_unit(0, FAR, 4, 30, 4, 4, 30, 30, 4, 4), CARET_LINE);
	is("... it selects a word: what is selected",
	   caret_program_unit(0, FAR, 4, 33, 4, 4, 30, 33, 4, 4), CARET_ALL);
	is("... the same with the ends the other way round",
	   caret_program_unit(0, FAR, 4, 30, 4, 4, 33, 30, 4, 4), CARET_ALL);
	is("Find next: another match selected", caret_program_unit(1, FAR, 33, 53, 30, 33, 50, 53, 33, 33), CARET_ALL);
	is("the focus moved 300 ms before: nothing (it is said)",
	   caret_program_unit(0, 300 * MS, 4, 30, 4, 4, 30, 30, 4, 4), CARET_NONE);
	is("... nor a selection", caret_program_unit(0, 300 * MS, 4, 33, 4, 4, 30, 33, 4, 4), CARET_NONE);
	is("... with a command key neither", caret_program_unit(1, 300 * MS, 4, 30, 4, 4, 30, 30, 4, 4), CARET_NONE);
	is("nothing changed: nothing", caret_program_unit(0, FAR, 7, 7, 7, 7, 7, 7, 7, 7), CARET_NONE);
	is("the same selection: nothing", caret_program_unit(0, FAR, 9, 9, 3, 9, 3, 9, 9, 9), CARET_NONE);
	is("only the selection gone: nothing", caret_program_unit(0, FAR, 9, 9, 3, 9, 9, 9, 9, 9), CARET_NONE);
	is("the caret not known before: nothing", caret_program_unit(0, FAR, -1, 9, 0, 0, 9, 9, -1, -1), CARET_NONE);
	is("a log appended to at the caret: nothing",
	   caret_program_unit(0, FAR, 100, 120, 100, 100, 120, 120, 100, 120), CARET_NONE);
	is("... the caret left before the text: nothing",
	   caret_program_unit(0, FAR, 100, 100, 100, 100, 100, 100, 100, 120), CARET_NONE);
	is("text inserted before the caret pushed it on: nothing",
	   caret_program_unit(0, FAR, 50, 55, 50, 50, 55, 55, 55, 55), CARET_NONE);
	is("text deleted before the caret pulled it back: nothing",
	   caret_program_unit(0, FAR, 50, 45, 50, 50, 45, 45, 45, 45), CARET_NONE);
	is("a typed letter whose key was long ago (inserted at the caret): nothing",
	   caret_program_unit(0, FAR, 50, 51, 50, 50, 51, 51, 50, 51), CARET_NONE);
	is("text inserted, but the caret jumped elsewhere: the line",
	   caret_program_unit(0, FAR, 50, 3, 50, 50, 3, 3, 50, 60), CARET_LINE);
	is("what got selected was just inserted (completion): nothing",
	   caret_program_unit(0, FAR, 3, 12, 3, 3, 3, 12, 3, 12), CARET_NONE);
	is("a selection elsewhere than what was inserted: what is selected",
	   caret_program_unit(0, FAR, 3, 40, 3, 3, 30, 40, 3, 12), CARET_ALL);
	is("Ctrl+Z took the typed text away (the caret went back with it): the line",
	   caret_program_unit(1, FAR, 50, 45, 50, 50, 45, 45, 45, 45), CARET_LINE);
	is("Ctrl+Z put deleted text back, selected: what is selected",
	   caret_program_unit(1, FAR, 50, 58, 50, 50, 50, 58, 50, 58), CARET_ALL);

	/* (1.14.0) a Find bar: the focus in its field, the match in another text */
	is("a find field (one line) and a text view: read", caret_match_texts(1, 1, 0, 0, 0, 1), 1);
	is("... the focus not editable: not", caret_match_texts(0, 1, 0, 0, 0, 1), 0);
	is("... the focus a text area (more lines): not", caret_match_texts(1, 0, 0, 0, 0, 1), 0);
	is("... the focus a password field or terminal: not", caret_match_texts(1, 1, 1, 0, 0, 1), 0);
	is("... the other text of one line (another field): not", caret_match_texts(1, 1, 0, 1, 0, 1), 0);
	is("... the other text a password field or terminal: not", caret_match_texts(1, 1, 0, 0, 1, 1), 0);
	is("... in another window: not", caret_match_texts(1, 1, 0, 0, 0, 0), 0);
	is("Enter finds the next match", caret_match_next(XK_Return, 0), 1);
	is("Shift+Enter (the previous one)", caret_match_next(XK_Return, ShiftMask), 1);
	is("keypad Enter", caret_match_next(XK_KP_Enter, 0), 1);
	is("F3", caret_match_next(XK_F3, 0), 1);
	is("Ctrl+G", caret_match_next(XK_g, ControlMask), 1);
	is("a typed letter doesn't", caret_match_next(XK_e, 0), 0);
	is("Backspace doesn't", caret_match_next(XK_BackSpace, 0), 0);
	/* caret_match_at(key, next, same, from, at, os, oe, ns, ne, changed, lo, hi) */
	is("a letter typed: the match selected elsewhere, its start",
	   caret_match_at(1, 0, 0, 0, 33, 0, 0, 30, 33, 0, 0, 0), 30);
	is("... the text seen for the first time (caret not known): the match",
	   caret_match_at(1, 0, 0, -1, 33, 0, 0, 30, 33, 0, -1, -1), 30);
	is("... the ends the other way round", caret_match_at(1, 0, 0, 0, 30, 0, 0, 33, 30, 0, 0, 0), 30);
	is("no key just before (the program's own move in a text not the focus): nothing",
	   caret_match_at(0, 0, 0, 0, 33, 0, 0, 30, 33, 0, 0, 0), -1);
	is("the next letter makes the same match longer: nothing",
	   caret_match_at(1, 0, 0, 33, 34, 30, 33, 30, 34, 0, 33, 33), -1);
	is("... Backspace makes it shorter: nothing",
	   caret_match_at(1, 0, 0, 34, 33, 30, 34, 30, 33, 0, 34, 34), -1);
	is("the next letter: the first match is further on: its start",
	   caret_match_at(1, 0, 0, 33, 64, 30, 33, 60, 64, 0, 33, 33), 60);
	is("Enter: the next match", caret_match_at(1, 1, 0, 64, 84, 60, 64, 80, 84, 0, 64, 64), 80);
	is("Enter: the next match before (wrapped round)", caret_match_at(1, 1, 0, 84, 34, 80, 84, 30, 34, 0, 84, 84), 30);
	is("Enter, only one match (the same selection): nothing",
	   caret_match_at(1, 1, 0, 34, 34, 30, 34, 30, 34, 0, 34, 34), -1);
	is("no match (nothing changed): nothing", caret_match_at(1, 0, 0, 34, 34, 30, 34, 30, 34, 0, 34, 34), -1);
	is("only the selection went away: nothing", caret_match_at(1, 0, 0, 34, 34, 30, 34, 34, 34, 0, 34, 34), -1);
	is("a find that only moves the caret: there", caret_match_at(1, 0, 0, 5, 40, 5, 5, 40, 40, 0, 5, 5), 40);
	is("... the caret where it was: nothing", caret_match_at(1, 0, 0, 40, 40, 40, 40, 40, 40, 0, 40, 40), -1);
	is("the caret not known now (and nothing selected): nothing",
	   caret_match_at(1, 0, 0, 5, -1, 5, 5, -1, -1, 0, 5, 5), -1);
	is("a filter that puts in only the lines found (the caret went along): nothing",
	   caret_match_at(1, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 120), -1);
	is("... the caret left at the end of it: nothing",
	   caret_match_at(1, 0, 0, 0, 120, 0, 0, 120, 120, 1, 0, 120), -1);
	is("... the text seen for the first time: nothing (it changed)",
	   caret_match_at(1, 0, 0, -1, 0, 0, 0, 0, 0, 1, -1, -1), -1);
	is("what got selected was just inserted: nothing",
	   caret_match_at(1, 0, 0, 3, 12, 3, 3, 3, 12, 1, 3, 12), -1);
	is("text inserted, but the match selected elsewhere: its start",
	   caret_match_at(1, 0, 0, 3, 44, 3, 3, 40, 44, 1, 3, 12), 40);
	is("a page's paragraph (Chromium: the caret not known), a new one: read",
	   caret_match_at(1, 0, 0, -1, 0, 0, 0, 0, 0, 0, -1, -1), 0);
	is("... the paragraph read last, by the next letter: nothing",
	   caret_match_at(1, 0, 1, -1, 0, 0, 0, 0, 0, 0, -1, -1), -1);
	is("... the paragraph read last, by Enter (the next match in it): read",
	   caret_match_at(1, 1, 1, -1, 0, 0, 0, 0, 0, 0, -1, -1), 0);

	/* (1.15.0) a field the program fills anew: caret_refill(old, new) */
	refill("a letter typed at the end", "kern", "kerne", 1, 4, 0, 1);
	refill("... in the middle", "kene", "kerne", 1, 2, 0, 1);
	refill("... at the start", "erne", "kerne", 1, 0, 0, 1);
	refill("... the first after one letter", "k", "ke", 1, 1, 0, 1);
	refill("... the same letter again (aa to aaa)", "aa", "aaa", 1, 2, 0, 1);
	refill("... a letter of two bytes", "gr\xc3\xbc", "gr\xc3\xbcn", 1, 3, 0, 1);
	refill("... after one of two bytes", "\xc3\xbc", "\xc3\xbc" "b", 1, 1, 0, 1);
	refill("Backspace at the end", "kerne", "kern", 1, 4, 1, 0);
	refill("Backspace in the middle", "kerne", "kene", 1, 2, 1, 0);
	refill("a letter typed over a selected word", "hello world", "hello x", 1, 6, 5, 1);
	refill("a program that changes what is typed (to upper case)", "ab", "ABc", 0, 0, 2, 3);
	refill("a text put in for another", "hello", "x", 0, 0, 5, 1);
	refill("... a long paste", "x", "xyz12", 0, 1, 0, 4);
	refill("the same text again: as before", "a", "a", 0, 1, 0, 0);
	refill("nothing there before", "", "a", 0, 0, 0, 1);
	is("says: a letter typed", caret_refill_says(XK_e, 0, 1), CARET_REFILL_INSERTED);
	is("says: two characters (a dead key's)", caret_refill_says(XK_e, 0, 2), CARET_REFILL_INSERTED);
	is("says: a paste of three: nothing (as without the refill)", caret_refill_says(XK_v, 0, 3),
	   CARET_REFILL_NOTHING);
	is("says: Backspace, what it deleted", caret_refill_says(XK_BackSpace, 1, 0), CARET_REFILL_DELETED);
	is("says: Delete, the character at the caret", caret_refill_says(XK_Delete, 1, 0), CARET_REFILL_AT_CARET);
	is("says: keypad Delete too", caret_refill_says(XK_KP_Delete, 1, 0), CARET_REFILL_AT_CARET);
	is("says: a letter over a selection, the letter", caret_refill_says(XK_x, 5, 1), CARET_REFILL_INSERTED);
	is("says: Ctrl+X (cut): nothing", caret_refill_says(XK_x, 5, 0), CARET_REFILL_NOTHING);

	/* (1.16.0) what the reader tells my-term about xterm */
	is("xterm's scroll bar (16 x 436 in 739 x 436)", term_is_scroll_bar(16, 436, 739, 436), 1);
	is("... not the text window itself", term_is_scroll_bar(724, 436, 739, 436), 0);
	is("... not a short window (a menu)", term_is_scroll_bar(16, 100, 739, 436), 0);
	is("... not without a size", term_is_scroll_bar(0, 436, 739, 436), 0);
	is("Shift+Page Up: back", term_page_key(XK_Prior, ShiftMask), 'U');
	is("Shift+Page Down: forward", term_page_key(XK_Next, ShiftMask), 'D');
	is("Ctrl+Shift+Page Up: xterm scrolls too (other modifiers don't matter)",
	   term_page_key(XK_Prior, ShiftMask | ControlMask), 'U');
	is("Page Up without Shift: nothing (the program gets it)", term_page_key(XK_Prior, 0), 0);
	is("Shift+Up: nothing", term_page_key(XK_Up, ShiftMask), 0);
	is("a boolean resource: true", term_resource_bool("true", 0), 1);
	is("... On", term_resource_bool("On", 0), 1);
	is("... FALSE", term_resource_bool("FALSE", 1), 0);
	is("... not set: the default", term_resource_bool(NULL, 1), 1);
	is("... nonsense: the default", term_resource_bool("maybe", 0), 0);
	is("a number resource", term_resource_int("5", 2, 200), 5);
	is("... with a blank after it", term_resource_int("7 ", 2, 200), 7);
	is("... not a number: the default", term_resource_int("x5", 2, 200), 2);
	is("... too big: the default", term_resource_int("500", 2, 200), 2);
	is("... negative: the default", term_resource_int("-1", 2, 200), 2);
	{
		char l[700];

		term_config_line(l, sizeof l, 2, 1024, 1, 0, 250, NULL);
		str("the config line without charClass", l, "C 2 1024 1 0 250 -\n");
		term_config_line(l, sizeof l, 5, 0, 0, 1, 400, " 33:48, 37-38 : 48,0x2d:48");
		str("... with charClass (blanks taken out)", l, "C 5 0 0 1 400 33:48,37-38:48,0x2d:48\n");
		term_config_line(l, sizeof l, 2, 1024, 1, 0, 250, "33:48;rm");
		str("... a charClass with other characters: not passed on", l, "C 2 1024 1 0 250 -\n");
		term_config_line(l, sizeof l, 2, 1024, 1, 0, 250, "");
		str("... an empty one", l, "C 2 1024 1 0 250 -\n");
	}
	return fails != 0;
}
EOF
if ! gcc -Wall -Wextra -Werror -I"$SRC/panel" -o "$W/t" "$W/t.c" $(pkg-config --cflags glib-2.0 x11) $(pkg-config --libs glib-2.0); then
	echo "FAIL the test doesn't build"
	exit 1
fi
"$W/t"
RC=$?
[ $RC = 0 ] && echo "all passed" || echo "some FAILED"
exit $RC
