/*
 * Shared scaffolding for the hardware-zoom spike.
 *
 * The question these programs answer is the one doc/scale_accel.md §7 leaves
 * open: can the graphics hardware do the 2x/4x pixel replication that the CPU
 * currently does in nn_32, and is it actually faster on the machine in hand?
 *
 * Every program here measures the SAME baseline first -- expand 320x200x8 into
 * a zoomed 32-bit image and hand it to X, which is what the game does today --
 * so each run is self-contained and two runs can be compared without trusting
 * that the machine was in the same state.
 *
 * Deliberately no SDL. The spike must build and run even if the SDL stages are
 * broken or absent, and mixing SDL's own X11 setup in would make it unclear
 * whose window manager interaction was being measured.
 */
#ifndef ZOOM_COMMON_H
#define ZOOM_COMMON_H

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/XShm.h>

#include <sys/ipc.h>
#include <sys/shm.h>
#include <sys/time.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* The game's internal resolution; the thing being magnified. */
#define SRC_W 320
#define SRC_H 200

/* Distinct source frames, cycled during a run. Pre-generated so that pattern
   generation never lands inside a measurement, while still keeping the source
   from being one permanently cache-warm buffer -- which would flatter every
   path equally but the CPU one most. */
#define SRC_FRAMES 4

static double
now_ms(void)
{
	struct timeval tv;

	gettimeofday(&tv, NULL);
	return (double)tv.tv_sec * 1000.0 + (double)tv.tv_usec / 1000.0;
}

/* ------------------------------------------------------------------ source */

static unsigned char zoom_src[SRC_FRAMES][SRC_W * SRC_H];
static unsigned char zoom_pal_r[256], zoom_pal_g[256], zoom_pal_b[256];

/*
 * Reference indices, mapped to pure primaries and drawn as three bars across
 * the top third of every frame.
 *
 * The diagonal noise below proves throughput but says nothing about channel
 * order -- a swapped R and B looks exactly as plausible. These do: the printed
 * expectation is RED / GREEN / BLUE top to bottom, and any other answer names
 * the fault. That matters because the byte order lrectwrite wants for
 * PM_SIZE 32 is not documented anywhere we could find and is currently a guess.
 */
#define IDX_RED   1
#define IDX_GREEN 2
#define IDX_BLUE  3
#define BAR_H     18   /* per bar; three of them, so 54 of the 200 rows */

static void
zoom_make_source(void)
{
	int i, f, x, y;

	/* All three channels clearly different, so a channel swap or a missing
	   colour-index lookup is obvious on screen rather than plausible. */
	for (i = 0; i < 256; ++i)
	{
		zoom_pal_r[i] = (unsigned char)i;
		zoom_pal_g[i] = (unsigned char)((i * 3) & 0xff);
		zoom_pal_b[i] = (unsigned char)(255 - i);
	}

	zoom_pal_r[IDX_RED]   = 255; zoom_pal_g[IDX_RED]   = 0;   zoom_pal_b[IDX_RED]   = 0;
	zoom_pal_r[IDX_GREEN] = 0;   zoom_pal_g[IDX_GREEN] = 255; zoom_pal_b[IDX_GREEN] = 0;
	zoom_pal_r[IDX_BLUE]  = 0;   zoom_pal_g[IDX_BLUE]  = 0;   zoom_pal_b[IDX_BLUE]  = 255;

	/* Fine detail on purpose: a flat image would let any path that secretly
	   compresses or skips look good. The frame term makes it move. */
	for (f = 0; f < SRC_FRAMES; ++f)
		for (y = 0; y < SRC_H; ++y)
			for (x = 0; x < SRC_W; ++x)
				zoom_src[f][y * SRC_W + x] =
					(unsigned char)((x ^ y) + (x >> 3) * 7 + f * 61);

	/* Bars last, so they overwrite the noise rather than the other way round.
	   Deliberately at the TOP, which also makes a vertical flip unmistakable. */
	for (f = 0; f < SRC_FRAMES; ++f)
		for (y = 0; y < 3 * BAR_H; ++y)
		{
			const unsigned char idx = (y < BAR_H) ? IDX_RED
			                        : (y < 2 * BAR_H) ? IDX_GREEN : IDX_BLUE;

			memset(&zoom_src[f][y * SRC_W], idx, SRC_W);
		}
}

/*
 * Pack the palette the way the game keeps rgb_palette[]: one 32-bit entry, one
 * lookup per pixel.
 *
 * The first version of this spike converted through three separate byte arrays
 * and shifts, which cost about 1.8x per pixel what the baseline scaler's single
 * packed lookup does -- so every "palette pass" figure it printed was inflated
 * and the CPU-assisted modes were measured unfairly against a baseline that did
 * it the fast way. Same packing for everyone now.
 */
