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
 * SCOPE: truecolor displays, and the O2 whatever its desktop. An O2's default
 * desktop is 8-bit, but its graphics (CRM) have 24-bit visuals beside it and
 * IRIS GL takes one happily. Measured there (R10000 195 MHz, 8-bit desktop):
 *
 *      zoom   palette-direct path   this path
 *      2x         52 fps              55 fps
 *      3x         23 fps              46 fps
 *      4x         18 fps              36 fps
 *
 * Any other indexed display keeps the sgi_palette_direct_active() path, which
 * writes palette indices straight into the window surface: there is no Indy
 * here to test a change against. See compat/sgi_hooks.h.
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

/*
 * Wanted, but not worth giving up hardware zoom over. They are needed only when
 * the window is bigger than the picture -- to re-aim the drawing area after a
 * resize and to paint the letterbox borders black. Without them a fullscreen or
 * resized window would keep whatever was around the picture before, which is
 * ugly; falling all the way back to the software path over that would be worse.
 */
static void (*p_viewport)(Screencoord, Screencoord, Screencoord, Screencoord);
static void (*p_scrmask)(Screencoord, Screencoord, Screencoord, Screencoord);
static void (*p_cpack)(unsigned long);
static void (*p_clear)(void);

static SDL_bool load_gl_library(void)
{
	static const struct { const char *name; void **slot; } required[] = {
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
	static const struct { const char *name; void **slot; } optional[] = {
		{ "viewport",     (void **)&p_viewport     },
		{ "scrmask",      (void **)&p_scrmask      },
		{ "cpack",        (void **)&p_cpack        },
		{ "clear",        (void **)&p_clear        },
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

	for (unsigned i = 0; i < sizeof required / sizeof *required; ++i)
	{
		*required[i].slot = dlsym(gl_lib, required[i].name);
		if (*required[i].slot == NULL)
		{
			glz_log("libgl.so has no '%s'; not using hardware zoom", required[i].name);
			gl_lib = NULL;
			return SDL_FALSE;
		}
	}

	for (unsigned i = 0; i < sizeof optional / sizeof *optional; ++i)
	{
		*optional[i].slot = dlsym(gl_lib, optional[i].name);
		if (*optional[i].slot == NULL)
			glz_log("libgl.so has no '%s'; letterbox borders will not be"
			        " repainted", optional[i].name);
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

/* What the framebuffer is currently set up for. Any disagreement with the live
   window size or scaler means the drawing area and the zoom factor have to be
   re-established before the next lrectwrite -- see reconfigure(). */
static int cfg_win_w, cfg_win_h, cfg_zoom;
static int off_x, off_y;

/* Whose child the window was when IRIS GL was last bound to it. SDL's legacy
   fullscreen reparents the window into an override-redirect cover window, and a
   binding made before that is to a drawable in a different place on the screen
   -- see reconfigure(). */
static Window cfg_parent;

/*
 * Pixel-transfer state, re-applied after every winset.
 *
 * Whether any of this is per-drawable rather than global is not documented
 * anywhere this port could find, and the difference is invisible until a resize
 * silently drops it -- a dithered or shredded picture, with nothing in the log
 * to say why. Four calls on a geometry change cost nothing; being wrong about it
 * costs a trip to the hardware to find out.
 */
static void gl_setup_state(void)
{
	/* Not optional: lrectwrite output is dithered unless this is off, which
	   would turn flat game colours into stipple. */
	p_dither(DT_OFF);
	p_pixmode(PM_TTOB, 1);          /* our rows run top to bottom          */
	p_pixmode(PM_SIZE, 32);         /* packed pixels, not colour indices   */
	p_pixmode(PM_STRIDE, SRC_W);    /* 32-bit words per source row         */
}

/* Who the window's parent currently is, or None if the question cannot be
   answered. Used only to notice a reparent. */
static Window window_parent(void)
{
	Window root, parent, *children = NULL;
	unsigned int n = 0;

	if (!XQueryTree(bound_dpy, bound_win, &root, &parent, &children, &n))
		return None;

	if (children != NULL)
		XFree(children);

	return parent;
}

/* The graphics IRIS GL is running on, by the name its gversion() gives:
   "GL4DCRM-6.5" on an O2, "GL4DNP-6.5" on an Indy. */
static SDL_bool graphics_is_o2(void)
{
	char name[32] = "";
	long (*p_gversion)(char *) = (long (*)(char *))dlsym(gl_lib, "gversion");

	if (p_gversion != NULL)
		p_gversion(name);

	return SDL_strncmp(name, "GL4DCRM", 7) == 0 ? SDL_TRUE : SDL_FALSE;
}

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

	/* See SCOPE at the top: an indexed desktop keeps the palette-direct path,
	   except on an O2. */
	if (DefaultDepth(dpy, screen) < 24 && !graphics_is_o2())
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

	gl_setup_state();

	/* Nothing configured yet: the first present reconfigures, whatever the
	   window turns out to be. */
	cfg_win_w = cfg_win_h = cfg_zoom = 0;
	cfg_parent = window_parent();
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
	return (SDL_strcmp(name, "1x")   == 0 ||
	        SDL_strcmp(name, "None") == 0 ||   /* upstream's name for 1x */
	        SDL_strcmp(name, "2x")   == 0 ||
	        SDL_strcmp(name, "3x")   == 0 ||
	        SDL_strcmp(name, "4x")   == 0) ? SDL_TRUE : SDL_FALSE;
}

SDL_bool sgi_glzoom_active(void)
{
	int zoom;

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

	/*
	 * Deliberately NOT a test on the window size.
	 *
	 * It was, and that cost the hardware path a whole session on the O2: at the
	 * moment the game goes fullscreen SDL's idea of the window is briefly the
	 * old one, this returned false, and the caller took that for the player
	 * having chosen something incompatible and surrendered permanently. Sizes
	 * are transient and SDL's copy of them is not even reliable -- 4Dwm clamped
	 * a 1280-wide request to 1264, measured -- so geometry belongs in
	 * reconfigure(), which asks the X server and clamps the offsets.
	 *
	 * What is left here is only what the player chose, which is exactly what a
	 * one-way surrender should be keyed on.
	 */
	zoom = (int)scalers[scaler].width / vga_width;
	return (zoom >= 1 && zoom <= 4) ? SDL_TRUE : SDL_FALSE;
}

/*
 * Give up for the rest of the session.
 *
 * Reached when the picture stops being something this path can deliver -- a
 * scaler that interpolates, or a scaling mode that stretches. SDL would then
 * want to draw into a window IRIS GL is still bound to, which is a combination
 * nobody has tested; unlinking first is cheap and removes the question. The
 * decision is deliberately one-way -- re-binding on every menu change would
 * make the failure modes depend on the order the player pressed things in.
 */
void sgi_glzoom_release(void)
{
	const char *why;

	if (state != GLZ_READY)
		return;

	/* Name the actual reason. The predicate has two arms and this used to blame
	   the scaler for both, which sends anyone reading the log after a
	   scaling-mode change looking in the wrong place. Both arms are player
	   choices -- nothing transient can reach here any more, which is the point:
	   this surrender is for the rest of the session. */
	if (scaling_mode != SCALE_CENTER)
		why = "scaling mode is not 'Center'";
	else
		why = "scaler is not integer replication";

	p_GLXunlink(bound_dpy, bound_win);
	state = GLZ_OFF;

	glz_log("%s ('%s' / '%s') -- released the hardware path for this session",
	        why, scalers[scaler].name, scaling_mode_names[scaling_mode]);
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

/*
 * Re-establish everything that depends on the window's geometry or the zoom.
 *
 * Both change at run time and both used to be ignored, which is what made the
 * Scaler menu item look broken: SDL_SetWindowSize() resizes the X window under
 * a window IRIS GL is still bound to, and GL keeps drawing into the area it was
 * given when GLXlink ran. Picking 4x after 2x therefore delivered a
 * quadruple-size picture into a rectangle still the size of the old window, and
 * picking 2x after 4x left three quarters of the old frame on screen.
 *
 * The size is taken from X rather than from SDL_GetWindowSize(), because the
 * only size that can be wrong here is SDL's -- the drawable is what GL clips
 * against. One round trip per geometry change is nothing; per frame it would
 * not be, which is why the SDL size is what triggers the check.
 */
static void reconfigure(int zoom, int sdl_w, int sdl_h)
{
	XWindowAttributes attr;
	int win_w, win_h;

	/* Remember what triggered this, not what X reported: if the two ever
	   disagree, comparing against X's answer would re-trigger on every frame
	   and put a server round trip in the frame loop. */
	cfg_win_w = sdl_w;
	cfg_win_h = sdl_h;
	cfg_zoom = zoom;

	if (!XGetWindowAttributes(bound_dpy, bound_win, &attr))
		return;

	win_w = attr.width;
	win_h = attr.height;

	/*
	 * A reparent is not a resize, and GLXwinset is not enough for it.
	 *
	 * SDL's legacy fullscreen -- the path a non-EWMH window manager such as
	 * 4Dwm forces -- moves the window into an override-redirect cover window.
	 * IRIS GL was linked to that window while it was somewhere else on the
	 * screen and under a different parent, and a binding is to a drawable in a
	 * place, not to an ID. So notice the new parent and link again from
	 * scratch; anything less risks GL happily drawing where the window used to
	 * be, which looks exactly like nothing being drawn at all.
	 *
	 * Only on an actual reparent. A plain resize -- which is what the Scaler
	 * menu does -- is handled by winset, and that is measured to work; relinking
	 * there as well would put an untested step on the path that is known good.
	 */
	{
		const Window parent = window_parent();

		if (parent != cfg_parent)
		{
			GLXconfig *cfg, *p;
			int visid = 0, cmapid = 0;

			glz_log("window was reparented (%#lx -> %#lx); relinking IRIS GL",
			        (unsigned long)cfg_parent, (unsigned long)parent);
			cfg_parent = parent;

			p_GLXunlink(bound_dpy, bound_win);

			cfg = get_config(bound_dpy, DefaultScreen(bound_dpy), &visid, &cmapid);
			if (cfg == NULL)
			{
				glz_log("relink: GLXgetconfig failed; software path from here");
				state = GLZ_OFF;
				return;
			}

			for (p = cfg; p->buffer != 0; ++p)
				if (p->buffer == GLX_NORMAL && p->mode == GLX_WINDOW)
					p->arg = (int)bound_win;

			if (p_GLXlink(bound_dpy, cfg) < 0)
			{
				glz_log("relink: GLXlink failed; software path from here");
				state = GLZ_OFF;
				return;
			}
		}
	}

	/* Make the window current again and hand GL its new extent. Also re-apply
	   the pixel-transfer state, which may or may not have survived. */
	p_GLXwinset(bound_dpy, bound_win);
	gl_setup_state();

	if (p_viewport != NULL)
		p_viewport(0, (Screencoord)(win_w - 1), 0, (Screencoord)(win_h - 1));
	if (p_scrmask != NULL)
		p_scrmask(0, (Screencoord)(win_w - 1), 0, (Screencoord)(win_h - 1));

	p_rectzoom((float)zoom, (float)zoom);

	/* Centre the picture, exactly as calc_dst_render_rect() does for
	   SCALE_CENTER. GL's origin is the lower left and SDL's the upper left, but
	   the offset is the same either way because it is half the difference. */
	off_x = (win_w - SRC_W * zoom) / 2;
	off_y = (win_h - SRC_H * zoom) / 2;

	/* Only reachable if the drawable is smaller than SDL claims, which is a
	   bug somewhere else; draw from the corner rather than off-window. */
	if (off_x < 0)
		off_x = 0;
	if (off_y < 0)
		off_y = 0;

	/* Whatever was on screen before is now the wrong size or in the wrong
	   place, and lrectwrite only touches the picture, so clear once here rather
	   than paint borders every frame. cpack(0) is black in IRIS GL's own
	   channel order. */
	if (p_cpack != NULL && p_clear != NULL)
	{
		p_cpack(0);
		p_clear();
	}

	glz_log("window %dx%d (SDL says %dx%d), zoom %dx,"
	        " picture %dx%d at (%d,%d)",
	        win_w, win_h, sdl_w, sdl_h, zoom,
	        SRC_W * zoom, SRC_H * zoom, off_x, off_y);
}

void sgi_glzoom_present(void)
{
	const int zoom = (int)scalers[scaler].width / vga_width;
	int win_w = 0, win_h = 0;

	/* SDL's idea of the size is free to read and changes at the same moment the
	   real one does; the expensive, authoritative query happens only then. */
	SDL_GetWindowSize(main_window, &win_w, &win_h);

	if (zoom != cfg_zoom || win_w != cfg_win_w || win_h != cfg_win_h)
	{
		reconfigure(zoom, win_w, win_h);

		/* A relink can fail, and then there is nothing to draw through. Lose
		   this frame rather than push pixels at a dead binding; the next one
		   goes down the software ladder, which sgi_glzoom_active() now reports
		   correctly because reconfigure() cleared the state. */
		if (!sgi_glzoom_active())
			return;
	}

	/* x1,y1 is the lower-left of the filled region and the zoom fills past
	   x2/y2, so what is named here is the SOURCE extent offset to where the
	   picture goes, not the destination rectangle. */
	p_lrectwrite((Screencoord)off_x, (Screencoord)off_y,
	             (Screencoord)(off_x + SRC_W - 1), (Screencoord)(off_y + SRC_H - 1),
	             (const unsigned long *)staging);

	/* Drain the pipe before the next frame overwrites the staging buffer. */
	p_finish();
}
