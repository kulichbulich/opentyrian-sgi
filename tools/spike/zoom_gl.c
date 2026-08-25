/*
 * Spike: OpenGL as the hardware-zoom route, the alternative to IRIS GL.
 *
 * doc/scale_accel.md is written for an Indy, whose Newport hardware has no
 * usable OpenGL fast path -- so it reaches for IRIS GL. On an O2 that reasoning
 * does not carry: the graphics are a different architecture entirely, OpenGL is
 * the native API rather than a compatibility layer, and libGLcore.so exports
 * everything needed. This measures the three plausible ways.
 *
 *   rgba  glPixelZoom + glDrawPixels(GL_RGBA). CPU expands 8-bit indices to
 *         32-bit at 320x200; hardware does the replication.
 *   ci    glDrawPixels(GL_COLOR_INDEX) with GL_MAP_COLOR and a pixel map, so the
 *         driver does the palette lookup AND the zoom and the CPU hands over the
 *         game's own 8-bit surface untouched. Best case by far -- if it is not
 *         secretly a software path, which is exactly what this measures.
 *   tex   glTexImage2D + a textured quad. The route a modern port would take,
 *         and the one most likely to be genuinely accelerated. Costs a 256x256
 *         texture upload per frame instead of a 320x200 pixel rectangle.
 *
 * Note that "hardware" is a hope, not a claim: every one of these is allowed to
 * fall back to the driver's software path, and on pixel-transfer operations
 * that is common. The timings are the point.
 *
 * usage: zoom_gl [zoom] [frames] [rgba|ci|tex|all]
 */
#include "zoom_common.h"

#include <GL/gl.h>
#include <GL/glx.h>

static unsigned int rgba_buf[SRC_W * SRC_H];

/* Nearest power of two at or above 320x200, since this predates
   GL_ARB_texture_non_power_of_two by about a decade. */
#define TEX_W 512
#define TEX_H 256
static unsigned int tex_buf[TEX_W * TEX_H];

/*
 * GL_RGBA + GL_UNSIGNED_BYTE is byte order R,G,B,A in memory, which on a
 * big-endian machine is this packing. Built once into a 32-bit table so the
 * per-frame pass is a single lookup per pixel, matching both the game's
 * rgb_palette[] and the baseline this is measured against -- the first version
 * of this spike did three byte lookups and shifts per pixel and reported an
 * inflated "palette pass" as a result.
 */
static unsigned int rgba_pal[256];

static void
build_rgba_palette(void)
{
	int i;

	zoom_pack_palette(rgba_pal, 24, 16, 8);
	for (i = 0; i < 256; ++i)
		rgba_pal[i] |= 0xffu;   /* opaque alpha in the low byte */
}

static void
convert_rgba(const unsigned char *src)
{
	zoom_convert(src, rgba_buf, rgba_pal);
}

