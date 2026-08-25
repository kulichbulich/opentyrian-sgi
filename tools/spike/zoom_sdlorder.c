/*
 * Spike: does SDL's video init poison IRIS GL?
 *
 * The game hangs inside GLXgetconfig. zoom_irisgl, which calls the identical
 * sequence, does not. Three explanations have been proposed and measured, and
 * all three were wrong:
 *
 *   - "GLXlink needs its own visual"      -- true, but unrelated to this hang.
 *   - "the second X connection breaks it" -- the spike opens one too.
 *   - "SDL's XInitThreads enables Xlib locking" -- XInitThreads returns 0 on
 *     this machine. Xlib here has no thread support at all, so SDL's call is a
 *     no-op and cannot be the cause.
 *
 * So stop reasoning about differences and reproduce the one that is left: the
 * game has initialised SDL's video subsystem before IRIS GL is first touched,
 * and the spike has not. This program does exactly the game's sequence, prints
 * a flushed line before every step, and makes the SDL half optional -- so the
 * A/B is two runs of one binary rather than a comparison between two programs
 * that differ in a dozen ways.
 *
 *   ./zoom_sdlorder            IRIS GL first, no SDL     (expected: works)
 *   ./zoom_sdlorder sdl        SDL video init first      (expected: hangs)
 *
 * `sdl` hangs and the plain run does not: measured, so the ordering is the
 * cause. `pre` then decides what to do about it. It touches IRIS GL before SDL
 * exists -- which is the proposed fix, moving the probe ahead of
 * SDL_InitSubSystem(SDL_INIT_VIDEO) -- and then calls GLXgetconfig a SECOND
 * time afterwards. That second call stands in for the GLXlink the real
 * integration has to make once the window exists:
 *
 *   both calls return  -> binding IRIS GL early inoculates it; move the probe.
 *   second call hangs  -> too late to matter that we went first; the whole
 *                         approach needs SDL not to load its own Xlib.
 *
 * It also prints whether rld has ended up with two copies of Xlib, since SDL
 * dlopens "libX11.so" (RTLD_NOW|RTLD_LOCAL) while this binary links
 * "libX11.so.1" -- the same file under two names, which rld may or may not
 * treat as the same object. Two copies would mean IRIS GL is handed a Display
 * that the Xlib it calls into has never heard of.
 */
#include <X11/Xlib.h>
#include <X11/Xutil.h>

#include <gl/gl.h>
#include <gl/glws.h>

#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "SDL.h"

/*
 * Has rld ended up with two Xlibs? dlopen returns the same handle for an object
 * already loaded, so two different handles for two names of one file is the
 * tell. RTLD_NOLOAD would be the polite way to ask, but IRIX's dlfcn.h does not
 * have it, so this opens them -- harmless, since one of the two is loaded
 * either way.
 */
static void
report_xlib_instances(void)
{
	void *a = dlopen("libX11.so", RTLD_LAZY);
	void *b = dlopen("libX11.so.1", RTLD_LAZY);

	printf("  libX11.so   -> %p\n", a);
	printf("  libX11.so.1 -> %p   %s\n", b,
	       (a != NULL && a == b) ? "SAME object, one Xlib"
	                             : "DIFFERENT -- two Xlibs in this process!");
	fflush(stdout);
}

static void
step(const char *what)
{
	printf("step: %s\n", what);
	fflush(stdout);
}

static GLXconfig *(*p_GLXgetconfig)(void *, long, GLXconfig *);
static void *gl_lib;

/* dlopen + dlsym, once. */
static int
load_gl(void)
{
	if (gl_lib != NULL)
		return 1;

	step("dlopen(libgl.so)");
	gl_lib = dlopen("libgl.so", RTLD_LAZY);
	if (gl_lib == NULL)
	{
		printf("  dlopen failed: %s\n", dlerror());
		return 0;
	}

	step("dlsym(GLXgetconfig)");
	p_GLXgetconfig = (GLXconfig *(*)(void *, long, GLXconfig *))
		dlsym(gl_lib, "GLXgetconfig");
	if (p_GLXgetconfig == NULL)
	{
		printf("  dlsym failed\n");
		return 0;
	}

	return 1;
}

