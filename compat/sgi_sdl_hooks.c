/*
 * SGI/IRIX port add-ons that wrap SDL video calls, hooked in by the macros at
 * the bottom of compat/sgi_compat.h so that opentyrian2000-master/src stays
 * untouched:
 *
 *   sgi_show_window_verbose()   - reports the detected graphics mode. Wraps the
 *                                 game's single SDL_ShowWindow() call, at the
 *                                 end of init_video() once window + renderer +
 *                                 texture + scaler all exist.
 *   sgi_native_format_details() - make the render texture use the window's own
 *   sgi_create_native_texture()   pixel format instead of hardcoded XRGB8888.
 *
 * This translation unit is deliberately compiled WITHOUT the -include of
 * sgi_compat.h (see the Makefile), so the SDL functions called here are the
 * real ones, not the macros.
 */
#include <SDL3/SDL.h>

#include <X11/Xlib.h>

#include "palette.h"
#include "video.h"
#include "video_scale.h"

#include "sgi_hooks.h"

#include <stdio.h>

/*
 * Every diagnostic in this file goes to stdout, not stderr, so that
 *
 *     ./opentyrian2000.bin > dump.log
 *
 * captures it. On this target that matters more than usual: the interesting
 * lines (the negotiated graphics mode, the audio spec, the running frame rate)
 * are the ones that have to be read back from a machine you are not sitting at,
 * and an IRIX console has no scrollback worth the name.
 *
 * The flush is not optional. stdout is fully buffered when it is a file rather
 * than a terminal, so without it the fps lines would arrive in 4 kB batches --
 * and a run that is killed rather than quit, which is how a wedged guest
 * usually ends, would leave an empty log. Per-line flushing costs nothing here:
 * the startup lines are a handful, and the counter writes once every
 * SGI_FPS_COUNTER milliseconds.
 */
#define sgi_report(...) do { printf(__VA_ARGS__); fflush(stdout); } while (0)

/* Bits actually used by a channel mask, e.g. 0x00ff0000 -> 8. */
static int mask_bits(Uint32 mask)
{
	int bits = 0;

	while (mask != 0)
	{
		bits += mask & 1;
		mask >>= 1;
	}

	return bits;
}

/* Displayable colour count for a pixel format: 2^(indexed ? bpp : R+G+B bits). */
static double format_colors(SDL_PixelFormat format)
{
	int bpp;
	Uint32 rmask, gmask, bmask, amask;

	if (!SDL_GetMasksForPixelFormat(format, &bpp, &rmask, &gmask, &bmask, &amask))
		return 0.0;

	const int bits = SDL_ISPIXELFORMAT_INDEXED(format)
		? bpp
		: mask_bits(rmask) + mask_bits(gmask) + mask_bits(bmask);

	/* 2^24 overflows nothing here, but keep it in a double so the printf below
	   needs no 64-bit format specifier -- IRIX's printf has no %llu. */
	double colors = 1.0;
	for (int i = 0; i < bits; ++i)
		colors *= 2.0;

	return colors;
}

