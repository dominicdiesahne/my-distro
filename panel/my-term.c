/*
 * my-term (1.4.0, review keys and full-screen programs 1.5.0, the caret on
 * a command line 1.13.0, its start marked by the shell 1.14.0): lets the
 * screen reader read terminals. xterm knows nothing about the accessibility
 * bus, so my-reader can't ask it for its text; instead the xterm wrapper
 * (/usr/bin/xterm) runs the program in it through my-term while the screen
 * reader is on:
 *
 *     my-term [PROGRAM [ARGS]]       (default: $SHELL, else /bin/sh; 1.14.0: as a login shell)
 *
 * my-term runs PROGRAM on a pseudo-terminal of its own and copies
 * everything between it and the xterm unchanged (keys in, output out,
 * window size along). It sends text to my-reader through
 * $XDG_RUNTIME_DIR/my-reader.say as "WINDOWID<tab>TEXT" (an empty TEXT is
 * said as "blank"); my-reader says it only while this xterm (WINDOWID, set
 * by xterm) is the active window:
 *
 *   - what the program writes, without the escape sequences (colours,
 *     cursor movement), in pieces of up to about a second of output. Typed
 *     letters come back as the terminal's echo and are said too; a password
 *     prompt doesn't echo, so a password is never said.
 *   - a full-screen program (nano, htop, less, mc: on the terminal's
 *     alternate screen) isn't read as it writes, its screen changes all the
 *     time. After a key, once its screen is quiet, my-term says what the key
 *     changed: the line the cursor went to, the letters typed or deleted on
 *     the cursor's line, or else the line that got highlighted (a selected
 *     row in htop or a menu: reverse video or a background colour).
 *   - (1.13.0) caret keys on the normal screen (a shell's command line, as
 *     the reader does in text fields): once the program's echo is quiet,
 *     my-term reads its copy of the screen and says
 *        Left / Right, Ctrl+B / F       the character now at the cursor
 *        Home / End, Ctrl+A / E         the same ("blank" past the end)
 *        Ctrl+Left / Right, Alt+Left /  the word moved over
 *          Right, Alt+B / F
 *        Backspace                      the character it deleted
 *        Delete                         the character now at the cursor
 *        Up / Down, Ctrl+P / N          the new command line (history),
 *                                         without the prompt
 *     and not the echo itself (the shell's redraw). If the cursor didn't
 *     move and nothing changed (no echo: a password prompt, the start of
 *     the line) nothing is said. A key held down is read once, when it
 *     stops. A character alone goes as "WINDOWID:c<tab>CHAR" ("space" for a
 *     space; my-reader says it in its language).
 *   - (1.14.0) where the command line starts isn't guessed when the shell
 *     marks its prompt: the desktop's shell (BusyBox ash, /etc/profile.d/
 *     prompt.sh, in xterm only) writes the invisible semantic prompt
 *     sequences "ESC ] 133 ; A BEL" before the prompt and "ESC ] 133 ; B BEL"
 *     after it (and ";D;status" for the end of a command). The command line
 *     starts at the cursor where 133;B arrives; that follows scrolling and
 *     clears like before, and survives Ctrl+L, so Up / Down always read only
 *     the command. Without markers (another shell, a PS1 of the user's own)
 *     the cursor once quiet after Enter or Ctrl+C is taken as before. The
 *     sequences aren't said and aren't on the screen copy; xterm ignores
 *     them, so they pass on unchanged. (1.15.0) Also with a prompt of the
 *     user's own: bash, zsh and BusyBox ash put them back around it
 *     (/usr/lib/my-distro/prompt-marks.bash, prompt-marks.sh, /etc/zshrc).
 *   - (1.16.0) without the marks (a PS1 set at the prompt in ash, another
 *     shell, a PROMPT_COMMAND that sets PS1 after ours) my-term finds the
 *     prompt itself: a shell that waits for a command line has its line
 *     editing on, so the terminal is out of canonical mode (tcgetattr of
 *     the pseudo-terminal: ICANON off). When it goes there (and on Enter,
 *     as before) the cursor once quiet is where the command line starts,
 *     and the prompt's last line up to there is kept: after the screen was
 *     cleared (Ctrl+L) the row the command line is on that begins with it
 *     is the prompt again. A shell without line editing (canonical mode)
 *     is read as before: the cursor once quiet after Enter.
 *   - (1.17.0) the prompt found after the screen was cleared also when its
 *     last line changed (the time in it): the shell draws the command line
 *     again with the cursor as far into it as before, so the command line
 *     starts that far before the cursor (if its text up to the cursor is the
 *     same as before the key); else the prompt kept, where digits may be
 *     other digits and cells that differed between earlier prompts of the
 *     same width anything. In canonical mode (dash, no line editing) the
 *     cursor once quiet counts only while the program in the foreground
 *     waits for a line: it is blocked reading the terminal
 *     (/proc/PID/syscall of the terminal's foreground process group; if
 *     that can't be read, as before).
 *   - (1.15.0) a click in the terminal (the left button): the line clicked;
 *     a drag, a double click (a word) or a triple click (lines) what it
 *     selected, as "WINDOWID:s<tab>TEXT" (my-reader says "TEXT selected";
 *     "space": only blanks). Only reading: the shell's cursor doesn't move.
 *     my-term has no X connection; my-reader, which sees every button
 *     (XInput 2 raw events), writes where the pointer is to the fifo
 *     $XDG_RUNTIME_DIR/my-term.WINDOWID that my-term makes:
 *        "P|R X Y W H TIME STATE"  pressed / released at X, Y in the window
 *                                  under the pointer (W x H), at the X
 *                                  server's TIME (ms), with the modifiers
 *                                  STATE
 *     and my-term finds the cell from xterm's cell size (the window size in
 *     pixels xterm gives with the rows and columns, else W, H) and its
 *     border (internalBorder, 2). Like xterm: presses up to 250 ms
 *     (multiClickTime) after the last release count as a double or triple
 *     click, words are letters, digits and "_" (charClass). A single or
 *     double click is read after that time (another click may follow); the
 *     review line goes to the line clicked. Not while the program takes the mouse
 *     itself (mouse tracking: mc, htop; it gets the clicks as keys) unless
 *     Shift is held (then xterm selects).
 *   - (1.16.0) clicks also in xterm's scrollback, with its scroll bar, any
 *     border, the right button and xterm's character classes:
 *        "P|R X Y W H TIME STATE BUTTON SBX SBY SBW SBH"
 *     BUTTON 1 to 5; X, Y in xterm's text window (W x H) and its scroll bar
 *     in it, if shown (SBX, SBW: its left edge and width with its border;
 *     SBY, SBH: the top and height inside it; all 0 without one). The
 *     border is xterm's internalBorder if the window's size agrees (the
 *     cells, the scroll bar and twice the border, with less than a cell
 *     over), else what the size leaves. my-term keeps the lines that
 *     scrolled off the top as xterm does (saveLines of them) and works out
 *     which xterm shows as xterm moves them: the wheel (5 lines, with Ctrl
 *     half a screen; not while the program takes the mouse), Shift+Page Up
 *     / Down (half a screen; my-reader sends "K U|D STATE" for the active
 *     xterm), clicks on the scroll bar (Xaw's: the left / right button a
 *     line per text row down to the pointer forward / back, the middle one
 *     jumps there), Alt+middle click (clear-saved-lines); any output (and,
 *     with scrollKey, any key) brings it back to the bottom. The right
 *     button extends the selection as xterm does (the end nearer the
 *     pointer goes there, by the unit of the selection: characters, words
 *     or lines) and says what is selected then. Words are xterm's
 *     character classes (charClass), changed by the resource if it is set.
 *     my-reader sends xterm's resources before each press:
 *        "C BORDER SAVELINES SCROLLTTYOUTPUT SCROLLKEY MULTICLICKTIME CHARCLASS"
 *     (CHARCLASS "-": not set).
 *   - (1.17.0) xterm's command line (/proc/PPID/cmdline, if the parent is
 *     an xterm) wins over those resources: -sl, -cc, -b, -mc, -si / +si,
 *     -sk / +sk and -xrm for them (for the -name / -class given). xterm is
 *     asked itself (DECRQM) whether scrollTtyOutput and scrollKey are on, as
 *     my-term starts and after a Ctrl click (its menus can turn them on and
 *     off); after a menu also which screen it shows ("Show Alternate
 *     Screen") and where its cursor is (DECXCPR): somewhere else than in
 *     the copy, xterm was reset ("Do Full Reset", "Reset and Clear Saved
 *     Lines"): the copy is cleared, and the saved lines from before aren't
 *     read (they may be gone). The answers are taken out of what xterm
 *     types. With scrollTtyOutput off, output while scrolled back leaves
 *     xterm that many lines back (the lines move on under it, as xterm
 *     does). The scrollback has no limit of its own (saveLines lines, kept
 *     without their trailing blanks). A resize moves lines between the
 *     shown screen and the scrollback also on the alternate screen, and
 *     the normal screen loses its top rows there, as in xterm.
 *   - (1.17.0) a triple click selects the whole line, over the rows it
 *     wraps on (xterm's cutToBeginningOfLine, by default), and a double
 *     click's word goes on over a wrap, as xterm does: my-term keeps which
 *     rows wrapped (written on past the last column).
 *   - (1.19.0) the image's xterm (desktop/patches/xterm) says itself what
 *     was worked out above: how many lines it shows back, a reset from its
 *     menu (soft, full, with the saved lines cleared) and "Show Alternate
 *     Screen", whenever it was chosen. It makes a pair of connected sockets
 *     for the my-term it starts and gives it one, by its number in
 *     MY_TERM_CHANNEL; my-term takes that out of the environment and closes
 *     it to the program it runs, so nothing in the terminal can read or write
 *     it. An xterm without it is followed and asked as before (1.17.0). The
 *     alternate screen is kept as xterm keeps it while the normal one is
 *     shown, so what "Show Alternate Screen" shows is read.
 *   - (1.19.0) whether a program waits for a line (no line editing) is asked
 *     of the pseudo-terminal itself, so it is known for another user's too
 *     (dash under su); see tty_read_waits.
 *   - (1.19.0) a prompt whose width changed as it was drawn again is found
 *     by the command line after it, where the shell put the cursor somewhere
 *     else in it, or by the prompt with numbers of any length (9:59, 10:00),
 *     or by what the prompts seen had in common at their start and end.
 *   - review keys, kept from the program (my-term keeps a copy of the
 *     screen for them):
 *        Ctrl+Shift+Up / Down    the line above / below (the review line)
 *        Ctrl+Shift+End          the cursor's line (the review line goes there)
 *        Ctrl+Shift+Home         the whole screen
 *        Ctrl+Shift+Page Up      the last output again
 */
#define _GNU_SOURCE                       /* (struct ucred) */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pty.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#define SAY_MAX 600
#define MAXR 200
#define MAXC 400

static int master = -1;
static volatile sig_atomic_t winch;
static char say[SAY_MAX + 1], last_said[SAY_MAX + 1];
static size_t say_len;
static char fifo[256], window[32];

/* --- The copy of the screen -------------------------------------------------------------- */

#define HL 0x80000000u                    /* the cell is highlighted */
static uint32_t scr[MAXR][MAXC], saved_scr[MAXR][MAXC];   /* (1.19.0) saved_: the screen not shown, also the alternate one */
static unsigned char wrapped[MAXR], saved_wrapped[MAXR];   /* (1.17.0) the row goes on in the next one */
static int rows = 24, cols = 80, cy, cx, saved_cy, saved_cx, wrap_next;
static int top, bot = 23;                 /* the scrolling region */
static int alt;                           /* a full-screen program (alternate screen) */
static int reverse, bg;                   /* the current attributes */
static enum { TEXT, ESC, CSI, OSC, OSC_ESC, ESC_SKIP } state;
static char csi[64];                      /* the parameters of the escape sequence */
static size_t csi_len;
static uint32_t utf8;                     /* a character being decoded */
static int utf8_more;
static int mute;                          /* (1.13.0) a caret key's echo isn't said */
static int out_newline;                   /* the output had a new line */
static int in_y = -1, in_x;               /* (1.13.0) where the command line starts */
static int mark_b;                        /* (1.14.0) 133;B came in this output */
static int prompt_pending = 1;            /* the command line starts at the next quiet cursor */
static char osc[16];                      /* (1.14.0) the start of an OSC string */
static size_t osc_len;
static int osc_is;                        /* ... of an OSC ("ESC ]"; not DCS and the like) */
static int mouse_mode;                    /* (1.15.0) the program takes the clicks (mouse tracking) */
static int px_w, px_h;                    /* (1.15.0) the text's size in pixels (xterm's winsize) */
static uint32_t prompt_txt[MAXC];         /* (1.16.0) the prompt's last line, up to the command line */
static int prompt_len;                    /* (0: not known) */
static int was_editing;                   /* (1.16.0) the terminal was out of canonical mode */
static unsigned char prompt_var[MAXC];    /* (1.17.0) cells of it that differed between prompts */

/* (1.16.0) xterm's scrollback: the lines that scrolled off the top of the
 * normal screen (as xterm saves them: the scrolling region starts at the
 * top), up to its saveLines. Lines are numbered: screen row R is line
 * scrolled + R, the scrollback the sb_count lines before. (1.17.0) No limit
 * of its own (until 1.16.0: 4096 lines): a ring of lines kept without
 * their trailing blanks, as large as it needs to be, up to saveLines. */
