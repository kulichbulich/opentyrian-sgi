/*
 * compat/sgi_hooks.h -- shared between the compat translation units.
 *
 * Not force-included anywhere and not visible to the game: this is only how
 * sgi_sdl_hooks.c and sgi_video_scale.c agree on state neither owns alone.
 */
#ifndef SGI_HOOKS_H
#define SGI_HOOKS_H

#include <SDL3/SDL.h>

/*
 * True when the scaler may write straight into the window surface, so that the
 * render texture is never touched and SDL_RenderTexture becomes a no-op.
 *
 * This removes an entire copy of the picture per frame. The stock path writes
 * every pixel to memory twice before the X server sees it: scaler -> texture,
 * then SDL_RenderTexture texture -> window surface, then XShmPutImage -> VRAM.
 * Writing the surface directly drops the middle step -- at 2x, ~6.1 MB of byte
 * traffic per frame becomes ~3.1 MB.
 *
 * The decision is made **at runtime, per frame, from what the X server actually
 * gave us**; there is no build switch, because the deployment hardware and the
 * test emulator disagree and one binary has to cover both. Three conditions:
 *
 *  - The window surface holds what the scaler produces: either INDEX8 (an
 *    indexed display -- a stock Indy is depth-8 PseudoColor -- where the scaler
 *    writes palette indices), or a 32-bit format equal to the texture format,
 *    which native_texture_format() already made the window's own. On an O2's
 *    24-bit desktop that is the XRGB8888 case; there is no conversion left to do,
 *    only a copy to avoid.
 *  - The picture keeps its size (SCALE_CENTER). Writing the surface ignores the
 *    dst_rect SDL_RenderTexture would honour, so anything stretched must fall
 *    back. A window of another size than the picture is fine in either
 *    direction, see sgi_visible_picture().
 *  - SGI_SKIP_REDUNDANT_CLEAR is compiled in. This one is not a property of the
 *    display: scale_and_flip() runs the scaler *before* SDL_RenderClear, so
 *    without that hook to skip it the clear would wipe the frame the scaler
 *    just wrote and the screen would go black. The clear hook skips on exactly
 *    the geometry tested above, so the two agree whenever both are enabled --
 *    but a `make SKIP_REDUNDANT_CLEAR=0` build must not silently produce a
 *    black window.
 */
bool sgi_direct_surface_active(void);

/* The part of the picture the window shows: src in game pixels, dst in the
   window. Ask only while sgi_direct_surface_active(). */
void sgi_visible_picture(SDL_Rect *src, SDL_Rect *dst);

/*
 * The indexed sub-case of the above: the surface is INDEX8, so the scaler must
 * store one byte per pixel instead of a Uint32 and the palette has to be pushed
 * to the X colormap.
 *
 * Kept separate from sgi_direct_surface_active() because only two callers care
 * about the depth -- nn_32(), which picks between byte and 64-bit stores, and
 * the SDL_RenderTexture hook, which syncs the palette. Everything else (lock,
 * unlock, skipping the copy) is identical at both depths.
 */
bool sgi_palette_direct_active(void);

/*
 * Texture lock/unlock, routed through the palette-aware wrappers.
 *
 * Files in compat/ are compiled WITHOUT the -include of sgi_compat.h, because
 * they have to see the genuine SDL entry points they wrap. The flip side is that
 * the macro redirects in that header do NOT apply here, so a plain
 * SDL_LockTexture() call in this directory reaches SDL, not the wrapper -- which
 * on an indexed display would hand the scaler the texture's pixels instead of
 * the window surface's, leaving everything it draws to be discarded by the
 * no-op SDL_RenderTexture. Compat code must therefore name the wrapper explicitly.
 */
bool sgi_lock_texture(SDL_Texture *texture, const SDL_Rect *rect,
                      void **pixels, int *pitch);
void sgi_unlock_texture(SDL_Texture *texture);

/*
 * Was --fps (or a bare `fps`) on the command line?
 *
 * The frame counter is compiled in by default but silent until asked for: a
 * line every SGI_FPS_COUNTER milliseconds is exactly what you want when
 * measuring and exactly what you do not want when playing. Set in
 * compat/sgi_args.c, which strips the option before the game's own parser sees
 * it; read by the SDL_RenderPresent wrapper.
 */
bool sgi_fps_enabled(void);

/*
 * The X display and window behind an SDL window; false on any other driver.
 * Only for files that include <X11/Xlib.h>.
 */
#ifdef XlibSpecificationRelease
bool sgi_x11_window(SDL_Window *window, Display **display, Window *xwindow);
#endif

/*
 * Fullscreen in a lower video mode; off unless --modeswitch was given.
 * compat/sgi_modeswitch.c. The scaler hook is called from init_texture()'s
 * SDL_GetPixelFormatDetails, before anything asks for the new window surface; a
 * NATIVE_TEX_FORMAT=0 build has no such hook and keeps the mode it started in.
 */
void sgi_modeswitch_enable(const char *program);   /* program: argv[0] */
/* Not for people: how the program restores the desktop's format after the game
   is gone. Does not return. */
#define SGI_MODESWITCH_RESTORE "--modeswitch-restore"
void sgi_modeswitch_restore(const char *format);
void sgi_modeswitch_scaler_changed(SDL_Window *window);

/*
 * Hardware pixel replication via IRIS GL, the rung above the direct-surface
 * path. compat/sgi_glzoom.c has the measurements and the reasoning; what
 * matters to callers is the shape:
 *
 *   sgi_glzoom_probe()    before SDL_CreateWindow -- may set
 *                         SDL_VIDEO_X11_VISUALID, because IRIS GL refuses to
 *                         bind to a window on any other visual (measured).
 *   sgi_glzoom_bind()     after the window exists; GLXlink or give up.
 *   sgi_glzoom_active()   per frame, same shape as sgi_direct_surface_active():
 *                         SCALE_CENTER, window == scaler size, and a scaler
 *                         that really is integer replication.
 *   sgi_glzoom_convert()  palette pass at 320x200 -- the only CPU work left.
 *   sgi_glzoom_present()  rectzoom + lrectwrite + finish.
 *   sgi_glzoom_release()  one-way surrender when the scaler stops qualifying.
 *
 * Truecolor displays only, by decision: an indexed desktop keeps the existing
 * palette-direct path, which already works and is fast there, and there is no
 * Indy on hand to test a change against.
 *
 * Compiled away entirely without SGI_GL_ZOOM, hence the stubs below rather than
 * #ifdefs at every call site.
 */
#ifdef SGI_GL_ZOOM

void sgi_glzoom_probe(void);
bool sgi_glzoom_bind(SDL_Window *window);
bool sgi_glzoom_active(void);
void sgi_glzoom_convert(SDL_Surface *src_surface);
void sgi_glzoom_present(void);
void sgi_glzoom_release(void);

#else

#define sgi_glzoom_probe()        ((void)0)
#define sgi_glzoom_bind(w)        (false)
#define sgi_glzoom_active()       (false)
#define sgi_glzoom_convert(s)     ((void)0)
#define sgi_glzoom_present()      ((void)0)
#define sgi_glzoom_release()      ((void)0)

#endif /* SGI_GL_ZOOM */

#endif /* SGI_HOOKS_H */
