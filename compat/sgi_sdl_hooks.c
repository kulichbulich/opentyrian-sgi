/*
 * SGI/IRIX port add-ons that wrap SDL video calls, hooked in by the macros at
 * the bottom of compat/sgi_compat.h so that opentyrian2000-master/src stays
 * untouched:
 *
 *   sgi_show_window_verbose()   - reports the detected graphics mode. Wraps the
 *                                 game's single SDL_ShowWindow() call, at the
 *                                 end of init_video() once window + renderer +
 *                                 texture + scaler all exist.
 *   sgi_alloc_native_format()   - make the render texture use the window's own
 *   sgi_create_native_texture()   pixel format instead of hardcoded RGB888.
 *
 * This translation unit is deliberately compiled WITHOUT the -include of
 * sgi_compat.h (see the Makefile), so the SDL functions called here are the
 * real ones, not the macros.
 */
#include "SDL.h"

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
static double format_colors(Uint32 format)
{
	int bpp;
	Uint32 rmask, gmask, bmask, amask;

	if (!SDL_PixelFormatEnumToMasks(format, &bpp, &rmask, &gmask, &bmask, &amask))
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

void sgi_show_window_verbose(SDL_Window *window)
{
	const int display = SDL_GetWindowDisplayIndex(window);

	/* Bind the hardware zoom path before anything is reported, so the verdict
	   below names the rung actually in use. This is the right moment for it:
	   init_video() calls SDL_ShowWindow exactly once, at the very end, when the
	   window, renderer, texture and scaler all exist.

	   The result is deliberately discarded -- failure is not an error, it is
	   the next rung down -- and cast to void so that the GL_ZOOM=0 build, where
	   this is a macro expanding to a constant, does not warn. */
	(void)sgi_glzoom_bind(window);

	SDL_DisplayMode mode;
	if (display >= 0 && SDL_GetCurrentDisplayMode(display, &mode) == 0)
	{
		sgi_report("video: display %d: %dx%d @ %d Hz, %s, %.0f colors\n",
		        display, mode.w, mode.h, mode.refresh_rate,
		        SDL_GetPixelFormatName(mode.format), format_colors(mode.format));
	}
	else
	{
		sgi_report("video: display mode unavailable: %s\n", SDL_GetError());
	}

	const Uint32 wformat = SDL_GetWindowPixelFormat(window);
	int wbpp;
	Uint32 rmask = 0, gmask = 0, bmask = 0, amask = 0;
	SDL_PixelFormatEnumToMasks(wformat, &wbpp, &rmask, &gmask, &bmask, &amask);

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
	if (target != NULL && target->format != NULL)
	{
		const char *verdict;

		/* In direct mode the texture is never drawn from: the scaler writes
		   straight into the window surface and SDL_RenderCopy is a no-op.
		   Reporting the formats as a MISMATCH would be alarming and wrong --
		   there is nothing left to convert. The texture still exists only so
		   the scaler can read its dimensions via SDL_QueryTexture.

		   Worth distinguishing the two on the line, because which one you get
		   is decided by the X server and is the single biggest thing to check
		   when the frame rate is not what was expected. */
		if (sgi_glzoom_active())
			verdict = "gl-zoom, hardware replication, texture unused";
		else if (sgi_palette_direct_active())
			verdict = "direct 8-bit, texture unused, no RenderCopy";
		else if (sgi_direct_surface_active())
			verdict = "direct 32-bit, texture unused, no RenderCopy";
		else
			verdict = (main_window_tex_format != NULL
			           && main_window_tex_format->format == target->format->format)
			              ? "match, present is a row copy"
			              : "MISMATCH, SDL converts every pixel";

		sgi_report("video: window surface %s, texture %s -- %s\n",
		        SDL_GetPixelFormatName(target->format->format),
		        main_window_tex_format != NULL
		            ? SDL_GetPixelFormatName(main_window_tex_format->format)
		            : "?",
		        verdict);
	}

	SDL_Renderer *renderer = SDL_GetRenderer(window);
	if (renderer != NULL)
	{
		SDL_RendererInfo info;
		int ow = 0, oh = 0;
		SDL_GetRendererOutputSize(renderer, &ow, &oh);

		if (SDL_GetRendererInfo(renderer, &info) == 0)
		{
			sgi_report("video: renderer '%s'%s%s, output %dx%d\n",
			        info.name,
			        (info.flags & SDL_RENDERER_ACCELERATED) ? ", accelerated" : ", software",
			        (info.flags & SDL_RENDERER_PRESENTVSYNC) ? ", vsync" : "",
			        ow, oh);
		}
	}

	sgi_report("video: %dx%d -> scaler '%s' (%dx%d), scaling mode '%s', %s\n",
	        vga_width, vga_height,
	        scalers[scaler].name, scalers[scaler].width, scalers[scaler].height,
	        scaling_mode_names[scaling_mode],
	        fullscreen_display == -1 ? "windowed" : "fullscreen");

	SDL_ShowWindow(window);
}

/*
 * video.c's init_texture() hardcodes SDL_PIXELFORMAT_RGB888 (`int bpp = 32; //
 * TODOSDL2`). IRIX's 24-bit X visual is BGR888, so every SDL_RenderCopy() had to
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
 * main_window_tex_format->BitsPerPixel.
 */
static Uint32 native_texture_format(Uint32 fallback)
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

	if (target == NULL || target->format == NULL)
		return fallback;

	const Uint32 format = target->format->format;

	/* Test bytes, not bits. SDL_BITSPERPIXEL() reads the "bits" field of the
	   format enum, which for the packed formats without an alpha channel is 24 --
	   SDL_BITSPERPIXEL(SDL_PIXELFORMAT_BGR888) == 24 even though
	   SDL_AllocFormat(SDL_PIXELFORMAT_BGR888)->BitsPerPixel == 32. Checking bits
	   here silently rejected the window's own format and fell back to the game's
	   hardcoded RGB888, i.e. exactly the mismatch this is supposed to avoid. The
	   game needs a 32-bit container either way: init_scaler() picks scaler32 from
	   main_window_tex_format->BitsPerPixel (the struct field, which is 32) and
	   nn_32 writes Uint32 per pixel. */
	if (format == SDL_PIXELFORMAT_UNKNOWN || SDL_BYTESPERPIXEL(format) != 4)
		return fallback;

	return format;
}