struct sb_line {
	int len;                             /* the cells kept (the rest: blanks) */
	unsigned char wrapped;               /* (1.17.0) it goes on in the next line */
	uint32_t c[];
};
static struct sb_line **sb;               /* the ring: the oldest at sb_first */
static int sb_cap, sb_first, sb_count;
static long long scrolled;                /* the lines that went into it, ever */
static int save_lines = 1024;             /* xterm's saveLines */
static int view, view_known = 1;          /* xterm shows the screen VIEW lines back (0: the bottom) */
static int scroll_tty_output = 1;         /* xterm's scrollTtyOutput: output brings it to the bottom */
static int scroll_key;                    /* scrollKey: a key does */
static int stt_known, sk_known;           /* (1.17.0) xterm said them (DECRQM) or the program set them */
static int chan = -1;                     /* (1.19.0) what xterm says itself comes here (else -1) */
static int no_alt;                        /* (1.19.0) xterm's titeInhibit: programs get no alternate screen */
static int replaying;                     /* (1.19.0) output already said goes into the copy again */
static long long sb_doubt = -1;           /* (1.17.0) lines before this one may be gone (xterm was reset) */

static struct sb_line **sb_at(int i)      /* the I-th kept line, the oldest 0 */
{
	return &sb[(sb_first + i) % sb_cap];
}

/* away with the oldest lines, down to N */
static void sb_trim(int n)
{
	n = n < 0 ? 0 : n;
	while (sb_count > n) {
		free(*sb_at(0));
		*sb_at(0) = NULL;
		sb_first = (sb_first + 1) % sb_cap;
		sb_count--;
	}
	if (chan < 0 && view > sb_count)     /* (1.19.0: else xterm says it) */
		view = sb_count;
}

static void sb_clear(void)
{
	sb_trim(0);
	if (chan < 0) {
		view = 0;
		view_known = 1;
	}
	sb_doubt = -1;
}

static void sb_push(const uint32_t *row, int wrap)
{
	struct sb_line *l;
	int len = cols;

	scrolled++;                          /* (1.17.0: with scrollTtyOutput off xterm stays VIEW lines back) */
	if (save_lines <= 0)
		return;
	while (len > 0 && (row[len - 1] & ~HL) <= ' ')
		len--;
	if (sb_count >= save_lines)
		sb_trim(save_lines - 1);
	if (sb_count == sb_cap) {            /* a larger ring */
		int cap = sb_cap < 256 ? 256 : sb_cap * 2;
		struct sb_line **n;

		cap = cap > save_lines ? save_lines : cap;
		if (!(n = calloc(cap, sizeof *n))) {
			sb_clear();
			return;
		}
		for (int i = 0; i < sb_count; i++)
			n[i] = *sb_at(i);
		free(sb);
		sb = n;
		sb_cap = cap;
		sb_first = 0;
	}
	if (!(l = malloc(sizeof *l + sizeof(uint32_t) * len))) {
		sb_clear();                      /* (the numbers of the lines would be off) */
		return;
	}
	l->len = len;
	l->wrapped = wrap != 0;
	memcpy(l->c, row, sizeof(uint32_t) * len);
	*sb_at(sb_count++) = l;
}

/* the newest line of the scrollback back into ROW (a larger window) */
static void sb_pop(uint32_t *row, unsigned char *wrap)
{
	struct sb_line *l = *sb_at(sb_count - 1);

	for (int c = 0; c < MAXC; c++)
		row[c] = c < l->len ? l->c[c] : ' ';
	*wrap = l->wrapped;
	free(l);
	*sb_at(--sb_count) = NULL;
	scrolled--;
}

/* (1.17.0) line L of the screen or the scrollback: there (1), its cells,
 * whether it wraps on into the next */
static const struct sb_line *sb_line(long long l)
{
	if (l < scrolled && l >= scrolled - sb_count)
		return *sb_at((int)(sb_count - (scrolled - l)));
	return NULL;
}

static int line_have(long long l)
{
	return (l >= scrolled && l < scrolled + rows) || sb_line(l);
}

static uint32_t line_cell(long long l, int c)
{
	const struct sb_line *s;

	if (c < 0 || c >= MAXC)
		return ' ';
	if (l >= scrolled && l < scrolled + rows)
		return scr[l - scrolled][c];
	if ((s = sb_line(l)))
		return c < s->len ? s->c[c] : ' ';
	return ' ';
}

static int line_wrapped(long long l)
{
	const struct sb_line *s;

	if (l >= scrolled && l < scrolled + rows)
		return wrapped[l - scrolled];
	return (s = sb_line(l)) ? s->wrapped : 0;
}

/* the output's text is said: not of full-screen programs, nor a caret key's echo */
static int speaking(void)
{
	return !alt && !mute && !replaying;
}

static void clear_cells(int r, int c0, int c1)
{
	for (int c = c0; c < c1 && c < MAXC; c++)
		scr[r][c] = ' ';
}

/* (1.17.0) a row cleared to its end doesn't wrap on (xterm's ClearRight) */
static void clear_to_end(int r, int c0)
{
	clear_cells(r, c0, cols);
	wrapped[r] = 0;
}

static void scroll_up(int t, int b, int n)
{
	for (; n > 0; n--) {
		if (!alt && t == 0)
			sb_push(scr[0], wrapped[0]); /* (1.16.0) into xterm's scrollback */
		memmove(scr[t], scr[t + 1], sizeof scr[0] * (b - t));
		memmove(&wrapped[t], &wrapped[t + 1], b - t);
		clear_to_end(b, 0);
		if (!alt && in_y >= t && in_y <= b)
			in_y = in_y == t ? -1 : in_y - 1;   /* the command line moves along */
	}
}

static void scroll_down(int t, int b, int n)
{
	for (; n > 0; n--) {
		memmove(scr[t + 1], scr[t], sizeof scr[0] * (b - t));
		memmove(&wrapped[t + 1], &wrapped[t], b - t);
		clear_to_end(t, 0);
		if (!alt && in_y >= t && in_y <= b)
			in_y = in_y == b ? -1 : in_y + 1;
	}
}

/* (1.16.0) the program waits for a line with its own line editing (a
 * shell at its prompt): the terminal isn't in canonical mode (the master
 * side of a pseudo-terminal gives the settings of its other side) */
static int line_editing(void)
{
	struct termios t;

	return master >= 0 && tcgetattr(master, &t) == 0 && !(t.c_lflag & ICANON);
}

/* (1.19.0) a program is blocked in read() on the pseudo-terminal's other
 * side: 1 yes, 0 no, -1 can't be told. The kernel lets one reader in at a
 * time (n_tty's atomic_read_lock) and a waiting one holds that lock, so a
 * read that must not wait gets EAGAIN then, and one of 0 bytes gets 0 else:
 * nothing is taken from what was typed, and it doesn't matter whose program
 * waits (su). The other side is opened through the master (TIOCGPTPEER, not
 * by its name, which may be another user's by now) and closed at once: kept
 * open, my-term wouldn't see the last program go. Programs that wait in
 * poll() or select() aren't seen. */
static int tty_read_waits(void)
{
	char c;
	int fd = master >= 0 ? ioctl(master, TIOCGPTPEER, O_RDONLY | O_NOCTTY | O_NONBLOCK | O_CLOEXEC) : -1, r;

	if (fd < 0)
		return -1;
	r = read(fd, &c, 0) == 0 ? 0 : errno == EAGAIN ? 1 : -1;
	close(fd);
	return r;
}

/* (1.17.0) the program in the foreground (the terminal's foreground
 * process group: its leader) waits for what is typed: it is blocked
 * reading the terminal (read on it, or poll / select with it as its
 * standard input). 1 yes, 0 no (it runs, or reads something else), -1
 * can't be told (/proc/PID/syscall not readable: another user's program,
 * su; 1.19.0: then what tty_read_waits says). A shell without line editing (dash) waits so for a command line. */
static dev_t tty_dev;                     /* the pseudo-terminal's other side */
static int fg_busy;                       /* a command runs (looked at less often) */

static int fg_waits_proc(void)
{
	char path[64], buf[256];
	long nr = -1, fdn = -1;
	pid_t pg = master >= 0 ? tcgetpgrp(master) : -1;
	struct stat st;
	int fd, waits;
	ssize_t n;

	if (pg <= 0 || !tty_dev)
		return -1;
	snprintf(path, sizeof path, "/proc/%d/syscall", (int)pg);
	if ((fd = open(path, O_RDONLY | O_CLOEXEC)) < 0)
		return errno == ENOENT ? 0 : -1; /* (the leader is gone: the rest of a pipeline runs) */
	n = read(fd, buf, sizeof buf - 1);
	close(fd);
	if (n <= 0)
		return -1;
	buf[n] = '\0';
	if (sscanf(buf, "%ld %lx", &nr, &fdn) < 1)
		return 0;                        /* ("running") */
	waits = nr == SYS_ppoll || nr == SYS_pselect6;
#ifdef SYS_poll
	waits |= nr == SYS_poll;
#endif
#ifdef SYS_select
	waits |= nr == SYS_select;
#endif
	if (waits)
		fdn = 0;
	else if (nr != SYS_read && nr != SYS_readv)
		return 0;
	snprintf(path, sizeof path, "/proc/%d/fd/%ld", (int)pg, fdn);
	if (stat(path, &st) != 0)
		return errno == ENOENT ? 0 : -1;
	return S_ISCHR(st.st_mode) && st.st_rdev == tty_dev;
}

static int fg_reads_tty(void)
{
	int waits = tty_read_waits(), proc;

	if (waits == 1)
		return 1;
	proc = fg_waits_proc();              /* (poll and select too, if it may be looked at) */
	return proc >= 0 ? proc : waits;
}

/* (1.19.0) how much of their start and end the prompts seen had in common
 * (-1: only one seen, or prompts of another kind) */
static int prompt_pre = -1, prompt_suf;

static void compare_prompts(const uint32_t *now, int len)
{
	int pre = 0, suf = 0, seen = 0, least = len < prompt_len ? len : prompt_len;

	if (prompt_len <= 0 || (len == prompt_len && !memcmp(now, prompt_txt, sizeof *now * len)))
		return;
	while (pre < least && now[pre] == prompt_txt[pre])
		pre++;
	while (suf < least - pre && now[len - 1 - suf] == prompt_txt[prompt_len - 1 - suf])
		suf++;
	if (prompt_pre >= 0) {
		pre = pre < prompt_pre ? pre : prompt_pre;
		suf = suf < prompt_suf ? suf : prompt_suf;
	}
	for (int i = 1; i <= suf; i++)       /* (the end must have more than blanks: "$ ") */
		seen |= now[len - i] > ' ';
	prompt_pre = seen ? pre : -1;
	prompt_suf = seen ? suf : 0;
}

/* (1.16.0) the prompt's last line, up to where the command line starts
 * (in_y, in_x), to find it again after the screen was cleared */
static void remember_prompt(void)
{
	uint32_t now[MAXC];
	int seen = 0, differ = 0;

	if (alt || in_y < 0 || in_y >= rows || in_x <= 0 || in_x >= cols) {
		prompt_len = 0;
		return;
	}
	for (int c = 0; c < in_x; c++) {
		now[c] = scr[in_y][c] & ~HL;
		seen |= now[c] > ' ';
		differ += prompt_len == in_x && !prompt_var[c] && now[c] != prompt_txt[c];
	}
	if (!seen) {                         /* (blanks alone aren't a prompt) */
		prompt_len = 0;
		return;
	}
	compare_prompts(now, in_x);
	/* (1.17.0) a prompt as wide as the last one, mostly the same: the cells
	 * that differ change (the time, a counter); another prompt: none known */
	if (prompt_len == in_x && differ * 2 <= in_x)
		for (int c = 0; c < in_x; c++)
			prompt_var[c] |= now[c] != prompt_txt[c];
	else
		memset(prompt_var, 0, sizeof prompt_var);
	memcpy(prompt_txt, now, sizeof(uint32_t) * in_x);
	prompt_len = in_x;
}

/* (1.17.0) row R begins with the prompt kept: each cell as it was, a digit
 * for a digit, anything where prompts differed; one cell at least as it was */
static int prompt_at(int r)
{
	int fixed = 0;

	for (int c = 0; c < prompt_len; c++) {
		uint32_t ch = scr[r][c] & ~HL, p = prompt_txt[c];

		if (prompt_var[c])
			continue;
		if (ch != p && !(p >= '0' && p <= '9' && ch >= '0' && ch <= '9'))
			return 0;
		fixed += p > ' ' && ch == p;
	}
	return fixed > 0;
}

/* (1.16.0) where the command line starts is lost: not known (ESC [2J), below
 * the cursor or no longer the prompt kept (BusyBox's Ctrl+L: ESC [H ESC [J,
 * the prompt drawn at the top) */
static int prompt_lost(void)
{
	if (in_y < 0 || in_y > cy)
		return 1;
	if (prompt_len <= 0 || in_x != prompt_len)
		return 0;
	return !prompt_at(in_y);
}

static int key_alt;                       /* the burst began on the alternate screen */
static int key_pos;                       /* the cursor then (row * cols + column) */
static uint32_t key_scr[MAXR][MAXC];      /* the screen then */
static int cursor_pos(void);

