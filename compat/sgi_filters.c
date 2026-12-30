/*
 * compat/sgi_filters.c -- the filters over the whole playfield, eight pixels at
 * a time.
 *
 * Replaces these functions of backgrnd.c:
 *
 *     water_filter()       seven levels: the ground shows through moving water
 *     lava_filter()        five levels: hot air above lava
 *     blur_filter()        four levels: the picture before shines through
 *     iced_blur_filter()   two levels: ... and everything is blue
 *     JE_filterScreen()    one hue or a change of brightness for everything: a
 *                          level's fade in, some special weapons
 *
 * Each of them calculates 49,000 to 59,000 pixels of a frame, one after the
 * other. It is always a sum of up to four brightnesses (the lower four bits of a
 * pixel; the upper four are the hue), and eight such sums fit side by side into
 * one 64-bit register. See sgi_background.c for the library and for how the
 * functions get into the game. Build with FAST_FILTERS=0 to get the stock
 * routines back.
 *
 * Measured on an O2 (R5000, 200 MHz), ms for one picture:
 *
 *                                   stock   here
 *     lava                           8.2     1.9
 *     water                          4.5     1.7
 *     blur                           3.2     0.9
 *     iced blur                      3.0     0.9
 *     darker or brighter             2.9     0.5
 *
 * In the game, CPU time per frame: a level with lava 28.0 -> 20.5 ms (34 -> 46
 * frames a second), one with water 20.2 -> 17.2 ms.
 *
 * The pictures are the same as the stock ones, for all arguments.
 */

#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdlib.h>

#include <SDL3/SDL.h>

#include "backgrnd.h"
#include "config.h"
#include "video.h"

#include "pseudo_simd.h"

enum { SCREEN_W = 320, WAVE_H = 185, BLUR_H = 184 };
enum { FIELD_X = 24, FIELD_W = 264, FIELD_H = 184 };    /* the playfield */

/* As in sgi_background.c: read once per call, through a volatile pointer. */
typedef struct {
	psimd_k k;
	psimd_t brightness;     /* the lower four bits of each pixel */
	psimd_t blue;           /* the bits that water_filter() looks at */
	psimd_t lava;           /* the hues of lava_filter() and iced_blur_filter() */
	psimd_t ice;
	psimd_t above14;        /* + 15 or more gives 0x80 */
} lane_table;
static const lane_table lane_values = {
	PSIMD_VALUES, PSIMD_ALL8(0x0f), PSIMD_ALL8(0x30), PSIMD_ALL8(0x70), PSIMD_ALL8(0x80), PSIMD_ALL8(0x80 - 15)
};
static const lane_table *volatile lane_constants = &lane_values;

/* The mean of two brightnesses, in each of the eight pixels. */
#define MEAN(a, b, low) (((((a) & (low)) + ((b) & (low))) >> 1) & (low))

#define ASSERT_8_BIT(surface) assert((surface)->format == SDL_PIXELFORMAT_INDEX8)

/*
 * Water and lava
 *
 * Both go from the last pixel to the first one, and the row below, which is
 * finished already, shines through the current one. "waver" moves what is read
 * to the side; it changes every few rows, always between two groups of eight.
 * So a group reads only pixels that are finished (below) or not yet begun
 * (above), and it does not matter that its eight pixels are calculated at once.
 */

void water_filter(SDL_Surface *dst, SDL_Surface *src)
{
	ASSERT_8_BIT(src);
	ASSERT_8_BIT(dst);

	const lane_table t = *lane_constants;
	const psimd_t hue = PSIMD_ALL8((Uint8)(smoothie_data[1] << 4));
	const int dst_pitch = dst->pitch, src_pitch = src->pitch;
	Uint8 *d = (Uint8 *)dst->pixels + (WAVE_H - 1) * dst_pitch;
	const Uint8 *s = (const Uint8 *)src->pixels + (WAVE_H - 1) * src_pitch;
	int w = SCREEN_W * WAVE_H - 1;

	for (int y = WAVE_H; y > 0; y--, d -= dst_pitch, s -= src_pitch)
	{
		for (int x = SCREEN_W - 8; x >= 0; x -= 8, w -= 8)
		{
			const int waver = abs(((w >> 10) & 0x07) - 4) - 1;
			const psimd_t pixels = PSIMD_LOAD_ANY(s + x);
			const psimd_t water = psimd_nonzero8(&t.k, pixels & t.blue);
			const psimd_t below = PSIMD_LOAD_ANY(d + x + waver + dst_pitch);

			PSIMD_STORE_ANY(d + x, ((MEAN(pixels, below, t.brightness) | hue) & water) | (pixels & ~water));
		}
	}
}

void lava_filter(SDL_Surface *dst, SDL_Surface *src)
{
	ASSERT_8_BIT(src);
	ASSERT_8_BIT(dst);

	const lane_table t = *lane_constants;
	const int dst_pitch = dst->pitch, src_pitch = src->pitch;
	const Uint8 *const dst_ll = dst->pixels, *const src_ll = src->pixels;   /* lower limits */
	const bool in_place = dst_ll == src_ll;
	Uint8 *d = (Uint8 *)dst->pixels + (WAVE_H - 1) * dst_pitch;
	const Uint8 *s = src_ll + (WAVE_H - 1) * src_pitch;
	int w = SCREEN_W * WAVE_H - 1;

	for (int y = WAVE_H; y > 0; y--, d -= dst_pitch, s -= src_pitch)
	{
		for (int x = SCREEN_W - 8; x >= 0; x -= 8, w -= 8)
		{
			const int waver = abs(((w >> 9) & 0x0f) - 8) - 1;
			const Uint8 *const here = s + x + waver, *const above = d + x + waver - dst_pitch;

			if (above >= dst_ll && here >= src_ll && !(in_place && waver > 0))
			{
				/* Four brightnesses are 60 at most. */
				const psimd_t sum = 2 * (PSIMD_LOAD_ANY(here) & t.brightness)
				                    + (PSIMD_LOAD_ANY(above) & t.brightness)
				                    + (PSIMD_LOAD_ANY(d + x + waver + dst_pitch) & t.brightness);

				PSIMD_STORE_ANY(d + x, ((sum >> 2) & t.brightness) | t.lava);
			}
			else
			{
				/* The first row, where there is nothing above. Or another
				   filter came before this one: then source and target are
				   the same surface, and a pixel can depend on its right
				   neighbour. */
				for (int i = 7; i >= 0; i--)
				{
					int value = d[x + i + waver + dst_pitch] & 0x0f;

					if (here + i >= src_ll)
						value += (here[i] & 0x0f) * 2;
					if (above + i >= dst_ll)
						value += above[i] & 0x0f;
					d[x + i] = (value / 4) | 0x70;
				}
			}
		}
	}
}

