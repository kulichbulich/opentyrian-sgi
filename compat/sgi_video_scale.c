/*
 * compat/sgi_video_scale.c -- faster nearest-neighbour scaler for IRIX / MIPS N32.
 *
 * Replaces video_scale.c's nn_32(), which in-guest profiling found to be the
 * single largest consumer of frame time during gameplay (44% of sampled
 * instructions at the 2x scaler). The stock loop is
 *
 *     for each source pixel
 *         for (z = scale; z > 0; z--)
 *             *(Uint32 *)dst = rgb_palette[*src], dst += 4;
 *
 * which loses three ways on this target:
 *
 *  1. The palette lookup sits *inside* the replication loop, so it is redone
 *     for every output pixel. It cannot be hoisted by the compiler: the store
 *     `*(Uint32 *)dst` may alias `rgb_palette[]` and `*src` as far as C's type
 *     rules are concerned (Uint8 * aliases everything), so `*src` and the
 *     palette entry must be reloaded after each store. At 2x that is twice the
 *     loads actually needed; at 4x, four times.
 *  2. Every output pixel is a separate 32-bit store. N32 has 64-bit registers,
 *     and horizontal doubling writes two *identical* pixels — so one `sd` does
 *     the work of two `sw`.
 *  3. The second output row is produced by a memcpy of the first, which reads
 *     back the row that was just written. Writing both rows in the same loop
 *     drops that read pass entirely and keeps the two destinations hot.
 *
 * Memory operations per 320-pixel source row at 2x:
 *
 *     stock:  640 lb + 640 lw + 640 sw + memcpy(2560 B)  ~= 2560 ops
 *     here:   320 lb + 320 lw + 640 sd                    = 1280 ops
 *
 * The generic path below (any scale other than 2) keeps the stock structure but
 * still hoists the palette lookup, so 3x/4x benefit from fix 1 alone.
 *
 * This file provides `nn_32` under the game's own name. video_scale.c is
 * compiled with -D'nn_32(a,b)=sgi_stock_nn_32(a,b)', which rewrites its forward
 * declaration and its definition -- both of which carry a parameter list -- but
 * not the bare `nn_32` tokens in the `scalers[]` table, so the table ends up
 * pointing here. That keeps opentyrian2000-master/src untouched. See the
 * FAST_NN_SCALER knob in the Makefile; build with FAST_NN_SCALER=0 to get the
 * stock routine back.
 */

#include <stdint.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "opentyr.h"
#include "palette.h"
#include "video.h"

#include "pseudo_simd.h"
#include "sgi_hooks.h"

/* mips-pseudo-simd's masks, for the 8-bit path below. See sgi_background.c. */
static const psimd_k lane_values = PSIMD_VALUES;
static const psimd_k *volatile lane_constants = &lane_values;

void nn_32(SDL_Surface *src_surface, SDL_Texture *dst_texture);