SDL_PixelFormat *sgi_alloc_native_format(Uint32 format)
{
	return SDL_AllocFormat(native_texture_format(format));
}

SDL_Texture *sgi_create_native_texture(SDL_Renderer *renderer, Uint32 format,
                                       int access, int w, int h)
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

	if (target == NULL || target->format == NULL)
		return NULL;

	/* The surface has to already hold what the scaler produces, or bypassing
	   SDL_RenderCopy would skip a conversion rather than just a copy.

	   INDEX8 is the indexed display: the scaler writes palette indices, and the
	   texture (which native_texture_format() kept at 32 bpp, INDEX8 being
	   unusable as a texture format) is simply never read.

	   Otherwise the surface must match the texture format exactly. On a 24-bit
	   desktop native_texture_format() has already set that to the window's own
	   format, so this normally holds -- and when it does, SDL_RenderCopy was
	   doing nothing but moving a megabyte from one buffer to another. */
	if (target->format->format != SDL_PIXELFORMAT_INDEX8 &&
	    (main_window_tex_format == NULL ||
	     main_window_tex_format->format != target->format->format))
		return NULL;

	/* The scaler writes at the surface origin, so the picture must start there
	   and cover the surface exactly -- otherwise the dst_rect that
	   SDL_RenderCopy would have honoured matters and we must not bypass it. */
	int window_w = 0, window_h = 0;
	SDL_GetWindowSize(main_window, &window_w, &window_h);

	if (window_w != (int)scalers[scaler].width ||
	    window_h != (int)scalers[scaler].height)
		return NULL;

	return target;
#endif
}

SDL_bool sgi_direct_surface_active(void)
{
	return direct_surface_target() != NULL ? SDL_TRUE : SDL_FALSE;
}

SDL_bool sgi_palette_direct_active(void)
{
	SDL_Surface *const target = direct_surface_target();

	return (target != NULL &&
	        target->format->format == SDL_PIXELFORMAT_INDEX8)
	           ? SDL_TRUE : SDL_FALSE;
}

