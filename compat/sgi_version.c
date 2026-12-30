/*
 * SGI/IRIX port version banner, hooked in by the macro in compat/sgi_compat.h so
 * that opentyrian2000-master/src stays untouched:
 *
 *   sgi_sdl_init_verbose()  - prints what this build is, then calls SDL_Init().
 *
 * opentyr.c calls SDL_Init(0) exactly once, at line 761, immediately after its
 * own welcome banner and before anything else happens -- so wrapping it puts the
 * report where a reader expects it, next to the `video:` and `audio:` lines the
 * other hooks emit later.
 *
 * The version values come from sgi_version.h, which the Makefile generates into
 * $(OBJDIR) and rewrites only when they actually change. This is the only
 * translation unit that includes it, which is the point: a new commit changes
 * SGI_PORT_VERSION, and only this file has to be recompiled.
 *
 * This translation unit is deliberately compiled WITHOUT the -include of
 * sgi_compat.h (see the Makefile), so the SDL_Init called below is the real one
 * and not the macro that got us here.
 */
#include <SDL3/SDL.h>

#include "sgi_version.h"

#include <stdio.h>

bool
sgi_sdl_init_verbose(SDL_InitFlags flags)
{
    /* Line 1: what this build is. SGI_COMMIT_DATE is the *commit* date, not the
       build date -- a build timestamp would make otherwise identical builds
       differ, and byte-identical rebuilds of one commit are worth keeping. */
    printf("sgi: opentyrian-sgi %s (%s), commit %s\n",
           SGI_PORT_VERSION, SGI_BUILD_TYPE, SGI_COMMIT_DATE);

    /* Line 2: which SDL is statically linked in. The version macros are SDL's
       own compile-time ones, so they describe the headers this was built
       against; the revision is the submodule commit, which is what actually
       identifies the fix set (see SDL-CHANGES.md). */
    printf("sgi: SDL3 %d.%d.%d, submodule %s\n",
           SDL_MAJOR_VERSION, SDL_MINOR_VERSION, SDL_MICRO_VERSION,
           SGI_SDL_REVISION);

    /* stdout is a pipe or a file often enough on this target (the emulator's
       serial console, a redirect into a log) that it may be fully buffered, and
       an early SDL failure would then discard both lines. */
    fflush(stdout);

    return SDL_Init(flags);
}