/* (1.17.0) the command line as it was once quiet last (1.19.0: not as the
 * keys began), and how far into it the cursor was; cmd_len -1: not known */
#define CMD_MAX 4096
static uint32_t cmd_txt[CMD_MAX];
static int cmd_len = -1, cmd_off;

static uint32_t cell_at(int pos)
{
	return pos >= 0 && pos < rows * cols ? scr[pos / cols][pos % cols] & ~HL : ' ';
}

/* where the text of the row at the cursor ends (over the rows it wraps on) */
static int text_end(void)
{
	int last = cy, end;

	while (last < rows - 1 && wrapped[last])
		last++;
	end = (last + 1) * cols;
	while (end > cy * cols && cell_at(end - 1) <= ' ')
		end--;
	return end;
}

static void remember_command(void)
{
	int start = in_y * cols + in_x, end;

	cmd_len = -1;
	if (alt || in_y < 0 || start > cursor_pos())
		return;
	end = text_end();
	end = end < cursor_pos() ? cursor_pos() : end;
	if (end - start > CMD_MAX)
		return;
	cmd_len = end - start;
	cmd_off = cursor_pos() - start;
	for (int i = 0; i < cmd_len; i++)
		cmd_txt[i] = cell_at(start + i);
}

/* the first N cells of the command line are at START: it starts there */
static int command_at(int start, int n)
{
	if (start < 0 || start + n > rows * cols)
		return 0;
	for (int i = 0; i < n; i++)
		if (cell_at(start + i) != cmd_txt[i])
			return 0;
	in_y = start / cols;
	in_x = start % cols;
	return 1;
}

/* (1.17.0) the shell drew the command line again (Ctrl+L) with the cursor
 * as far into it as before the key: it starts that far before the cursor,
 * if what is between is what was there before (a prompt that changed, the
 * time in it, doesn't matter then) */
static int follow_command(void)
{
	return cmd_len >= 0 && command_at(cursor_pos() - cmd_off, cmd_off);
}

/* (1.19.0) ... or with the cursor somewhere else in it: the same command
 * line is the last of the text there, after a blank or what the prompt
 * ends with */
static int find_command(void)
{
	int len = cmd_len, start;
	uint32_t before;

	while (len > 0 && cmd_txt[len - 1] <= ' ')
		len--;
	if (len <= 0)
		return 0;
	start = text_end() - len;
	if (start < 0 || start > cursor_pos())
		return 0;
	before = start % cols ? cell_at(start - 1) : ' ';
	if (before > ' ' && (prompt_len <= 0 || before != prompt_txt[prompt_len - 1]))
		return 0;
	return command_at(start, len);
}

static int is_digit(uint32_t ch)
{
	return ch >= '0' && ch <= '9';
}

/* (1.19.0) where the prompt kept ends in row R, if the numbers in it may
 * have got longer or shorter (9:59 and 10:00, also " 9:59"); 0: it isn't
 * there */
static int prompt_resized(int r)
{
	int fixed = 0, c = 0;

	for (int i = 0; i < prompt_len; c++) {
		uint32_t p = prompt_txt[i], ch = c < cols ? scr[r][c] & ~HL : 0;

		if (is_digit(p) && ch == ' ' && c + 1 < cols && is_digit(scr[r][c + 1] & ~HL))
			continue;                    /* (a number padded with a blank now) */
		if (p == ' ' && is_digit(ch) && i + 1 < prompt_len && is_digit(prompt_txt[i + 1]))
			p = prompt_txt[++i];         /* (... or before) */
		if (is_digit(p) && is_digit(ch)) {
			while (i < prompt_len && is_digit(prompt_txt[i]))
				i++;
			while (c + 1 < cols && is_digit(scr[r][c + 1] & ~HL))
				c++;
			continue;
		}
		if (ch != p && (!ch || !prompt_var[i]))
			return 0;
		fixed += p > ' ' && ch == p;
		i++;
	}
	return fixed > 0 ? c : 0;
}

/* (1.19.0) ... if what is between the start and the end that the prompts
 * seen had in common changed (the folder in it) */
static int prompt_ends(int r)
{
	if (prompt_pre < 0 || prompt_suf <= 0 || prompt_pre + prompt_suf > prompt_len)
		return 0;
	for (int c = 0; c < prompt_pre; c++)
		if ((scr[r][c] & ~HL) != prompt_txt[c])
			return 0;
	for (int c = prompt_pre; c + prompt_suf < cols; c++) {
		int i = 0;

		while (i < prompt_suf && (scr[r][c + i] & ~HL) == prompt_txt[prompt_len - prompt_suf + i])
			i++;
		if (i == prompt_suf)
			return c + i;
	}
	return 0;
}

static int prompt_same(int r)
{
	return prompt_at(r) ? prompt_len : 0;
}

/* (1.16.0) where the command line starts was lost (the screen was
 * cleared, Ctrl+L, and the shell drew its prompt again without marks):
 * (1.17.0) found from the cursor (follow_command), else the top row of
 * the command line at the cursor (with the rows it wrapped from) that
 * begins with the prompt seen last; (1.19.0) else by the command line, or
 * a prompt like it of another width */
static void find_prompt(void)
{
	static int (*const like[])(int) = { prompt_same, prompt_resized, prompt_ends };
	int first = cy;

	if (alt)
		return;
	if (follow_command()) {
		remember_prompt();
		return;
	}
	while (first > 0 && cy - first < 8 && wrapped[first - 1])
		first--;
	for (size_t i = 0; i < sizeof like / sizeof like[0]; i++) {
		if (i == 1 && find_command()) {
			remember_prompt();
			return;
		}
		for (int r = first; prompt_len > 0 && r <= cy; r++) {
			int end = like[i](r);

			if (end > 0 && end < cols && (r < cy || cx >= end)) {
				in_y = r;
				in_x = end;
				remember_prompt();
				return;
			}
		}
	}
}

/* (1.14.0) an OSC string ended: "133;B" is the end of the prompt, where the
 * command line starts (A, C and D aren't needed). Nothing of it is said or
 * put on the copy of the screen. */
static void osc_end(void)
{
	osc[osc_len] = '\0';
	if (osc_is && !alt && !strncmp(osc, "133;", 4)) {
		if (osc[4] == 'B') {
			in_y = cy;
			in_x = cx;
			if (wrap_next) {             /* (the cursor waits at the last column) */
				in_x = 0;
				in_y = cy < rows - 1 ? cy + 1 : cy;
			}
			prompt_pending = 0;
			mark_b = 1;
			remember_prompt();
		}
	}
	osc_len = 0;
	osc_is = 0;
}

static void clamp(void)
{
	cy = cy < 0 ? 0 : cy >= rows ? rows - 1 : cy;
	cx = cx < 0 ? 0 : cx >= cols ? cols - 1 : cx;
	wrap_next = 0;
}

static void newline(void)
{
	if (cy == bot)
		scroll_up(top, bot, 1);
	else if (cy < rows - 1)
		cy++;
}

static void screen_clear(void)
{
	for (int r = 0; r < MAXR; r++)
		clear_cells(r, 0, MAXC);
	memset(wrapped, 0, sizeof wrapped);
}

/* the ROWS rows of screen S (and its wrap flags W) N up (the top ones go,
 * blank ones at the bottom) or -N down (onto rows below them, which there
 * must be; blank rows come in at the top) */
static void shift_rows(uint32_t (*s)[MAXC], unsigned char *w, int n)
{
	if (n > 0) {
		memmove(s[0], s[n], sizeof s[0] * (rows - n));
		memmove(w, w + n, rows - n);
		for (int i = rows - n; i < rows; i++)
			for (int c = 0; c < MAXC; c++)
				s[i][c] = ' ';
		memset(w + rows - n, 0, n);
	} else if (n < 0) {
		n = -n;
		memmove(s[n], s[0], sizeof s[0] * rows);
		memmove(w + n, w, rows);
		for (int i = 0; i < n; i++)
			for (int c = 0; c < MAXC; c++)
				s[i][c] = ' ';
		memset(w, 0, n);
	}
}

static void resize(int r, int c)
{
	int nr = r < 1 ? 24 : r > MAXR ? MAXR : r, down = 0;

	/* (1.16.0) as xterm does (resizeGravity SouthWest): smaller, the rows
	 * above the cursor that don't fit go to the scrollback; larger, the
	 * newest lines of the scrollback come down onto the screen. (1.17.0)
	 * The screen shown, also the alternate one (xterm's ScreenResize: its
	 * rows go to the scrollback too); the normal screen behind it loses as
	 * many rows off its top and gets new ones at the bottom (Reallocate),
	 * its saved cursor moves down with the rows that came down. */
	if (nr < rows && cy > nr - 1) {
		int up = cy - (nr - 1);

		for (int i = 0; i < up; i++)
			sb_push(scr[i], wrapped[i]);
		shift_rows(scr, wrapped, up);
		shift_rows(saved_scr, saved_wrapped, up);   /* (1.19.0: the alternate one too) */
		cy -= up;
		in_y = in_y < 0 ? -1 : in_y - up < 0 ? -1 : in_y - up;
	} else if (nr > rows && sb_count > 0) {
		down = nr - rows < sb_count ? nr - rows : sb_count;
		shift_rows(scr, wrapped, -down);
		for (int i = down - 1; i >= 0; i--)
			sb_pop(scr[i], &wrapped[i]);
		cy += down;
		if (alt)
			saved_cy += down;
		else if (in_y >= 0)
			in_y += down;
	}
	for (int i = rows + down; i < nr; i++) {
		clear_cells(i, 0, MAXC);
		wrapped[i] = 0;
	}
	for (int i = rows; i < nr; i++) {
		for (int c = 0; c < MAXC; c++)
			saved_scr[i][c] = ' ';
		saved_wrapped[i] = 0;
	}
	view = chan < 0 && view > sb_count ? sb_count : view;
	rows = nr;
	cols = c < 1 ? 80 : c > MAXC ? MAXC : c;
	top = 0;
	bot = rows - 1;
	clamp();
}

static void put_cell(uint32_t ch)
{
	if (wrap_next) {
		wrapped[cy] = 1;                 /* (1.17.0) xterm's LINEWRAPPED */
		cx = 0;
		newline();
		wrap_next = 0;
	}
	scr[cy][cx] = ch | ((reverse || bg) ? HL : 0);
	if (cx == cols - 1)
		wrap_next = 1;
	else
		cx++;
}

/* the numbers of a CSI sequence: "1;6" -> 1, 6 */
static int params(int *p, int max)
{
	int n = 0;
	const char *s = csi + (csi[0] == '?' || csi[0] == '>' || csi[0] == '=');

	memset(p, 0, sizeof(int) * max);
	while (n < max) {
		p[n++] = atoi(s);
		if (!(s = strchr(s, ';')))
			break;
		s++;
	}
	return n;
}

static void sgr(void)
{
	int p[16], n = params(p, 16);

	for (int i = 0; i < n; i++) {
		if (p[i] == 0)
			reverse = bg = 0;
		else if (p[i] == 7)
			reverse = 1;
		else if (p[i] == 27)
			reverse = 0;
		else if ((p[i] >= 40 && p[i] <= 47) || (p[i] >= 100 && p[i] <= 107))
			bg = 1;
		else if (p[i] == 49)
			bg = 0;
		else if (p[i] == 48) {
			bg = 1;
			i += i + 1 < n && p[i + 1] == 2 ? 4 : 2;  /* 48;5;N or 48;2;R;G;B */
		} else if (p[i] == 38)
			i += i + 1 < n && p[i + 1] == 2 ? 4 : 2;
	}
}

/* the alternate screen shown (ON) or the normal one again; the cursor saved
 * and restored with it (mode 1049); (1.19.0) CLEAR: the alternate screen is
 * blanked, else it is as it was left (xterm keeps it: 47, 1047, its menu) */
static void alt_screen(int on, int save_cursor, int clear)
{
	if (on == alt) {
		if (on && clear)
			screen_clear();
		return;
	}
	if (on && save_cursor) {
		saved_cy = cy;
		saved_cx = cx;
	}
	if (!on && clear)
		screen_clear();
	for (int r = 0; r < MAXR; r++) {
		uint32_t row[MAXC];
		unsigned char w = wrapped[r];

		memcpy(row, scr[r], sizeof row);
		memcpy(scr[r], saved_scr[r], sizeof row);
		memcpy(saved_scr[r], row, sizeof row);
		wrapped[r] = saved_wrapped[r];
		saved_wrapped[r] = w;
	}
	if (on && clear)
		screen_clear();
	if (!on && save_cursor) {
		cy = saved_cy;
		cx = saved_cx;
		clamp();                         /* (1.17.0: resized meanwhile) */
	}
	alt = on;
	say_len = 0;
}

/* (1.19.0) xterm was reset: HOW 's' soft (DECSTR), 'h' full, 'c' full with
 * the saved lines cleared (RIS, "Reset and Clear Saved Lines") */
static void reset_copy(int how)
{
	top = 0;
	bot = rows - 1;
	reverse = bg = 0;
	saved_cy = saved_cx = 0;
	if (how == 's')
		return;
	alt_screen(0, 0, 1);
	screen_clear();
	cy = cx = 0;
	wrap_next = 0;
	mouse_mode = 0;
	in_y = -1;
	prompt_pending = 1;
	if (how == 'c')
		sb_clear();
}