static void
zoom_pack_palette(unsigned int pal[256], int r_shift, int g_shift, int b_shift)
{
	int i;

	for (i = 0; i < 256; ++i)
		pal[i] = ((unsigned int)zoom_pal_r[i] << r_shift) |
		         ((unsigned int)zoom_pal_g[i] << g_shift) |
		         ((unsigned int)zoom_pal_b[i] << b_shift);
}

static void
zoom_convert(const unsigned char *src, unsigned int *dst, const unsigned int pal[256])
{
	int i;

	for (i = 0; i < SRC_W * SRC_H; ++i)
		dst[i] = pal[src[i]];
}

static void
zoom_say_expected(int zoom)
{
	printf("\nLeaving the window up for 3 s -- CHECK THE PICTURE:\n");
	printf("  * three bars across the TOP: RED, then GREEN, then BLUE\n");
	printf("  * below them a moving diagonal pattern in sharp %dx blocks\n", zoom);
	printf("  * no blur, no dithering\n");
	printf("  Wrong bar ORDER or wrong colours = wrong channel packing.\n");
	printf("  Bars at the BOTTOM = the image is flipped vertically.\n");
	fflush(stdout);
}


/*
 * Reproduce SDL's Xlib threading, on demand.
 *
 * SDL_x11video.c:158 calls XInitThreads() unconditionally while initialising
 * video -- before anything of ours runs -- and that is the one concrete
 * difference between this spike, where IRIS GL works, and the game, where
 * GLXgetconfig hangs. XInitThreads is process-global and turns on Xlib's
 * internal locking; libgl.so predates it by years.
 *
 * ZOOM_XINITTHREADS=1 puts the spike in the same state, which either reproduces
 * the hang -- confirming the cause in an isolated program instead of in the
 * game -- or clears XInitThreads and sends the search elsewhere.
 */
static void
zoom_maybe_init_threads(int argc, char **argv)
{
	/* Taken from argv as well as the environment, because `VAR=x cmd` is a
	   Bourne-shell construct and IRIX hands root a csh, where it is simply a
	   command name that does not exist. Two attempts at this measurement were
	   lost to that before the program's own "not called" line gave it away. */
	int want = (getenv("ZOOM_XINITTHREADS") != NULL);
	int i;

	for (i = 1; i < argc; ++i)
		if (strcmp(argv[i], "threads") == 0)
			want = 1;

	if (!want)
	{
		printf("  XInitThreads: NOT called (add the word 'threads' to the command line to mimic SDL)\n");
	}
	else
	{
		const int ok = XInitThreads();

		printf("  XInitThreads: called, returned %d%s\n", ok,
		       ok ? "" : "  (FAILED -- Xlib refused threading)");
		printf("                if the next step never prints, this is why\n");
	}
	fflush(stdout);
}

/* ------------------------------------------------------------------ window */

static Window
zoom_make_window(Display *dpy, int screen, Visual *vis, int depth,
                 Colormap cmap, int w, int h, const char *title)
{
	XSetWindowAttributes swa;
	Window win;

	swa.colormap = cmap;
	swa.border_pixel = 0;
	swa.background_pixel = 0;
	swa.event_mask = StructureNotifyMask | KeyPressMask;

	win = XCreateWindow(dpy, RootWindow(dpy, screen), 0, 0, w, h, 0, depth,
	                    InputOutput, vis,
	                    CWColormap | CWBorderPixel | CWBackPixel | CWEventMask,
	                    &swa);
	if (win == None)
		return None;

	XStoreName(dpy, win, title);
	XMapWindow(dpy, win);

	/* Wait for the map to complete. Drawing into an unmapped window is
	   discarded, which would turn a throughput test into a measurement of how
	   fast the server can throw pixels away. */
	for (;;)
	{
		XEvent ev;

		XNextEvent(dpy, &ev);
		if (ev.type == MapNotify && ev.xmap.window == win)
			break;
	}
	XSync(dpy, False);

	return win;
}

/* --------------------------------------------------------------- reporting */

static void
zoom_report(const char *label, int frames, double total_ms)
{
	printf("  %-34s %8.3f ms/frame   %7.1f fps\n",
	       label, total_ms / frames, frames * 1000.0 / total_ms);
	fflush(stdout);
}

static void
zoom_report_split(const char *label, int frames, double total_ms, double part_ms,
                  const char *part_label)
{
	printf("  %-34s %8.3f ms/frame   %7.1f fps   (%s %.3f ms)\n",
	       label, total_ms / frames, frames * 1000.0 / total_ms,
	       part_label, part_ms / frames);
	fflush(stdout);
}

/* ------------------------------------------------- the baseline being beaten
 *
 * What the game does today: nn_32 turns the 8-bit surface into zoomed 32-bit
 * pixels, and X puts that on screen. Both halves are timed separately, because
 * hardware zoom removes the first entirely and only reduces the second.
 *
 * Uses MIT-SHM when the server offers it, which SDL also does -- without it the
 * whole image would go through the X protocol socket and the baseline would be
 * unfairly slow.
 */