void nn_32(SDL_Surface *src_surface, SDL_Texture *dst_texture)
{
	int dst_width, dst_height, dst_pitch;
	void *tmp_ptr;

	/* Hardware zoom: the replication is the graphics engine's job, so all that
	   is left here is the palette, and only at 320x200 -- flat ~4.4 ms whether
	   the scaler is 2x or 4x, where this routine's own cost scales with the
	   output. Nothing is locked and no texture is touched; the staging buffer
	   reaches the framebuffer from sgi_render_present().

	   Checked per frame rather than latched, because the predicate also covers
	   the scaling mode and the scaler choice, and the player can change both
	   from the menu mid-run. */
	if (sgi_glzoom_active())
	{
		sgi_glzoom_convert(src_surface);
		return;
	}

	dst_width = dst_texture->w;
	dst_height = dst_texture->h;

	const int scale = dst_width / vga_width;

	/* The texture takes the whole picture. A window can be smaller than that,
	   see sgi_visible_picture(). */
	SDL_Rect part = { 0, 0, vga_width, vga_height }, place;

	if (sgi_direct_surface_active())
		sgi_visible_picture(&part, &place);

	const int height = part.h,
	          width  = part.w;

	if (!sgi_lock_texture(dst_texture, NULL, &tmp_ptr, &dst_pitch))
		return;

	const int src_pitch = src_surface->pitch;
	const Uint8 *src = (const Uint8 *)src_surface->pixels
	                 + part.y * src_pitch + part.x;
	Uint8 *dst = tmp_ptr;

	/* 8-bit palette output: `dst` is the window surface itself (sgi_lock_texture
	   handed it to us), one byte per pixel. So this replicates palette *indices*
	   and never touches rgb_palette[] at all -- the X colormap does the colour
	   lookup in hardware. A quarter of the bytes of the 32-bit path, and the
	   SDL_RenderTexture that would otherwise write them all a second time is gone.

	   Checked here rather than assumed, because the predicate also covers the
	   scaling mode and window size, which the player can change at runtime; when
	   it stops holding we fall through to the stock 32-bit paths below. */
	if (sgi_palette_direct_active())
	{
		const psimd_k k = *lane_constants;

		/* As for the 32-bit paths: true in practice, but an unaligned `sd`
		   traps, so check. The source is read eight pixels at a time too. */
		const bool aligned =
			((((uintptr_t)src | (uintptr_t)(unsigned int)src_pitch |
			   (uintptr_t)dst | (uintptr_t)(unsigned int)dst_pitch) & 7u) == 0) &&
			(width & 7) == 0;

		for (int y = height; y > 0; y--)
		{
			const Uint8 *s = src;
			Uint8 *const row = dst;

			if (scale == 2 && aligned)
			{
				/* Eight pixels in, two registers of eight out: the bytes
				   a b c d become 0a 0b 0c 0d in four lanes, and a shifted
				   copy fills the gaps, aa bb cc dd. That is 5 memory
				   operations for eight pixels instead of 40. On an O2
				   (R5000) memory is the limit: 3.6 -> 2.6 ms a picture. */
				Uint8 *d0 = dst;
				Uint8 *d1 = dst + dst_pitch;

				for (int x = width; x > 0; x -= 8)
				{
					const psimd_t p = PSIMD_LOAD(s);
					psimd_t a = psimd_bytes_to_lanes(&k, (unsigned int)(p >> 32));
					psimd_t b = psimd_bytes_to_lanes(&k, (unsigned int)p);

					a |= a << 8;
					b |= b << 8;
					PSIMD_STORE(d0, a);  PSIMD_STORE(d0 + 8, b);
					PSIMD_STORE(d1, a);  PSIMD_STORE(d1 + 8, b);
					s += 8;  d0 += 16;  d1 += 16;
				}
			}
			else if (scale == 2)
			{
				/* Two rows at once, as in the 32-bit 2x path: avoids reading
				   back the row that was just written. */
				Uint8 *d0 = dst;
				Uint8 *d1 = dst + dst_pitch;

				for (int x = width; x > 0; x--)
				{
					const Uint8 p = *s++;

					d0[0] = p;  d0[1] = p;  d0 += 2;
					d1[0] = p;  d1[1] = p;  d1 += 2;
				}
			}
			else
			{
				Uint8 *d = dst;

				for (int x = width; x > 0; x--)
				{
					const Uint8 p = *s++;

					for (int i = scale; i > 0; i--)
						*d++ = p;
				}

				/* One row is at most 1280 bytes here, so the read-back stays in
				   cache and memcpy beats open-coding it. */
				for (int r = 1; r < scale; r++)
					memcpy(row + (size_t)r * dst_pitch, row,
					       (size_t)width * scale);
			}

			src += src_pitch;
			dst += scale * dst_pitch;
		}

		sgi_unlock_texture(dst_texture);
		return;
	}

	/* The 64-bit store path needs the row base and the stride between rows to
	   be 8-byte aligned. Both are in practice (SDL_malloc'd texture buffer,
	   pitch = 4 * dst_width), but check rather than assume -- an unaligned `sd`
	   traps on MIPS, and a texture of some other width would be a silent
	   landmine. Also require room for every row the loop writes ahead. */
	const bool aligned =
		(dst_height >= scale * height) &&
		((((uintptr_t)dst | (uintptr_t)(unsigned int)dst_pitch) & 7u) == 0);

	if (scale == 4 && aligned)
	{
		/* Same three fixes as the 2x path. Quadrupling writes four identical
		   pixels per source pixel, so each output row takes two `sd` instead of
		   four `sw`, and all four rows are written here rather than memcpy'd
		   from the first -- which at 4x saved reading back 3 * 5120 bytes per
		   source row. Per source pixel: 1 lbu + 1 lwu + 8 sd = 10 memory ops,
		   against roughly 18 on the generic path.

		   Not unrolled over source pixels like the 2x case: four live row
		   pointers plus the pixel already use enough registers, and the eight
		   stores per iteration leave little loop overhead to amortise. */
		for (int y = height; y > 0; y--)
		{
			const Uint8 *s = src;
			Uint64 *d0 = (Uint64 *)dst;
			Uint64 *d1 = (Uint64 *)(dst + dst_pitch);
			Uint64 *d2 = (Uint64 *)(dst + 2 * dst_pitch);
			Uint64 *d3 = (Uint64 *)(dst + 3 * dst_pitch);

			for (int x = width; x > 0; x--)
			{
				Uint64 p = rgb_palette[*s++];
				p |= p << 32;

				d0[0] = p;  d0[1] = p;  d0 += 2;
				d1[0] = p;  d1[1] = p;  d1 += 2;
				d2[0] = p;  d2[1] = p;  d2 += 2;
				d3[0] = p;  d3[1] = p;  d3 += 2;
			}

			src += src_pitch;
			dst += 4 * dst_pitch;
		}
	}
	else if (scale == 2 && aligned)
	{
		for (int y = height; y > 0; y--)
		{
			const Uint8 *s = src;
			Uint64 *d0 = (Uint64 *)dst;
			Uint64 *d1 = (Uint64 *)(dst + dst_pitch);

			/* Four source pixels per iteration: the four palette loads are
			   issued before any store, which is what lets them stay hoisted
			   despite the aliasing rules described above. */
			for (int x = width >> 2; x > 0; x--)
			{
				Uint64 p0 = rgb_palette[s[0]];
				Uint64 p1 = rgb_palette[s[1]];
				Uint64 p2 = rgb_palette[s[2]];
				Uint64 p3 = rgb_palette[s[3]];

				/* Both halves are the same pixel, so this is endian-neutral. */
				p0 |= p0 << 32;  d0[0] = p0;  d1[0] = p0;
				p1 |= p1 << 32;  d0[1] = p1;  d1[1] = p1;
				p2 |= p2 << 32;  d0[2] = p2;  d1[2] = p2;
				p3 |= p3 << 32;  d0[3] = p3;  d1[3] = p3;

				s += 4;
				d0 += 4;
				d1 += 4;
			}

			for (int x = width & 3; x > 0; x--)
			{
				Uint64 p = rgb_palette[*s++];
				p |= p << 32;
				*d0++ = p;
				*d1++ = p;
			}

			src += src_pitch;
			dst += 2 * dst_pitch;
		}
	}
	else
	{
		for (int y = height; y > 0; y--)
		{
			const Uint8 *s = src;
			Uint8 *const row = dst;
			Uint32 *d = (Uint32 *)dst;

			for (int x = width; x > 0; x--)
			{
				const Uint32 p = rgb_palette[*s++];   /* once per source pixel */
				for (int z = scale; z > 0; z--)
					*d++ = p;
			}

			src += src_pitch;
			dst += dst_pitch;

			for (int z = scale; z > 1; z--)
			{
				memcpy(dst, row, (size_t)width * scale * 4);
				dst += dst_pitch;
			}
		}
	}

	sgi_unlock_texture(dst_texture);
}