bool sgi_show_window_verbose(SDL_Window *window)
{
	const SDL_DisplayID display = SDL_GetDisplayForWindow(window);

	/* Bind the hardware zoom path before anything is reported, so the verdict
	   below names the rung actually in use. This is the right moment for it:
	   init_video() calls SDL_ShowWindow exactly once, at the very end, when the
	   window, renderer, texture and scaler all exist.

	   The result is deliberately discarded -- failure is not an error, it is
	   the next rung down -- and cast to void so that the GL_ZOOM=0 build, where
	   this is a macro expanding to a constant, does not warn. */
	(void)sgi_glzoom_bind(window);

	const SDL_DisplayMode *const mode = SDL_GetCurrentDisplayMode(display);
	if (mode != NULL)
	{
		sgi_report("video: display %d: %dx%d @ %.0f Hz, %s, %.0f colors\n",
		        (int)display, mode->w, mode->h, mode->refresh_rate,
		        SDL_GetPixelFormatName(mode->format), format_colors(mode->format));
	}
	else
	{
		sgi_report("video: display mode unavailable: %s\n", SDL_GetError());
	}

	const SDL_PixelFormat wformat = SDL_GetWindowPixelFormat(window);
	int wbpp;
	Uint32 rmask = 0, gmask = 0, bmask = 0, amask = 0;
	SDL_GetMasksForPixelFormat(wformat, &wbpp, &rmask, &gmask, &bmask, &amask);

	int ww = 0, wh = 0;
	SDL_GetWindowSize(window, &ww, &wh);

	sgi_report("video: window %dx%d, %s: %d bpp, %.0f colors"
	                " (R=%#010x G=%#010x B=%#010x)\n",
	        ww, wh, SDL_GetPixelFormatName(wformat), wbpp, format_colors(wformat),
	        (unsigned int)rmask, (unsigned int)gmask, (unsigned int)bmask);

	/* The two formats that must agree for the present to be a row copy rather
	   than a per-pixel channel shuffle: what the software renderer blits into
	   (the window surface) and what the scaler writes (the texture, via
	   main_window_tex_format). Printed separately because they come from
	   different places in SDL and can disagree -- see native_texture_format(). */
	SDL_Surface *const target = SDL_GetWindowSurface(window);
	if (target != NULL)
	{
		const char *verdict;

		/* In direct mode the texture is never drawn from: the scaler writes
		   straight into the window surface and SDL_RenderTexture is a no-op.
		   Reporting the formats as a MISMATCH would be alarming and wrong --
		   there is nothing left to convert. The texture still exists only so
		   the scaler can read its dimensions.

		   Worth distinguishing the two on the line, because which one you get
		   is decided by the X server and is the single biggest thing to check
		   when the frame rate is not what was expected. */
		if (sgi_glzoom_active())
			verdict = "gl-zoom, hardware replication, texture unused";
		else if (sgi_palette_direct_active())
			verdict = "direct 8-bit, texture unused, no RenderTexture";
		else if (sgi_direct_surface_active())
			verdict = "direct 32-bit, texture unused, no RenderTexture";
		else
			verdict = (main_window_tex_format != NULL
			           && main_window_tex_format->format == target->format)
			              ? "match, present is a row copy"
			              : "MISMATCH, SDL converts every pixel";

		sgi_report("video: window surface %s, texture %s -- %s\n",
		        SDL_GetPixelFormatName(target->format),
		        main_window_tex_format != NULL
		            ? SDL_GetPixelFormatName(main_window_tex_format->format)
		            : "?",
		        verdict);
	}

	SDL_Renderer *renderer = SDL_GetRenderer(window);
	if (renderer != NULL)
	{
		int ow = 0, oh = 0;
		SDL_GetRenderOutputSize(renderer, &ow, &oh);

		sgi_report("video: renderer '%s', output %dx%d\n",
		        SDL_GetRendererName(renderer), ow, oh);
	}

	sgi_report("video: %dx%d -> scaler '%s' (%dx%d), scaling mode '%s', %s\n",
	        vga_width, vga_height,
	        scalers[scaler].name, scalers[scaler].width, scalers[scaler].height,
	        scaling_mode_names[scaling_mode],
	        fullscreen_display == -1 ? "windowed" : "fullscreen");

	return SDL_ShowWindow(window);
}

/*
 * video.c's init_texture() hardcodes SDL_PIXELFORMAT_XRGB8888 (`int bpp = 32; //
 * TODOSDL2`). IRIX's 24-bit X visual is XBGR8888, so every SDL_RenderTexture() had to
 * swap channels per pixel on the way to the window surface instead of copying
 * rows. Handing both init_texture() calls the window's own format removes that:
 * SDL then blits same-format to same-format.
 *
 * Colours stay correct because palette.c derives rgb_palette[] with
 * SDL_MapRGB(main_window_tex_format, ...), so the scaler writes whatever byte
 * order this returns. The other consumers are format-agnostic too: yuv_palette[]
 * comes from rgb_to_yuv() on the raw components, scale2x/3x only compare and copy
 * whole pixels, and hqNx's interpolation masks (0x00FF00 / 0xFF00FF) treat the
 * two outer channels identically, so swapping R and B does not change its
 * arithmetic.
 *
 * Falls back to the game's choice unless the window really is 32 bpp -- video.c
 * only knows how to drive 32- and 16-bit scalers, and picks between them from
 * main_window_tex_format->bits_per_pixel.
 */
