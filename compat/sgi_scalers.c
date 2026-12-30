/*
 * compat/sgi_scalers.c -- the scaler list this port offers, replacing the nine
 * entries video_scale.c ships with the four that mean anything here.
 *
 * Upstream's table is None / 2x / Scale2x / hq2x / 3x / Scale3x / hq3x / 4x /
 * hq4x. Five of those interpolate colours, and on this target that is not a
 * matter of taste:
 *
 *   - On a stock Indy the window surface is INDEX8 and the game writes palette
 *     indices into it. Interpolating two indices produces a third index whose
 *     colour has nothing to do with either -- Scale2x and hqNx cannot be made
 *     to work in an indexed space at all.
 *   - On a truecolor machine they disqualify the hardware zoom path, because
 *     IRIS GL's rectzoom is integer pixel replication and nothing else. Picking
 *     one costs the 4.1x that gl-zoom is worth at 4x (see compat/sgi_glzoom.c),
 *     and does it silently.
 *   - hqNx is also the most expensive scaler in the table on a machine whose
 *     display path is already the bottleneck.
 *
 * So the menu offers exactly the four zoom factors the hardware can deliver.
 * Build with TRIM_SCALERS=0 for upstream's full list.
 *
 * HOW THIS REPLACES THE TABLE WITHOUT TOUCHING opentyrian2000-master/src:
 * video_scale.c is compiled with -Dscalers=sgi_stock_scalers (and the same for
 * scalers_count and set_scaler_by_name), so its definitions -- and the extern
 * declarations it sees in video_scale.h -- are renamed, while every other
 * translation unit still says `scalers` and links to the table below. Same
 * mechanism as the nn_32 redirect; see the Makefile.
 *
 * The scaler functions themselves are read out of the stock table at run time
 * rather than named directly. nn_32 is a global only when FAST_NN_SCALER=1; at
 * FAST_NN_SCALER=0 it is static inside video_scale.c and unreachable from here.
 * Going through sgi_stock_scalers[0] costs one indirect call per frame and
 * keeps the two knobs independent, which matters more.
 */

#include <SDL3/SDL.h>

#include "opentyr.h"
#include "video.h"
#include "video_scale.h"

extern const struct Scalers sgi_stock_scalers[];

/* Entry 0 of the stock table is "None", i.e. plain nearest-neighbour at 1x --
   whichever implementation of it this build selected. All four entries below
   share it; the zoom factor comes from the width/height fields, exactly as it
   does upstream, where one function serves None/2x/3x/4x too. */
static void nn_32_stock(SDL_Surface *src, SDL_Texture *dst)
{
	sgi_stock_scalers[0].scaler32(src, dst);
}

static void nn_16_stock(SDL_Surface *src, SDL_Texture *dst)
{
	sgi_stock_scalers[0].scaler16(src, dst);
}

const struct Scalers scalers[] =
{
	{ 1 * vga_width, 1 * vga_height, nn_16_stock, nn_32_stock, "1x" },
	{ 2 * vga_width, 2 * vga_height, nn_16_stock, nn_32_stock, "2x" },
	{ 3 * vga_width, 3 * vga_height, nn_16_stock, nn_32_stock, "3x" },
	{ 4 * vga_width, 4 * vga_height, nn_16_stock, nn_32_stock, "4x" },
};
const uint scalers_count = COUNTOF(scalers);

/*
 * Names that no longer exist map to the zoom factor of the same size.
 *
 * Without this, an opentyrian.cfg written by an older build -- or upstream's
 * own default, which config.c sets to "Scale2x" before reading the file --
 * would match nothing, leave `scaler` at 0, and silently drop the player to 1x.
 * A config that said Scale2x wanted a 640x400 picture, so 2x is the honest
 * reading of it, and the file is rewritten with the new name on exit.
 */
void set_scaler_by_name(const char *name)
{
	static const struct { const char *from, *to; } aliases[] =
	{
		{ "None",    "1x" },
		{ "Scale2x", "2x" },
		{ "hq2x",    "2x" },
		{ "Scale3x", "3x" },
		{ "hq3x",    "3x" },
		{ "hq4x",    "4x" },
	};

	for (uint i = 0; i < COUNTOF(aliases); ++i)
	{
		if (SDL_strcmp(name, aliases[i].from) == 0)
		{
			name = aliases[i].to;
			break;
		}
	}

	for (uint i = 0; i < scalers_count; ++i)
	{
		if (SDL_strcmp(name, scalers[i].name) == 0)
		{
			scaler = i;
			return;
		}
	}
}