int
main(int argc, char **argv)
{
	static int attrs[] = {
		GLX_RGBA,
		GLX_RED_SIZE, 5, GLX_GREEN_SIZE, 5, GLX_BLUE_SIZE, 5,
		None
	};
	Display *dpy;
	int screen, zoom, frames;
	const char *mode = (argc > 3) ? argv[3] : "all";
	const int do_rgba = (strcmp(mode, "all") == 0 || strcmp(mode, "rgba") == 0);
	const int do_ci   = (strcmp(mode, "all") == 0 || strcmp(mode, "ci")   == 0);
	const int do_tex  = (strcmp(mode, "all") == 0 || strcmp(mode, "tex")  == 0);
	XVisualInfo *vi;
	GLXContext ctx;
	Window win;
	Colormap cmap;
	double t0, conv_ms, total_ms;
	int f, i, w, h;
	GLfloat map_r[256], map_g[256], map_b[256], map_a[256];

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

	printf("zoom spike: OpenGL glPixelZoom / glDrawPixels / texture\n");
	printf("  display     %dx%d depth %d, %d frames, zoom %dx (%dx%d window)\n\n",
	       DisplayWidth(dpy, screen), DisplayHeight(dpy, screen),
	       DefaultDepth(dpy, screen), frames, zoom, w, h);
	fflush(stdout);

	zoom_make_source();
	build_rgba_palette();

	printf("baseline (what the game does today):\n");
	zoom_run_baseline(dpy, screen, zoom, frames);
	printf("\n");

	vi = glXChooseVisual(dpy, screen, attrs);
	if (vi == NULL)
	{
		printf("glXChooseVisual found no RGBA visual -- no OpenGL route here\n");
		return 2;
	}
	ctx = glXCreateContext(dpy, vi, NULL, True /* direct */);
	if (ctx == NULL)
	{
		printf("glXCreateContext failed\n");
		return 2;
	}

	cmap = XCreateColormap(dpy, RootWindow(dpy, screen), vi->visual, AllocNone);
	win = zoom_make_window(dpy, screen, vi->visual, vi->depth, cmap, w, h,
	                       "zoom spike: OpenGL");
	if (win == None || !glXMakeCurrent(dpy, win, ctx))
	{
		printf("could not make the GL context current on the window\n");
		return 2;
	}

	printf("OpenGL: %s / %s\n", (const char *)glGetString(GL_RENDERER),
	       (const char *)glGetString(GL_VERSION));
	printf("  direct rendering: %s   visual %#lx depth %d\n\n",
	       glXIsDirect(dpy, ctx) ? "YES" : "no (going through the server!)",
	       (unsigned long)vi->visualid, vi->depth);
	fflush(stdout);

	/* Pixel-for-pixel projection, origin top-left, so glPixelZoom's negative Y
	   lands the image the same way up as every other path here. */
	glViewport(0, 0, w, h);
	glMatrixMode(GL_PROJECTION);
	glLoadIdentity();
	glOrtho(0.0, (GLdouble)w, 0.0, (GLdouble)h, -1.0, 1.0);
	glMatrixMode(GL_MODELVIEW);
	glLoadIdentity();
	glDisable(GL_DITHER);

	if (do_rgba)
	{
		glPixelZoom((GLfloat)zoom, -(GLfloat)zoom);
		conv_ms = 0.0;

		t0 = now_ms();
		for (f = 0; f < frames; ++f)
		{
			const double c0 = now_ms();

			convert_rgba(zoom_src[f % SRC_FRAMES]);
			conv_ms += now_ms() - c0;

			glRasterPos2i(0, h);
			glDrawPixels(SRC_W, SRC_H, GL_RGBA, GL_UNSIGNED_BYTE, rgba_buf);
			glFinish();
		}
		total_ms = now_ms() - t0;
		zoom_report_split("glPixelZoom + glDrawPixels RGBA", frames, total_ms,
		                  conv_ms, "palette pass");
	}

	if (do_ci)
	{
		for (i = 0; i < 256; ++i)
		{
			map_r[i] = zoom_pal_r[i] / 255.0f;
			map_g[i] = zoom_pal_g[i] / 255.0f;
			map_b[i] = zoom_pal_b[i] / 255.0f;
			map_a[i] = 1.0f;
		}
		glPixelMapfv(GL_PIXEL_MAP_I_TO_R, 256, map_r);
		glPixelMapfv(GL_PIXEL_MAP_I_TO_G, 256, map_g);
		glPixelMapfv(GL_PIXEL_MAP_I_TO_B, 256, map_b);
		glPixelMapfv(GL_PIXEL_MAP_I_TO_A, 256, map_a);
		glPixelTransferi(GL_MAP_COLOR, GL_TRUE);
		glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
		glPixelZoom((GLfloat)zoom, -(GLfloat)zoom);

		t0 = now_ms();
		for (f = 0; f < frames; ++f)
		{
			glRasterPos2i(0, h);
			glDrawPixels(SRC_W, SRC_H, GL_COLOR_INDEX, GL_UNSIGNED_BYTE,
			             zoom_src[f % SRC_FRAMES]);
			glFinish();
		}
		total_ms = now_ms() - t0;
		zoom_report("glDrawPixels GL_COLOR_INDEX (no CPU)", frames, total_ms);

		glPixelTransferi(GL_MAP_COLOR, GL_FALSE);
	}

	if (do_tex)
	{
		GLuint tex = 0;

		glGenTextures(1, &tex);
		glBindTexture(GL_TEXTURE_2D, tex);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, TEX_W, TEX_H, 0,
		             GL_RGBA, GL_UNSIGNED_BYTE, tex_buf);
		glEnable(GL_TEXTURE_2D);
		glPixelStorei(GL_UNPACK_ROW_LENGTH, SRC_W);
		conv_ms = 0.0;

		t0 = now_ms();
		for (f = 0; f < frames; ++f)
		{
			const double c0 = now_ms();

			convert_rgba(zoom_src[f % SRC_FRAMES]);
			conv_ms += now_ms() - c0;

			/* Sub-image upload: only the 320x200 actually used, not the whole
			   padded texture. */
			glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, SRC_W, SRC_H,
			                GL_RGBA, GL_UNSIGNED_BYTE, rgba_buf);

			glBegin(GL_QUADS);
			glTexCoord2f(0.0f, 0.0f);                                glVertex2i(0, h);
			glTexCoord2f((GLfloat)SRC_W / TEX_W, 0.0f);              glVertex2i(w, h);
			glTexCoord2f((GLfloat)SRC_W / TEX_W, (GLfloat)SRC_H / TEX_H); glVertex2i(w, 0);
			glTexCoord2f(0.0f, (GLfloat)SRC_H / TEX_H);              glVertex2i(0, 0);
			glEnd();
			glFinish();
		}
		total_ms = now_ms() - t0;
		zoom_report_split("glTexSubImage2D + textured quad", frames, total_ms,
		                  conv_ms, "palette pass");

		glDisable(GL_TEXTURE_2D);
	}

	zoom_say_expected(zoom);
	sleep(3);

	glXMakeCurrent(dpy, None, NULL);
	glXDestroyContext(dpy, ctx);
	return 0;
}