static SDL_PixelFormat native_texture_format(SDL_PixelFormat fallback)
{
	if (main_window == NULL)
		return fallback;

	/* It must be the *window surface's* format, not SDL_GetWindowPixelFormat():
	   that one returns display->current_mode.format (SDL_video.c), derived from
	   the screen's default visual, whereas the software renderer blits into the
	   window framebuffer surface, whose format X11_CreateWindowFramebuffer
	   derives from the window's own visual. On this target the two disagree, and
	   using the display-mode format left SDL doing a channel-swapping blit
	   (Blit_3or4_to_3or4__inversed_rgb, 20% of the game's instructions in an
	   in-guest profile) -- the exact cost this hook exists to remove.

	   The surface already exists by the time init_texture() runs: init_renderer()
	   goes first and the software renderer is built on SDL_GetWindowSurface(). */
	SDL_Surface *const target = SDL_GetWindowSurface(main_window);

	if (target == NULL)
		return fallback;

	const SDL_PixelFormat format = target->format;

	/* Test bytes, not bits. SDL_BITSPERPIXEL() reads the "bits" field of the
	   format enum, which for the packed formats without an alpha channel is 24 --
	   SDL_BITSPERPIXEL(SDL_PIXELFORMAT_XBGR8888) == 24 even though
	   SDL_GetPixelFormatDetails(SDL_PIXELFORMAT_XBGR8888)->bits_per_pixel == 32. Checking bits
	   here silently rejected the window's own format and fell back to the game's
	   hardcoded XRGB8888, i.e. exactly the mismatch this is supposed to avoid. The
	   game needs a 32-bit container either way: init_scaler() picks scaler32 from
	   main_window_tex_format->bits_per_pixel (the struct field, which is 32) and
	   nn_32 writes Uint32 per pixel. */
	if (format == SDL_PIXELFORMAT_UNKNOWN || SDL_BYTESPERPIXEL(format) != 4)
		return fallback;

	return format;
}

const SDL_PixelFormatDetails *sgi_native_format_details(SDL_PixelFormat format)
{
	/* init_texture()'s first SDL call, and so the last moment before the window
	   surface is looked at: a mode change replaces that surface. */
	sgi_modeswitch_scaler_changed(main_window);

	return SDL_GetPixelFormatDetails(native_texture_format(format));
}

SDL_Texture *sgi_create_native_texture(SDL_Renderer *renderer, SDL_PixelFormat format,
                                       SDL_TextureAccess access, int w, int h)
{
	return SDL_CreateTexture(renderer, native_texture_format(format), access, w, h);
}

/*
 * 8-bit palette output. See the comment in compat/sgi_compat.h for why this
 * exists and what it saves, and compat/sgi_hooks.h for the runtime condition.
 */

/*
 * The one place the decision is made. Returns the window surface when the
 * scaler may write into it directly, NULL when the texture path has to stand.
 * See compat/sgi_hooks.h for what each condition is protecting against.
 *
 * Where the picture goes is sgi_visible_picture()'s business, below.
 */