int sgi_lock_texture(SDL_Texture *texture, const SDL_Rect *rect,
                     void **pixels, int *pitch)
{
	SDL_Surface *const target = direct_surface_target();

	if (target != NULL)
	{
		/* The surface's own pitch, not width*bpp: X11 pads scanlines, and every
		   scaler takes the pitch from here rather than assuming one. */
		*pixels = target->pixels;
		*pitch = target->pitch;
		return 0;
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
 * pixels in main_window_tex_format, which in this mode is RGB888 -- the INDEX8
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
	static SDL_bool cached_valid = SDL_FALSE;

	if (cached_valid && SDL_memcmp(cached, rgb_palette, sizeof(cached)) == 0)
		return;

	SDL_memcpy(cached, rgb_palette, sizeof(cached));
	cached_valid = SDL_TRUE;

	SDL_Color colors[256];

	for (int i = 0; i < 256; ++i)
	{
		SDL_GetRGB(rgb_palette[i], main_window_tex_format,
		           &colors[i].r, &colors[i].g, &colors[i].b);
		colors[i].a = SDL_ALPHA_OPAQUE;
	}

	SDL_SetPaletteColors(target->format->palette, colors, 0, 256);
}

int sgi_render_copy(SDL_Renderer *renderer, SDL_Texture *texture,
                    const SDL_Rect *srcrect, const SDL_Rect *dstrect)
{
	/* In gl-zoom mode nothing was written into a texture or a surface at all --
	   the staging buffer goes to the hardware in sgi_render_present(). */
	if (sgi_glzoom_active())
		return 0;

	SDL_Surface *const target = direct_surface_target();

	if (target != NULL)
	{
		/* The pixels are already in the window surface. At 32 bpp that is the
		   whole story and this call simply disappears; only an indexed surface
		   has colours left to catch up, and this is the last point before the
		   present. */
		if (target->format->format == SDL_PIXELFORMAT_INDEX8 &&
		    target->format->palette != NULL && main_window_tex_format != NULL)
			sync_surface_palette(target);

		return 0;
	}

	return SDL_RenderCopy(renderer, texture, srcrect, dstrect);
}


/*
 * Skip the per-frame full-window clear when the picture covers every pixel.
 *
 * scale_and_flip() does SDL_RenderClear() and then SDL_RenderCopy() into
 * dst_rect. In SCALE_CENTER mode dst_rect is exactly the texture size, so when
 * the window is that size too the clear fills the whole window with black
 * microseconds before the copy overwrites all of it -- one wasted
 * width*height*4 byte fill per frame (1 MB at 2x, 4 MB at 4x), which on an
 * emulated Indy is the same order as the copy itself.
 *
 * Any other case (window bigger than the picture, or a mode that letterboxes)
 * still clears, so the borders never show stale pixels. The very first call is
 * always let through: init_video() clears and presents before the game has drawn
 * anything, and skipping that would flash an uninitialised framebuffer.
 */
int sgi_render_clear(SDL_Renderer *renderer)
{
	static SDL_bool initial_clear_done = SDL_FALSE;

	if (initial_clear_done && main_window != NULL && scaling_mode == SCALE_CENTER)
	{
		int window_w = 0, window_h = 0;
		SDL_GetWindowSize(main_window, &window_w, &window_h);

		if (window_w == scalers[scaler].width && window_h == scalers[scaler].height)
			return 0;
	}

	initial_clear_done = SDL_TRUE;

	return SDL_RenderClear(renderer);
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
void sgi_render_present(SDL_Renderer *renderer)
{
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
		SDL_RenderPresent(renderer);
	}

#ifndef SGI_FPS_COUNTER
	/* Built without the counter; the wrapper still exists because gl-zoom
	   needs somewhere to present from. */
	(void)0;
}
#else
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
		return;
	}

	const Uint32 elapsed = now - interval_ticks;

	if (elapsed < (Uint32)SGI_FPS_COUNTER)
		return;

	const Uint32 total_elapsed = now - first_ticks;

	sgi_report("fps: %.1f  (avg %.1f over %lu frames)\n",
	        interval_frames * 1000.0 / elapsed,
	        total_elapsed > 0 ? total_frames * 1000.0 / total_elapsed : 0.0,
	        total_frames);

	interval_ticks = now;
	interval_frames = 0;
}
#endif /* SGI_FPS_COUNTER */

/*
 * Cap the audio output rate, and report what SDL negotiated.
 *
 * loudness.c asks for 44100 Hz; opl.c's OPL2 emulator then synthesises every one
 * of those samples in the audio callback, which is more than the emulated Indy
 * can do in real time -- see the SGI_AUDIO_RATE comment in compat/sgi_compat.h
 * for the profile that showed it. SGI_AUDIO_RATE (0 = leave alone) replaces the
 * request; SDL_AUDIO_ALLOW_FREQUENCY_CHANGE is then cleared so the driver cannot
 * hand a higher rate straight back, which would put us right back where we
 * started. If the hardware insists on another rate SDL inserts its own
 * resampling stream, which is far cheaper than FM synthesis at 4x the rate.
 *
 * `samples` is left alone on purpose: at a lower rate the same buffer covers
 * proportionally more time, so the audio thread wakes up less often and has more
 * slack to stay ahead.
 */
Uint32 sgi_open_audio_device(const char *device, int iscapture,
                             const SDL_AudioSpec *desired, SDL_AudioSpec *obtained,
                             int allowed_changes)
{
	SDL_AudioSpec ask = *desired;

	if (SGI_AUDIO_RATE > 0 && !iscapture && ask.freq != SGI_AUDIO_RATE)
	{
		sgi_report("audio: capping requested rate %d -> %d Hz"
		                " (OPL synthesis cost, see compat/sgi_compat.h)\n",
		        ask.freq, (int)SGI_AUDIO_RATE);

		ask.freq = SGI_AUDIO_RATE;
		allowed_changes &= ~SDL_AUDIO_ALLOW_FREQUENCY_CHANGE;
	}

	const SDL_AudioDeviceID id =
		SDL_OpenAudioDevice(device, iscapture, &ask, obtained, allowed_changes);

	if (id == 0)
		return id;

	sgi_report("audio: driver '%s', asked %d Hz / %d samples,"
	                " got %d Hz / %d samples / %d ch, %d-bit%s\n",
	        SDL_GetCurrentAudioDriver() != NULL ? SDL_GetCurrentAudioDriver() : "?",
	        ask.freq, ask.samples,
	        obtained->freq, obtained->samples, obtained->channels,
	        (int)SDL_AUDIO_BITSIZE(obtained->format),
	        obtained->freq != ask.freq ? " (SDL resamples)" : "");

	return id;
}