/* Blur: the mean of the new picture and of the one before. */

static inline __attribute__((always_inline))
void blur(SDL_Surface *dst, SDL_Surface *src, const bool iced)
{
	ASSERT_8_BIT(src);
	ASSERT_8_BIT(dst);

	const lane_table t = *lane_constants;
	const int dst_pitch = dst->pitch, src_pitch = src->pitch;
	Uint8 *d = dst->pixels;
	const Uint8 *s = src->pixels;

	for (int y = BLUR_H; y > 0; y--, d += dst_pitch, s += src_pitch)
	{
		for (int x = 0; x < SCREEN_W; x += 8)
		{
			const psimd_t pixels = PSIMD_LOAD_ANY(s + x), before = PSIMD_LOAD_ANY(d + x);

			PSIMD_STORE_ANY(d + x, MEAN(pixels, before, t.brightness) | (iced ? t.ice : pixels & ~t.brightness));
		}
	}
}

void iced_blur_filter(SDL_Surface *dst, SDL_Surface *src)
{
	blur(dst, src, true);
}

void blur_filter(SDL_Surface *dst, SDL_Surface *src)
{
	blur(dst, src, false);
}

/* One colour and more or less brightness for the whole playfield. */

/* Without lanes: GCC itself turns a loop as simple as this one into 64-bit
   operations. */
static void set_hue(Uint8 *p, int pitch, Uint8 hue)
{
	for (int y = FIELD_H; y > 0; y--, p += pitch)
		for (int x = 0; x < FIELD_W; x++)
			p[x] = (p[x] & 0x0f) | hue;
}

static void darken(Uint8 *p, int pitch, int by)
{
	const lane_table t = *lane_constants;
	const psimd_t less = PSIMD_ALL8(by);

	for (int y = FIELD_H; y > 0; y--, p += pitch)
	{
		for (int x = 0; x < FIELD_W; x += 8)
		{
			const psimd_t pixels = PSIMD_LOAD_ANY(p + x);
			/* 0x80 in each byte: no byte borrows from the next one, and
			   where the 0x80 is gone the brightness fell below 0. */
			const psimd_t value = ((pixels & t.brightness) | t.k.h1) - less;
			psimd_t mask = value & t.k.h1;

			mask -= mask >> 7;                      /* 7f, or 0 below 0 */
			PSIMD_STORE_ANY(p + x, (pixels & ~t.brightness) | (value & mask));
		}
	}
}

static void brighten(Uint8 *p, int pitch, int by)
{
	const lane_table t = *lane_constants;
	const psimd_t more = PSIMD_ALL8(by);

	for (int y = FIELD_H; y > 0; y--, p += pitch)
	{
		for (int x = 0; x < FIELD_W; x += 8)
		{
			const psimd_t pixels = PSIMD_LOAD_ANY(p + x);
			const psimd_t value = (pixels & t.brightness) + more;
			psimd_t mask = (value + t.above14) & t.k.h1;

			mask -= mask >> 7;                      /* 7f from 15 on */
			PSIMD_STORE_ANY(p + x, (pixels & ~t.brightness) | ((value | mask) & t.brightness));
		}
	}
}

void JE_filterScreen(JE_shortint col, JE_shortint int_)
{
	/* The fade, as in backgrnd.c. */
	if (filterFade)
	{
		levelBrightness += levelBrightnessChg;
		if ((filterFadeStart && levelBrightness < -14) || levelBrightness > 14)
		{
			levelBrightnessChg = -levelBrightnessChg;
			filterFadeStart = false;
			levelFilter = levelFilterNew;
		}
		if (!filterFadeStart && levelBrightness == 0)
		{
			filterFade = false;
			levelBrightness = -99;
		}
	}

	const int pitch = VGAScreen->pitch;
	Uint8 *const field = (Uint8 *)VGAScreen->pixels + FIELD_X;

	if (col != -99 && filtrationAvail)
		set_hue(field, pitch, (Uint8)(col * 16));

	if (int_ == -99 || !explosionTransparent)
		return;

	if (int_ < 0)
	{
		darken(field, pitch, -int_);
	}
	else if (int_ <= 15)
	{
		if (int_ > 0)
			brighten(field, pitch, int_);
	}
	else
	{
		/* Rare: a few frames in a million. The stock routine turns a sum of
		   31 and more into black, so this one does it too. */
		for (int y = 0; y < FIELD_H; y++)
		{
			for (int x = 0; x < FIELD_W; x++)
			{
				Uint8 *const p = field + y * pitch + x;

				*p = (*p & 0xf0) | ((*p & 0x0f) + int_ >= 0x1f ? 0 : 0x0f);
			}
		}
	}
}
