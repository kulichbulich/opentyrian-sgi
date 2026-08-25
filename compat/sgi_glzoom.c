/*
 * Hardware pixel replication through IRIS GL rectzoom() + lrectwrite().
 *
 * The top rung of this port's display ladder. Instead of the CPU expanding the
 * game's 320x200 8-bit surface into a zoomed 32-bit image, it converts only the
 * palette -- still at 320x200 -- and the graphics hardware does the replication
 * on the way to the framebuffer.
 *
 * Measured on a real O2 (tools/spike/, October runs):
 *
 *      zoom   CPU path (today)              this path
 *      2x     22.9 ms  (scaler 15.7)         9.05 ms  (palette 4.40 + HW 4.66)
 *      4x    106.0 ms  (scaler 80.9)        20.37 ms  (palette 4.34 + HW 16.0)
 *
 * The palette pass is flat at ~4.4 ms because it is always 320x200 whatever the
 * zoom; everything the zoom factor multiplies now happens in hardware. At 4x
 * that is the difference between 9.4 fps and 49.1 fps, i.e. between a native
 * 1280x800 picture being unusable and being playable.
 *
 * SCOPE: truecolor displays only. On an indexed display the existing
 * sgi_palette_direct_active() path already writes palette indices straight into
 * the window surface, works, and is fast; there is no Indy here to test a
 * change against, so it is left alone. See compat/sgi_hooks.h.
 *
 * WHY THE PROBE HAS TO RUN BEFORE THE WINDOW EXISTS, which is the awkward part
 * of this file: IRIS GL will not bind to just any window. Measured --
 *
 *      GLXgetconfig gave visual 0x36, depth 24, class 4
 *      DEFAULT visual is  0x32, depth 24, class 4  -- DIFFERENT
 *      *** GLXlink FAILED on the DEFAULT visual.
 *
 * Same depth, same class, still refused. So the window has to be created with
 * the visual GLXgetconfig names, and SDL only offers that choice through
 * SDL_VIDEO_X11_VISUALID, which it reads inside SDL_CreateWindow. Hence a probe
 * on a private X connection before that call, and a bind after it.
 *
 * This translation unit is compiled WITHOUT the -include of sgi_compat.h, so
 * the SDL functions called here are the real ones and not the macros.
 */
#include "SDL.h"
#include "SDL_syswm.h"

#include <X11/Xlib.h>
#include <X11/Xutil.h>

#include <gl/gl.h>
#include <gl/glws.h>

#include <dlfcn.h>
#include <stdarg.h>
#include <stdio.h>

#include "opentyr.h"
#include "palette.h"
#include "video.h"
#include "video_scale.h"

#include "sgi_hooks.h"

#define SRC_W 320
#define SRC_H 200

/*
 * Every step of the probe and the bind announces itself, and flushes.
 *
 * This is not decoration. The first attempt at this path hung somewhere between
 * SDL's video init and the window being shown, and the log could not say where:
 * a successful probe printed nothing, stdout is fully buffered when redirected
 * to a file, and the process was killed rather than exiting -- so the log ended
 * mid-line at a 4 kB boundary with everything after it lost. A handful of
 * flushed lines turns "it hangs somewhere in there" into a line number.
 *
 * They are permanent rather than gated behind a debug flag for the same reason
 * the video: and audio: lines are: this port is debugged through logs from a
 * machine nobody is sitting at.
 */
static void glz_log(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	printf("gl-zoom: ");
	vprintf(fmt, ap);
	printf("\n");
	va_end(ap);
	fflush(stdout);
}

/*
 * libgl.so is loaded at run time, not linked against, and that is forced rather
 * than chosen: this project's cross linker is GNU ld 2.20.1 -- the last
 * binutils with IRIX support, so upgrading is not an option -- and it
 * SEGFAULTS on libgl.so, reproducibly, even linking an empty main().
 * --no-keep-memory, --traditional-format, -z muldefs, --hash-style=sysv and
 * --no-add-needed were all tried and none help.
 *
 * dlopen sidesteps it entirely and is the better failure mode anyway: a
 * function missing on the target becomes a named log line instead of the
 * `rld: Fatal Error: attempted access to unresolvable symbol` abort this port
 * has already been bitten by four times (PORTING.md Bug #11).
 */
static void *gl_lib;

