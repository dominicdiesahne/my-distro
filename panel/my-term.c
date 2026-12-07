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
 *   - review keys, kept from the program (my-term keeps a copy of the
 *     screen for them):
 *        Ctrl+Shift+Up / Down    the line above / below (the review line)
 *        Ctrl+Shift+End          the cursor's line (the review line goes there)
 *        Ctrl+Shift+Home         the whole screen
 *        Ctrl+Shift+Page Up      the last output again
 */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pty.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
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
static uint32_t scr[MAXR][MAXC], saved_scr[MAXR][MAXC];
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

/* the output's text is said: not of full-screen programs, nor a caret key's echo */
static int speaking(void)
{
	return !alt && !mute;
}

static void clear_cells(int r, int c0, int c1)
{
	for (int c = c0; c < c1 && c < MAXC; c++)
		scr[r][c] = ' ';
}

static void scroll_up(int t, int b, int n)
{
	for (; n > 0; n--) {
		memmove(scr[t], scr[t + 1], sizeof scr[0] * (b - t));
		clear_cells(b, 0, cols);
		if (!alt && in_y >= t && in_y <= b)
			in_y = in_y == t ? -1 : in_y - 1;   /* the command line moves along */
	}
}

static void scroll_down(int t, int b, int n)
{
	for (; n > 0; n--) {
		memmove(scr[t + 1], scr[t], sizeof scr[0] * (b - t));
		clear_cells(t, 0, cols);
		if (!alt && in_y >= t && in_y <= b)
			in_y = in_y == b ? -1 : in_y + 1;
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
}

static void resize(int r, int c)
{
	rows = r < 1 ? 24 : r > MAXR ? MAXR : r;
	cols = c < 1 ? 80 : c > MAXC ? MAXC : c;
	top = 0;
	bot = rows - 1;
	clamp();
}

static void put_cell(uint32_t ch)
{
	if (wrap_next) {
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

static void alt_screen(int on, int save_cursor)
{
	if (on == alt)
		return;
	if (on) {
		memcpy(saved_scr, scr, sizeof scr);
		if (save_cursor) {
			saved_cy = cy;
			saved_cx = cx;
		}
		screen_clear();
	} else {
		memcpy(scr, saved_scr, sizeof scr);
		if (save_cursor) {
			cy = saved_cy;
			cx = saved_cx;
		}
	}
	alt = on;
	say_len = 0;
}

static void do_csi(char final)
{
	int p[16], n = params(p, 16), a = p[0] ? p[0] : 1;

	if (csi[0] == '?') {
		if (final == 'h' || final == 'l')
			for (int i = 0; i < n; i++) {
				if (p[i] == 1049 || p[i] == 1047 || p[i] == 47)
					alt_screen(final == 'h', p[i] == 1049);
				else if (p[i] == 9 || (p[i] >= 1000 && p[i] <= 1003)) {
					int bit = 1 << (p[i] == 9 ? 4 : p[i] - 1000);

					mouse_mode = final == 'h' ? mouse_mode | bit : mouse_mode & ~bit;
				}
			}
		return;
	}
	if (csi[0] == '>' || csi[0] == '=')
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
			clear_cells(cy, cx, cols);
			for (int r = cy + 1; r < rows; r++)
				clear_cells(r, 0, cols);
		} else if (p[0] == 1) {
			for (int r = 0; r < cy; r++)
				clear_cells(r, 0, cols);
			clear_cells(cy, 0, cx + 1);
		} else {
			for (int r = 0; r < rows; r++)
				clear_cells(r, 0, cols);
			if (!alt)
				in_y = -1;               /* (Ctrl+L: the prompt comes again) */
		}
		break;
	case 'K':
		if (p[0] == 0)
			clear_cells(cy, cx, cols);
		else if (p[0] == 1)
			clear_cells(cy, 0, cx + 1);
		else
			clear_cells(cy, 0, cols);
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
				if (!alt)
					in_y = -1;
				screen_clear();
				cy = cx = 0;
				top = 0;
				bot = rows - 1;
				reverse = bg = 0;
				mouse_mode = 0;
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
static int key_alt;                       /* the burst began on the alternate screen */
static int key_pos;                       /* the cursor then (row * cols + column) */
static int out_since_key;                 /* the program wrote since the burst began */
static uint32_t key_scr[MAXR][MAXC];      /* the screen then */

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

#define BORDER 2                          /* xterm's internalBorder */
#define MULTI_CLICK_MS 250                /* xterm's multiClickTime */

static char click_path[300];              /* the fifo my-reader writes the clicks to */
static int click_fd = -1;
static char click_buf[256];
static size_t click_len;
static int press_pos = -1, clicks;        /* where the button went down (row * cols + column), */
static unsigned long press_time, release_time;   /* how often in a row; when (X's ms) */
static long long click_due;               /* a single click is read then (no double click) */
static int click_row;

/* the cell at X, Y of a window W x H (xterm's text window); 0: not in it */
static int cell_at(int x, int y, int w, int h, int *pos)
{
	int fw = px_w > 0 ? px_w / cols : (w - 2 * BORDER) / cols;
	int fh = px_h > 0 ? px_h / rows : (h - 2 * BORDER) / rows;
	int r, c;

	if (fw <= 0 || fh <= 0 || w < cols * fw || h < rows * fh)
		return 0;                        /* (another window: a scroll bar, a menu) */
	c = (x - BORDER) / fw;
	r = (y - BORDER) / fh;
	c = c < 0 ? 0 : c >= cols ? cols - 1 : c;
	r = r < 0 ? 0 : r >= rows ? rows - 1 : r;
	*pos = r * cols + c;
	return 1;
}

/* the word class of a cell, as xterm's charClass has them by default:
 * letters, digits and "_" (and characters past ASCII) are a word, blanks
 * are one, any other character is a class of its own */
static uint32_t cell_class(uint32_t ch)
{
	ch &= ~HL;
	if (ch <= ' ')
		return ' ';
	if (ch >= 0x80 || (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'z') ||
	    (ch >= 'A' && ch <= 'Z') || ch == '_')
		return 'w';
	return ch;
}

/* the cells from position A to B (both in) as text: the rows' parts
 * without trailing blanks, joined by a space (none after a full row: a
 * line that wraps); without the blanks around it */
static size_t range_text(int a, int b, char *out, size_t size)
{
	size_t n = 0, s;

	for (int r = a / cols; r <= b / cols && r < rows; r++) {
		int c0 = r == a / cols ? a % cols : 0, c1 = r == b / cols ? b % cols + 1 : cols;
		char t[MAXC * 4 + 1];
		size_t k = row_text(r, c0, c1, t, sizeof t);

		if (r > a / cols && is_blank(scr[r - 1][cols - 1]) && n + 1 < size)
			out[n++] = ' ';
		if (n + k >= size)
			k = size - n - 1;
		memcpy(out + n, t, k);
		n += k;
	}
	while (n > 0 && out[n - 1] == ' ')
		n--;
	out[n] = '\0';
	s = strspn(out, " ");
	memmove(out, out + s, n - s + 1);
	return n - s;
}

/* the button was let go at POS after a drag, a double or a triple click:
 * what is selected now */
static void say_selection(int pos)
{
	char t[MAXC * 4 * 8 + 1];
	int a = press_pos < pos ? press_pos : pos, b = press_pos < pos ? pos : press_pos;
	size_t n;

	if (clicks >= 3) {                   /* lines */
		a = a / cols * cols;
		b = b / cols * cols + cols - 1;
	} else if (clicks == 2) {            /* words: to where the class changes */
		uint32_t ca = cell_class(scr[a / cols][a % cols]), cb = cell_class(scr[b / cols][b % cols]);

		while (a % cols > 0 && cell_class(scr[a / cols][a % cols - 1]) == ca)
			a--;
		while (b % cols < cols - 1 && cell_class(scr[b / cols][b % cols + 1]) == cb)
			b++;
	}
	n = range_text(a, b, t, sizeof t);
	if (n)
		send_line(":s", t, n);
	else                                 /* (only blanks) */
		send_line(":s", clicks >= 3 ? "" : "space", clicks >= 3 ? 0 : 5);
	review = b / cols;
}

/* a line from my-reader: "P|R X Y W H TIME STATE" */
static void click_line(const char *l)
{
	char what;
	int x, y, w, h, pos;
	unsigned long t;
	unsigned int state;

	if (sscanf(l, "%c %d %d %d %d %lu %u", &what, &x, &y, &w, &h, &t, &state) != 7)
		return;
	if (mouse_mode && !(state & 1))      /* (ShiftMask: xterm selects all the same) */
		return;                          /* the program gets the click (as keys) */
	if (!cell_at(x, y, w, h, &pos)) {
		press_pos = -1;
		return;
	}
	if (what == 'P') {
		clicks = press_pos >= 0 && t - release_time <= MULTI_CLICK_MS ? clicks + 1 : 1;
		press_pos = pos;
		press_time = t;
		click_due = 0;
	} else if (what == 'R' && press_pos >= 0) {
		release_time = t;
		if (pos == press_pos) {          /* a click (or a double one): read once */
			click_row = pos / cols;      /* no more clicks can come */
			click_due = now_ms() + MULTI_CLICK_MS + 50;
		} else {
			say_selection(pos);          /* a drag */
		}
	}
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
	if (clicks > 1 && press_pos >= 0 && press_pos < rows * cols)
		say_selection(press_pos);        /* the word, the line */
	else if (click_row < rows) {
		review = click_row;
		say_row(click_row);
	}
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
	if (have_tty) {
		raw = saved;
		cfmakeraw(&raw);
		tcsetattr(0, TCSANOW, &raw);
	}
	while (!quit) {
		struct pollfd p[3] = { { 0, POLLIN, 0 }, { master, POLLIN, 0 }, { click_fd, POLLIN, 0 } };
		char buf[4096];
		ssize_t n;
		int timeout = (say_len || key_at || (prompt_pending && !alt)) ? 150 : -1;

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
		n = poll(p, click_fd >= 0 ? 3 : 2, timeout);
		if (n < 0) {
			if (errno == EINTR)
				continue;
			break;
		}
		if (click_fd >= 0 && (p[2].revents & POLLIN))
			click_read();
		if (click_due && now_ms() >= click_due)
			click_say_due();
		if (n == 0 || (say_len && now_ms() - first > 1000)) {
			long long t = now_ms();

			flush_say();             /* quiet for a moment, or a second of output */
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
				int pos = cursor_pos();

				in_y = pos / cols;   /* (1.13.0) the prompt is there: the */
				in_x = pos % cols;   /* command line starts at the cursor */
				prompt_pending = 0;
			}
			if (n == 0)
				continue;
		}
		if (p[0].revents & POLLIN) {
			n = read(0, buf, sizeof buf);
			if (n <= 0)
				break;
			n = take_review_keys(buf, n);
			if (n > 0) {
				review = -1;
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
			for (ssize_t o = 0, w; o < n; o += w)
				if ((w = write(1, buf + o, n - o)) <= 0)
					break;
			if (!say_len)
				first = now_ms();
			last_out = now_ms();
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
