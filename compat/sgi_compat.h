/*
 * SGI/IRIX N32 cross-build compatibility shim.
 *
 * The cross toolchain's sysroot (SGI_GCC/irix-gcc/irix-gcc65n32-cross/sysroot)
 * is missing prototypes for a handful of C99/POSIX functions that DO exist as
 * linkable symbols in libc.so/libm.so (confirmed via `nm -D`) -- their
 * headers (stdio.h, math.h) just never declare them. This header is
 * force-included (see the game Makefile's -include flag) instead of patching
 * opentyrian2000-master's sources, so that tree stays pristine.
 */
#ifndef SGI_COMPAT_H
#define SGI_COMPAT_H

#include <stdarg.h>
#include <stddef.h>

/* stdio.h: no declaration at all for either. */
extern int snprintf(char *str, size_t size, const char *format, ...);
extern int vsnprintf(char *str, size_t size, const char *format, va_list ap);

/*
 * math.h: no declaration at all for round/roundf under this build's feature-test
 * macros -- and, worse, no guarantee the target has them either.
 *
 * Both carry `#pragma optional` in the sysroot's internal/math_core.h, which is
 * how SGI marks a function that may be absent from the runtime libm of an older
 * IRIX 6.5. MIPSpro turns that into a weak reference; GCC ignores the pragma and
 * emits a strong one, so the program aborts at the first call with
 *
 *     rld: Fatal Error: attempted access to unresolvable symbol
 *          in ./opentyrian2000.bin: roundf
 *
 * That happened on a real O2 (PORTING.md Bug #11). Redirect both to our own
 * implementations in compat/sgi_libc.c, which use only floor()/ceil().
 *
 * Function-like on purpose, as with the nn_32 redirect: the game calls round and
 * roundf 58 times and never takes their address, so a macro reaches every use
 * without touching opentyrian2000-master/src. sgi_libc.c is compiled without
 * this header, so the definitions there are not rewritten into themselves.
 */
extern double sgi_round(double x);
extern float sgi_roundf(float x);
#define round(x)  sgi_round(x)
#define roundf(x) sgi_roundf(x)

/*
 * Per-user config/save directory -> the directory the game was started from.
 *
 * config.c's get_user_directory() builds that path from $XDG_CONFIG_HOME, then
 * $HOME, and only falls back to "." when neither variable is set. On this
 * target the fallback is what we want: the game is launched from its own
 * directory (TYRIAN_DIR), and $HOME/.config normally does not exist on IRIX --
 * config.c only mkdir()s the last path component, so opentyrian.cfg,
 * tyrian.cfg and tyrian.sav would silently fail to be written.
 *
 * Hiding those two variables from getenv() is enough to select the "." branch,
 * which keeps opentyrian2000-master/src pristine. stdlib.h is included first so
 * that the real getenv() is declared before the macro shadows it; getenv() is
 * used nowhere else in the game sources. Build with CONFIG_IN_CWD=0 to get the
 * stock $XDG_CONFIG_HOME/$HOME behaviour back.
 */
#ifdef SGI_CONFIG_IN_CWD

#include <stdlib.h>
#include <string.h>

static inline char *sgi_compat_getenv(const char *name)
{
	if (strcmp(name, "XDG_CONFIG_HOME") == 0 || strcmp(name, "HOME") == 0)
		return NULL;

	return getenv(name);
}

#define getenv(name) sgi_compat_getenv(name)

#endif /* SGI_CONFIG_IN_CWD */

/*
 * Startup report of the detected graphics mode (depth / colour count / scaler).
 *
 * video.c calls SDL_ShowWindow() exactly once, at the very end of init_video()
 * once window + renderer + texture + scaler are all set up -- the ideal moment
 * to dump what SDL actually picked. Rewriting that one call keeps the reporting
 * out of the vendored sources; the implementation lives in
 * compat/sgi_sdl_hooks.c, which prints and then calls the real SDL_ShowWindow.
 *
 * SDL_Window is an opaque `typedef struct SDL_Window SDL_Window`, so declaring
 * the hook with `struct SDL_Window *` is type-compatible without needing SDL's
 * headers here -- which matters, because this file is force-included *before*
 * each translation unit's own #includes. Build with VIDEO_INFO=0 to drop it.
 */
#ifdef SGI_VIDEO_INFO

struct SDL_Window;
extern void sgi_show_window_verbose(struct SDL_Window *window);

#define SDL_ShowWindow(window) sgi_show_window_verbose(window)

#endif /* SGI_VIDEO_INFO */

