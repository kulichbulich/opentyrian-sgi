/*
 * compat/sgi_modeswitch.c -- fullscreen in a lower video mode (--modeswitch).
 *
 * The game only ever asks SDL for fullscreen without a mode, which keeps the
 * desktop's resolution: at 2x the picture is 640x400 in the middle of a
 * 1280x1024 screen. With --modeswitch this wrapper asks for a real mode change
 * instead, to the smallest video format the picture fits in, so the monitor does
 * some of the enlarging and the game draws no more than before. How much that
 * gains is up to the graphics: Newport (Indy, Indigo2 XL) has nothing below
 * 1024x768 that is not interlaced.
 *
 * The switch itself is SDL's (SDL_X11_SGIVC, through the X server's
 * SGI-VIDEO-CONTROL extension). What is decided here is which mode, and that
 * the desktop gets its own back.
 *
 * Off unless asked for: it depends on what the monitor accepts, and it has run
 * on far fewer machines than the rest of the port.
 *
 * Hooked in as SDL_SetWindowFullscreen() through compat/sgi_compat.h; video.c
 * calls it twice, both in reinit_fullscreen().
 */

/* <limits.h> hides NAME_MAX under -std=c99 without this, and XSGIvc.h sizes the
   structures the library fills in with it. */
#define _SGI_SOURCE 1

#include <limits.h>

#include <SDL3/SDL.h>

#include <X11/Xlib.h>
#include <X11/extensions/XSGIvc.h>

#include <dlfcn.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "video.h"
#include "video_scale.h"

#include "sgi_hooks.h"

/* Same contract as in sgi_sdl_hooks.c: stdout, flushed per line. */
#define sgi_report(...) do { printf(__VA_ARGS__); fflush(stdout); } while (0)

static bool enabled;

/*
 * Putting the desktop's video format back, whatever happens to the game.
 *
 * The format belongs to the X server, not to this process, so it outlives it.
 * SDL restores it in SDL_Quit(), but the game does not always get there: closing
 * the window or SIGTERM ends in a bare exit(0) (keyboard.c), and a crash in
 * nothing at all. Both were seen leaving a 1280x1024 desktop in 1024x768.
 *
 * So a child process waits on a pipe whose other end only the game holds. The
 * kernel closes that end when the game is gone, by any route, SIGKILL included,
 * and the child then compares formats and restores the first one if they differ.
 * It is forked during argument parsing, before there is an X connection, an SDL
 * or a second thread that fork() could duplicate half of.
 *
 * The child does its waiting as /bin/sh, not as a copy of the game: IRIX's
 * killall sends SIGKILL unless told otherwise, to every process of that name,
 * and that is how a wedged game gets killed from another terminal. Once the game
 * is gone the shell runs this binary again with SGI_MODESWITCH_RESTORE and the
 * format's name, which only gets as far as sgi_modeswitch_restore(). The second
 * it waits first is for a killall still going through the process list: without
 * it, that run was seen being killed as well.
 *
 * libXsgivc is dlopen'd for the same reason SDL does it: a machine without it
 * should lose this option, not the game.
 */
typedef Status (*query_channel_fn)(Display *, int, int, XSGIvcChannelInfo **);
typedef Status (*load_format_fn)(Display *, int, int, const char *);

static query_channel_fn query_channel;
static load_format_fn load_format;

/* The format channel 0 is showing; false when the server cannot say. SDL uses
   the first active channel, which is this one on anything with one head. */
static bool current_format(char *name, size_t size)
{
	Display *const display = XOpenDisplay(NULL);
	XSGIvcChannelInfo *info = NULL;
	int opcode, event, error;
	bool ok = false;

	if (display == NULL)
		return false;

	if (XQueryExtension(display, XSGIVC_PROTOCOL_NAME, &opcode, &event, &error) &&
	    query_channel(display, DefaultScreen(display), 0, &info) && info != NULL)
	{
		SDL_strlcpy(name, info->vfinfo.name, size);
		ok = name[0] != '\0';
		XFree(info);
	}
	XCloseDisplay(display);
	return ok;
}

static bool load_library(void)
{
	void *const lib = dlopen("libXsgivc.so", RTLD_LAZY);
	if (lib == NULL)
		return false;
	query_channel = (query_channel_fn)dlsym(lib, "XSGIvcQueryChannelInfo");
	load_format = (load_format_fn)dlsym(lib, "XSGIvcLoadVideoFormatByName");
	return (query_channel != NULL && load_format != NULL);
}

static void restore(const char *original)
{
	char now[XSGIVC_FORMATNAME_MAX];

	if (current_format(now, sizeof(now)) && strcmp(now, original) != 0)
	{
		Display *const display = XOpenDisplay(NULL);

		if (display != NULL)
		{
			load_format(display, DefaultScreen(display), 0, original);
			XSync(display, False);
			XCloseDisplay(display);
			sgi_report("video: --modeswitch: game ended in '%s', restored '%s'\n",
			        now, original);
		}
	}
}

/* The other end of the shell command below. By now main() has printed its
   welcome into /dev/null; the real stdout is descriptor 3. */
void sgi_modeswitch_restore(const char *original)
{
	fflush(stdout);
	dup2(3, STDOUT_FILENO);

	if (load_library())
		restore(original);
	exit(0);
}