static void do_csi(char final)
{
	int p[16], n = params(p, 16), a = p[0] ? p[0] : 1;

	if (csi[0] == '?') {
		if (final == 'h' || final == 'l')
			for (int i = 0; i < n; i++) {
				if (p[i] == 1049 || p[i] == 1047 || p[i] == 47) {
					if (!no_alt)         /* (blanked by 1049 as it comes, by 1047 as it goes) */
						alt_screen(final == 'h', p[i] == 1049, p[i] == (final == 'h' ? 1049 : 1047));
				} else if (p[i] == 1046) {
					no_alt = final == 'l';   /* (1.19.0) set by the program */
					if (no_alt)
						alt_screen(0, 0, 0);
				} else if (p[i] == 9 || (p[i] >= 1000 && p[i] <= 1003)) {
					int bit = 1 << (p[i] == 9 ? 4 : p[i] - 1000);

					mouse_mode = final == 'h' ? mouse_mode | bit : mouse_mode & ~bit;
				} else if (p[i] == 1010) {
					scroll_tty_output = final == 'h';   /* (1.17.0) set by the program */
					stt_known = 1;
				} else if (p[i] == 1011) {
					scroll_key = final == 'h';
					sk_known = 1;
				}
			}
		return;
	}
	if (csi[0] == '!' && final == 'p')
		reset_copy('s');                 /* (1.19.0) DECSTR */
	if (csi[0] == '>' || csi[0] == '=' || csi[0] == '!')
		return;
	switch (final) {
	case 'A': cy -= a; if (cy < top && cy + a >= top) cy = top; clamp(); break;
	case 'B': case 'e': cy += a; if (cy > bot && cy - a <= bot) cy = bot; clamp(); break;
	case 'C': case 'a': cx += a; clamp(); break;
	case 'D': cx -= a; clamp(); break;
	case 'E': cy += a; cx = 0; clamp(); break;
	case 'F': cy -= a; cx = 0; clamp(); break;
	case 'G': case '`': cx = a - 1; clamp(); break;
	case 'd': cy = a - 1; clamp(); break;
	case 'H': case 'f': cy = (p[0] ? p[0] : 1) - 1; cx = (n > 1 && p[1] ? p[1] : 1) - 1; clamp(); break;
	case 'J':
		if (p[0] == 0) {
			clear_to_end(cy, cx);
			for (int r = cy + 1; r < rows; r++)
				clear_to_end(r, 0);
		} else if (p[0] == 1) {
			for (int r = 0; r < cy; r++)
				clear_to_end(r, 0);
			clear_cells(cy, 0, cx + 1);
		} else if (p[0] == 3) {
			sb_clear();                  /* (1.16.0) xterm: erase the saved lines only */
		} else {
			for (int r = 0; r < rows; r++)
				clear_to_end(r, 0);
			if (!alt)
				in_y = -1;               /* (Ctrl+L: the prompt comes again) */
		}
		break;
	case 'K':
		if (p[0] == 0)
			clear_to_end(cy, cx);
		else if (p[0] == 1)
			clear_cells(cy, 0, cx + 1);
		else
			clear_to_end(cy, 0);
		break;
	case 'X': clear_cells(cy, cx, cx + a); break;
	case 'P':
		if (a > cols - cx)
			a = cols - cx;
		memmove(&scr[cy][cx], &scr[cy][cx + a], sizeof(uint32_t) * (cols - cx - a));
		clear_cells(cy, cols - a, cols);
		break;
	case '@':
		if (a > cols - cx)
			a = cols - cx;
		memmove(&scr[cy][cx + a], &scr[cy][cx], sizeof(uint32_t) * (cols - cx - a));
		clear_cells(cy, cx, cx + a);
		break;
	case 'L': if (cy >= top && cy <= bot) scroll_down(cy, bot, a); break;
	case 'M': if (cy >= top && cy <= bot) scroll_up(cy, bot, a); break;
	case 'S': scroll_up(top, bot, a); break;
	case 'T': scroll_down(top, bot, a); break;
	case 'r':
		top = (p[0] ? p[0] : 1) - 1;
		bot = (n > 1 && p[1] ? p[1] : rows) - 1;
		if (top < 0 || bot >= rows || top >= bot) {
			top = 0;
			bot = rows - 1;
		}
		cy = cx = 0;
		wrap_next = 0;
		break;
	case 's': saved_cy = cy; saved_cx = cx; break;
	case 'u': cy = saved_cy; cx = saved_cx; clamp(); break;
	case 'm': sgr(); break;
	default: break;
	}
}

static void put_say(char c)
{
	if (say_len == SAY_MAX) {                 /* keep the newest */
		memmove(say, say + SAY_MAX / 2, SAY_MAX / 2);
		say_len = SAY_MAX / 2;
	}
	say[say_len++] = c;
}

/* the output: into the copy of the screen, and its text to be said */
static void collect(const char *buf, ssize_t n)
{
	for (ssize_t i = 0; i < n; i++) {
		unsigned char c = buf[i];

		switch (state) {
		case TEXT:
			if (utf8_more) {
				if ((c & 0xc0) == 0x80) {
					utf8 = utf8 << 6 | (c & 0x3f);
					if (--utf8_more == 0)
						put_cell(utf8);
					if (speaking())
						put_say(c);
					break;
				}
				utf8_more = 0;           /* broken: start again with this byte */
			}
			if (c == 0x1b) {
				state = ESC;
			} else if (c == '\r') {
				cx = 0;
				wrap_next = 0;
			} else if (c == '\n' || c == 0x0b || c == 0x0c) {
				newline();
				wrap_next = 0;
				out_newline = 1;
				if (speaking())
					put_say(' ');
			} else if (c == '\b') {
				if (cx > 0)
					cx--;
				wrap_next = 0;
				if (speaking() && say_len > 0)
					say_len--;           /* the shell's backspace */
			} else if (c == '\t') {
				cx = (cx / 8 + 1) * 8;
				clamp();
				if (speaking())
					put_say(' ');
			} else if (c >= 0xc0 && c < 0xf8) {
				utf8_more = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : 1;
				utf8 = c & (0x3f >> utf8_more);
				if (speaking())
					put_say(c);
			} else if (c >= 0x20 && c != 0x7f && c < 0x80) {
				put_cell(c);
				if (speaking())
					put_say(c);
			}
			break;
		case ESC:
			state = TEXT;
			csi_len = 0;
			if (c == '[')
				state = CSI;
			else if (c == ']' || c == 'P' || c == '_' || c == '^') {
				state = OSC;             /* (window titles; DCS and the like alike) */
				osc_is = c == ']';
				osc_len = 0;
			}
			else if (c == '(' || c == ')' || c == '*' || c == '+' || c == '#' || c == '%')
				state = ESC_SKIP;        /* (character sets: one more byte) */
			else if (c == '7') {
				saved_cy = cy;
				saved_cx = cx;
			} else if (c == '8') {
				cy = saved_cy;
				cx = saved_cx;
				clamp();
			} else if (c == 'D') {
				newline();
			} else if (c == 'E') {
				cx = 0;
				newline();
			} else if (c == 'M') {
				if (cy == top)
					scroll_down(top, bot, 1);
				else if (cy > 0)
					cy--;
			} else if (c == 'c') {
				reset_copy('c');         /* (RIS; 1.19.0: the saved lines too, as xterm) */
			}
			break;
		case ESC_SKIP:
			state = TEXT;
			break;
		case CSI:
			if (c >= 0x40 && c <= 0x7e) {
				state = TEXT;
				csi[csi_len] = '\0';
				do_csi(c);
			} else if (csi_len < sizeof csi - 1) {
				csi[csi_len++] = c;
			}
			break;
		case OSC:
			if (c == 7) {
				state = TEXT;
				osc_end();
			} else if (c == 0x1b) {
				state = OSC_ESC;
			} else if (osc_len < sizeof osc - 1) {
				osc[osc_len++] = c;
			}
			break;
		case OSC_ESC:
			if (c == '\\') {
				state = TEXT;
				osc_end();
			} else {
				state = OSC;
			}
			break;
		}
	}
}

/* --- Saying ---------------------------------------------------------------------------------- */

/* sends TEXT (empty: "blank") to my-reader, if it runs (it made the fifo);
 * KIND after the window: "" text, ":c" (1.13.0) a character alone */
static void send_line(const char *kind, const char *text, size_t len)
{
	int fd;

	if (fifo[0] && (fd = open(fifo, O_WRONLY | O_NONBLOCK | O_CLOEXEC)) >= 0) {
		char line[MAXC * 4 * 8 + 64];
		int n = snprintf(line, sizeof line, "%s%s\t%.*s\n", window, kind, (int)len, text);

		if (n >= (int)sizeof line) {
			n = sizeof line - 1;
			line[n - 1] = '\n';
		}
		if (n > 0 && write(fd, line, n) < 0) {
			/* the reader is busy or gone: never mind */
		}
		close(fd);
	}
}

static void send_say(const char *text, size_t len)
{
	send_line("", text, len);
}

static void flush_say(void)
{
	size_t start = 0;

	while (start < say_len && say[start] == ' ')
		start++;
	if (start < say_len) {
		send_say(say + start, say_len - start);
		snprintf(last_said, sizeof last_said, "%.*s", (int)(say_len - start), say + start);
	}
	say_len = 0;
}

/* the character of a cell as UTF-8 into OUT (room for 4); its length */
static size_t cell_utf8(uint32_t ch, char *out)
{
	size_t n = 0;

	ch &= ~HL;
	if (ch < 0x20)
		ch = ' ';
	if (ch < 0x80) {
		out[n++] = ch;
	} else if (ch < 0x800) {
		out[n++] = 0xc0 | ch >> 6;
		out[n++] = 0x80 | (ch & 0x3f);
	} else if (ch < 0x10000) {
		out[n++] = 0xe0 | ch >> 12;
		out[n++] = 0x80 | (ch >> 6 & 0x3f);
		out[n++] = 0x80 | (ch & 0x3f);
	} else {
		out[n++] = 0xf0 | ch >> 18;
		out[n++] = 0x80 | (ch >> 12 & 0x3f);
		out[n++] = 0x80 | (ch >> 6 & 0x3f);
		out[n++] = 0x80 | (ch & 0x3f);
	}
	return n;
}

/* row R as UTF-8 without its trailing spaces (but up to column UPTO); from
 * column C0 to C1 */
static size_t row_text_upto(int r, int c0, int c1, int upto, char *out, size_t size)
{
	size_t n = 0, keep = 0;

	for (int c = c0; c < c1 && c < cols && n + 5 < size; c++) {
		uint32_t ch = scr[r][c] & ~HL;

		n += cell_utf8(ch, out + n);
		if (ch > ' ' || c < upto)
			keep = n;
	}
	out[keep] = '\0';
	return keep;
}

static size_t row_text(int r, int c0, int c1, char *out, size_t size)
{
	return row_text_upto(r, c0, c1, 0, out, size);
}

static void say_row(int r)
{
	char t[MAXC * 4 + 1];
	size_t n = row_text(r, 0, cols, t, sizeof t), s = strspn(t, " ");

	send_say(t + s, n - s);
}

static void say_screen(void)
{
	char all[MAXC * 4 * 8 + 1], t[MAXC * 4 + 1];
	size_t len = 0;

	for (int r = 0; r < rows; r++) {
		size_t n = row_text(r, 0, cols, t, sizeof t), s = strspn(t, " ");

		if (n > s && len + (n - s) + 2 < sizeof all) {
			memcpy(all + len, t + s, n - s);
			len += n - s;
			all[len++] = '.';
			all[len++] = ' ';
		}
	}
	send_say(all, len);
}

/* --- After a key in a full-screen program: what changed ------------------------------------- */

static int review = -1;                   /* the review line (-1: the cursor's) */
static long long key_at;                  /* a key went to a full-screen program */
static int last_cy = -1;
static char last_line[MAXC * 4 + 1];

/* the first highlighted row that changed since the last look, or -1 */
static uint32_t hl_sig[MAXR];

static int changed_highlight(void)
{
	int found = -1;

	for (int r = 0; r < rows; r++) {
		uint32_t s = 0;

		for (int c = 0; c < cols; c++)
			if (scr[r][c] & HL)
				s = s * 31 + c + 1;
		if (s != hl_sig[r] && s && found < 0)
			found = r;
		hl_sig[r] = s;
	}
	return found;
}

static void remember_screen(void)
{
	last_cy = cy;
	row_text_upto(cy, 0, cols, cx, last_line, sizeof last_line);
	changed_highlight();
}

static void after_key(void)
{
	char now[MAXC * 4 + 1];
	int hl;

	row_text_upto(cy, 0, cols, cx, now, sizeof now);
	hl = changed_highlight();
	if (cy != last_cy) {
		say_row(cy);                     /* the cursor went to another line */
	} else if (strcmp(now, last_line)) {
		/* the same line, other letters: what was typed, else what went */
		size_t a = strlen(last_line), b = strlen(now), pre = 0, suf = 0;

		while (pre < a && pre < b && last_line[pre] == now[pre])
			pre++;
		while (suf < a - pre && suf < b - pre && last_line[a - 1 - suf] == now[b - 1 - suf])
			suf++;
		while (pre > 0 && ((unsigned char)now[pre] & 0xc0) == 0x80)
			pre--;                       /* whole characters */
		if (b - pre - suf > 0)
			send_say(now + pre, b - pre - suf);
		else if (a - pre - suf > 0)
			send_say(last_line + pre, a - pre - suf);
	} else if (hl >= 0) {
		say_row(hl);                     /* a row got highlighted */
	}
	last_cy = cy;
	memcpy(last_line, now, sizeof now);
}