static SDL_Surface *direct_surface_target(void)
{
#ifndef SGI_SKIP_REDUNDANT_CLEAR
	/* scale_and_flip() clears *after* running the scaler, so without the hook
	   that skips it there is nothing to write into that survives to the
	   present. Not a display property -- a build-configuration one. */
	return NULL;
#else
	if (main_window == NULL || scaling_mode != SCALE_CENTER)
		return NULL;

	SDL_Surface *const target = SDL_GetWindowSurface(main_window);

	if (target == NULL)
		return NULL;

	/* The surface has to already hold what the scaler produces, or bypassing
	   SDL_RenderTexture would skip a conversion rather than just a copy.

	   INDEX8 is the indexed display: the scaler writes palette indices, and the
	   texture (which native_texture_format() kept at 32 bpp, INDEX8 being
	   unusable as a texture format) is simply never read.

	   Otherwise the surface must match the texture format exactly. On a 24-bit
	   desktop native_texture_format() has already set that to the window's own
	   format, so this normally holds -- and when it does, SDL_RenderTexture was
	   doing nothing but moving a megabyte from one buffer to another. */
	if (target->format != SDL_PIXELFORMAT_INDEX8 &&
	    (main_window_tex_format == NULL ||
	     main_window_tex_format->format != target->format))
		return NULL;

#if !defined(SGI_FAST_NN_SCALER) || !defined(SGI_TRIM_SCALERS)
	/* The stock scalers always write the whole picture. Only nn_32() in
	   compat/sgi_video_scale.c leaves out what a smaller window cannot show. */
	int window_w = 0, window_h = 0;
	SDL_GetWindowSize(main_window, &window_w, &window_h);

	if (window_w < (int)scalers[scaler].width ||
	    window_h < (int)scalers[scaler].height)
		return NULL;
#endif

	return target;
#endif
}

static void visible_axis(int window, int pixels, int scale,
                         int *first, int *count, int *position)
{
	/* The same arithmetic calc_dst_render_rect() does for SCALE_CENTER, so the
	   picture lands where SDL_RenderTexture would have put it. */
	const int start = (window - pixels * scale) / 2;
	const int hidden = (start < 0) ? (scale - 1 - start) / scale : 0;

	*first = hidden;
	*position = start + hidden * scale;
	*count = SDL_clamp((window - *position) / scale, 0, pixels - hidden);
}

/*
 * The part of the picture that the window shows, in game pixels (src) and in
 * window pixels (dst).
 *
 * All of it, in nearly every case: a window has the scaler's size, and in
 * fullscreen it is the whole desktop with the picture in the middle. But 4Dwm
 * makes no window wider than the screen less its own frame, so 4x on a
 * 1280x1024 desktop is a 1264x800 window for a 1280x800 picture. Two game
 * pixels at either side are cut off then. Whole ones only: a window of some
 * other size keeps a black edge narrower than a game pixel.
 */
void sgi_visible_picture(SDL_Rect *src, SDL_Rect *dst)
{
	const int scale = (int)scalers[scaler].width / vga_width;
	int window_w = 0, window_h = 0;

	SDL_GetWindowSize(main_window, &window_w, &window_h);
	visible_axis(window_w, vga_width, scale, &src->x, &src->w, &dst->x);
	visible_axis(window_h, vga_height, scale, &src->y, &src->h, &dst->y);
	dst->w = src->w * scale;
	dst->h = src->h * scale;
}

bool sgi_direct_surface_active(void)
{
	return direct_surface_target() != NULL;
}

bool sgi_palette_direct_active(void)
{
	SDL_Surface *const target = direct_surface_target();

	return (target != NULL &&
	        target->format == SDL_PIXELFORMAT_INDEX8)
	          ;
}

bool sgi_lock_texture(SDL_Texture *texture, const SDL_Rect *rect,
                      void **pixels, int *pitch)
{
	SDL_Surface *const target = direct_surface_target();

	if (target != NULL)
	{
		SDL_Rect src, dst;

		sgi_visible_picture(&src, &dst);

		/* The surface's own pitch, not width*bpp: X11 pads scanlines, and every
		   scaler takes the pitch from here rather than assuming one. Offsetting
		   the base pointer is all a letterboxed picture needs -- the scaler
		   walks rows by that same pitch, so it stays inside its rectangle.
		   When the window is smaller than the picture, this is where the first
		   visible pixel goes, and nn_32() leaves out the others. */
		*pixels = (Uint8 *)target->pixels
		        + (size_t)dst.y * (size_t)target->pitch
		        + (size_t)dst.x * SDL_BYTESPERPIXEL(target->format);
		*pitch = target->pitch;
		return true;
	}

	return SDL_LockTexture(texture, rect, pixels, pitch);
}

