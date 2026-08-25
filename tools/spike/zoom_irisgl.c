/*
 * Spike: IRIS GL rectzoom() + lrectwrite() as a replacement for nn_32.
 *
 * Answers doc/scale_accel.md §7 questions 2 and 3 -- does GLXlink bind to an X
 * window we created ourselves (SDL's is no different), and what does the
 * hardware-zoomed write actually cost.
 *
 * Two modes, and the difference between them is the whole question of how much
 * this is worth:
 *
 *   ci    pixmode(PM_SIZE, 8) -- hand over the game's 8-bit surface untouched
 *         and let the pixel pipeline do BOTH the palette lookup and the zoom.
 *         The CPU then reads 64 kB per frame and writes nothing. Needs a
 *         colour-index visual, which a 24-bit desktop may simply not offer.
 *
 *   rgb   pixmode(PM_SIZE, 32) -- the CPU still expands 8-bit indices to 32-bit
 *         pixels, but at 320x200, not at 320*zoom x 200*zoom. Hardware does only
 *         the replication. Works on a truecolor visual. Saves the replication
 *         (4x the bytes at zoom 2, 16x at zoom 4) and nothing else.
 *
 * usage: zoom_irisgl [zoom] [frames] [ci|rgb]
 */
/* zoom_common.h FIRST, and that is load-bearing: it pulls in <X11/X.h>, which
   defines X_H, which is what makes <gl/gl.h> skip its own
   `typedef unsigned short Cursor[16]`. The other order gives a hard conflict
   with Xlib's `typedef XID Cursor` -- IRIS GL predates X11 on these machines
   and gl.h still carries the collision guard for it. */
#include "zoom_common.h"

#include <gl/gl.h>
#include <gl/glws.h>

#include <dlfcn.h>

/*
 * libgl.so is loaded at run time rather than linked against, and that is a
 * workaround, not a design choice: this project's cross linker is GNU ld
 * 2.20.1 (the last binutils with IRIX support), and it SEGFAULTS on
 * libgl.so -- reproducibly, even linking an empty main(). Verified against
 * --no-keep-memory, --traditional-format, -z muldefs, --hash-style=sysv and
 * --no-add-needed; none help. Nothing can be done about it from here, since
 * newer binutils dropped the target entirely.
 *
 * dlopen sidesteps the linker completely, and has a real advantage besides: a
 * function missing on the target is a named error message rather than the
 * `rld: Fatal Error: attempted access to unresolvable symbol` abort that this
 * port has already been bitten by four times (PORTING.md Bug #11).
 *
 * gl.h is still included -- for GLXconfig, Screencoord, Colorindex and the
 * PM_ and GLX_ constants. Only the linkage is avoided.
 */
static void *gl_lib;

static GLXconfig *(*p_GLXgetconfig)(void *, long, GLXconfig *);
static long (*p_GLXlink)(void *, GLXconfig *);
static long (*p_GLXwinset)(void *, unsigned long);
static void (*p_rectzoom)(float, float);
static void (*p_lrectwrite)(Screencoord, Screencoord, Screencoord, Screencoord,
                            const unsigned long *);
static void (*p_pixmode)(long, long);
static void (*p_dither)(long);
static void (*p_mapcolor)(Colorindex, short, short, short);
static void (*p_finish)(void);

static int
load_irisgl(void)
{
	static const struct { const char *name; void **slot; } wanted[] = {
		{ "GLXgetconfig", (void **)&p_GLXgetconfig },
		{ "GLXlink",      (void **)&p_GLXlink      },
		{ "GLXwinset",    (void **)&p_GLXwinset    },
		{ "rectzoom",     (void **)&p_rectzoom     },
		{ "lrectwrite",   (void **)&p_lrectwrite   },
		{ "pixmode",      (void **)&p_pixmode      },
		{ "dither",       (void **)&p_dither       },
		{ "mapcolor",     (void **)&p_mapcolor     },
		{ "finish",       (void **)&p_finish       },
	};
	unsigned i;

	gl_lib = dlopen("libgl.so", RTLD_LAZY);
	if (gl_lib == NULL)
	{
		printf("  dlopen(libgl.so) failed: %s\n", dlerror());
		printf("  -> IRIS GL is not present on this machine at all.\n");
		return 0;
	}

	for (i = 0; i < sizeof wanted / sizeof *wanted; ++i)
	{
		*wanted[i].slot = dlsym(gl_lib, wanted[i].name);
		if (*wanted[i].slot == NULL)
		{
			printf("  libgl.so has no '%s' -- IRIS GL here is incomplete\n",
			       wanted[i].name);
			return 0;
		}
	}

	return 1;
}

/* PM_STRIDE counts 32-bit words between source rows, whatever PM_SIZE is. */
#define WORDS_PER_ROW(bytes) (((bytes) + 3) / 4)