/* One full query, on its own connection. Called twice in `pre` mode -- the
   second time standing in for the GLXlink the real integration must make after
   SDL owns the display. */
static int
query(const char *label)
{
	GLXconfig desired[3], *cfg, *p;
	Display *dpy;
	int screen, visid = 0;

	printf("\n--- %s ---\n", label);
	fflush(stdout);

	step("XOpenDisplay(NULL)");
	dpy = XOpenDisplay(NULL);
	if (dpy == NULL)
	{
		printf("  XOpenDisplay failed\n");
		return 0;
	}
	screen = DefaultScreen(dpy);
	printf("  display %dx%d depth %d\n",
	       DisplayWidth(dpy, screen), DisplayHeight(dpy, screen),
	       DefaultDepth(dpy, screen));
	fflush(stdout);

	desired[0].buffer = GLX_NORMAL; desired[0].mode = GLX_RGB;    desired[0].arg = 1;
	desired[1].buffer = GLX_NORMAL; desired[1].mode = GLX_DOUBLE; desired[1].arg = 0;
	desired[2].buffer = 0;          desired[2].mode = 0;          desired[2].arg = 0;

	step("GLXgetconfig  <-- if nothing follows, it hung here");
	cfg = p_GLXgetconfig(dpy, screen, desired);
	step("GLXgetconfig RETURNED");

	if (cfg == NULL)
	{
		printf("  ... but returned NULL\n");
		return 0;
	}

	for (p = cfg; p->buffer != 0; ++p)
		if (p->buffer == GLX_NORMAL && p->mode == GLX_VISUAL)
			visid = p->arg;

	printf("  OK: visual %#x\n", (unsigned)visid);
	fflush(stdout);
	return 1;
}

static int
start_sdl(void)
{
	/* Exactly what opentyr.c:761 and video.c:69 do, in that order. */
	step("SDL_Init(0)");
	if (SDL_Init(0) != 0)
	{
		printf("  SDL_Init failed: %s\n", SDL_GetError());
		return 0;
	}

	step("SDL_InitSubSystem(SDL_INIT_VIDEO)  <-- SDL dlopens its own Xlib here");
	if (SDL_InitSubSystem(SDL_INIT_VIDEO) != 0)
	{
		printf("  SDL_InitSubSystem failed: %s\n", SDL_GetError());
		return 0;
	}
	step("SDL video is up");
	return 1;
}

int
main(int argc, char **argv)
{
	const char *mode = (argc > 1) ? argv[1] : "";
	const int with_sdl = (strcmp(mode, "sdl") == 0);
	const int pre = (strcmp(mode, "pre") == 0);

	printf("zoom spike: SDL-vs-IRIS-GL initialisation order\n");
	printf("  mode: %s\n",
	       pre        ? "pre -- IRIS GL first, then SDL video, then IRIS GL again"
	       : with_sdl ? "sdl -- SDL video init first (the game's order)"
	                  : "(none) -- IRIS GL only, no SDL (the control)");
	fflush(stdout);

	if (pre)
	{
		if (!load_gl() || !query("BEFORE SDL exists"))
			return 2;

		if (!start_sdl())
			return 1;
		report_xlib_instances();

		if (!query("AFTER SDL video init -- stands in for GLXlink"))
			return 3;

		printf("\nRESULT: both queries returned.\n");
		printf("        Touching IRIS GL before SDL inoculates it -- so moving the\n");
		printf("        probe ahead of SDL_InitSubSystem(SDL_INIT_VIDEO) is the fix.\n");
		fflush(stdout);
		return 0;
	}

	if (with_sdl)
	{
		if (!start_sdl())
			return 1;
		report_xlib_instances();
	}

	if (!load_gl() || !query(with_sdl ? "AFTER SDL video init" : "no SDL in this process"))
		return 3;

	printf("\nRESULT: GLXgetconfig survived.\n");
	printf("        %s\n", with_sdl
	       ? "So SDL's video init is NOT what wedges it -- look elsewhere."
	       : "Control as expected; now run with 'sdl', then with 'pre'.");
	fflush(stdout);
	return 0;
}
