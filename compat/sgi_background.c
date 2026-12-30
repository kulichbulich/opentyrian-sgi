/*
 * compat/sgi_background.c -- background tiles, eight pixels at a time.
 *
 * Replaces backgrnd.c's blit_background_row() and blit_background_row_blend().
 * The game draws up to three layers of 24x28 tiles over the whole playfield in
 * every frame, and the stock loop looks at each pixel for itself: is it above
 * the surface, is it below it, is it colour 0 (transparent)? On an O2 (R5000,
 * 200 MHz) that was 22 % of the game's time with hardware zoom and 27 %
 * without it.
 *
 * N32 has 64-bit registers. So a row of a tile is three registers of eight
 * pixels, the limits are checked once per row, and a mask with ff for every
 * pixel that is not 0 takes the place of the eight decisions. The operations
 * come from mips-pseudo-simd, the library that SDL uses for the same purpose
 * (external/SDL/external/mips-pseudo-simd); its header is all that is needed.
 *
 * Measured on that O2 with the game's own tiles, ms for one full picture:
 *
 *                                   stock   here
 *     no transparent pixel           3.4     0.9
 *     partly transparent             3.2     0.8
 *     blend, no transparent pixel    5.7     1.3
 *     blend, partly transparent      4.2     0.9
 *
 * and 20 % less CPU time per frame of the demo (19.7 -> 15.7 ms).
 *
 * How it gets into the game: every call is inside backgrnd.c, next to the
 * definition, so the -D renaming used for nn_32() cannot tell the two apart.
 * Instead compat/sgi_compat.h marks the stock functions as weak, and the linker
 * prefers the ordinary definitions here. That keeps opentyrian2000-master/src
 * untouched. Build with FAST_BACKGROUND=0 to get the stock routines back.
 */

#include <assert.h>
#include <stdbool.h>
#include <stddef.h>

#include <SDL3/SDL.h>

#include "backgrnd.h"

#include "pseudo_simd.h"

enum { TILE_W = 24, TILE_H = 28, TILES = 12 };

/* The masks of the library, and one of our own behind them. Read through a
   volatile pointer, once per call, so that they stay in registers; as constants
   in the code GCC would build every one of them again out of several
   instructions (see pseudo_simd.h). */
typedef struct { psimd_k k; psimd_t brightness; } lane_table;
static const lane_table lane_values = { PSIMD_VALUES, PSIMD_ALL8(0x0f) };
static const lane_table *volatile lane_constants = &lane_values;

/* What the blending puts on the screen for one pixel or for eight: the hue
   (upper four bits) of the tile, and the mean of both brightnesses. A sum of
   two brightnesses has five bits, so it cannot reach the next pixel. */
#define MIX(tile, screen, low) \
	(((tile) & ~(low)) | (((((tile) & (low)) + ((screen) & (low))) >> 1) & (low)))

static inline __attribute__((always_inline))
void draw_row(SDL_Surface *surface, int x, int y, Uint8 **map, const bool blend)
{
	assert(surface->format == SDL_PIXELFORMAT_INDEX8);

	const lane_table t = *lane_constants;

	Uint8 *const ll = surface->pixels;                      /* lower limit */
	Uint8 *const ul = ll + surface->h * surface->pitch;     /* upper limit */
	Uint8 *line = ll + y * surface->pitch + x;

	for (int row = 0; row < TILE_H; row++, line += surface->pitch)
	{
		if (line + TILES * TILE_W < ll)
			continue;                               /* still above the surface */

		Uint8 *p = line;

		for (int tile = 0; tile < TILES; tile++, p += TILE_W)
		{
			const Uint8 *data = map[tile];

			if (data == NULL)
				continue;

			data += row * TILE_W;

			if (p >= ll && p + TILE_W <= ul)
			{
				for (int i = 0; i < TILE_W; i += 8)
				{
					psimd_t s = PSIMD_LOAD_ANY(data + i);

					if (s == 0)
						continue;       /* eight transparent pixels */

					const psimd_t mask = psimd_nonzero8(&t.k, s);

					/* Most tiles of the lowest layer have no
					   transparent pixel at all, and then the
					   screen need not be read. */
					if (blend || ~mask != 0)
					{
						const psimd_t d = PSIMD_LOAD_ANY(p + i);

						if (blend)
							s = MIX(s, d, t.brightness) & mask;
						s |= d & ~mask;
					}
					PSIMD_STORE_ANY(p + i, s);
				}
			}
			else
			{
				/* The first and the last row of the surface: pixel by
				   pixel, with the limits of the stock routine. */
				for (int i = 0; i < TILE_W; i++)
				{
					if (p + i >= ul)
						return;
					if (p + i >= ll && data[i] != 0)
						p[i] = blend ? MIX(data[i], p[i], 0x0f) : data[i];
				}
			}
		}
	}
}

void blit_background_row(SDL_Surface *surface, int x, int y, Uint8 **map)
{
	draw_row(surface, x, y, map, false);
}

void blit_background_row_blend(SDL_Surface *surface, int x, int y, Uint8 **map)
{
	draw_row(surface, x, y, map, true);
}