static GLXconfig *
get_config(Display *dpy, int screen, int want_rgb, int *visid, int *cmapid)
{
	GLXconfig desired[4];
	GLXconfig *cfg, *p;
	int n = 0;

	desired[n].buffer = GLX_NORMAL;
	desired[n].mode = GLX_RGB;
	desired[n].arg = want_rgb ? 1 : 0;
	++n;

	/* Single buffered on purpose: the baseline is a single-buffered PutImage,
	   and a swapbuffers() would add a full-window copy that has nothing to do
	   with the zoom being measured. */
	desired[n].buffer = GLX_NORMAL;
	desired[n].mode = GLX_DOUBLE;
	desired[n].arg = 0;
	++n;

	desired[n].buffer = 0;
	desired[n].mode = 0;
	desired[n].arg = 0;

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

int
main(int argc, char **argv)
{
	Display *dpy;
	int screen, zoom, frames;
	const char *mode = (argc > 3) ? argv[3] : "rgb";
	const int want_rgb = (strcmp(mode, "ci") != 0);
	/*
	 * defvis: build the window from the screen's DEFAULT visual instead of the
	 * one GLXgetconfig recommends, and see whether GLXlink still binds.
	 *
	 * This is the question the first round of the spike could not answer and
	 * the one the real integration turns on. SDL picks its own visual, and we
	 * cannot hand it GLXgetconfig's choice after the fact -- only before, via
	 * SDL_VIDEO_X11_VISUALID, which needs a whole extra probe running before
	 * SDL_CreateWindow. If GLXlink is happy with an arbitrary visual of the
	 * right class, none of that machinery has to exist.
	 */
	const int defvis = (strcmp(mode, "defvis") == 0);
	GLXconfig *cfg, *p;
	int visid = 0, cmapid = 0;
	XVisualInfo tmpl, *vinfo;
	int nvis = 0;
	Window win;
	Visual *win_visual;
	int win_depth;
	Colormap win_cmap;
	unsigned int pal[256];
	double t0, conv_ms = 0.0, total_ms;
	int f, w, h;
	unsigned int *rgbbuf = NULL;

	zoom_args(argc, argv, &zoom, &frames);
	w = SRC_W * zoom;
	h = SRC_H * zoom;

	zoom_maybe_init_threads(argc, argv);

	dpy = XOpenDisplay(NULL);
	if (dpy == NULL)
	{
		fprintf(stderr, "cannot open display\n");
		return 1;
	}
	screen = DefaultScreen(dpy);

	printf("zoom spike: IRIS GL rectzoom/lrectwrite\n");
	printf("  display     %dx%d depth %d, %d frames, zoom %dx (%dx%d window)\n",
	       DisplayWidth(dpy, screen), DisplayHeight(dpy, screen),
	       DefaultDepth(dpy, screen), frames, zoom, w, h);
	printf("  mode        %s\n\n",
	       defvis ? "defvis (rgb, but on the screen's DEFAULT visual)"
	              : want_rgb ? "rgb (PM_SIZE 32, CPU does the palette)"
	                         : "ci  (PM_SIZE 8, hardware does everything)");
	fflush(stdout);

	zoom_make_source();

	printf("baseline (what the game does today):\n");
	zoom_run_baseline(dpy, screen, zoom, frames);
	printf("\n");

	printf("IRIS GL:\n");
	fflush(stdout);

	if (!load_irisgl())
		return 2;

	cfg = get_config(dpy, screen, want_rgb, &visid, &cmapid);
	if (cfg == NULL || visid == 0)
	{
		printf("  GLXgetconfig returned no %s visual -- this display cannot do it\n",
		       want_rgb ? "RGB" : "colour-index");
		return 2;
	}

	tmpl.visualid = (VisualID)visid;
	vinfo = XGetVisualInfo(dpy, VisualIDMask, &tmpl, &nvis);
	if (vinfo == NULL || nvis < 1)
	{
		printf("  visual id %#x from GLXgetconfig does not resolve\n", visid);
		return 2;
	}
	printf("  GLXgetconfig gave visual %#x, depth %d, class %d\n",
	       visid, vinfo->depth, vinfo->class);

	if (defvis)
	{
		XVisualInfo dtmpl, *dvi;
		int dn = 0;

		win_visual = DefaultVisual(dpy, screen);
		win_depth = DefaultDepth(dpy, screen);
		win_cmap = DefaultColormap(dpy, screen);

		dtmpl.visualid = XVisualIDFromVisual(win_visual);
		dvi = XGetVisualInfo(dpy, VisualIDMask, &dtmpl, &dn);
		printf("  DEFAULT visual is  %#lx, depth %d, class %d  -- %s\n",
		       (unsigned long)dtmpl.visualid, win_depth,
		       (dvi != NULL && dn > 0) ? dvi->class : -1,
		       ((int)dtmpl.visualid == visid)
		           ? "SAME as GLXgetconfig's, so this proves nothing"
		           : "DIFFERENT, which is what makes this test worth running");
		if (dvi != NULL)
			XFree(dvi);
	}
	else
	{
		win_visual = vinfo->visual;
		win_depth = vinfo->depth;
		win_cmap = (Colormap)cmapid;
	}

	win = zoom_make_window(dpy, screen, win_visual, win_depth, win_cmap, w, h,
	                       defvis ? "zoom spike: IRIS GL (default visual)"
	                              : "zoom spike: IRIS GL");
	if (win == None)
	{
		printf("  could not create a window with that visual\n");
		return 2;
	}

	/* Hand the window back to the config list before linking: GLXlink reads
	   GLX_WINDOW from it. This is the step that decides whether IRIS GL will
	   attach to a window somebody else created -- the open question. */
	for (p = cfg; p->buffer != 0; ++p)
		if (p->buffer == GLX_NORMAL && p->mode == GLX_WINDOW)
			p->arg = (int)win;

	if (p_GLXlink(dpy, cfg) < 0)
	{
		if (defvis)
		{
			printf("  *** GLXlink FAILED on the DEFAULT visual.\n");
			printf("      Not fatal to the approach, but it means the game cannot\n");
			printf("      simply bind to the window SDL made: the integration has\n");
			printf("      to probe first and force SDL_VIDEO_X11_VISUALID to %#x\n",
			       visid);
			printf("      before SDL_CreateWindow runs.\n");
		}
		else
		{
			printf("  *** GLXlink FAILED -- IRIS GL will not bind to this window.\n");
			printf("      That kills the whole approach as designed; see\n");
			printf("      doc/scale_accel.md §7 question 2.\n");
		}
		return 3;
	}
	if (p_GLXwinset(dpy, win) < 0)
	{
		printf("  *** GLXwinset FAILED after a successful GLXlink\n");
		return 3;
	}
	printf("  GLXlink + GLXwinset OK\n");
	fflush(stdout);

	/* Not optional: lrectwrite output on Indy-class hardware is dithered
	   unless this is off, which in colour-index mode corrupts the indices
	   outright rather than merely shading them. */
	p_dither(DT_OFF);
	p_pixmode(PM_TTOB, 1);   /* our source rows run top to bottom */

	if (want_rgb)
	{
		/*
		 * Channel packing. IRIS GL's own cpack() is documented as taking
		 * 0xAABBGGRR -- red in the LOW byte -- so that is the default here and
		 * it is a reasoned guess rather than a coin flip. It is still a guess:
		 * nothing in lrectwrite(3G) or pixmode(3G) states the packing for
		 * PM_SIZE 32 outright.
		 *
		 * ZOOM_PACK=rgb flips it to 0x00RRGGBB so the other order can be tried
		 * without a rebuild. The colour bars say which is right in one look.
		 */
		const char *pack = getenv("ZOOM_PACK");
		const int abgr = (pack == NULL || strcmp(pack, "abgr") == 0);

		zoom_pack_palette(pal, abgr ? 0 : 16, 8, abgr ? 16 : 0);
		printf("  packing     %s (ZOOM_PACK=%s to try the other)\n",
		       abgr ? "0xAABBGGRR, like cpack()" : "0x00RRGGBB",
		       abgr ? "rgb" : "abgr");

		p_pixmode(PM_SIZE, 32);
		p_pixmode(PM_STRIDE, WORDS_PER_ROW(SRC_W * 4));
		rgbbuf = (unsigned int *)malloc((size_t)SRC_W * SRC_H * 4);
		if (rgbbuf == NULL)
			return 4;
	}
	else
	{
		int i;

		p_pixmode(PM_SIZE, 8);
		p_pixmode(PM_STRIDE, WORDS_PER_ROW(SRC_W));
		for (i = 0; i < 256; ++i)
			p_mapcolor((Colorindex)i, zoom_pal_r[i], zoom_pal_g[i], zoom_pal_b[i]);
	}

	p_rectzoom((float)zoom, (float)zoom);

	t0 = now_ms();
	for (f = 0; f < frames; ++f)
	{
		const unsigned char *src = zoom_src[f % SRC_FRAMES];
		const unsigned long *buf;

		if (want_rgb)
		{
			const double c0 = now_ms();

			/* One packed lookup per pixel, exactly as the game's rgb_palette[]
			   is used -- see zoom_pack_palette() for why that matters. */
			zoom_convert(src, rgbbuf, pal);
			conv_ms += now_ms() - c0;
			buf = (const unsigned long *)rgbbuf;
		}
		else
		{
			buf = (const unsigned long *)src;
		}

		/* x1,y1 is the lower-left of the filled region and the zoom fills past
		   x2/y2, so the source extent -- not the destination -- is named here. */
		p_lrectwrite(0, 0, SRC_W - 1, SRC_H - 1, buf);

		/* Drain the pipe, or this measures how fast commands can be queued. */
		p_finish();
	}
	total_ms = now_ms() - t0;

	if (want_rgb)
		zoom_report_split("rectzoom + lrectwrite (32bpp)", frames, total_ms,
		                  conv_ms, "palette pass");
	else
		zoom_report("rectzoom + lrectwrite (8bpp index)", frames, total_ms);

	zoom_say_expected(zoom);
	sleep(3);

	return 0;
}