static GLXconfig *(*p_GLXgetconfig)(void *, long, GLXconfig *);
static long (*p_GLXlink)(void *, GLXconfig *);
static long (*p_GLXunlink)(void *, unsigned long);
static long (*p_GLXwinset)(void *, unsigned long);
static void (*p_rectzoom)(float, float);
static void (*p_lrectwrite)(Screencoord, Screencoord, Screencoord, Screencoord,
                            const unsigned long *);
static void (*p_pixmode)(long, long);
static void (*p_dither)(long);
static void (*p_finish)(void);

static SDL_bool load_gl_library(void)
{
	static const struct { const char *name; void **slot; } wanted[] = {
		{ "GLXgetconfig", (void **)&p_GLXgetconfig },
		{ "GLXlink",      (void **)&p_GLXlink      },
		{ "GLXunlink",    (void **)&p_GLXunlink    },
		{ "GLXwinset",    (void **)&p_GLXwinset    },
		{ "rectzoom",     (void **)&p_rectzoom     },
		{ "lrectwrite",   (void **)&p_lrectwrite   },
		{ "pixmode",      (void **)&p_pixmode      },
		{ "dither",       (void **)&p_dither       },
		{ "finish",       (void **)&p_finish       },
	};

	if (gl_lib != NULL)
		return SDL_TRUE;

	gl_lib = dlopen("libgl.so", RTLD_LAZY);
	if (gl_lib == NULL)
	{
		/* Worth one line: on a machine without IRIS GL the fallback is correct
		   but completely silent, and "why is it not using the fast path" is
		   then unanswerable from a log. */
		glz_log("no libgl.so (%s); software path", dlerror());
		return SDL_FALSE;
	}

	for (unsigned i = 0; i < sizeof wanted / sizeof *wanted; ++i)
	{
		*wanted[i].slot = dlsym(gl_lib, wanted[i].name);
		if (*wanted[i].slot == NULL)
		{
			glz_log("libgl.so has no '%s'; not using hardware zoom", wanted[i].name);
			gl_lib = NULL;
			return SDL_FALSE;
		}
	}

	return SDL_TRUE;
}

/* Ask for a single-buffered RGB config and report the visual and colormap it
   names. Single buffered because the game presents by writing the visible
   framebuffer, exactly as the SDL path it replaces does; a swapbuffers() would
   add a full-window copy that buys nothing here. */
static GLXconfig *get_config(Display *dpy, int screen, int *visid, int *cmapid)
{
	GLXconfig desired[3];
	GLXconfig *cfg, *p;

	desired[0].buffer = GLX_NORMAL; desired[0].mode = GLX_RGB;    desired[0].arg = 1;
	desired[1].buffer = GLX_NORMAL; desired[1].mode = GLX_DOUBLE; desired[1].arg = 0;
	desired[2].buffer = 0;          desired[2].mode = 0;          desired[2].arg = 0;

	cfg = p_GLXgetconfig(dpy, screen, desired);
	if (cfg == NULL)
		return NULL;

	*visid = *cmapid = 0;
	for (p = cfg; p->buffer != 0; ++p)
	{
		if (p->buffer != GLX_NORMAL)
			continue;
		if (p->mode == GLX_VISUAL)
			*visid = p->arg;
		else if (p->mode == GLX_COLORMAP)
			*cmapid = p->arg;
	}

	return cfg;
}

/* ------------------------------------------------------------------- state */

static enum { GLZ_UNTRIED, GLZ_READY, GLZ_OFF } state = GLZ_UNTRIED;
static int probed_visid;             /* what the probe told SDL to use     */
static Display *probe_dpy;           /* held open on purpose, see the probe */
static Display *bound_dpy;
static Window bound_win;
static Uint32 *staging;              /* 320x200 in cpack order             */
static Uint32 cpack_palette[256];
static Uint32 cached_rgb[256];
static SDL_bool palette_valid;
static int last_zoom;

/* --------------------------------------------------------------- the probe */