/* --- (1.13.0) After a key on the normal screen: the caret ---------------------------------- */

/* What the last key of a burst does on a command line (bash's and BusyBox
 * ash's line editing) */
enum { K_OTHER, K_ENTER, K_CHAR, K_WORD, K_BACK, K_DEL, K_HIST };

static int key_kind;                      /* the burst's last key */
static int out_since_key;                 /* the program wrote since the burst began */

static int kind_of_csi(char intro, const char *p, size_t len, char final)
{
	if (len == 0 || (len == 1 && p[0] == '1')) {
		switch (final) {
		case 'C': case 'D': case 'H': case 'F': return K_CHAR;
		case 'A': case 'B': return intro == 'O' || len == 0 ? K_HIST : K_OTHER;
		}
	}
	if (intro == '[' && len == 3 && (!memcmp(p, "1;5", 3) || !memcmp(p, "1;3", 3)) &&
	    (final == 'C' || final == 'D'))
		return K_WORD;                   /* Ctrl or Alt + Left / Right */
	if (intro == '[' && final == '~' && len == 1)
		return p[0] == '3' ? K_DEL : strchr("1478", p[0]) ? K_CHAR : K_OTHER;
	return K_OTHER;
}

/* the kind of the last key in BUF (typed: N bytes) */
static int kind_of_keys(const char *buf, ssize_t n)
{
	int kind = K_OTHER;

	for (ssize_t i = 0; i < n;) {
		unsigned char c = buf[i];

		if (c == 0x1b && i + 1 < n && (buf[i + 1] == '[' || buf[i + 1] == 'O')) {
			ssize_t j = i + 2;

			while (j < n && buf[j] >= 0x20 && buf[j] <= 0x3f)
				j++;
			kind = j < n ? kind_of_csi(buf[i + 1], buf + i + 2, j - i - 2, buf[j]) : K_OTHER;
			i = j + 1;
			continue;
		}
		if (c == 0x1b && i + 1 < n) {    /* Alt+key (xterm: metaSendsEscape) */
			kind = buf[i + 1] == 'b' || buf[i + 1] == 'f' ? K_WORD : K_OTHER;
			i += 2;
			continue;
		}
		switch (c) {
		case 0x7f: case '\b': kind = K_BACK; break;
		case 0x01: case 0x05: case 0x02: case 0x06: kind = K_CHAR; break;  /* Ctrl+A E B F */
		case 0x10: case 0x0e: kind = K_HIST; break;                        /* Ctrl+P N */
		case '\r': case '\n': case 0x03: kind = K_ENTER; break;            /* (Ctrl+C) */
		default: kind = K_OTHER; break;
		}
		i++;
	}
	return kind;
}

static int cursor_pos(void)
{
	return cy * cols + cx + (wrap_next ? 1 : 0);
}

/* the cells from position A to B of screen S (rows joined: a command line
 * that wraps) without the spaces around them; its length */
static size_t cells_text(uint32_t (*s)[MAXC], int a, int b, char *out, size_t size)
{
	size_t n = 0, start;

	for (int p = a; p < b && p < rows * cols && n + 5 < size; p++)
		n += cell_utf8(s[p / cols][p % cols], out + n);
	while (n > 0 && out[n - 1] == ' ')
		n--;
	out[n] = '\0';
	start = strspn(out, " ");
	memmove(out, out + start, n - start + 1);
	return n - start;
}

static int is_blank(uint32_t ch)
{
	return (ch & ~HL) <= ' ';
}

/* the character at position POS: "b", "space", or "blank" past the end */
static void say_char_at(int pos)
{
	int r = pos / cols, c = pos % cols;
	char t[8];

	if (r < rows && !is_blank(scr[r][c])) {
		send_line(":c", t, cell_utf8(scr[r][c], t));
		return;
	}
	for (; r < rows && c < cols; c++)
		if (!is_blank(scr[r][c])) {
			send_line(":c", "space", 5);
			return;
		}
	send_line(":c", "", 0);
}

/* the command line: from where it starts (after the prompt) to the end of
 * the cursor's row; the whole row if that isn't known */
static void say_command(void)
{
	char t[MAXC * 4 * 8 + 1];
	int start = in_y >= 0 && in_y <= cy ? in_y * cols + in_x : cy * cols;

	if (start > cursor_pos())
		start = cy * cols;
	send_say(t, cells_text(scr, start, (cy + 1) * cols, t, sizeof t));
}

static int screen_changed(void)
{
	for (int r = 0; r < rows; r++)
		if (memcmp(scr[r], key_scr[r], sizeof(uint32_t) * cols))
			return 1;
	return 0;
}

static void after_caret(void)
{
	char t[MAXC * 4 * 8 + 1];
	int pos = cursor_pos(), old = key_pos;
	size_t n;

	switch (key_kind) {
	case K_CHAR:
		if (pos != old)
			say_char_at(pos);
		break;
	case K_WORD:                         /* the word moved over */
		if (pos == old)
			break;
		if ((n = cells_text(scr, pos < old ? pos : old, pos < old ? old : pos, t, sizeof t)))
			send_say(t, n);
		else
			say_char_at(pos);
		break;
	case K_BACK:                         /* what went: the cells it went back over */
		if (pos >= old)
			break;
		n = cells_text(key_scr, pos, old, t, sizeof t);
		if (old - pos == 1 || !n)
			send_line(":c", n ? t : "space", n ? n : 5);
		else
			send_say(t, n);
		break;
	case K_DEL:
		if (pos == old && screen_changed())
			say_char_at(pos);
		break;
	case K_HIST:
		if (pos != old || screen_changed())
			say_command();
		break;
	}
}

/* --- Review keys -------------------------------------------------------------------------- */

static const struct {
	const char *seq;
	char what;
} keys[] = {
	{ "\033[1;6A", 'u' },              /* Ctrl+Shift+Up */
	{ "\033[1;6B", 'd' },              /* Ctrl+Shift+Down */
	{ "\033[1;6F", 'c' },              /* Ctrl+Shift+End */
	{ "\033[1;6H", 's' },              /* Ctrl+Shift+Home */
	{ "\033[5;6~", 'l' },              /* Ctrl+Shift+Page Up */
};

static void review_key(char what)
{
	if (review < 0 || review >= rows)
		review = cy;
	switch (what) {
	case 'u': if (review > 0) review--; say_row(review); break;
	case 'd': if (review < rows - 1) review++; say_row(review); break;
	case 'c': review = cy; say_row(review); break;
	case 's': say_screen(); break;
	case 'l': send_say(last_said, strlen(last_said)); break;
	}
}

/* takes the review keys out of what was typed; returns the new length */
static ssize_t take_review_keys(char *buf, ssize_t n)
{
	ssize_t o = 0;

	for (ssize_t i = 0; i < n;) {
		int hit = 0;

		if (buf[i] == 0x1b)
			for (size_t k = 0; k < sizeof keys / sizeof keys[0]; k++) {
				size_t l = strlen(keys[k].seq);

				if ((size_t)(n - i) >= l && !memcmp(buf + i, keys[k].seq, l)) {
					review_key(keys[k].what);
					i += l;
					hit = 1;
					break;
				}
			}
		if (!hit)
			buf[o++] = buf[i++];
	}
	return o;
}

static long long now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void on_winch(int s)
{
	(void)s;
	winch = 1;
}

static volatile sig_atomic_t quit;

static void on_quit(int s)
{
	(void)s;
	quit = 1;
}

/* --- (1.15.0) Clicks: the line clicked, what a drag selected ------------------------------- */

#define BORDER 2                          /* xterm's internalBorder (by default) */
#define MULTI_CLICK_MS 250                /* xterm's multiClickTime (by default) */

static char click_path[300];              /* the fifo my-reader writes the clicks to */
static int click_fd = -1;
static char click_buf[1024];
static size_t click_len;
static int border = BORDER, multi_click = MULTI_CLICK_MS;   /* (1.16.0) from xterm's resources */
static long long press_pos = -1;          /* where the button went down (a cell: line * MAXC + column) */
static int clicks, rclicks, last_button;  /* left / right presses in a row; the button pressed last */
static unsigned long press_time, release_time;   /* when (X's ms) */
static long long click_due;               /* a single click is read then (no double click) */
static long long click_at;                /* ... the line clicked */
static long long sel_a, sel_b;            /* (1.16.0) xterm's selection (cells, both in), */
static long long raw_a, raw_b;            /* the cells it was made from (pressed, let go), */
static int sel_unit = 1, sel_empty = 1;   /* by characters (1), words (2) or lines (3); none */
static int ext_start;                     /* the right button moves the selection's start */
static int bar_button;                    /* (1.16.0) a button went down on xterm's scroll bar */

/* a line from my-reader: "P|R X Y W H TIME STATE [BUTTON SBX SBY SBW SBH]" */
struct ptr {
	char what;
	int x, y, w, h;
	unsigned long t;
	unsigned int state;
	int button, sbx, sby, sbw, sbh;
};

/* where xterm's text is in its window W x H: its left and top edge and
 * the cell size; 0 if that window isn't xterm's text (a menu, a narrow
 * window). (1.16.0) Beside xterm's scroll bar (on the left by default; on
 * the right with rightScrollBar). The border: half of what the cells
 * leave if that is the same across and down (the size xterm made itself:
 * xterm -b too), else xterm's internalBorder if the size agrees (twice
 * the border, with less than a cell over: a window manager's size isn't
 * always a whole number of cells), else half the smaller leftover. */
static int layout(const struct ptr *p, int *ox, int *oy, int *fw, int *fh)
{
	int left = 0, right = 0, aw, sw, sh, b = border;

	if (p->sbw > 0) {
		if (p->sbx < p->w / 2)
			left = p->sbx + p->sbw;
		else
			right = p->w - p->sbx;
	}
	aw = p->w - left - right;
	*fw = px_w > 0 ? px_w / cols : (aw - 2 * b) / cols;
	*fh = px_h > 0 ? px_h / rows : (p->h - 2 * b) / rows;
	if (*fw <= 0 || *fh <= 0 || aw < cols * *fw || p->h < rows * *fh)
		return 0;
	sw = aw - cols * *fw;
	sh = p->h - rows * *fh;
	if (sw == sh)                        /* (xterm's own size: the border all round, nothing over) */
		b = sw / 2;
	else if (sw < 2 * b || sh < 2 * b || sw - 2 * b >= *fw || sh - 2 * b >= *fh)
		b = (sw < sh ? sw : sh) / 2;
	*ox = left + b;
	*oy = b;
	return 1;
}

/* where the pointer is: 1 in the text (*POS: the cell, of the line xterm
 * shows there, 1.16.0: also in its scrollback), 2 on the scroll bar, 0
 * neither; *FH the cell height */
static int pointer_at(const struct ptr *p, long long *pos, int *fh)
{
	int ox, oy, fw, r, c;

	if (!layout(p, &ox, &oy, &fw, fh))
		return 0;
	if (p->sbw > 0 && p->x >= p->sbx && p->x < p->sbx + p->sbw)
		return 2;
	c = p->x < ox ? 0 : (p->x - ox) / fw;
	r = p->y < oy ? 0 : (p->y - oy) / *fh;
	c = c >= cols ? cols - 1 : c;
	r = r >= rows ? rows - 1 : r;
	*pos = (scrolled - (alt && chan < 0 ? 0 : view) + r) * MAXC + c;
	return 1;
}

/* the character of a cell (blank where the line is gone) */
static uint32_t cell_of(long long pos)
{
	return line_cell(pos / MAXC, (int)(pos % MAXC)) & ~HL;
}

/* a cell as xterm counts them (row * columns + column: which end of the
 * selection is nearer) */
static long long coord(long long pos)
{
	return pos / MAXC * cols + pos % MAXC;
}

/* (1.16.0) the character classes of a double click's word, as xterm has
 * them (charclass.c, init_classtab: a later range wins; -1: a class of its
 * own, the character's code), and the ranges of the charClass resource
 * after them */
struct cclass {
	int lo, hi, cls;
};

