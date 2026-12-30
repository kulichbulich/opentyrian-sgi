/*
 * Frame rate ceiling.
 *
 * The game paces itself from an emulated x86 PIT: nortsong.c's wait_delay()
 * sleeps until `frameCountMax * delaySpeed * pitPeriod` has elapsed, so the
 * frame rate is a *game setting*, not a property of the machine. config.c's
 * JE_setNewGameSpeed() picks the two factors from the Game Speed menu:
 *
 *      mode              delaySpeed   frameCountMax    fps
 *      Slug Mode           0x5300           4          14.0
 *      Slower              0x4300           3          23.2
 *      Slow / Normal       0x4300           2          34.8
 *      Pentium Hyper       0x3000           2          48.6   <- the old ceiling
 *      (hotkey turbo)      0x2000           2          72.8
 *
 * SGI_MAX_FPS replaces that ceiling with one of our own. Anything the game asks
 * for that is *faster than Normal* is pinned to exactly SGI_MAX_FPS, and any
 * mode at all that would exceed SGI_MAX_FPS is slowed to it. Normal and the
 * slower modes are otherwise left alone -- Slug Mode exists on purpose and
 * "cap the maximum" must not mean "make everything run at the maximum".
 *
 * At the default of 60 that makes Pentium Hyper 60 fps instead of 48.6 and
 * brings the hotkey turbo down from 72.8, so nothing in the game exceeds 60.
 *
 * *** This changes how fast the game plays, not just how often it draws. ***
 * In Tyrian the two are the same clock: every enemy, shot and star moves per
 * tick. That is exactly what the Game Speed menu has always done -- Pentium
 * Hyper is 40% faster than Normal, and this makes the fastest setting 23%
 * faster again. If the intent were only to bound the presentation rate without
 * touching gameplay, this is the wrong lever and it would have to go in the
 * SDL_RenderPresent hook instead.
 *
 * Known gap, stated rather than papered over: fonthand.c sets frameCountMax to
 * 0 in two places, which means "do not wait at all". Those paths are text
 * effects, they last a fraction of a second, and no ceiling expressed in terms
 * of delaySpeed can reach them -- there is nothing to scale. Enforcing the
 * limit there would need a sleep in the present hook, which was considered and
 * rejected: SDL_Delay's granularity on this target is coarse enough that
 * rounding a 16.67 ms budget up would cost more frames than the text paths ever
 * gain.
 *
 * How the redirect works, following the nn_32 pattern already used here:
 * nortsong.c is compiled with -D'setDelaySpeed(s)=sgi_stock_set_delay_speed(s)',
 * so *its* definition takes that name, while every other translation unit gets
 * the macro in compat/sgi_compat.h and calls the wrapper below. The prototype in
 * nortsong.h is rewritten to match on both sides, so no declaration is needed
 * beyond the one for the renamed original.
 *
 * This translation unit is compiled WITHOUT the -include of sgi_compat.h, so
 * setDelaySpeed is not a macro here and the name below is the real definition.
 */
#include <SDL3/SDL.h>

#include "nortsong.h"

/* nortsong.c's, under the name the Makefile's -D gives it. */
extern void sgi_stock_set_delay_speed(Uint16 speed);

/* nortsong.c:43, duplicated because it is static there. The period of the x86
   programmable interval timer, in milliseconds. */
static const double pit_period_ms = (12.0 / 14318180.0) * 1000.0;

/* JE_setNewGameSpeed()'s value for Normal and Slow; the boundary between the
   modes that are meant to be fast and the ones that are meant not to be. */
#define NORMAL_DELAY_SPEED 0x4300

void
sgi_set_delay_speed(Uint16 speed)
{
	/* frameCountMax == 0 means no wait at all; there is no period to adjust,
	   and dividing by it would be a fine way to end the process. */
	if (frameCountMax > 0)
	{
		const double want =
			(1000.0 / (double)SGI_MAX_FPS) / (double)frameCountMax / pit_period_ms;

		/* Not round(): this file is compiled without sgi_compat.h's redirect,
		   and round() is one of the functions an older IRIX 6.5 does not have
		   (PORTING.md Bug #11). +0.5 on a known-positive value is the same
		   thing here and needs no libm at all. */
		if (want >= 1.0 && want <= 65535.0)
		{
			const Uint16 limit = (Uint16)(want + 0.5);

			/* Larger delaySpeed == longer period == fewer frames. So a mode
			   below NORMAL_DELAY_SPEED is one asking to run fast, and gets
			   pinned to the limit whichever side of it that lands; a mode above
			   it is only ever slowed down, never sped up. */
			if (speed < NORMAL_DELAY_SPEED || speed < limit)
				speed = limit;
		}
	}

	sgi_stock_set_delay_speed(speed);
}