static void
zoom_run_baseline(Display *dpy, int screen, int zoom, int frames)
{
	const int w = SRC_W * zoom, h = SRC_H * zoom;
	Visual *const vis = DefaultVisual(dpy, screen);
	const int depth = DefaultDepth(dpy, screen);
	Window win;
	GC gc;
	XImage *img = NULL;
	XShmSegmentInfo shm;
	int use_shm = XShmQueryExtension(dpy);
	unsigned int pal[256];
	unsigned int *dst;
	double t0, expand_ms = 0.0, total_ms;
	int f, x, y, zx, zy;

	if (depth < 24)
	{
		printf("  baseline: default visual is depth %d, not 24/32 --\n"
		       "            skipping (this spike's baseline assumes truecolor)\n",
		       depth);
		return;
	}

	win = zoom_make_window(dpy, screen, vis, depth,
	                       DefaultColormap(dpy, screen), w, h,
	                       "zoom spike: CPU baseline");
	if (win == None)
	{
		printf("  baseline: could not create window\n");
		return;
	}
	gc = XCreateGC(dpy, win, 0, NULL);

	if (use_shm)
	{
		img = XShmCreateImage(dpy, vis, depth, ZPixmap, NULL, &shm, w, h);
		if (img != NULL)
		{
			shm.shmid = shmget(IPC_PRIVATE, (size_t)img->bytes_per_line * img->height,
			                   IPC_CREAT | 0600);
			if (shm.shmid < 0)
			{
				XDestroyImage(img);
				img = NULL;
				use_shm = 0;
			}
			else
			{
				shm.shmaddr = img->data = (char *)shmat(shm.shmid, NULL, 0);
				shm.readOnly = False;
				XShmAttach(dpy, &shm);
				XSync(dpy, False);
				/* Mark it destroyed now: the segment lives until both sides
				   detach, so a crash cannot leak it. SDL does the same. */
				shmctl(shm.shmid, IPC_RMID, NULL);
			}
		}
		else
		{
			use_shm = 0;
		}
	}

	if (img == NULL)
	{
		char *data = (char *)malloc((size_t)w * h * 4);

		img = XCreateImage(dpy, vis, depth, ZPixmap, 0, data, w, h, 32, 0);
		if (img == NULL)
		{
			printf("  baseline: could not create image\n");
			return;
		}
	}

	/* Pack in the visual's own channel order, so the baseline is not paying for
	   a channel swap the real build does not pay either. Derived from the
	   visual's masks rather than assumed: this spike has to run on both a
	   BGR888 guest and an RGB888 O2. */
	{
		int rs = 0, gs = 0, bs = 0;
		unsigned long m;

		for (m = vis->red_mask;   m && !(m & 1); m >>= 1) ++rs;
		for (m = vis->green_mask; m && !(m & 1); m >>= 1) ++gs;
		for (m = vis->blue_mask;  m && !(m & 1); m >>= 1) ++bs;
		zoom_pack_palette(pal, rs, gs, bs);
	}

	dst = (unsigned int *)img->data;

	t0 = now_ms();
	for (f = 0; f < frames; ++f)
	{
		const unsigned char *src = zoom_src[f % SRC_FRAMES];
		const double e0 = now_ms();

		for (y = 0; y < SRC_H; ++y)
		{
			unsigned int *row = dst + (size_t)(y * zoom) * w;

			for (x = 0; x < SRC_W; ++x)
			{
				const unsigned int p = pal[src[y * SRC_W + x]];

				for (zx = 0; zx < zoom; ++zx)
					row[x * zoom + zx] = p;
			}
			for (zy = 1; zy < zoom; ++zy)
				memcpy(row + (size_t)zy * w, row, (size_t)w * 4);
		}

		expand_ms += now_ms() - e0;

		if (use_shm)
			XShmPutImage(dpy, win, gc, img, 0, 0, 0, 0, w, h, False);
		else
			XPutImage(dpy, win, gc, img, 0, 0, 0, 0, w, h);

		/* Without this the loop measures how fast requests can be queued. */
		XSync(dpy, False);
	}
	total_ms = now_ms() - t0;

	zoom_report_split(use_shm ? "CPU scaler + XShmPutImage"
	                          : "CPU scaler + XPutImage (no SHM!)",
	                  frames, total_ms, expand_ms, "scaler alone");

	if (use_shm)
	{
		XShmDetach(dpy, &shm);
		shmdt(shm.shmaddr);
		img->data = NULL;
	}
	XDestroyImage(img);
	XFreeGC(dpy, gc);
	XDestroyWindow(dpy, win);
	XSync(dpy, False);
}

/* Common argv handling: [zoom] [frames]. */
static void
zoom_args(int argc, char **argv, int *zoom, int *frames)
{
	*zoom = (argc > 1) ? atoi(argv[1]) : 2;
	*frames = (argc > 2) ? atoi(argv[2]) : 300;

	if (*zoom < 1 || *zoom > 8)
		*zoom = 2;
	if (*frames < 1)
		*frames = 300;
}

#endif /* ZOOM_COMMON_H */
