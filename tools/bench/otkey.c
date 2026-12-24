/*
 * otkey <window name> <key or milliseconds>...
 *
 * Sends key presses to a window found by its name, so that a benchmark can start
 * the game's demo with nobody at the keyboard. A number is a pause.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <X11/Xlib.h>
#include <X11/Xutil.h>

static void pause_ms(int ms)
{
	sleep(ms / 1000);
	usleep(ms % 1000 * 1000L);
}

static Window find(Display *dpy, Window w, const char *wanted)
{
	Window root, parent, *children = NULL, found = None;
	unsigned int n = 0, i;
	char *name = NULL;

	if (XFetchName(dpy, w, &name) && name != NULL)
	{
		XWindowAttributes attr;
		const int hit = strcmp(name, wanted) == 0;

		XFree(name);
		if (hit && XGetWindowAttributes(dpy, w, &attr) && attr.map_state == IsViewable)
			return w;
	}

	if (!XQueryTree(dpy, w, &root, &parent, &children, &n))
		return None;
	for (i = 0; i < n && found == None; ++i)
		found = find(dpy, children[i], wanted);
	if (children != NULL)
		XFree(children);

	return found;
}

/* Windows come and go while the tree is walked. */
static int ignore_error(Display *dpy, XErrorEvent *e)
{
	(void)dpy; (void)e;
	return 0;
}

static void send_key(Display *dpy, Window w, const char *key, int type)
{
	XKeyEvent e;

	memset(&e, 0, sizeof e);
	e.type = type;
	e.display = dpy;
	e.window = w;
	e.root = DefaultRootWindow(dpy);
	e.same_screen = True;
	e.time = CurrentTime;
	e.keycode = XKeysymToKeycode(dpy, XStringToKeysym(key));
	XSendEvent(dpy, w, True, type == KeyPress ? KeyPressMask : KeyReleaseMask, (XEvent *)&e);
	XSync(dpy, False);
}

int main(int argc, char **argv)
{
	Display *dpy = XOpenDisplay(NULL);
	Window w;
	int i;

	if (dpy == NULL || argc < 3)
	{
		fprintf(stderr, "usage: otkey <window name> <key or milliseconds>...\n");
		return 2;
	}
	XSetErrorHandler(ignore_error);

	w = find(dpy, DefaultRootWindow(dpy), argv[1]);
	if (w == None)
	{
		fprintf(stderr, "otkey: no visible window '%s'\n", argv[1]);
		return 1;
	}

	for (i = 2; i < argc; ++i)
	{
		if (argv[i][0] >= '0' && argv[i][0] <= '9')
		{
			pause_ms(atoi(argv[i]));
			continue;
		}
		send_key(dpy, w, argv[i], KeyPress);
		pause_ms(120);
		send_key(dpy, w, argv[i], KeyRelease);
		pause_ms(250);
	}

	XCloseDisplay(dpy);
	return 0;
}