/*
 * --modeswitch: fullscreen in a lower video mode. Forwards untouched unless the
 * option was given. See compat/sgi_modeswitch.c.
 */
struct SDL_Window;
extern int sgi_set_window_fullscreen(struct SDL_Window *window, unsigned int flags);

#define SDL_SetWindowFullscreen(window, flags) sgi_set_window_fullscreen(window, flags)

/*
 * Hardware zoom probe, which has to run before SDL initialises video.
 *
 * Not merely before the window: before SDL loads Xlib. MEASURED, in
 * tools/spike/zoom_sdlorder.c, three runs of one program --
 *
 *   IRIS GL alone .................. GLXgetconfig returns
 *   SDL video init, then IRIS GL ... GLXgetconfig HANGS
 *   IRIS GL, then SDL, then IRIS GL. both return
 *
 * and the same program reports why:
 *
 *   libX11.so   -> fbdf6f4
 *   libX11.so.1 -> fbdf62c   DIFFERENT -- two Xlibs in this process!
 *
 * SDL dlopens "libX11.so" (SDL_VIDEO_DRIVER_X11_DYNAMIC) while the binary links
 * "libX11.so.1" through DT_NEEDED. Same file, two names, and IRIX's rld loads it
 * twice with two sets of global state. libgl.so dlopened *after* that binds its
 * Xlib calls to the second instance, is then handed a Display belonging to the
 * first, and wedges. Loading libgl first makes it bind to the linked Xlib, and
 * the third run shows it stays healthy even once SDL's copy appears.
 *
 * So the hook is SDL_InitSubSystem rather than SDL_CreateWindow: video.c:69 is
 * the call that pulls in SDL's Xlib, and the probe has to be ahead of it. It
 * also still has to be ahead of SDL_CreateWindow so that
 * SDL_VIDEO_X11_VISUALID is set in time -- one hook satisfies both.
 *
 * The wrapper forwards every other subsystem untouched and lives in
 * compat/sgi_glzoom.c. Build with GL_ZOOM=0 to drop the lot.
 */
#ifdef SGI_GL_ZOOM

extern int sgi_init_subsystem_probed(unsigned int flags);

#define SDL_InitSubSystem(flags) sgi_init_subsystem_probed(flags)

#endif /* SGI_GL_ZOOM */

/*
 * Port version banner at startup.
 *
 * opentyr.c prints its welcome banner and then calls SDL_Init(0) exactly once,
 * at line 761 -- the only SDL_Init in the whole game -- which makes it the
 * natural place to hang one more startup report, in the same style as the
 * `video:` and `audio:` lines the other hooks emit.
 *
 * The version itself comes from a header generated by the Makefile into
 * $(OBJDIR)/sgi_version.h, deliberately not from a -D: every -D in this project
 * is recorded in .build-flags, so a version there would recompile all ~50 game
 * objects on every commit. The implementation lives in compat/sgi_version.c,
 * which is the only translation unit that includes the generated header.
 *
 * The game's own OPENTYRIAN_VERSION is left alone -- it is upstream's version of
 * Tyrian, which is a different thing from the version of this port.
 *
 * Build with VERSION_BANNER=0 to drop the line and the translation unit.
 */
#ifdef SGI_VERSION_BANNER

extern int sgi_sdl_init_verbose(unsigned int flags);

#define SDL_Init(flags) sgi_sdl_init_verbose(flags)

#endif /* SGI_VERSION_BANNER */

/*
 * Render texture in the window's own pixel format instead of hardcoded RGB888.
 *
 * IRIX's 24-bit visual is BGR888, so the hardcoded format in video.c's
 * init_texture() costs a per-pixel channel swap in every SDL_RenderCopy(). Both
 * of that function's format-dependent calls are rewritten here; see
 * compat/sgi_sdl_hooks.c for why this is colour-safe. Build with
 * NATIVE_TEX_FORMAT=0 to go back to the stock behaviour.
 *
 * `unsigned int` matches SDL's Uint32 on this target (inttypes.h: uint32_t is
 * unsigned int), so these declarations stay compatible with SDL's own.
 */
#ifdef SGI_NATIVE_TEX_FORMAT

struct SDL_PixelFormat;
struct SDL_Renderer;
struct SDL_Texture;

extern struct SDL_PixelFormat *sgi_alloc_native_format(unsigned int format);
extern struct SDL_Texture *sgi_create_native_texture(struct SDL_Renderer *renderer,
                                                     unsigned int format,
                                                     int access, int w, int h);

