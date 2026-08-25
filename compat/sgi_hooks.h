/*
 * compat/sgi_hooks.h -- shared between the compat translation units.
 *
 * Not force-included anywhere and not visible to the game: this is only how
 * sgi_sdl_hooks.c and sgi_video_scale.c agree on state neither owns alone.
 */
#ifndef SGI_HOOKS_H
#define SGI_HOOKS_H

#include "SDL.h"

/*
 * True when this frame may be written straight into the window surface as
 * 8-bit palette indices, bypassing the render texture entirely.
 *
 * This is the whole of the 8-bit/32-bit decision, and it is made **at runtime,
 * per frame, from what the X server actually gave us** -- there is no build
 * switch. On an indexed display (a stock SGI Indy, whose default visual is
 * depth-8 PseudoColor) it turns itself on; on a 24-bit desktop it stays off and
 * everything behaves exactly as the stock 32-bit path. One binary covers both,
 * which matters because the target hardware and the test emulator disagree.
 *
 * Requires the window surface to really be INDEX8 *and* the picture to land at
 * the surface origin covering it exactly (SCALE_CENTER with the window sized to
 * the scaler) -- writing into the surface ignores the dst_rect that
 * SDL_RenderCopy would otherwise honour, so anything letterboxed or scaled must
 * fall back. The player can change those from the menu mid-run, hence a live
 * check rather than anything cached at startup.
 *
 * Both sgi_lock_texture() (which hands out the surface pixels) and nn_32()
 * (which decides between byte and 32-bit stores) must agree, hence this being
 * shared rather than duplicated.
 */
SDL_bool sgi_palette_direct_active(void);

/*
 * Texture lock/unlock, routed through the palette-aware wrappers.
 *
 * Files in compat/ are compiled WITHOUT the -include of sgi_compat.h, because
 * they have to see the genuine SDL entry points they wrap. The flip side is that
 * the macro redirects in that header do NOT apply here, so a plain
 * SDL_LockTexture() call in this directory reaches SDL, not the wrapper -- which
 * on an indexed display would hand the scaler the texture's pixels instead of
 * the window surface's, leaving everything it draws to be discarded by the
 * no-op SDL_RenderCopy. Compat code must therefore name the wrapper explicitly.
 */
int sgi_lock_texture(SDL_Texture *texture, const SDL_Rect *rect,
                     void **pixels, int *pitch);
void sgi_unlock_texture(SDL_Texture *texture);

#endif /* SGI_HOOKS_H */