static const struct cclass cc_default[] = {
	{ 0, 0, 32 }, { 1, 31, 1 }, { '\t', '\t', 32 }, { '0', '9', 48 }, { 'A', 'Z', 48 },
	{ '_', '_', 48 }, { 'a', 'z', 48 }, { 127, 159, 1 }, { 160, 191, -1 }, { 192, 255, 48 },
	{ 215, 215, -1 }, { 247, 247, -1 },
	{ 0x0100, 0xffdf, 48 }, { 0x037e, 0x037e, -1 }, { 0x0387, 0x0387, -1 }, { 0x055a, 0x055f, -1 },
	{ 0x0589, 0x0589, -1 }, { 0x0700, 0x070d, -1 }, { 0x104a, 0x104f, -1 }, { 0x10fb, 0x10fb, -1 },
	{ 0x1361, 0x1368, -1 }, { 0x166d, 0x166e, -1 }, { 0x17d4, 0x17dc, -1 }, { 0x1800, 0x180a, -1 },
	{ 0x2000, 0x200a, 32 }, { 0x200b, 0x200f, 1 }, { 0x2010, 0x27ff, -1 }, { 0x202a, 0x202e, 1 },
	{ 0x2060, 0x206f, 1 }, { 0x2070, 0x207f, 0x2070 }, { 0x2080, 0x208f, 0x2080 },
	{ 0x3000, 0x3000, 32 }, { 0x3001, 0x3020, -1 }, { 0x3040, 0x309f, 0x3040 },
	{ 0x30a0, 0x30ff, 0x30a0 }, { 0x3300, 0x9fff, 0x4e00 }, { 0xac00, 0xd7a3, 0xac00 },
	{ 0xf900, 0xfaff, 0x4e00 }, { 0xfe30, 0xfe6b, -1 }, { 0xfeff, 0xfeff, 1 }, { 0xff00, 0xff0f, -1 },
	{ 0xff1a, 0xff20, -1 }, { 0xff3b, 0xff40, -1 }, { 0xff5b, 0xff64, -1 }, { 0xfff9, 0xfffb, 1 },
};
#define CC_MAX 64
static struct cclass cc_user[CC_MAX];
static int cc_users;

static long char_class(uint32_t ch)
{
	long cls = -1;

	ch &= ~HL;
	for (size_t i = 0; i < sizeof cc_default / sizeof cc_default[0]; i++)
		if ((long)ch >= cc_default[i].lo && (long)ch <= cc_default[i].hi)
			cls = cc_default[i].cls;
	for (int i = 0; i < cc_users; i++)
		if ((long)ch >= cc_user[i].lo && (long)ch <= cc_user[i].hi)
			cls = cc_user[i].cls;
	return cls < 0 ? (long)ch : cls;
}

/* xterm's charClass: "low[-high][:class][,...]" (numbers as strtol reads
 * them, blanks anywhere; without a class each character is one of its
 * own); like xterm, the ranges before a mistake count */
static void set_char_classes(const char *s)
{
	char t[600], *p = t, *e;
	size_t n = 0;

	for (; *s && n < sizeof t - 1; s++)
		if (*s != ' ' && *s != '\t')
			t[n++] = *s;
	t[n] = '\0';
	cc_users = 0;
	while (*p && cc_users < CC_MAX) {
		long lo, hi, cls = -1;

		if (*p < '0' || *p > '9')
			break;
		lo = hi = strtol(p, &e, 0);
		p = e;
		if (*p == '-') {
			if (p[1] < '0' || p[1] > '9')
				break;
			hi = strtol(p + 1, &e, 0);
			p = e;
		}
		if (*p == ':') {
			if (p[1] < '0' || p[1] > '9')
				break;
			cls = strtol(p + 1, &e, 0);
			p = e;
		}
		if (lo < 0 || hi < lo || (*p && *p != ','))
			break;
		cc_user[cc_users].lo = (int)lo;
		cc_user[cc_users].hi = (int)hi;
		cc_user[cc_users++].cls = (int)cls;
		if (*p == ',')
			p++;
	}
}

/* (1.17.0) what xterm's command line set (-1, NULL: nothing) */
static int opt_border = -1, opt_save = -1, opt_stt = -1, opt_sk = -1, opt_multi = -1;
static char *opt_cc;

/* the resources set: the C line's values, those of the command line over them */
static void apply_config(int b, int s, int o, int k, int m, const char *cc)
{
	b = opt_border >= 0 ? opt_border : b;
	s = opt_save >= 0 ? opt_save : s;
	m = opt_multi >= 0 ? opt_multi : m;
	border = b >= 0 && b <= 200 ? b : BORDER;
	if (chan < 0)                        /* (1.19.0: else xterm said it) */
		save_lines = s >= 0 ? s : 1024;
	sb_trim(save_lines);                 /* (xterm keeps no more) */
	if (!stt_known)                      /* (xterm's own answer counts: its menu may have changed it) */
		scroll_tty_output = opt_stt >= 0 ? opt_stt : o != 0;
	if (!sk_known)
		scroll_key = opt_sk >= 0 ? opt_sk : k != 0;
	multi_click = m > 0 && m < 10000 ? m : MULTI_CLICK_MS;
	set_char_classes(opt_cc ? opt_cc : cc && strcmp(cc, "-") ? cc : "");
}

/* (1.16.0) "C BORDER SAVELINES SCROLLTTYOUTPUT SCROLLKEY MULTICLICKTIME CHARCLASS" */
static void config_line(const char *l)
{
	int b, s, o, k, m;
	char cc[600] = "-";

	if (sscanf(l, "C %d %d %d %d %d %599s", &b, &s, &o, &k, &m, cc) < 5)
		return;
	apply_config(b, s, o, k, m, cc);
}

/* (1.17.0) a resource of xterm's -xrm "SPEC: VALUE" for its text widget:
 * 1 if SPEC names resource NAME (or CLASS) of NAME_ / CLASS_.vt100 ("*"
 * anywhere, the components in order; xterm's own name or class first) */
static int xrm_is(const char *spec, const char *res, const char *res_class, const char *inst, const char *app)
{
	char t[256], *comp[16];
	int n = 0, loose = 0;

	snprintf(t, sizeof t, "%s", spec);
	for (char *p = t; *p && n < 16;) {
		if (*p == '*')
			loose = 1;
		while (*p == '*' || *p == '.')
			*p++ = '\0';
		if (!*p)
			break;
		comp[n++] = p;
		p += strcspn(p, "*.");
	}
	if (n == 0 || (strcmp(comp[n - 1], res) && strcmp(comp[n - 1], res_class)))
		return 0;
	if (n == 1)
		return loose;                    /* "*saveLines" */
	if (t[0] && strcmp(comp[0], inst) && strcmp(comp[0], app))
		return 0;                        /* (another program's) */
	for (int i = t[0] ? 1 : 0; i < n - 1; i++)
		if (strcmp(comp[i], "vt100") && strcmp(comp[i], "VT100"))
			return 0;
	return loose || n == 3 || (n == 2 && !t[0]);
}

static int xrm_bool(const char *v)
{
	return !strcasecmp(v, "true") || !strcasecmp(v, "on") || !strcasecmp(v, "yes") || !strcmp(v, "1");
}

/* (1.17.0) xterm's command line, if the parent is an xterm: the options
 * that set the resources my-term needs win over xrdb's (the C line) */
static void xterm_options(void)
{
	char path[64], buf[16384], *arg[512], name[128], cls[128], *base;
	int fd, n = 0, len = 0, r;

	snprintf(path, sizeof path, "/proc/%d/cmdline", (int)getppid());
	if ((fd = open(path, O_RDONLY | O_CLOEXEC)) < 0)
		return;
	while (len < (int)sizeof buf - 1 && (r = read(fd, buf + len, sizeof buf - 1 - len)) > 0)
		len += r;
	close(fd);
	buf[len] = '\0';
	for (int i = 0; i < len && n < 512; i += strlen(buf + i) + 1)
		arg[n++] = buf + i;
	if (n == 0)
		return;
	base = strrchr(arg[0], '/') ? strrchr(arg[0], '/') + 1 : arg[0];
	if (!strstr(base, "xterm"))
		return;
	snprintf(name, sizeof name, "%s", base);
	snprintf(cls, sizeof cls, "XTerm");
	for (int i = 1; i + 1 < n; i++) {    /* (the name and class first: -xrm's resources are theirs) */
		if (!strcmp(arg[i], "-e"))
			break;
		if (!strcmp(arg[i], "-name"))
			snprintf(name, sizeof name, "%s", arg[++i]);
		else if (!strcmp(arg[i], "-class"))
			snprintf(cls, sizeof cls, "%s", arg[++i]);
	}
	for (int i = 1; i < n && strcmp(arg[i], "-e"); i++) {
		const char *a = arg[i], *v = i + 1 < n ? arg[i + 1] : NULL;

		if (!strcmp(a, "-si") || !strcmp(a, "+si"))
			opt_stt = a[0] == '+';
		else if (!strcmp(a, "-sk") || !strcmp(a, "+sk"))
			opt_sk = a[0] == '-';
		else if (!v)
			break;
		else if (!strcmp(a, "-sl") && ++i)
			opt_save = atoi(v);
		else if (!strcmp(a, "-b") && ++i)
			opt_border = atoi(v);
		else if (!strcmp(a, "-mc") && ++i)
			opt_multi = atoi(v);
		else if (!strcmp(a, "-cc") && ++i)
			opt_cc = strdup(v);
		else if (!strcmp(a, "-xrm") && ++i) {
			char spec[256], *val;

			snprintf(spec, sizeof spec, "%s", v);
			if (!(val = strchr(spec, ':')))
				continue;
			*val++ = '\0';
			val += strspn(val, " \t");
			for (char *e = spec + strlen(spec); e > spec && (e[-1] == ' ' || e[-1] == '\t');)
				*--e = '\0';
			if (xrm_is(spec + strspn(spec, " \t"), "saveLines", "SaveLines", name, cls))
				opt_save = atoi(val);
			else if (xrm_is(spec + strspn(spec, " \t"), "internalBorder", "BorderWidth", name, cls))
				opt_border = atoi(val);
			else if (xrm_is(spec + strspn(spec, " \t"), "multiClickTime", "MultiClickTime", name, cls))
				opt_multi = atoi(val);
			else if (xrm_is(spec + strspn(spec, " \t"), "charClass", "CharClass", name, cls))
				opt_cc = strdup(val);
			else if (xrm_is(spec + strspn(spec, " \t"), "scrollTtyOutput", "-", name, cls))
				opt_stt = xrm_bool(val);
			else if (xrm_is(spec + strspn(spec, " \t"), "scrollKey", "-", name, cls))
				opt_sk = xrm_bool(val);
		} else if (!strcmp(a, "-name") || !strcmp(a, "-class"))
			i++;
	}
	apply_config(BORDER, 1024, 1, 0, MULTI_CLICK_MS, "-");
}

/* the cells from A to B (both in) as text: each line's part without its
 * trailing blanks, joined by a space (none after a row that wraps on,
 * 1.17.0: as xterm marked it, its blanks kept); without the blanks around
 * it */
static size_t range_text(long long a, long long b, char *out, size_t size)
{
	size_t n = 0, s;

	for (long long l = a / MAXC; l <= b / MAXC && n + 6 < size; l++) {
		int c0 = l == a / MAXC ? (int)(a % MAXC) : 0, c1 = l == b / MAXC ? (int)(b % MAXC) + 1 : cols;
		int on = l < b / MAXC && line_wrapped(l);
		size_t keep;

		if (l > a / MAXC && !line_wrapped(l - 1))
			out[n++] = ' ';
		keep = n;
		for (int c = c0; c < c1 && c < cols && n + 5 < size; c++) {
			uint32_t ch = line_cell(l, c) & ~HL;

			n += cell_utf8(ch, out + n);
			if (ch > ' ' || on)
				keep = n;
		}
		n = keep;
	}
	while (n > 0 && out[n - 1] == ' ')
		n--;
	out[n] = '\0';
	s = strspn(out, " ");
	memmove(out, out + s, n - s + 1);
	return n - s;
}

/* the review line goes to line L, if it is on the screen */
static void review_to(long long l)
{
	if (l >= scrolled && l < scrolled + rows)
		review = (int)(l - scrolled);
}

/* (1.17.0) the cell before / after POS on its line, over a wrap (xterm's
 * PrevRow / NextRow for a wrapped row); -1: none */
static long long cell_before(long long pos)
{
	if (pos % MAXC > 0)
		return pos - 1;
	return line_wrapped(pos / MAXC - 1) && line_have(pos / MAXC - 1) ? (pos / MAXC - 1) * MAXC + cols - 1 : -1;
}

static long long cell_after(long long pos)
{
	if (pos % MAXC < cols - 1)
		return pos + 1;
	return line_wrapped(pos / MAXC) && line_have(pos / MAXC + 1) ? (pos / MAXC + 1) * MAXC : -1;
}

/* xterm's selection from the cells A and B by UNIT: words to where the
 * class changes, lines whole; (1.17.0) both over the rows a line wraps on
 * (xterm's Select_WORD, Select_LINE with cutToBeginningOfLine) */
static void select_cells(long long a, long long b, int unit)
{
	raw_a = a < b ? a : b;
	raw_b = a < b ? b : a;
	sel_a = raw_a;
	sel_b = raw_b;
	sel_unit = unit;
	sel_empty = 0;
	if (unit == 3) {
		long long la = sel_a / MAXC, lb = sel_b / MAXC;

		for (int i = 0; i < 1000 && line_wrapped(la - 1) && line_have(la - 1); i++)
			la--;
		for (int i = 0; i < 1000 && line_wrapped(lb) && line_have(lb + 1); i++)
			lb++;
		sel_a = la * MAXC;
		sel_b = lb * MAXC + cols - 1;
	} else if (unit == 2) {
		long ca = char_class(cell_of(sel_a)), cb = char_class(cell_of(sel_b));
		long long p;

		while ((p = cell_before(sel_a)) >= 0 && char_class(cell_of(p)) == ca)
			sel_a = p;
		while ((p = cell_after(sel_b)) >= 0 && char_class(cell_of(p)) == cb)
			sel_b = p;
	}
}

