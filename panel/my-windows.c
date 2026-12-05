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
 * Prints the number, exits 0. Exits 2 (prints nothing) if it can't tell: no
 * X display, no window manager that lists its windows. The program needs no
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

int main(int argc, char **argv)
{
	Atom a_list, a_type, a_desktop, a_dock;
	unsigned long *list, n, i;
	int count = 0;

	if (argc != 2) {
		fprintf(stderr, "usage: my-windows CLASS\n");
		return 2;
	}
	dpy = XOpenDisplay(NULL);
	if (!dpy)
		return 2;
	a_list = XInternAtom(dpy, "_NET_CLIENT_LIST", True);
	a_type = XInternAtom(dpy, "_NET_WM_WINDOW_TYPE", False);
	a_desktop = XInternAtom(dpy, "_NET_WM_WINDOW_TYPE_DESKTOP", False);
	a_dock = XInternAtom(dpy, "_NET_WM_WINDOW_TYPE_DOCK", False);
	if (a_list == None) {
		XCloseDisplay(dpy);
		return 2;
	}
	n = longs(DefaultRootWindow(dpy), a_list, XA_WINDOW, &list);
	if (!list) {                       /* (no list: no window manager, or none yet) */
		XCloseDisplay(dpy);
		return 2;
	}
	for (i = 0; i < n; i++) {
		XClassHint ch = { NULL, NULL };

		if (!XGetClassHint(dpy, (Window)list[i], &ch))
			continue;
		if (((ch.res_name && !strcasecmp(ch.res_name, argv[1])) ||
		     (ch.res_class && !strcasecmp(ch.res_class, argv[1]))) &&
		    is_wanted_type((Window)list[i], a_type, a_desktop, a_dock))
			count++;
		if (ch.res_name)
			XFree(ch.res_name);
		if (ch.res_class)
			XFree(ch.res_class);
	}
	XFree(list);
	XCloseDisplay(dpy);
	printf("%d\n", count);
	return 0;
}