void sgi_glzoom_probe(void)
{
	Display *dpy;
	int screen, visid = 0, cmapid = 0;
	XVisualInfo tmpl, *vinfo;
	int nvis = 0;
	char buf[32];

	if (state != GLZ_UNTRIED)
		return;
	state = GLZ_OFF;

	/*
	 * Runtime escape hatch, and not merely a convenience.
	 *
	 * This probe runs before the window exists and, when it succeeds, changes
	 * the visual SDL will use -- so a machine where GLXlink hangs or misbehaves
	 * would be left with no way out short of a rebuild, on hardware that may be
	 * across the room. One environment variable is cheap insurance:
	 *
	 *     SGI_NO_GL_ZOOM=1 ./opentyrian2000.bin
	 *
	 * GL_ZOOM=0 at build time remains the way to remove the code entirely.
	 */
	if (SDL_getenv("SGI_NO_GL_ZOOM") != NULL)
	{
		glz_log("disabled by SGI_NO_GL_ZOOM");
		return;
	}

	glz_log("probe: loading libgl.so");
	if (!load_gl_library())
		return;

	/* A private connection: SDL has not opened one yet, and this must finish
	   before SDL_CreateWindow reads the environment variable set below. */
	glz_log("probe: opening a private X connection");
	dpy = XOpenDisplay(NULL);
	if (dpy == NULL)
	{
		glz_log("probe: XOpenDisplay failed; software path");
		return;
	}
	screen = DefaultScreen(dpy);

	/* Truecolor only -- see SCOPE at the top. An indexed desktop keeps the
	   existing palette-direct path, which is already good there. */
	if (DefaultDepth(dpy, screen) < 24)
	{
		glz_log("display is depth %d, not truecolor -- palette path keeps it",
		        DefaultDepth(dpy, screen));
		XCloseDisplay(dpy);
		return;
	}

	/* From here on the connection is never closed, on any path. GLXgetconfig
	   initialises IRIS GL against it, and closing the display out from under a
	   library that has just bound itself to it is precisely the class of
	   untested difference that produced this bug. The failure paths below give
	   up on hardware zoom; they do not tidy up. */
	glz_log("probe: calling GLXgetconfig");
	probe_dpy = dpy;

	if (get_config(dpy, screen, &visid, &cmapid) == NULL || visid == 0)
	{
		glz_log("probe: GLXgetconfig named no RGB visual; software path");
		return;
	}
	glz_log("probe: GLXgetconfig wants visual %#x", (unsigned)visid);

	tmpl.visualid = (VisualID)visid;
	vinfo = XGetVisualInfo(dpy, VisualIDMask, &tmpl, &nvis);
	if (vinfo == NULL || nvis < 1)
	{
		glz_log("probe: visual %#x does not resolve; software path", (unsigned)visid);
		return;
	}

	/*
	 * Only force a visual SDL can actually describe. SDL_x11modes.c takes
	 * SDL_VIDEO_X11_VISUALID *without* running it past match_usable_visual, so
	 * an unnameable visual would sail through visual selection and only fail
	 * later inside X11_CreateWindowFramebuffer with "Unknown window pixel
	 * format" -- surfacing as SDL_CreateRenderer failing and the game exiting.
	 * Depth-24/32 TrueColor is what X11_GetPixelFormatFromVisualInfo handles.
	 */
	if (vinfo->class != TrueColor || (vinfo->depth != 24 && vinfo->depth != 32))
	{
		glz_log("visual %#x is depth %d class %d, which SDL cannot name;"
		        " software path", (unsigned)visid, vinfo->depth, vinfo->class);
		XFree(vinfo);
		return;
	}

	XFree(vinfo);

	SDL_snprintf(buf, sizeof buf, "0x%x", (unsigned)visid);
	if (SDL_setenv("SDL_VIDEO_X11_VISUALID", buf, 1) != 0)
		return;

	glz_log("probe: forcing SDL_VIDEO_X11_VISUALID=%s", buf);
	probed_visid = visid;
	state = GLZ_UNTRIED;   /* the bind, after the window exists, decides */
}

/*
 * The wrapper the macro in compat/sgi_compat.h points at.
 *
 * Probes before SDL initialises video, then forwards. Every other subsystem
 * (audio, joystick) passes straight through -- only the video one matters,
 * because that is the call that dlopens SDL's own copy of Xlib and thereby
 * decides which of the two copies libgl.so will bind to. See the long comment
 * on the macro for the measurement behind that.
 */
int sgi_init_subsystem_probed(Uint32 flags)
{
	if (flags & SDL_INIT_VIDEO)
		sgi_glzoom_probe();

	return SDL_InitSubSystem(flags);
}

/* --------------------------------------------------------------- the bind */