#define SDL_AllocFormat(format) sgi_alloc_native_format(format)
#define SDL_CreateTexture(renderer, format, access, w, h) \
	sgi_create_native_texture(renderer, format, access, w, h)

#endif /* SGI_NATIVE_TEX_FORMAT */

/*
 * 8-bit palette output: scale straight into the window surface.
 *
 * **Selected automatically at runtime from the display SDL actually got** --
 * there is no build switch, and one binary serves both kinds of machine. That
 * matters because the deployment target and the test emulator disagree: a base
 * SGI Indy's default X visual is depth-8 PseudoColor, while the emulated guest
 * has been run at 24 bits. See sgi_palette_direct_active() in compat/sgi_hooks.c
 * for the exact condition; when it does not hold, every wrapper below forwards
 * to the SDL function it shadows and the stock 32-bit path runs unchanged.
 *
 * On an indexed display the stock path is doubly wasteful: it expands the game's
 * 8-bit surface into a 32-bit texture, and then SDL_RenderCopy() copies that
 * texture into the window surface, so every pixel is written to memory twice at
 * four times the width it needs. Per frame at 2x that is ~6.1 MB of traffic
 * where ~0.83 MB would do; at 4x, ~20 MB against ~3 MB. A real Indy's memory bus
 * sustains on the order of 100-150 MB/s, so 4x at 32bpp is not reachable at all.
 *
 * So on an indexed display SDL_LockTexture() hands the scaler the *window
 * surface's* pixels, the scaler writes palette indices (one byte each) into
 * them, and SDL_RenderCopy() becomes a no-op because the pixels are already
 * where they need to be. SDL_RenderPresent() needs no hook: the software
 * renderer's RenderPresent is SDL_UpdateWindowSurface() already.
 *
 * Colours come from the X colormap, which Library/sdl2-irix pushes from the
 * window surface's SDL_Palette whenever its version changes. palette.c stays
 * untouched: native_texture_format() rejects the INDEX8 surface as a texture
 * format and falls back to RGB888, so rgb_palette[] keeps holding true packed
 * RGB, which sgi_render_copy() unpacks into that SDL_Palette.
 */
struct SDL_Texture;
struct SDL_Rect;
struct SDL_Renderer;

extern int sgi_lock_texture(struct SDL_Texture *texture,
                            const struct SDL_Rect *rect,
                            void **pixels, int *pitch);
extern void sgi_unlock_texture(struct SDL_Texture *texture);
extern int sgi_render_copy(struct SDL_Renderer *renderer,
                           struct SDL_Texture *texture,
                           const struct SDL_Rect *srcrect,
                           const struct SDL_Rect *dstrect);

#define SDL_LockTexture(texture, rect, pixels, pitch) \
	sgi_lock_texture(texture, rect, pixels, pitch)
#define SDL_UnlockTexture(texture) sgi_unlock_texture(texture)
#define SDL_RenderCopy(renderer, texture, srcrect, dstrect) \
	sgi_render_copy(renderer, texture, srcrect, dstrect)

/*
 * Drop the redundant full-window clear in scale_and_flip().
 *
 * See compat/sgi_sdl_hooks.c: when the picture covers the whole window the
 * SDL_RenderClear() right before SDL_RenderCopy() is pure waste. Build with
 * SKIP_REDUNDANT_CLEAR=0 to keep clearing unconditionally like upstream.
 */
#ifdef SGI_SKIP_REDUNDANT_CLEAR

struct SDL_Renderer;
extern int sgi_render_clear(struct SDL_Renderer *renderer);

#define SDL_RenderClear(renderer) sgi_render_clear(renderer)

#endif /* SGI_SKIP_REDUNDANT_CLEAR */

/*
 * Frame rate counter, reported to stdout every SGI_FPS_COUNTER milliseconds.
 *
 * scale_and_flip()'s SDL_RenderPresent() is the frame boundary; see
 * compat/sgi_sdl_hooks.c. Build with FPS_COUNTER=0 to leave it out.
 *
 * SGI_GL_ZOOM also needs this hook, and needs it for correctness rather than
 * for reporting: in that mode the picture never enters the window surface, so
 * the frame reaches the screen from inside the wrapper and a build without it
 * would show nothing at all. Hence the two conditions -- FPS_COUNTER=0 used to
 * silently disable hardware zoom.
 */
#if defined(SGI_FPS_COUNTER) || defined(SGI_GL_ZOOM)

struct SDL_Renderer;
extern void sgi_render_present(struct SDL_Renderer *renderer);

#define SDL_RenderPresent(renderer) sgi_render_present(renderer)