void sgi_unlock_texture(SDL_Texture *texture)
{
	/* Nothing was locked in the direct case, so there is nothing to unlock. */
	if (direct_surface_target() != NULL)
		return;

	SDL_UnlockTexture(texture);
}

/*
 * Mirror the game's palette into the window surface's SDL_Palette.
 *
 * palette.c is left completely untouched. It maintains rgb_palette[] as packed
 * pixels in main_window_tex_format, which in this mode is XRGB8888 -- the INDEX8
 * window surface is not a valid texture format, so native_texture_format()
 * rejects it and falls back, and that fallback is exactly what makes
 * rgb_palette[] carry recoverable true-colour values here.
 *
 * Detecting change by comparing 1 kB is cheaper than reconstructing 256 colours,
 * and matters because fades rewrite the palette once per frame
 * (palette.c's fade_palette/fade_solid loops) while ordinary gameplay does not
 * touch it at all. SDL_SetPaletteColors bumps SDL_Palette::version, which is
 * what the X11 backend watches to decide whether to reissue XStoreColors.
 */
static void sync_surface_palette(SDL_Surface *target)
{
	static Uint32 cached[256];
	static bool cached_valid = false;

	if (cached_valid && SDL_memcmp(cached, rgb_palette, sizeof(cached)) == 0)
		return;

	SDL_memcpy(cached, rgb_palette, sizeof(cached));
	cached_valid = true;

	SDL_Color colors[256];

	for (int i = 0; i < 256; ++i)
	{
		SDL_GetRGB(rgb_palette[i], main_window_tex_format, NULL,
		           &colors[i].r, &colors[i].g, &colors[i].b);
		colors[i].a = SDL_ALPHA_OPAQUE;
	}

	SDL_SetPaletteColors(SDL_GetSurfacePalette(target), colors, 0, 256);
}

bool sgi_render_texture(SDL_Renderer *renderer, SDL_Texture *texture,
                        const SDL_FRect *srcrect, const SDL_FRect *dstrect)
{
	/* In gl-zoom mode nothing was written into a texture or a surface at all --
	   the staging buffer goes to the hardware in sgi_render_present(). */
	if (sgi_glzoom_active())
		return true;

	SDL_Surface *const target = direct_surface_target();

	if (target != NULL)
	{
		/* The pixels are already in the window surface. At 32 bpp that is the
		   whole story and this call simply disappears; only an indexed surface
		   has colours left to catch up, and this is the last point before the
		   present. */
		if (target->format == SDL_PIXELFORMAT_INDEX8 &&
		    SDL_GetSurfacePalette(target) != NULL && main_window_tex_format != NULL)
			sync_surface_palette(target);

		return true;
	}

	return SDL_RenderTexture(renderer, texture, srcrect, dstrect);
}


/*
 * Paint the letterbox borders, once per geometry change.
 *
 * The picture never covers them and never moves between frames, so repainting
 * them every frame is pure waste -- and expensive waste: fullscreen at 2x on a
 * 1280x1024 desktop leaves (1280*1024 - 640*400) * 4 = 4.2 MB of border, more
 * per frame than the picture itself. So remember what was painted and redo it
 * only when the window size or the scaler changed.
 *
 * Safe to run after the scaler has already written the frame -- which is the
 * order scale_and_flip() uses -- precisely because it touches only the four
 * rectangles around the picture.
 */
static int last_win_w = -1, last_win_h = -1, last_pic_w = -1, last_pic_h = -1;

