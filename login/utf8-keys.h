/*
 * Passwords typed as UTF-8 (1.15.0), for the login screen (my-login), the
 * screen lock (my-lock) and the permissions' password screen
 * (my-perms-prompt). Until 1.14.0 they took plain ASCII only, so a password
 * with ä ö ü ß € (set with passwd in a terminal, or in the Settings app)
 * could not be typed there.
 *
 * The keys are read through Xlib's own input method ("@im=none": no input
 * method server, nothing outside the program sees the keys) in a UTF-8
 * locale: Xutf8LookupString then gives what the X server's layout types,
 * with AltGr, dead keys and Compose (the program's event loop must pass
 * every event to XFilterEvent first). Without the input method (no UTF-8
 * locale for Xlib) keys_lookup turns the key's keysym into UTF-8 itself:
 * Latin-1, the Unicode keysyms and the euro sign, no dead keys.
 *
 * The password is kept as the UTF-8 bytes typed: the same bytes as a
 * terminal or a GTK window sends, so crypt() hashes the same password.
 * Control characters (C0, DEL, C1) and broken UTF-8 are left out, only
 * whole characters are added (as many as fit), Backspace takes away a whole
 * character, and the field shows a dot per character.
 *
 * Included by each program (one program each, no shared object), like
 * speech.h.
 */
#ifndef MY_UTF8_KEYS_H
#define MY_UTF8_KEYS_H

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <langinfo.h>
#include <locale.h>
#include <string.h>

static XIM keys_im;
static XIC keys_ic;

/* The length of the UTF-8 character at S (at most N bytes), 0 if it isn't
 * one or is a control character (C0, DEL, C1) */
static int utf8_char(const unsigned char *s, int n)
{
	int len = s[0] < 0x80 ? 1 : (s[0] & 0xe0) == 0xc0 ? 2 : (s[0] & 0xf0) == 0xe0 ? 3 :
	          (s[0] & 0xf8) == 0xf0 ? 4 : 0;
	unsigned long u;

	if (!len || len > n)
		return 0;
	u = len == 1 ? s[0] : s[0] & (0x7f >> len);
	for (int i = 1; i < len; i++) {
		if ((s[i] & 0xc0) != 0x80)
			return 0;
		u = u << 6 | (s[i] & 0x3f);
	}
	if (u < 0x20 || (u >= 0x7f && u < 0xa0) || (u >= 0xd800 && u < 0xe000) || u > 0x10ffff ||
	    (len == 2 && u < 0x80) || (len == 3 && u < 0x800) || (len == 4 && u < 0x10000))
		return 0;                                /* (control, surrogate, overlong) */
	return len;
}

/* Typed: the characters of S (N bytes of UTF-8) onto BUF (MAX bytes at
 * most, without the '\0'), whole characters only, as many as fit; control
 * characters left out */
static void utf8_type(char *buf, size_t max, const char *s, int n)
{
	size_t len = strlen(buf);

	for (int i = 0; i < n;) {
		int c = utf8_char((const unsigned char *)s + i, n - i);

		if (!c) {
			i++;
			continue;
		}
		if (len + c <= max) {
			memcpy(buf + len, s + i, c);
			len += c;
		}
		i += c;
	}
	buf[len] = '\0';
}

/* Backspace: the last character of BUF away (all of its bytes) */
static void utf8_back(char *buf)
{
	size_t len = strlen(buf), old = len;

	if (!len)
		return;
	do
		len--;
	while (len > 0 && ((unsigned char)buf[len] & 0xc0) == 0x80);
	memset(buf + len, 0, old - len);
}

/* A dot ("•") per character of BUF into DOTS (3 bytes per byte of BUF + 1) */
static void utf8_dots(const char *buf, char *dots)
{
	char *d = dots;

	for (const char *p = buf; *p; p++)
		if (((unsigned char)*p & 0xc0) != 0x80) {
			memcpy(d, "\xe2\x80\xa2", 3);
			d += 3;
		}
	*d = '\0';
}

/* Xlib's own input method for window W, in a UTF-8 locale; the window's
 * events: MASK and what the input method needs */
static void keys_setup(Display *d, Window w, long mask)
{
	long filter = 0;

	if (strcmp(nl_langinfo(CODESET), "UTF-8") && !setlocale(LC_CTYPE, "en_US.UTF-8"))
		setlocale(LC_CTYPE, "C.UTF-8");
	if (!XSupportsLocale() || !XSetLocaleModifiers("@im=none"))
		return;
	keys_im = XOpenIM(d, NULL, NULL, NULL);
	if (keys_im)
		keys_ic = XCreateIC(keys_im, XNInputStyle, XIMPreeditNothing | XIMStatusNothing,
		                    XNClientWindow, w, XNFocusWindow, w, (char *)NULL);
	if (!keys_ic)
		return;
	if (!XGetICValues(keys_ic, XNFilterEvents, &filter, (char *)NULL) && filter)
		XSelectInput(d, w, mask | filter);
	XSetICFocus(keys_ic);
}

/* Without the input method: the key's character as UTF-8 into OUT
 * (Latin-1 and Unicode keysyms and the euro sign; no dead keys) */
static int keys_fallback(XKeyEvent *e, char *out, int len, KeySym *ks)
{
	char latin[8];
	unsigned long u;
	int n = 0;

	XLookupString(e, latin, sizeof latin, ks, NULL);
	memset(latin, 0, sizeof latin);
	u = (*ks >= 0x20 && *ks <= 0x7e) || (*ks >= 0xa0 && *ks <= 0xff) ? *ks :
	    (*ks & 0xff000000) == 0x01000000 ? (*ks & 0xffffff) : *ks == XK_EuroSign ? 0x20ac : 0;
	if (!u || (e->state & ControlMask) || len < 5)
		return 0;
	if (u < 0x80)
		out[n++] = (char)u;
	else if (u < 0x800) {
		out[n++] = (char)(0xc0 | u >> 6);
		out[n++] = (char)(0x80 | (u & 0x3f));
	} else if (u < 0x10000) {
		out[n++] = (char)(0xe0 | u >> 12);
		out[n++] = (char)(0x80 | ((u >> 6) & 0x3f));
		out[n++] = (char)(0x80 | (u & 0x3f));
	} else {
		out[n++] = (char)(0xf0 | u >> 18);
		out[n++] = (char)(0x80 | ((u >> 12) & 0x3f));
		out[n++] = (char)(0x80 | ((u >> 6) & 0x3f));
		out[n++] = (char)(0x80 | (u & 0x3f));
	}
	return n;
}

/* A key press: what it types as UTF-8 into OUT (LEN bytes; '\0' after it)
 * and its keysym in *KS (NoSymbol if it has none); returns the length */
static int keys_lookup(XKeyEvent *e, char *out, int len, KeySym *ks)
{
	Status got = XLookupNone;
	int n;

	*ks = NoSymbol;
	if (keys_ic) {
		n = Xutf8LookupString(keys_ic, e, out, len - 1, ks, &got);
		if (got != XLookupKeySym && got != XLookupBoth)
			*ks = NoSymbol;
		if (got != XLookupChars && got != XLookupBoth)
			n = 0;
	} else
		n = keys_fallback(e, out, len - 1, ks);
	if (n < 0 || n >= len)
		n = 0;
	out[n] = '\0';
	return n;
}

#endif