static void wait_and_restore(int game_alive_fd, const char *program, const char *original)
{
	char byte;

	/* A ^C goes to the whole process group; the game decides what it means.
	   Ignored signals stay ignored across exec. */
	signal(SIGINT, SIG_IGN);
	signal(SIGHUP, SIG_IGN);
	signal(SIGTERM, SIG_IGN);

	if (game_alive_fd != STDIN_FILENO)
	{
		dup2(game_alive_fd, STDIN_FILENO);
		close(game_alive_fd);
	}
	execl("/bin/sh", "sh", "-c",
	      "while read x; do :; done; sleep 1;"
	      " exec \"$0\" " SGI_MODESWITCH_RESTORE " \"$1\" 3>&1 >/dev/null",
	      program, original, (char *)NULL);

	/* No shell to be had, so wait here and do without the killall protection. */
	while (read(STDIN_FILENO, &byte, 1) > 0)
		;
	restore(original);
}

static bool start_restorer(const char *program)
{
	char original[XSGIVC_FORMATNAME_MAX];
	int fds[2];

	if (!load_library() || !current_format(original, sizeof(original)) ||
	    pipe(fds) != 0)
		return false;

	const pid_t pid = fork();
	if (pid == 0)
	{
		close(fds[1]);
		wait_and_restore(fds[0], program, original);
		_exit(0);
	}

	close(fds[0]);
	if (pid < 0)
	{
		close(fds[1]);
		return false;
	}

	/* fds[1] stays open on purpose: it is the signal. */
	fcntl(fds[1], F_SETFD, FD_CLOEXEC);
	return true;
}

void sgi_modeswitch_enable(const char *program)
{
	if (enabled)
		return;

	if (!start_restorer(program))
	{
		sgi_report("video: --modeswitch ignored: this X server offers no video"
		           " mode control\n");
		return;
	}
	enabled = true;
}

/*
 * The smallest mode that holds the current scaler's picture, and among equals
 * the refresh rate nearest 60 Hz -- the one a monitor is least likely to refuse,
 * and all MAX_FPS can use. False when nothing smaller than the desktop fits.
 */
static bool pick_mode(SDL_DisplayID display, SDL_DisplayMode *best)
{
	const int pic_w = (int)scalers[scaler].width;
	const int pic_h = (int)scalers[scaler].height;
	const SDL_DisplayMode *const desktop = SDL_GetDesktopDisplayMode(display);
	bool found = false;
	int count = 0;

	if (desktop == NULL)
		return false;

	SDL_DisplayMode **const modes = SDL_GetFullscreenDisplayModes(display, &count);
	for (int i = 0; i < count; ++i)
	{
		const SDL_DisplayMode *const mode = modes[i];

		if (mode->w < pic_w || mode->h < pic_h ||
		    mode->w * mode->h >= desktop->w * desktop->h)
			continue;

		if (found)
		{
			const int area = mode->w * mode->h, best_area = best->w * best->h;

			if (area > best_area ||
			    (area == best_area &&
			     SDL_fabsf(mode->refresh_rate - 60) >= SDL_fabsf(best->refresh_rate - 60)))
				continue;
		}

		*best = *mode;
		found = true;
	}

	SDL_free(modes);
	return found;
}

/* Fullscreen in the desktop's own mode, which is what the game asks for. */
static bool desktop_fullscreen(SDL_Window *window)
{
	SDL_SetWindowFullscreenMode(window, NULL);
	return SDL_SetWindowFullscreen(window, true);
}

bool sgi_set_window_fullscreen(SDL_Window *window, bool fullscreen)
{
	if (!enabled || !fullscreen)
		return SDL_SetWindowFullscreen(window, fullscreen);

	const SDL_DisplayID display = SDL_GetDisplayForWindow(window);
	SDL_DisplayMode mode;

	if (!pick_mode(display, &mode))
	{
		sgi_report("video: --modeswitch: no smaller mode fits %dx%d,"
		           " using the desktop's\n",
		        (int)scalers[scaler].width, (int)scalers[scaler].height);
		return desktop_fullscreen(window);
	}

	sgi_report("video: --modeswitch: %dx%d @ %.0f Hz for a %dx%d picture\n",
	        mode.w, mode.h, mode.refresh_rate,
	        (int)scalers[scaler].width, (int)scalers[scaler].height);

	if (SDL_SetWindowFullscreenMode(window, &mode) &&
	    SDL_SetWindowFullscreen(window, true))
		return true;

	sgi_report("video: --modeswitch: failed (%s), using the desktop's mode\n",
	        SDL_GetError());
	SDL_SetWindowFullscreen(window, false);
	return desktop_fullscreen(window);
}

/*
 * Choosing another scaler while fullscreen changes which mode is right. The
 * game does nothing to the window in that case -- in desktop fullscreen there
 * is nothing to do -- so init_texture() is where this port finds out.
 */
void sgi_modeswitch_scaler_changed(SDL_Window *window)
{
	if (!enabled || window == NULL)
		return;

	/* Before the first SDL_ShowWindow() there is no mode set yet; showing the
	   window applies the one reinit_fullscreen() has already asked for. */
	const SDL_WindowFlags flags = SDL_GetWindowFlags(window);
	if (!(flags & SDL_WINDOW_FULLSCREEN) || (flags & SDL_WINDOW_HIDDEN))
		return;

	const SDL_DisplayID display = SDL_GetDisplayForWindow(window);
	const SDL_DisplayMode *const now = SDL_GetCurrentDisplayMode(display);
	const SDL_DisplayMode *const desktop = SDL_GetDesktopDisplayMode(display);
	SDL_DisplayMode want;

	if (now == NULL || desktop == NULL)
		return;
	if (!pick_mode(display, &want))
		want = *desktop;
	if (want.w == now->w && want.h == now->h)
		return;

	SDL_SetWindowFullscreen(window, false);
	sgi_set_window_fullscreen(window, true);
}