static void repaint_borders(SDL_Surface *target)
{
	SDL_Rect src, dst;

	const int pic_w = (int)scalers[scaler].width;
	const int pic_h = (int)scalers[scaler].height;
	const int win_w = target->w;
	const int win_h = target->h;

	if (win_w == last_win_w && win_h == last_win_h &&
	    pic_w == last_pic_w && pic_h == last_pic_h)
		return;

	last_win_w = win_w;
	last_win_h = win_h;
	last_pic_w = pic_w;
	last_pic_h = pic_h;

	sgi_visible_picture(&src, &dst);

	if (win_w == dst.w && win_h == dst.h)
		return;   /* no border at all; nothing to paint, but now recorded */

	const SDL_Rect borders[4] = {
		{ 0,             0,             win_w,                 dst.y                 },  /* above */
		{ 0,             dst.y + dst.h, win_w,                 win_h - dst.y - dst.h },
		{ 0,             dst.y,         dst.x,                 dst.h                 },  /* left  */
		{ dst.x + dst.w, dst.y,         win_w - dst.x - dst.w, dst.h                 },
	};

	/* Index 0 on the indexed display, and not via SDL_MapRGB: that would search
	   the surface palette, and this runs *before* sgi_render_copy() has synced
	   it, so on the first bordered frame the search would be against whatever
	   was there. Index 0 is the game's own black -- JE_clr256() clears the
	   screen with it -- so it is right whether or not the palette has caught up.
	   At 32 bpp the question does not arise and MapRGB is exact. */
	const Uint32 black = (target->format == SDL_PIXELFORMAT_INDEX8)
	                   ? 0u : SDL_MapSurfaceRGB(target, 0, 0, 0);

	SDL_FillSurfaceRects(target, borders, 4, black);
}

/*
 * Skip the per-frame full-window clear when the picture covers every pixel.
 *
 * scale_and_flip() does SDL_RenderClear() and then SDL_RenderTexture() into
 * dst_rect. In SCALE_CENTER mode dst_rect is exactly the texture size, so when
 * the window is that size too the clear fills the whole window with black
 * microseconds before the copy overwrites all of it -- one wasted
 * width*height*4 byte fill per frame (1 MB at 2x, 4 MB at 4x), which on an
 * emulated Indy is the same order as the copy itself.
 *
 * Any other case (a mode that stretches, or a format the direct path cannot
 * write) still clears, so the borders never show stale pixels. The very first
 * call is always let through: init_video() clears and presents before the game
 * has drawn anything, and skipping that would flash an uninitialised
 * framebuffer.
 */
bool sgi_render_clear(SDL_Renderer *renderer)
{
	static bool initial_clear_done = false;

	/* gl-zoom does not present through the window surface at all, so clearing
	   it would cost a full-window fill that nothing ever reads. Its own borders
	   are painted on the framebuffer by compat/sgi_glzoom.c. */
	if (sgi_glzoom_active())
		return true;

	if (initial_clear_done)
	{
		SDL_Surface *const target = direct_surface_target();

		if (target != NULL)
		{
			repaint_borders(target);
			return true;
		}
	}

	initial_clear_done = true;

	/* Whatever this clear is about to draw -- and whatever SDL_RenderTexture draws
	   after it -- covers the whole window, so the borders remembered above are
	   no longer what is on screen. Forget them, or coming back to a geometry
	   that was letterboxed once before would keep a stretched frame in its
	   margins. Center -> Integer -> Center does exactly that. */
	last_win_w = last_win_h = last_pic_w = last_pic_h = -1;

	return SDL_RenderClear(renderer);
}

/* The X display and window behind an SDL window; false on any other driver. */
bool sgi_x11_window(SDL_Window *window, Display **display, Window *xwindow)
{
	const SDL_PropertiesID props = SDL_GetWindowProperties(window);

	*display = SDL_GetPointerProperty(props, SDL_PROP_WINDOW_X11_DISPLAY_POINTER, NULL);
	*xwindow = (Window)SDL_GetNumberProperty(props, SDL_PROP_WINDOW_X11_WINDOW_NUMBER, None);

	return *display != NULL && *xwindow != None;
}

/*
 * Say what the geometry actually is, whenever it changes.
 *
 * The one thing a log could not answer while fullscreen was a black screen:
 * whether SDL and the X server agree about how big the window is. They can
 * disagree -- that was the whole of SDL bug A7 -- and when they do, every
 * symptom is downstream of it and none of them name it. So ask both, and print
 * the answer next to the picture size, the offset and the rung in use.
 *
 * Only on change, so this costs one X round trip per fullscreen toggle, scaler
 * change or scaling-mode change, and nothing per frame. The comparison is
 * against SDL's numbers alone; the round trip happens only once they move.
 */