/* what is selected now */
static void say_selection(void)
{
	char t[MAXC * 4 * 8 + 1];
	size_t n = range_text(sel_a, sel_b, t, sizeof t);

	if (n)
		send_line(":s", t, n);
	else                                 /* (only blanks) */
		send_line(":s", sel_unit == 3 ? "" : "space", sel_unit == 3 ? 0 : 5);
	review_to(sel_b / MAXC);
}

/* line L as it is (an empty text: "blank") */
static void say_line(long long l)
{
	char t[MAXC * 4 + 1];
	size_t n = 0, keep = 0, s;

	for (int c = 0; line_have(l) && c < cols && n + 5 < sizeof t; c++) {
		uint32_t ch = line_cell(l, c) & ~HL;

		n += cell_utf8(ch, t + n);
		if (ch > ' ')
			keep = n;
	}
	t[keep] = '\0';
	s = strspn(t, " ");
	send_say(t + s, keep - s);
	review_to(l);
}

/* the left button: a click (the line, read once no double click can
 * come), a double / triple click (the word / line), a drag */
static void left_button(const struct ptr *p, long long pos)
{
	if (p->what == 'P') {
		clicks = last_button == 1 && press_pos >= 0 && p->t - release_time <= (unsigned long)multi_click ?
		         clicks + 1 : 1;
		last_button = 1;
		press_pos = pos;
		press_time = p->t;
		click_due = 0;
		return;
	}
	if (press_pos < 0)
		return;
	release_time = p->t;
	if (pos == press_pos) {
		if ((clicks - 1) % 3 == 0) {     /* a click: nothing selected (the 4th: as the 1st) */
			sel_a = sel_b = raw_a = raw_b = pos;
			sel_unit = 1;
			sel_empty = 1;
		} else {
			select_cells(pos, pos, (clicks - 1) % 3 + 1);
		}
		click_at = pos / MAXC;
		click_due = now_ms() + multi_click + 50;
	} else {
		select_cells(press_pos, pos, (clicks - 1) % 3 + 1);
		say_selection();                 /* a drag */
	}
}

/* (1.16.0) the right button extends the selection, as xterm's
 * start-extend: the end nearer the pointer goes there (before the
 * selection: its start), by the selection's unit (pressed again within
 * the double-click time: the next unit, as xterm counts them) */
static void right_button(const struct ptr *p, long long pos)
{
	if (p->what == 'P') {
		long long c = coord(pos), s = coord(sel_a), e = sel_empty ? s : coord(sel_b) + 1;

		rclicks = last_button == 3 && press_pos >= 0 && p->t - release_time <= (unsigned long)multi_click ?
		          rclicks + 1 : 1;
		if (rclicks > 1)
			sel_unit = (rclicks - 1) % 3 + 1;
		last_button = 3;
		press_pos = pos;
		click_due = 0;
		ext_start = llabs(c - s) < llabs(c - e) || c < s;
		return;
	}
	if (press_pos < 0 || last_button != 3)
		return;
	release_time = p->t;
	select_cells(ext_start ? raw_b : raw_a, pos, sel_unit);
	say_selection();
}

/* --- (1.17.0) Asking xterm: its modes (DECRQM), its cursor (DECXCPR) ------------------------- */

static int ask_ok;                        /* the terminal is an xterm (TERM xterm*): it answers */
static long long asked_at;                /* a question went (0: none waits for its answer) */
static int asked_cursor;                  /* ... about the cursor (and the screen shown) too: how many */
static long long ask_due[4];              /* questions to ask then (after a menu) */
static long long out_at;                  /* the program wrote last then */

/* writes the questions to xterm, between escape sequences of the output
 * only; CURSOR: also which screen it shows and where its cursor is */
static int ask_xterm(int cursor)
{
	char q[64];
	int n;

	if (!ask_ok || chan >= 0 || state != TEXT || utf8_more)
		return 0;
	n = snprintf(q, sizeof q, "\033[?1010$p\033[?1011$p%s", cursor ? "\033[?47$p\033[?6n" : "");
	if (write(1, q, n) != n)
		return 0;
	asked_at = now_ms();
	asked_cursor += cursor;
	return 1;
}

/* a Ctrl click opened one of xterm's menus: what was chosen there (the
 * release goes to the menu, not to us) is seen by asking a few times */
static void menu_used(void)
{
	long long t = now_ms();

	if (chan >= 0)                       /* (1.19.0: it says so itself) */
		return;
	ask_due[0] = t + 600;
	ask_due[1] = t + 1500;
	ask_due[2] = t + 3000;
	ask_due[3] = t + 6000;
}

/* xterm was reset (its menu's "Do Full Reset" or "Reset and Clear Saved
 * Lines"): the screen blank, the cursor at the top, the modes as they
 * began; the saved lines may be gone */
static void xterm_reset(void)
{
	reset_copy('h');
	sb_doubt = scrolled;
	view_known = view == 0;
}

/* an answer: mode M is S (DECRQM: 1 set, 2 reset) */
static void answer_mode(int m, int s)
{
	int on = s == 1 || s == 3, quiet = out_at < asked_at - 300;

	if (s < 1 || s > 4)
		return;
	if (m == 1010) {
		scroll_tty_output = on;
		stt_known = 1;
	} else if (m == 1011) {
		scroll_key = on;
		sk_known = 1;
	} else if (m == 47 && asked_cursor && quiet && on != alt) {
		alt_screen(on, 0, 0);            /* ("Show Alternate Screen" switched it) */
	}
}

/* an answer: xterm's cursor is at R, C (from 1) */
static void answer_cursor(int r, int c)
{
	if (asked_cursor && out_at < asked_at - 300 && r == 1 && c == 1 && (cy != 0 || cx != 0))
		xterm_reset();
	asked_cursor -= asked_cursor > 0;
}

/* takes xterm's answers out of what it typed (while some are awaited):
 * "ESC [ ? M ; S $ y" and "ESC [ ? R ; C [; P] R"; the new length */
static ssize_t take_answers(char *buf, ssize_t n)
{
	ssize_t o = 0;

	if (!asked_at)
		return n;
	if (now_ms() - asked_at > 3000) {
		asked_at = 0;
		asked_cursor = 0;
		return n;
	}
	for (ssize_t i = 0; i < n;) {
		if (buf[i] == 0x1b && i + 2 < n && buf[i + 1] == '[' && buf[i + 2] == '?') {
			ssize_t j = i + 3;
			int v[3] = { 0, 0, 0 }, k = 0;

			for (; j < n && j - i < 32 && ((buf[j] >= '0' && buf[j] <= '9') || buf[j] == ';'); j++) {
				if (buf[j] == ';')
					k += k < 2;
				else if (v[k] < 100000)
					v[k] = v[k] * 10 + buf[j] - '0';
			}
			if (k == 1 && j + 1 < n && buf[j] == '$' && buf[j + 1] == 'y' &&
			    (v[0] == 1010 || v[0] == 1011 || v[0] == 47)) {
				answer_mode(v[0], v[1]);
				i = j + 2;
				continue;
			}
			if (k >= 1 && j < n && buf[j] == 'R' && asked_cursor) {
				answer_cursor(v[0], v[1]);
				i = j + 1;
				continue;
			}
		}
		buf[o++] = buf[i++];
	}
	return o;
}

/* (1.17.0) after xterm was reset its saved lines may be gone: scrolled
 * back further than the lines that came since, where it is isn't known
 * (until it is at the bottom again: it can't be further back than we) */
static void view_check(void)
{
	if (view == 0)
		view_known = 1;
	else if (sb_doubt >= 0 && view > scrolled - sb_doubt)
		view_known = 0;
}

/* (1.16.0) xterm shows N lines further back (N < 0: forward); (1.19.0)
 * worked out only if xterm doesn't say it */
static void scroll_view(int n)
{
	if (chan >= 0)
		return;
	view += n;
	view = view < 0 ? 0 : view > sb_count ? sb_count : view;
	view_check();
}

/* (1.16.0) a button let go after it went down on xterm's scroll bar (Xaw's
 * Scrollbar: StartScroll on the press, the scroll on the release): the
 * left button (and the wheel down) a line forward per text row down to
 * the pointer, the right one (and the wheel up) back; the middle one
 * moves the thumb there: the top line at that part of all the lines */
static void scroll_bar(const struct ptr *p, int fh)
{
	int b = bar_button, len = p->sbh > 0 ? p->sbh : p->h, y = p->y - p->sby, n;

	bar_button = 0;
	if (chan >= 0 || alt || fh <= 0 || len <= 0)
		return;
	y = y < 0 ? 0 : y > len ? len : y;
	if (b == 2) {
		int top = (int)((float)y / (float)len * (float)(sb_count + rows));

		view = sb_count - top;
		view = view < 0 ? 0 : view > sb_count ? sb_count : view;
		view_known = 1;                  /* (a place of its own, not a step from the last) */
		view_check();
		return;
	}
	n = y / fh;
	if (n == 0 && y > 0)
		n = 1;
	scroll_view(b == 1 || b == 5 ? -n : n);
}

/* a line from my-reader: "P|R X Y W H TIME STATE [BUTTON SBX SBY SBW SBH]" */
static void pointer_line(const char *l)
{
	struct ptr p;
	long long pos = -1;
	int fh = 0, in;

	memset(&p, 0, sizeof p);
	p.button = 1;
	if (sscanf(l, "%c %d %d %d %d %lu %u %d %d %d %d %d", &p.what, &p.x, &p.y, &p.w, &p.h, &p.t, &p.state,
	           &p.button, &p.sbx, &p.sby, &p.sbw, &p.sbh) < 7 || (p.what != 'P' && p.what != 'R'))
		return;
	in = pointer_at(&p, &pos, &fh);
	if (bar_button) {                    /* (a press on the scroll bar: until it is let go) */
		if (p.what == 'R')
			scroll_bar(&p, fh);
		return;
	}
	if (in == 2) {
		if (p.what == 'P')
			bar_button = p.button;
		return;
	}
	if (in == 0) {
		press_pos = -1;
		return;
	}
	if (p.button == 4 || p.button == 5) {   /* the wheel: 5 lines, with Ctrl half a screen */
		if (p.what == 'P' && !alt && !mouse_mode)
			scroll_view((p.state & 4 ? rows / 2 : 5) * (p.button == 4 ? 1 : -1));
		return;
	}
	if (p.state & 4) {                   /* (Ctrl: xterm's menus) */
		if (p.what == 'P')
			menu_used();                 /* (1.17.0) what they changed: xterm is asked */
		return;
	}
	if (mouse_mode && !(p.state & 1))    /* (ShiftMask: xterm selects all the same) */
		return;                          /* the program gets the click (as keys) */
	if (!alt && (!view_known || (sb_doubt >= 0 && pos / MAXC < sb_doubt))) {
		press_pos = -1;                  /* (which lines xterm shows isn't known; 1.17.0: */
		return;                          /* or they may be gone, xterm was reset) */
	}
	if (chan >= 0 && !line_have(pos / MAXC)) {
		press_pos = -1;                  /* (1.19.0: lines xterm still shows, but cleared) */
		return;
	}
	if (p.button == 1)
		left_button(&p, pos);
	else if (p.button == 3)
		right_button(&p, pos);
	else if (p.button == 2 && p.what == 'P' && (p.state & 8))
		if (chan < 0)                    /* (Alt: Meta+middle, xterm's clear-saved-lines; */
			reset_copy('c');             /* 1.19.0: that resets it too) */
}

/* --- (1.19.0) What xterm says itself (desktop/patches/xterm) ------------------------------- */

#define RING (128 * 1024)                 /* the output xterm may not have worked on yet */
static char *ring;
static long long out_total;               /* the output written to xterm, all of it */

/* the output on to xterm, kept a while for reset_at */
static void to_xterm(const char *buf, ssize_t n)
{
	for (ssize_t o = 0, w; o < n; o += w)
		if ((w = write(1, buf + o, n - o)) <= 0)
			break;
	if (chan < 0 || !ring)
		return;
	for (ssize_t i = 0; i < n; i++)
		ring[(out_total + i) % RING] = buf[i];
	out_total += n;
}

/* the socket xterm gave us (MY_TERM_CHANNEL: its number): only one made by
 * our parent, the xterm; not for the program we run */
static void chan_open(void)
{
	const char *e = getenv("MY_TERM_CHANNEL");
	int fd = e && *e && strlen(e) < 6 && strspn(e, "0123456789") == strlen(e) ? atoi(e) : -1, type = 0;
	struct ucred who;
	socklen_t l = sizeof type, lw = sizeof who;

	unsetenv("MY_TERM_CHANNEL");
	if (fd < 3 || getsockopt(fd, SOL_SOCKET, SO_TYPE, &type, &l) != 0 || type != SOCK_SEQPACKET ||
	    getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &who, &lw) != 0 || who.pid != getppid() ||
	    fcntl(fd, F_SETFD, FD_CLOEXEC) != 0)
		return;
	if ((ring = malloc(RING)))
		chan = fd;
}

/* a reset (HOW) after BYTES of the output: what came after them, already
 * in the copy, goes in again */