#endif /* SGI_FPS_COUNTER || SGI_GL_ZOOM */

/*
 * Audio output rate override + a report of what SDL actually negotiated.
 *
 * loudness.c asks for 11025 * OUTPUT_QUALITY = 44100 Hz and sets
 * audioSampleRate from the result, which is the rate the OPL2/AdLib emulator in
 * opl.c then synthesises at (opl.h: `#define opl_init() adlib_init(...)`). On an
 * emulated Indy that FM synthesis at 44.1 kHz eats the whole CPU: profiling a
 * frozen run put 7 of 8 sampled PCs inside adlib_getsample()/operator_output(),
 * with the emulator reporting zero graphics operations in the same interval --
 * the audio thread never got far enough ahead to sleep, so the main thread never
 * drew. Asking for a lower rate cuts that cost proportionally; SDL resamples to
 * whatever the hardware wants. 11025 Hz is also the game's own sample-effect
 * rate (nortsong.c), so SFX conversion degenerates to an 8->16-bit widening.
 *
 * Build with AUDIO_RATE=44100 for upstream behaviour, or AUDIO_RATE=0 to only
 * report the negotiated spec without changing it.
 */
#ifdef SGI_AUDIO_RATE

struct SDL_AudioSpec;
/* `desired` is const in SDL's own prototype -- must match, or the declaration
   this macro rewrites in SDL_audio.h conflicts with the one above. */
extern unsigned int sgi_open_audio_device(const char *device, int iscapture,
                                          const struct SDL_AudioSpec *desired,
                                          struct SDL_AudioSpec *obtained,
                                          int allowed_changes);

#define SDL_OpenAudioDevice(device, iscapture, desired, obtained, allowed_changes) \
	sgi_open_audio_device(device, iscapture, desired, obtained, allowed_changes)

#endif /* SGI_AUDIO_RATE */

/*
 * Faster nearest-neighbour scaler (compat/sgi_video_scale.c).
 *
 * video_scale.c is compiled with -D'nn_32(a,b)=sgi_stock_nn_32(a,b)', which
 * rewrites its forward declaration and its definition of nn_32 -- both carry a
 * parameter list, so the function-like macro fires -- but *not* the bare
 * `nn_32` tokens in its scalers[] table, which is the whole point: the table
 * ends up binding to the replacement below, and the game's own sources stay
 * untouched.
 *
 * Those bare tokens then have no declaration in scope, so provide one here.
 * This header is force-included ahead of the TU's own #includes, hence the
 * struct tags rather than SDL's typedefs; SDL.h completes the same tags later.
 */
#ifdef SGI_FAST_NN_SCALER

struct SDL_Surface;
struct SDL_Texture;
/* Parenthesised deliberately: `(nn_32)` is not followed by `(`, so the
   -D'nn_32(a,b)=...' redirect cannot fire on this declaration -- without the
   parentheses it would be rewritten too, and then collide with video_scale.c's
   own (renamed, static) prototype. */
extern void (nn_32)(struct SDL_Surface *src_surface,
                    struct SDL_Texture *dst_texture);

#endif /* SGI_FAST_NN_SCALER */

/*
 * Frame rate ceiling: pin the fast Game Speed modes to SGI_MAX_FPS.
 *
 * Same redirect shape as nn_32 above, and for the same reason -- the function
 * being replaced is defined in the game's own sources, so the definition and
 * the calls have to be told apart. nortsong.c is compiled with
 * -D'setDelaySpeed(s)=sgi_stock_set_delay_speed(s)', which renames its
 * definition; every other translation unit gets the macro below and reaches
 * compat/sgi_timing.c instead.
 *
 * The #ifndef is what keeps the two from colliding: in nortsong.c the name is
 * already a macro from the command line, which is processed before this
 * force-included header is read, so the definition here is skipped there.
 *
 * No extern is needed. The only callers -- config.c and tyrian2.c -- include
 * nortsong.h, whose `void setDelaySpeed(Uint16 speed);` this macro rewrites into
 * a correctly typed declaration of the wrapper. Declaring it here would mean
 * spelling Uint16 without SDL's headers, which this file is force-included
 * ahead of.
 *
 * Build with MAX_FPS=0 to drop the ceiling, the wrapper and the rename together.
 * See compat/sgi_timing.c for what the limit does and does not reach.
 */
#ifdef SGI_MAX_FPS
#ifndef setDelaySpeed

#define setDelaySpeed(s) sgi_set_delay_speed(s)

#endif /* setDelaySpeed */
#endif /* SGI_MAX_FPS */

#endif /* SGI_COMPAT_H */