static void report_geometry(void)
{
	static int last_w = -1, last_h = -1, last_scaler = -1;
	static int last_mode = -1, last_fullscreen = -2;
	static int watch_frames = 0;

	int win_w = 0, win_h = 0;

	if (main_window == NULL)
		return;

	SDL_GetWindowSize(main_window, &win_w, &win_h);

	const bool changed =
		(win_w != last_w || win_h != last_h || (int)scaler != last_scaler ||
		 (int)scaling_mode != last_mode || fullscreen_display != last_fullscreen)
		   ;

	/*
	 * Keep asking for a second after anything changes, not just once.
	 *
	 * The window manager's reply to a mode change does not arrive with it. On
	 * this target 4Dwm unmapped the window some milliseconds *after* the
	 * fullscreen switch completed, so a single check right afterwards saw a
	 * perfectly good window and the game then drew into nothing. Sixty X round
	 * trips after a menu selection cost nothing; the alternative is finding out
	 * from a photograph.
	 */
	if (changed)
		watch_frames = 60;
	else if (watch_frames > 0)
		--watch_frames;
	else
		return;

	last_w = win_w;
	last_h = win_h;
	last_scaler = (int)scaler;
	last_mode = (int)scaling_mode;
	last_fullscreen = fullscreen_display;

	const int pic_w = (int)scalers[scaler].width;
	const int pic_h = (int)scalers[scaler].height;

	/* What the X server says, which is what actually gets drawn into. */
	int drawable_w = -1, drawable_h = -1, drawable_x = 0, drawable_y = 0;
	const char *mapped = "?";
	bool off_screen = false;
	Display *display;
	Window xwindow;

	if (sgi_x11_window(main_window, &display, &xwindow))
	{
		XWindowAttributes attr;

		if (XGetWindowAttributes(display, xwindow, &attr))
		{
			drawable_w = attr.width;
			drawable_h = attr.height;
			drawable_x = attr.x;
			drawable_y = attr.y;
			mapped = (attr.map_state == IsViewable) ? "viewable"
			       : (attr.map_state == IsUnviewable) ? "UNVIEWABLE"
			                                          : "UNMAPPED";
			off_screen = (attr.map_state != IsViewable);
		}
	}

	int x0 = (win_w - pic_w) / 2, y0 = (win_h - pic_h) / 2;
	const char *path;

	if (sgi_glzoom_active())
	{
		path = "gl-zoom";   /* its own line has the place */
		x0 = y0 = 0;
	}
	else if (direct_surface_target() != NULL)
		path = sgi_palette_direct_active() ? "direct 8-bit" : "direct 32-bit";
	else
		path = "texture + RenderTexture";

	/* The watch loop above runs for a second after every change; only the
	   change itself and anything that goes wrong during it are worth a line. */
	if (!changed && !off_screen)
		return;

	sgi_report("video: geometry -- SDL window %dx%d, X drawable %dx%d at (%d,%d)"
	                " %s; picture %dx%d at (%d,%d), mode '%s', %s, path '%s'%s\n",
	        win_w, win_h, drawable_w, drawable_h, drawable_x, drawable_y, mapped,
	        pic_w, pic_h, x0, y0,
	        scaling_mode_names[scaling_mode],
	        fullscreen_display == -1 ? "windowed" : "fullscreen",
	        path,
	        (drawable_w >= 0 && (drawable_w != win_w || drawable_h != win_h))
	            ? "   *** SDL AND X DISAGREE ***" : "");
}

/*
 * Frame rate counter.
 *
 * scale_and_flip() ends with SDL_RenderPresent(), so that call is the frame
 * boundary. Every SGI_FPS_COUNTER milliseconds the rate over the interval and
 * the average since the first frame go to stdout. Deliberately no on-screen
 * overlay: drawing into the game's 8-bit surface would itself cost frame time
 * and skew what is being measured.
 */