static void reset_at(int how, long long bytes)
{
	long long lag = out_total - bytes;
	int nl = out_newline;

	reset_copy(how);
	if (how == 's' || lag <= 0 || lag > RING)
		return;
	if (how == 'h')
		sb_doubt = scrolled;             /* (some of the saved lines would be there twice) */
	state = TEXT;
	utf8_more = 0;
	replaying = 1;
	for (long long at = bytes; at < out_total;) {
		ssize_t n = RING - at % RING;

		n = n > out_total - at ? out_total - at : n;
		collect(ring + at % RING, n);
		at += n;
	}
	replaying = 0;
	out_newline = nl;
}

/* a message of xterm's: "V TOPLINE SAVELINES NOALT", "R s|h|c BYTES",
 * "A 0|1 BYTES" */
static void chan_read(void)
{
	char m[128], how;
	ssize_t n = recv(chan, m, sizeof m - 1, MSG_DONTWAIT);
	long long bytes;
	int a, b, c;

	if (n < 0 && (errno == EAGAIN || errno == EINTR))
		return;
	if (n <= 0) {                        /* (gone: worked out as before) */
		close(chan);
		chan = -1;
		return;
	}
	m[n] = '\0';
	if (sscanf(m, "V %d %d %d", &a, &b, &c) == 3) {
		view = a < 0 ? -a : 0;
		view_known = 1;
		save_lines = b < 0 ? 0 : b;
		sb_trim(save_lines);
		no_alt = c != 0;
	} else if (sscanf(m, "R %c %lld", &how, &bytes) == 2 && strchr("shc", how)) {
		reset_at(how, bytes);
	} else if (sscanf(m, "A %d", &a) == 1) {
		alt_screen(a != 0, 0, 0);        /* (its menu's "Show Alternate Screen") */
	}
}

/* (1.16.0) "K U|D STATE": Shift+Page Up / Down in this xterm (half a screen) */
static void page_key(const char *l)
{
	char d;
	unsigned int state;

	if (sscanf(l, "K %c %u", &d, &state) == 2 && !alt)
		scroll_view((d == 'U' ? 1 : -1) * (rows / 2));
}

/* a line from my-reader */
static void click_line(const char *l)
{
	if (l[0] == 'C')
		config_line(l);
	else if (l[0] == 'K')
		page_key(l);
	else
		pointer_line(l);
}

static void click_read(void)
{
	ssize_t n = read(click_fd, click_buf + click_len, sizeof click_buf - 1 - click_len);
	char *nl;

	if (n <= 0)
		return;
	click_len += n;
	click_buf[click_len] = '\0';
	while ((nl = strchr(click_buf, '\n'))) {
		*nl = '\0';
		click_line(click_buf);
		click_len -= nl + 1 - click_buf;
		memmove(click_buf, nl + 1, click_len + 1);
	}
	if (click_len == sizeof click_buf - 1)
		click_len = 0;                   /* (no line end: away with it) */
}

static void click_say_due(void)
{
	click_due = 0;
	if (!sel_empty && sel_unit > 1)
		say_selection();                 /* the word, the line */
	else if (line_have(click_at))
		say_line(click_at);
}

/* the fifo $XDG_RUNTIME_DIR/my-term.WINDOWID (only for a window id of digits) */
static void click_open(const char *rt, const char *wid)
{
	if (!rt || !*rt || !wid || !*wid || strspn(wid, "0123456789") != strlen(wid) || !strcmp(wid, "0"))
		return;
	snprintf(click_path, sizeof click_path, "%s/my-term.%s", rt, wid);
	unlink(click_path);                  /* (one left by a my-term that was killed) */
	if (mkfifo(click_path, 0600) != 0 ||
	    (click_fd = open(click_path, O_RDWR | O_NONBLOCK | O_CLOEXEC)) < 0) {
		click_path[0] = '\0';            /* (O_RDWR: never an end of file) */
		click_fd = -1;
	}
}

/* away with the fifo, if it is still this one (not one a my-term in this
 * my-term made for the same window) */
static void click_close(void)
{
	struct stat a, b;

	if (click_fd < 0)
		return;
	if (fstat(click_fd, &a) == 0 && stat(click_path, &b) == 0 && a.st_ino == b.st_ino && a.st_dev == b.st_dev)
		unlink(click_path);
	close(click_fd);
	click_fd = -1;
}

int main(int argc, char **argv)
{
	struct termios saved, raw;
	struct winsize ws;
	int have_tty = tcgetattr(0, &saved) == 0, status = 0;
	const char *rt = getenv("XDG_RUNTIME_DIR"), *wid = getenv("WINDOWID");
	long long first = 0, last_out = 0;
	pid_t child;

	if (rt && *rt)
		snprintf(fifo, sizeof fifo, "%s/my-reader.say", rt);
	snprintf(window, sizeof window, "%s", wid ? wid : "0");
	if (ioctl(0, TIOCGWINSZ, &ws) != 0)
		memset(&ws, 0, sizeof ws);
	screen_clear();
	alt_screen(1, 0, 1);                 /* (1.19.0: both screens blank) */
	alt_screen(0, 0, 0);
	chan_open();
	resize(ws.ws_row, ws.ws_col);
	px_w = ws.ws_xpixel;
	px_h = ws.ws_ypixel;
	child = forkpty(&master, NULL, have_tty ? &saved : NULL, ws.ws_row ? &ws : NULL);
	if (child < 0) {
		perror("my-term: forkpty");
		return 1;
	}
	if (child == 0) {
		const char *sh = getenv("SHELL");

		if (argc > 1)
			execvp(argv[1], argv + 1);
		else {
			/* 1.14.0: a login shell ("-sh"), as xterm starts one
			 * without my-term (XTerm*loginShell): it reads
			 * /etc/profile.d, so the prompt is the usual one, with
			 * the marks my-term uses to find the command line. */
			const char *path = sh && *sh ? sh : "/bin/sh";
			const char *base = strrchr(path, '/');
			char login[64];

			snprintf(login, sizeof login, "-%s", base ? base + 1 : path);
			execl(path, login, (char *)NULL);
		}
		perror("my-term");
		_exit(127);
	}
	signal(SIGWINCH, on_winch);
	signal(SIGPIPE, SIG_IGN);
	signal(SIGHUP, on_quit);             /* (1.15.0: the click fifo goes away) */
	signal(SIGTERM, on_quit);
	click_open(rt, wid);
	{
		/* (1.17.0) the pseudo-terminal's other side (fg_reads_tty), xterm's
		 * command line, xterm asked about scrollTtyOutput and scrollKey */
		unsigned int ptn;
		char pts[64];
		struct stat st;
		const char *term = getenv("TERM");

		if (ioctl(master, TIOCGPTN, &ptn) == 0 && snprintf(pts, sizeof pts, "/dev/pts/%u", ptn) > 0 &&
		    stat(pts, &st) == 0)
			tty_dev = st.st_rdev;
		xterm_options();
		ask_ok = term && !strncmp(term, "xterm", 5) && have_tty;
		ask_xterm(0);
	}
	if (have_tty) {
		raw = saved;
		cfmakeraw(&raw);
		tcsetattr(0, TCSANOW, &raw);
	}
	while (!quit) {
		struct pollfd p[4] = { { 0, POLLIN, 0 }, { master, POLLIN, 0 }, { click_fd, POLLIN, 0 }, { chan, POLLIN, 0 } };
		char buf[4096];
		ssize_t n;
		int timeout = (say_len || key_at || (prompt_pending && !alt)) ? (fg_busy && !say_len && !key_at ? 500 : 150) : -1;

		for (int i = 0; i < 4; i++) {    /* (1.17.0) questions for xterm after a menu */
			long long wait = ask_due[i] - now_ms();

			if (!ask_due[i])
				continue;
			if (wait <= 0 && ask_xterm(1)) {
				ask_due[i] = 0;
				break;                   /* (one at a time) */
			} else {
				wait = wait < 20 ? 20 : wait;
				if (timeout < 0 || wait < timeout)
					timeout = (int)wait;
			}
		}

		if (winch) {
			winch = 0;
			if (ioctl(0, TIOCGWINSZ, &ws) == 0) {
				ioctl(master, TIOCSWINSZ, &ws);
				resize(ws.ws_row, ws.ws_col);
				px_w = ws.ws_xpixel;
				px_h = ws.ws_ypixel;
			}
		}
		if (click_due) {                 /* (1.15.0) a single click waits to be read */
			long long wait = click_due - now_ms();

			wait = wait < 0 ? 0 : wait;
			if (timeout < 0 || wait < timeout)
				timeout = (int)wait;
		}
		n = poll(p, 4, timeout);         /* (one that is -1 is passed over) */
		if (n < 0) {
			if (errno == EINTR)
				continue;
			break;
		}
		if (chan >= 0 && p[3].revents)
			chan_read();                 /* (1.19.0: before the clicks, they need it) */
		if (click_fd >= 0 && (p[2].revents & POLLIN))
			click_read();
		if (click_due && now_ms() >= click_due)
			click_say_due();
		if (n == 0 || (say_len && now_ms() - first > 1000)) {
			long long t = now_ms();

			flush_say();             /* quiet for a moment, or a second of output */
			if (!alt && !prompt_pending && t - last_out >= 150 && prompt_lost() && line_editing())
				find_prompt();       /* (1.16.0) the prompt drawn again, without marks */
			if (!alt && !prompt_pending && t - last_out >= 150 && !prompt_lost())
				remember_command();  /* (1.19.0) */
			if (key_at && key_alt && t - last_out >= 150) {
				if (alt)
					after_key();     /* the full-screen program is quiet again */
				key_at = 0;
			} else if (key_at && !key_alt &&
			           (out_since_key ? t - last_out >= 150 : t - key_at >= 400)) {
				if (!alt)            /* (1.13.0) the echo is quiet (none: 400 ms) */
					after_caret();
				key_at = 0;
				mute = 0;
			}
			if (!key_at && prompt_pending && !alt && t - last_out >= 150) {
				int pos = cursor_pos(), ed = line_editing();

				/* (1.17.0) without line editing only once the program
				 * waits for a line (not while a command is busy) */
				fg_busy = !ed && fg_reads_tty() == 0;
				if (!fg_busy) {
					in_y = pos / cols;   /* (1.13.0) the prompt is there: the */
					in_x = pos % cols;   /* command line starts at the cursor */
					prompt_pending = 0;
					if (ed)
						remember_prompt();   /* (1.16.0) a shell at its prompt */
					remember_command();
				}
			}
			if (n == 0)
				continue;
		}
		if (p[0].revents & POLLIN) {
			n = read(0, buf, sizeof buf);
			if (n <= 0)
				break;
			n = take_answers(buf, n);    /* (1.17.0) xterm's answers aren't keys */
			n = take_review_keys(buf, n);
			if (n > 0 && scroll_key && chan < 0) {
				view = 0;            /* (1.16.0) xterm's scrollKey: back to the bottom */
				view_known = 1;
			}
			if (n > 0) {
				review = -1;
				fg_busy = 0;
				if (!key_at) {
					key_alt = alt;
					out_since_key = 0;
					if (alt) {
						remember_screen();
					} else {
						memcpy(key_scr, scr, sizeof scr);
						key_pos = cursor_pos();
					}
				}
				key_at = now_ms();
				key_kind = kind_of_keys(buf, n);
				mute = !alt && !key_alt && key_kind >= K_CHAR;
				if (key_kind == K_ENTER)
					prompt_pending = 1;
			}
			for (ssize_t o = 0, w; o < n; o += w)
				if ((w = write(master, buf + o, n - o)) <= 0)
					break;
		} else if (p[0].revents & (POLLHUP | POLLERR)) {
			break;
		}
		if (p[1].revents & POLLIN) {
			n = read(master, buf, sizeof buf);
			if (n <= 0)
				break;
			to_xterm(buf, n);
			if (!say_len)
				first = now_ms();
			last_out = out_at = now_ms();
			fg_busy = 0;
			if (scroll_tty_output && chan < 0) {
				view = 0;            /* (1.16.0) xterm shows the bottom again */
				view_known = 1;
			}
			if (key_at) {
				out_since_key = 1;
				if (mute && last_out - key_at > 1000) {
					mute = 0;        /* more than an echo: say it, read no caret */
					key_kind = K_OTHER;
				}
			}
			{
				int col0 = cx == 0 && !wrap_next;

				out_newline = 0;
				mark_b = 0;
				collect(buf, n);
				/* written without a key: a new prompt, if on a line of its own
				 * (not if the shell marked where it ends: 133;B, 1.14.0) */
				if (!key_at && !alt && !mark_b && (col0 || out_newline))
					prompt_pending = 1;
			}
			{
				/* (1.16.0) the program began to wait for a line with its line
				 * editing (a shell drawing its prompt): the command line starts
				 * at the cursor once quiet, unless 133;B said where */
				int ed = line_editing();

				if (ed && !was_editing && !alt && !mark_b)
					prompt_pending = 1;
				was_editing = ed;
			}
		} else if (p[1].revents & (POLLHUP | POLLERR)) {
			break;                   /* the program ended */
		}
	}
	flush_say();
	click_close();
	if (have_tty)
		tcsetattr(0, TCSANOW, &saved);
	close(master);
	if (quit) {                          /* (the terminal went: the program goes too) */
		kill(child, SIGHUP);
		return waitpid(child, &status, WNOHANG) == child && WIFEXITED(status) ? WEXITSTATUS(status) : 129;
	}
	if (waitpid(child, &status, 0) == child)
		return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
	return 0;
}
