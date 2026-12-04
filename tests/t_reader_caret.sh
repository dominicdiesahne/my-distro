#!/bin/bash
# The screen reader's caret reading (1.11.0) without a VM: what each key
# reads (panel/my-reader-caret.h: the character, word, line, paragraph,
# the selection), which part of a selection got selected or unselected,
# the names said for a character alone, and (1.12.0) whether a key or a
# click moved the caret and what a click reads. Needs gcc and the X11 and GLib
# headers: bash tests/t_reader_caret.sh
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
	return fails != 0;
}
EOF
if ! gcc -Wall -Wextra -Werror -I"$SRC/panel" -o "$W/t" "$W/t.c" $(pkg-config --cflags glib-2.0 x11); then
	echo "FAIL the test doesn't build"
	exit 1
fi
"$W/t"
RC=$?
[ $RC = 0 ] && echo "all passed" || echo "some FAILED"
exit $RC
