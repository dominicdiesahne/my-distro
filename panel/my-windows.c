/*
 * my-windows (1.13.0): how many windows of a program are open?
 *
 *     my-windows CLASS
 *
 * Counts the windows the window manager lists (_NET_CLIENT_LIST on the root
 * window) whose WM_CLASS, the program's name or its class, is CLASS (not
 * case-sensitive: "pcmanfm" counts "Pcmanfm"). Windows of the types desktop
 * and dock don't count (PCManFM's desktop is one, so is the taskbar).
 *
 * (1.17.0) Without such a list (no window manager, or one that doesn't keep
 * _NET_CLIENT_LIST) it asks the X server itself: the windows on the root
 * window (XQueryTree), and in a frame of a window manager the window
 * inside it, that are shown (mapped) or managed but hidden (WM_STATE normal
 * or iconic), with that
 * WM_CLASS, not of the types desktop and dock. Test hook:
 * MY_WINDOWS_NO_LIST=1 always asks the X server that way.
 *
 * Prints the number, exits 0. Exits 2 (prints nothing) if it can't tell: no
 * X display (1.17.0: before, also no window manager that lists its windows). The program needs no
 * permissions; it only reads. installed-fixups' helper
 * /usr/lib/my-distro/restart-pcmanfm uses it to restart an old PCManFM only
 * when it has no window open.
 *
 * Build: cc -Wall -Wextra -o my-windows my-windows.c -lX11
 */
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <stdio.h>
#include <stdlib.h>
#include <strings.h>

static Display *dpy;

/* The property PROP of W as a list of longs (atoms or windows) of TYPE; the
 * caller frees *out (with XFree). Returns how many. */
static unsigned long longs(Window w, Atom prop, Atom type, unsigned long **out)
{
	Atom t;
	int f;
	unsigned long n = 0, after = 0;
	unsigned char *data = NULL;

	*out = NULL;
	if (XGetWindowProperty(dpy, w, prop, 0, 4096, False, type, &t, &f, &n, &after, &data) != Success ||
	    !data) {
		return 0;
	}
	if (t != type || f != 32) {
		XFree(data);
		return 0;
	}
	*out = (unsigned long *)data;
	return n;
}

static int is_wanted_type(Window w, Atom a_type, Atom a_desktop, Atom a_dock)
{
	unsigned long *types, n = longs(w, a_type, XA_ATOM, &types), i;
	int skip = 0;

	for (i = 0; i < n; i++) {
		if (types[i] == a_desktop || types[i] == a_dock)
			skip = 1;
	}
	if (types)
		XFree(types);
	return !skip;
}

static Atom a_type, a_desktop, a_dock, a_wm_state;

/* Is W a window of program CLASS that counts? */
static int counts(Window w, const char *class)
{
	XClassHint ch = { NULL, NULL };
	int yes;

	if (!XGetClassHint(dpy, w, &ch))
		return 0;
	yes = ((ch.res_name && !strcasecmp(ch.res_name, class)) ||
	       (ch.res_class && !strcasecmp(ch.res_class, class))) &&
	      is_wanted_type(w, a_type, a_desktop, a_dock);
	if (ch.res_name)
		XFree(ch.res_name);
	if (ch.res_class)
		XFree(ch.res_class);
	return yes;
}

/* 1.17.0: WM_STATE of W: 1 normal, 3 iconic, 0 withdrawn, -1 none */
static long wm_state(Window w)
{
	Atom t;
	int f;
	unsigned long n = 0, after = 0;
	unsigned char *data = NULL;
	long st = -1;

	if (XGetWindowProperty(dpy, w, a_wm_state, 0, 2, False, a_wm_state, &t, &f, &n, &after, &data) ==
	        Success && data) {
		if (t == a_wm_state && f == 32 && n >= 1)
			st = ((long *)data)[0];
		XFree(data);
	}
	return st;
}

/* 1.17.0: the client window in W, a top-level window: W itself if it has
 * WM_CLASS or WM_STATE, else the first such window below it (a window
 * manager's frame), up to 3 levels down; None if there is none */
static Window client_of(Window w, int depth)
{
	XClassHint ch = { NULL, NULL };
	Window root, parent, *kids = NULL, found = None;
	unsigned int nk = 0, i;

	if (XGetClassHint(dpy, w, &ch)) {
		if (ch.res_name)
			XFree(ch.res_name);
		if (ch.res_class)
			XFree(ch.res_class);
		return w;
	}
	if (wm_state(w) >= 0)
		return w;
	if (depth >= 3 || !XQueryTree(dpy, w, &root, &parent, &kids, &nk))
		return None;
	for (i = 0; i < nk && found == None; i++)
		found = client_of(kids[i], depth + 1);
	if (kids)
		XFree(kids);
	return found;
}

static int viewable(Window w)
{
	XWindowAttributes wa;

	return XGetWindowAttributes(dpy, w, &wa) && wa.map_state == IsViewable;
}

/* 1.17.0: count the windows of CLASS from the X server's window tree: a
 * top-level window (or its client in a frame) that is shown, or that a
 * window manager manages but hides (WM_STATE normal: on another desktop;
 * iconic), counts; hidden ones without that (GTK's leader window, a closed
 * dialog) don't */
static int count_tree(const char *class)
{
	Window root, parent, *tops = NULL;
	unsigned int n = 0, i;
	int count = 0;
	long st;

	if (!XQueryTree(dpy, DefaultRootWindow(dpy), &root, &parent, &tops, &n))
		return -1;
	for (i = 0; i < n; i++) {
		Window c = client_of(tops[i], 0);

		if (c == None || !counts(c, class))
			continue;
		st = wm_state(c);
		if ((viewable(tops[i]) && viewable(c)) || st == 1 || st == 3)
			count++;
	}
	if (tops)
		XFree(tops);
	return count;
}

/* windows may go away while they are looked at: no reason to end */
static int ignore_errors(Display *d, XErrorEvent *e)
{
	(void)d;
	(void)e;
	return 0;
}

int main(int argc, char **argv)
{
	Atom a_list;
	unsigned long *list = NULL, n = 0, i;
	const char *nolist = getenv("MY_WINDOWS_NO_LIST");
	int count = 0;

	if (argc != 2) {
		fprintf(stderr, "usage: my-windows CLASS\n");
		return 2;
	}
	dpy = XOpenDisplay(NULL);
	if (!dpy)
		return 2;
	XSetErrorHandler(ignore_errors);
	a_list = XInternAtom(dpy, "_NET_CLIENT_LIST", True);
	a_type = XInternAtom(dpy, "_NET_WM_WINDOW_TYPE", False);
	a_desktop = XInternAtom(dpy, "_NET_WM_WINDOW_TYPE_DESKTOP", False);
	a_dock = XInternAtom(dpy, "_NET_WM_WINDOW_TYPE_DOCK", False);
	a_wm_state = XInternAtom(dpy, "WM_STATE", False);
	if (a_list != None && !(nolist && *nolist == '1'))
		n = longs(DefaultRootWindow(dpy), a_list, XA_WINDOW, &list);
	if (!list) {
		/* no list: no window manager, or one without it (1.17.0: ask the X server) */
		count = count_tree(argv[1]);
		XCloseDisplay(dpy);
		if (count < 0)
			return 2;
		printf("%d\n", count);
		return 0;
	}
	for (i = 0; i < n; i++) {
		if (counts((Window)list[i], argv[1]))
			count++;
	}
	XFree(list);
	XCloseDisplay(dpy);
	printf("%d\n", count);
	return 0;
}