SDL_bool sgi_glzoom_bind(SDL_Window *window)
{
	SDL_SysWMinfo wm;
	GLXconfig *cfg, *p;
	int visid = 0, cmapid = 0;
	XWindowAttributes attr;

	if (state != GLZ_UNTRIED || probed_visid == 0 || window == NULL)
		return SDL_FALSE;
	state = GLZ_OFF;

	SDL_VERSION(&wm.version);
	if (!SDL_GetWindowWMInfo(window, &wm) || wm.subsystem != SDL_SYSWM_X11)
	{
		glz_log("bind: not an X11 window; software path");
		return SDL_FALSE;
	}

	bound_dpy = wm.info.x11.display;
	bound_win = wm.info.x11.window;

	/* Did SDL honour the probe? If it picked something else, GLXlink would
	   fail anyway -- measured: same depth and class is not enough. */
	if (!XGetWindowAttributes(bound_dpy, bound_win, &attr) ||
	    (int)XVisualIDFromVisual(attr.visual) != probed_visid)
	{
		glz_log("bind: window is on visual %#x, not the %#x the probe asked for;"
		        " software path",
		        (unsigned)(attr.visual ? XVisualIDFromVisual(attr.visual) : 0),
		        (unsigned)probed_visid);
		return SDL_FALSE;
	}

	/* The config has to belong to the connection the window lives on, so this
	   is a second GLXgetconfig rather than one carried over from the probe. */
	glz_log("bind: re-running GLXgetconfig on SDL's connection");
	cfg = get_config(bound_dpy, DefaultScreen(bound_dpy), &visid, &cmapid);
	if (cfg == NULL || visid != probed_visid)
	{
		glz_log("bind: GLXgetconfig now says %#x, not %#x; software path",
		        (unsigned)visid, (unsigned)probed_visid);
		return SDL_FALSE;
	}

	for (p = cfg; p->buffer != 0; ++p)
		if (p->buffer == GLX_NORMAL && p->mode == GLX_WINDOW)
			p->arg = (int)bound_win;

	glz_log("bind: calling GLXlink on window %#lx", (unsigned long)bound_win);
	if (p_GLXlink(bound_dpy, cfg) < 0)
	{
		glz_log("bind: GLXlink failed; software path");
		return SDL_FALSE;
	}

	glz_log("bind: calling GLXwinset");
	if (p_GLXwinset(bound_dpy, bound_win) < 0)
	{
		glz_log("bind: GLXwinset failed; software path");
		return SDL_FALSE;
	}

	/* Zeroed, not merely allocated: init_video() presents once immediately
	   after showing the window, before any frame has been converted, and that
	   present goes through this path. Black is the right first frame. */
	/* Everything below -- PM_STRIDE, the lrectwrite extent, the convert loop --
	   is written for the game's fixed 320x200. Guard rather than assume: if that
	   ever changes, falling back is right and drawing past the buffer is not. */
	if (vga_width != SRC_W || vga_height != SRC_H)
		return SDL_FALSE;

	staging = (Uint32 *)SDL_calloc((size_t)SRC_W * SRC_H, sizeof(Uint32));
	if (staging == NULL)
	{
		p_GLXunlink(bound_dpy, bound_win);
		return SDL_FALSE;
	}

	/* Not optional: lrectwrite output is dithered unless this is off, which
	   would turn flat game colours into stipple. */
	p_dither(DT_OFF);
	p_pixmode(PM_TTOB, 1);          /* our rows run top to bottom          */
	p_pixmode(PM_SIZE, 32);         /* packed pixels, not colour indices   */
	p_pixmode(PM_STRIDE, SRC_W);    /* 32-bit words per source row         */

	last_zoom = 0;
	palette_valid = SDL_FALSE;
	state = GLZ_READY;
	glz_log("bind: ready -- hardware replication is live");
	return SDL_TRUE;
}

/* --------------------------------------------------------- the per-frame API */

/* The entries of video_scale.c's scalers[] that are pure pixel replication.
   Everything else in that table interpolates. */
static SDL_bool is_replicating_scaler(const char *name)
{
	return (SDL_strcmp(name, "None") == 0 ||
	        SDL_strcmp(name, "2x")   == 0 ||
	        SDL_strcmp(name, "3x")   == 0 ||
	        SDL_strcmp(name, "4x")   == 0) ? SDL_TRUE : SDL_FALSE;
}

