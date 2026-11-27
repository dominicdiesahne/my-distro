/*
 * my-term (1.4.0, review keys and full-screen programs 1.5.0): lets the
 * screen reader read terminals. xterm knows nothing about the accessibility
 * bus, so my-reader can't ask it for its text; instead the xterm wrapper
 * (/usr/bin/xterm) runs the program in it through my-term while the screen
 * reader is on:
 *
 *     my-term [PROGRAM [ARGS]]       (default: $SHELL, else /bin/sh)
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
	}
}

static void scroll_down(int t, int b, int n)
{
	for (; n > 0; n--) {
		memmove(scr[t + 1], scr[t], sizeof scr[0] * (b - t));
		clear_cells(t, 0, cols);
	}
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
			for (int i = 0; i < n; i++)
				if (p[i] == 1049 || p[i] == 1047 || p[i] == 47)
					alt_screen(final == 'h', p[i] == 1049);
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
					if (!alt)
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
				if (!alt)
					put_say(' ');
			} else if (c == '\b') {
				if (cx > 0)
					cx--;
				wrap_next = 0;
				if (!alt && say_len > 0)
					say_len--;           /* the shell's backspace */
			} else if (c == '\t') {
				cx = (cx / 8 + 1) * 8;
				clamp();
				if (!alt)
					put_say(' ');
			} else if (c >= 0xc0 && c < 0xf8) {
				utf8_more = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : 1;
				utf8 = c & (0x3f >> utf8_more);
				if (!alt)
					put_say(c);
			} else if (c >= 0x20 && c != 0x7f && c < 0x80) {
				put_cell(c);
				if (!alt)
					put_say(c);
			}
			break;
		case ESC:
			state = TEXT;
			csi_len = 0;
			if (c == '[')
				state = CSI;
			else if (c == ']' || c == 'P' || c == '_' || c == '^')
				state = OSC;             /* (window titles; DCS and the like alike) */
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
				screen_clear();
				cy = cx = 0;
				top = 0;
				bot = rows - 1;
				reverse = bg = 0;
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
			if (c == 7)
				state = TEXT;
			else if (c == 0x1b)
				state = OSC_ESC;
			break;
		case OSC_ESC:
			state = c == '\\' ? TEXT : OSC;
			break;
		}
	}
}

/* --- Saying ---------------------------------------------------------------------------------- */

/* sends TEXT (empty: "blank") to my-reader, if it runs (it made the fifo) */
static void send_say(const char *text, size_t len)
{
	int fd;

	if (fifo[0] && (fd = open(fifo, O_WRONLY | O_NONBLOCK | O_CLOEXEC)) >= 0) {
		char line[MAXC * 4 * 8 + 64];
		int n = snprintf(line, sizeof line, "%s\t%.*s\n", window, (int)len, text);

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

/* row R as UTF-8 without its trailing spaces (but up to column UPTO); from
 * column C0 to C1 */
static size_t row_text_upto(int r, int c0, int c1, int upto, char *out, size_t size)
{
	size_t n = 0, keep = 0;

	for (int c = c0; c < c1 && c < cols && n + 5 < size; c++) {
		uint32_t ch = scr[r][c] & ~HL;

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
		if (ch != ' ' || c < upto)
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
	child = forkpty(&master, NULL, have_tty ? &saved : NULL, ws.ws_row ? &ws : NULL);
	if (child < 0) {
		perror("my-term: forkpty");
		return 1;
	}
	if (child == 0) {
		const char *sh = getenv("SHELL");

		if (argc > 1)
			execvp(argv[1], argv + 1);
		else
			execl(sh && *sh ? sh : "/bin/sh", sh && *sh ? sh : "/bin/sh", (char *)NULL);
		perror("my-term");
		_exit(127);
	}
	signal(SIGWINCH, on_winch);
	signal(SIGPIPE, SIG_IGN);
	if (have_tty) {
		raw = saved;
		cfmakeraw(&raw);
		tcsetattr(0, TCSANOW, &raw);
	}
	for (;;) {
		struct pollfd p[2] = { { 0, POLLIN, 0 }, { master, POLLIN, 0 } };
		char buf[4096];
		ssize_t n;
		int timeout = (say_len || key_at) ? 150 : -1;

		if (winch) {
			winch = 0;
			if (ioctl(0, TIOCGWINSZ, &ws) == 0) {
				ioctl(master, TIOCSWINSZ, &ws);
				resize(ws.ws_row, ws.ws_col);
			}
		}
		n = poll(p, 2, timeout);
		if (n < 0) {
			if (errno == EINTR)
				continue;
			break;
		}
		if (n == 0 || (say_len && now_ms() - first > 1000)) {
			flush_say();             /* quiet for a moment, or a second of output */
			if (key_at && now_ms() - last_out >= 150) {
				if (alt)
					after_key();     /* the full-screen program is quiet again */
				key_at = 0;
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
				if (alt) {
					if (!key_at)
						remember_screen();
					key_at = now_ms();
				}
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
			collect(buf, n);
		} else if (p[1].revents & (POLLHUP | POLLERR)) {
			break;                   /* the program ended */
		}
	}
	flush_say();
	if (have_tty)
		tcsetattr(0, TCSANOW, &saved);
	close(master);
	if (waitpid(child, &status, 0) == child)
		return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
	return 0;
}
