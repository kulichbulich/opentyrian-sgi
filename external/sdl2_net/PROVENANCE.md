# SDL_net — vendored, frozen

Six files implementing the classic SDL_net 2.x API, which is what the game's
`network.c` actually calls.

## Where they came from

`opentyrian2000-master-esp/components/SDL3_net` — the ESP32 port's bundled
copy. Despite the directory name those sources implement the **SDL_net 2.x**
API, not SDL3's; only the include line needed retargeting:

```c
#include <SDL3/SDL.h>   ->   #include "SDL.h"
```

resolved via `-I<stage>/include/SDL2`. **That change is already applied to the
copy here** (`SDL_net.h` line 40), so `build-sdl2_net.sh` no longer patches
anything at build time.

Copyright headers: Sam Lantinga 1997-2022, Simeon Maxein 2012. zlib license,
same as SDL itself.

## Why vendored rather than a submodule

Two reasons, and the second is the decisive one.

1. It is frozen. One line was ever changed and no upstream is being tracked,
   so there is nothing to rebase and a submodule pin would buy nothing.

2. **The source tree it came from no longer exists.** `build-sdl2_net.sh`
   used to copy these files out of a sibling `Game/opentyrian2000-master-esp/`
   directory at build time; that directory has since been deleted, which left
   the network build silently broken -- the script would have failed at its
   first `cp`. These six files survived only inside the disposable
   `build/sdl2_net/` working directory of the previous checkout, which
   `make clean` does not remove but nothing guarantees either.

The second point is worth remembering as a general lesson: a build step that
reaches outside the repository is a dependency nobody is versioning, and it
breaks quietly whenever the thing it reaches for moves.

## Rebuilding

`./build-sdl2_net.sh` copies these into `build/sdl2_net/` and cross-compiles
`libSDL2_net.a` into `lib/lib/`. Stage 1 (`./build-sdl2.sh`) must run first --
it wipes `lib/`, so this stage always follows it, never precedes it.

Not needed at all for `make WITH_NETWORK=0`.