SDL_bool sgi_glzoom_active(void)
{
	int window_w = 0, window_h = 0, zoom;

	if (state != GLZ_READY || main_window == NULL || scaling_mode != SCALE_CENTER)
		return SDL_FALSE;

	/*
	 * rectzoom is integer pixel replication and nothing else, so only the
	 * scalers that mean exactly that qualify. Size is not the test -- Scale2x
	 * and hq2x are also 2x, and they interpolate, which is meaningless here
	 * (and in an indexed space is meaningless twice over).
	 *
	 * Matching on the name rather than on `scalers[scaler].scaler32 == nn_32`,
	 * which would be exact but only links when FAST_NN_SCALER=1: with the stock
	 * scaler that symbol is static inside video_scale.c and there is no global
	 * to compare against. Keeping the two knobs independent matters more than
	 * the last drop of exactness here, and these four names are fixed upstream
	 * data in a const table.
	 */
	if (!is_replicating_scaler(scalers[scaler].name))
		return SDL_FALSE;

	SDL_GetWindowSize(main_window, &window_w, &window_h);
	if (window_w != (int)scalers[scaler].width ||
	    window_h != (int)scalers[scaler].height)
		return SDL_FALSE;

	zoom = (int)scalers[scaler].width / vga_width;
	return (zoom >= 1 && zoom <= 4) ? SDL_TRUE : SDL_FALSE;
}

/*
 * Give up for the rest of the session.
 *
 * Reached when the player selects a scaler this path cannot do. SDL would then
 * want to draw into a window IRIS GL is still bound to, which is a combination
 * nobody has tested; unlinking first is cheap and removes the question. The
 * decision is deliberately one-way -- re-binding on every menu change would
 * make the failure modes depend on the order the player pressed things in.
 */
void sgi_glzoom_release(void)
{
	if (state != GLZ_READY)
		return;

	p_GLXunlink(bound_dpy, bound_win);
	state = GLZ_OFF;

	printf("gl-zoom: scaler '%s' is not integer replication -- released the"
	       " hardware path for this session\n", scalers[scaler].name);
	fflush(stdout);
}

/*
 * Palette pass: the only per-frame CPU work left, and it is 320x200 regardless
 * of zoom.
 *
 * rgb_palette[] cannot be used directly. palette.c packs it with
 * SDL_MapRGB(main_window_tex_format, ...) -- RGB888 on this target, i.e.
 * 0x00RRGGBB -- while lrectwrite with PM_SIZE 32 wants IRIS GL's own cpack()
 * order, 0xAABBGGRR, with red in the LOW byte. Confirmed on hardware by the
 * reference colour bars in the spike. So keep a second table in that order and
 * rebuild it only when the game's palette actually changes: ordinary gameplay
 * never touches it, fades rewrite it every frame, and a 1 kB memcmp is far
 * cheaper than 256 unpack/repack pairs done unconditionally.
 */
static void sync_palette(void)
{
	if (palette_valid && SDL_memcmp(cached_rgb, rgb_palette, sizeof cached_rgb) == 0)
		return;

	SDL_memcpy(cached_rgb, rgb_palette, sizeof cached_rgb);
	palette_valid = SDL_TRUE;

	for (int i = 0; i < 256; ++i)
	{
		Uint8 r, g, b;

		SDL_GetRGB(rgb_palette[i], main_window_tex_format, &r, &g, &b);
		cpack_palette[i] = ((Uint32)0xff << 24) | ((Uint32)b << 16) |
		                   ((Uint32)g << 8) | (Uint32)r;
	}
}

void sgi_glzoom_convert(SDL_Surface *src_surface)
{
	const Uint8 *src = src_surface->pixels;
	const int src_pitch = src_surface->pitch;
	Uint32 *dst = staging;

	sync_palette();

	for (int y = SRC_H; y > 0; --y)
	{
		const Uint8 *s = src;

		for (int x = SRC_W; x > 0; --x)
			*dst++ = cpack_palette[*s++];

		src += src_pitch;
	}
}

void sgi_glzoom_present(void)
{
	const int zoom = (int)scalers[scaler].width / vga_width;

	if (zoom != last_zoom)
	{
		p_rectzoom((float)zoom, (float)zoom);
		last_zoom = zoom;
	}

	/* x1,y1 is the lower-left of the filled region and the zoom fills past
	   x2/y2, so what is named here is the SOURCE extent, not the destination. */
	p_lrectwrite(0, 0, SRC_W - 1, SRC_H - 1, (const unsigned long *)staging);

	/* Drain the pipe before the next frame overwrites the staging buffer. */
	p_finish();
}