bool sgi_render_present(SDL_Renderer *renderer)
{
	bool presented = true;

	report_geometry();

	/* gl-zoom does its own present: the picture never entered SDL's texture or
	   window surface, so SDL_RenderPresent would push a stale (or blank) frame.
	   The frame counter below still runs, which is the point of keeping both
	   branches inside this one wrapper. */
	if (sgi_glzoom_active())
	{
		sgi_glzoom_present();
	}
	else
	{
		/* No-op unless gl-zoom was bound and has just stopped qualifying --
		   the player picked Scale2x, say. Doing it here rather than inside the
		   predicate keeps that from being a function with side effects, and
		   this is the one place per frame that sees the transition. */
		sgi_glzoom_release();
		presented = SDL_RenderPresent(renderer);
	}

#ifndef SGI_FPS_COUNTER
	/* Built without the counter; the wrapper still exists because gl-zoom
	   needs somewhere to present from. */
	return presented;
}
#else
	/* Compiled in, but silent unless asked for on the command line. */
	if (!sgi_fps_enabled())
		return presented;

	static Uint32 first_ticks = 0;
	static Uint32 interval_ticks = 0;
	static unsigned long interval_frames = 0;
	static unsigned long total_frames = 0;

	const Uint32 now = SDL_GetTicks();

	++interval_frames;
	++total_frames;

	if (first_ticks == 0)
	{
		first_ticks = interval_ticks = now;
		return presented;
	}

	const Uint32 elapsed = now - interval_ticks;

	if (elapsed < (Uint32)SGI_FPS_COUNTER)
		return presented;

	const Uint32 total_elapsed = now - first_ticks;

	sgi_report("fps: %.1f  (avg %.1f over %lu frames)\n",
	        interval_frames * 1000.0 / elapsed,
	        total_elapsed > 0 ? total_frames * 1000.0 / total_elapsed : 0.0,
	        total_frames);

	interval_ticks = now;
	interval_frames = 0;
	return presented;
}
#endif /* SGI_FPS_COUNTER */

/*
 * Cap the audio output rate, and report what SDL negotiated.
 *
 * loudness.c asks for 44100 Hz; opl.c's OPL2 emulator then synthesises every one
 * of those samples in the audio callback, which is more than the emulated Indy
 * can do in real time -- see the SGI_AUDIO_RATE comment in compat/sgi_compat.h
 * for the profile that showed it. SGI_AUDIO_RATE (0 = leave alone) replaces the
 * request, and the game then synthesises at that rate whatever the device does:
 * if the hardware insists on another one, SDL's audio stream resamples, which is
 * far cheaper than FM synthesis at 4x the rate.
 *
 * The size of the device's buffer in samples is left alone on purpose: at a lower
 * rate the same buffer covers proportionally more time, so the audio thread wakes
 * up less often and has more slack to stay ahead.
 */
SDL_AudioStream *sgi_open_audio_device_stream(SDL_AudioDeviceID device,
                                              const SDL_AudioSpec *spec,
                                              SDL_AudioStreamCallback callback,
                                              void *userdata)
{
	SDL_AudioSpec ask = *spec;

	if (SGI_AUDIO_RATE > 0 && ask.freq != SGI_AUDIO_RATE)
	{
		sgi_report("audio: capping requested rate %d -> %d Hz"
		                " (OPL synthesis cost, see compat/sgi_compat.h)\n",
		        ask.freq, (int)SGI_AUDIO_RATE);

		ask.freq = SGI_AUDIO_RATE;
	}

	SDL_AudioStream *const stream =
		SDL_OpenAudioDeviceStream(device, &ask, callback, userdata);

	if (stream == NULL)
		return NULL;

	SDL_AudioSpec got;
	int frames = 0;

	if (SDL_GetAudioDeviceFormat(SDL_GetAudioStreamDevice(stream), &got, &frames))
	{
		sgi_report("audio: driver '%s', asked %d Hz,"
		                " got %d Hz / %d samples / %d ch, %d-bit%s\n",
		        SDL_GetCurrentAudioDriver() != NULL ? SDL_GetCurrentAudioDriver() : "?",
		        ask.freq,
		        got.freq, frames, got.channels,
		        (int)SDL_AUDIO_BITSIZE(got.format),
		        got.freq != ask.freq ? " (SDL resamples)" : "");
	}

	return stream;
}
