/*
 * compat/sgi_args.c -- command-line options this port adds.
 *
 * Two of them. --modeswitch makes fullscreen change the video mode; see
 * compat/sgi_modeswitch.c for why that has to be asked for.
 *
 * --fps turns on the frame rate counter. It is off by default because the
 * counter writes a line to stdout every SGI_FPS_COUNTER milliseconds forever,
 * and on a machine you are actually playing on that is just noise scrolling
 * past. The counter exists to answer questions about performance, so it should
 * be asked.
 *
 * HOW THIS GETS IN WITHOUT TOUCHING params.c: the game's option table is a
 * `const Options options[]` *local to JE_paramCheck()*, so there is no symbol,
 * macro or wrapper that can reach it -- the same dead end as the Setup menu.
 * But JE_paramCheck() itself is a function with a parameter list, so the trick
 * used for nn_32 and setDelaySpeed works: params.c is compiled with
 * -D'JE_paramCheck(a,b)=sgi_stock_param_check(a,b)', which renames its
 * definition and the declaration it sees in params.h, while opentyr.c -- built
 * without that -D -- still calls JE_paramCheck and therefore lands here.
 *
 * So this function takes the port's own options out of argv and hands the rest
 * to the game's parser, which never learns they existed. Rewriting argv in
 * place is safe: parse_args() already permutes it.
 */

#include "SDL.h"

#include <stdio.h>

#include "sgi_hooks.h"

extern void sgi_stock_param_check(int argc, char *argv[]);

static SDL_bool fps_enabled;

SDL_bool sgi_fps_enabled(void)
{
	return fps_enabled;
}

/* Accept the long form the game's other options use, and the bare word, which
   is what anyone actually types. `-fps` is deliberately not accepted: the
   game's short options are single letters, so it would read as -f -p -s, and
   quietly enabling one thing while disabling sound is worse than an error. */
static SDL_bool is_fps_option(const char *arg)
{
	return (SDL_strcmp(arg, "--fps") == 0 ||
	        SDL_strcmp(arg, "fps") == 0) ? SDL_TRUE : SDL_FALSE;
}

static SDL_bool is_modeswitch_option(const char *arg)
{
	return (SDL_strcmp(arg, "--modeswitch") == 0 ||
	        SDL_strcmp(arg, "modeswitch") == 0) ? SDL_TRUE : SDL_FALSE;
}

static SDL_bool is_help_option(const char *arg)
{
	return (SDL_strcmp(arg, "-h") == 0 ||
	        SDL_strcmp(arg, "--help") == 0) ? SDL_TRUE : SDL_FALSE;
}

void JE_paramCheck(int argc, char *argv[])
{
	int kept = 0;

	for (int i = 0; i < argc; ++i)
	{
		if (i > 0 && is_fps_option(argv[i]))
		{
			fps_enabled = SDL_TRUE;
			continue;   /* consumed here; the game's parser never sees it */
		}

		if (i > 0 && is_modeswitch_option(argv[i]))
		{
			sgi_modeswitch_enable(argv[0]);
			continue;
		}
		if (i == 1 && argc == 3 && SDL_strcmp(argv[1], SGI_MODESWITCH_RESTORE) == 0)
			sgi_modeswitch_restore(argv[2]);

		/* The game's -h handler ends in exit(0), so anything this port wants
		   in the help has to be printed before delegating. Labelled, because a
		   reader should be able to tell which options are upstream's. */
		if (i > 0 && is_help_option(argv[i]))
		{
			printf("Additional options in this SGI port:\n"
			       "  --fps, fps                   Report frame rate to stdout\n"
			       "  --modeswitch                 Fullscreen changes the video mode to the\n"
			       "                               smallest one the picture fits in\n"
			       "\n");
			fflush(stdout);
		}

		argv[kept++] = argv[i];
	}

	argv[kept] = NULL;

#ifndef SGI_FPS_COUNTER
	if (fps_enabled)
	{
		printf("sgi: --fps ignored, this build has no frame counter"
		       " (built with FPS_COUNTER=0)\n");
		fflush(stdout);
		fps_enabled = SDL_FALSE;
	}
#endif

	sgi_stock_param_check(kept, argv);
}
