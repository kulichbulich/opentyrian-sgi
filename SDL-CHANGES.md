# Changes made to `Library/sdl2-irix`

Every modification this port relies on in the vendored SDL2 tree, why it exists,
and how to tell it is still there.

**Why this file exists separately.** `Library/sdl2-irix` is a sibling repository
with **no `.git`**, so there is no diff to consult and no history to blame — a
rebase, a re-export, or a fresh copy silently reverts everything below, and the
symptoms reappear far from the cause (three of these surface as an unrelated
"Couldn't find matching render driver"). PORTING.md tells the story of how each
bug was found; this file is the checklist.

**Scope.** Only `Library/sdl2-irix` is covered. Changes to the game live in
`compat/`, and the game's own sources are never touched — see CLAUDE.md.

## Index

| # | file(s) | change | needed for |
| --- | --- | --- | --- |
| A1 | `build-scripts/mkinstalldirs`, `updaterev.sh` | recreated; they were missing outright | any build at all |
| A2 | `video/x11/SDL_x11modes.c` | `case 8:` returned a `SDL_PixelType`, not a pixel format | 8-bit |
| A3 | `timer/unix/SDL_systimer.c` | `SDL_GetTicks()` was on IRIX's wrapping cycle counter | **everything** — random freezes |
| A4 | `video/x11/SDL_x11window.{c,h}`, `SDL_x11framebuffer.c` | writable colormap for PseudoColor + push the surface palette when it changes | 8-bit |
| A5 | `video/x11/SDL_x11modes.c` | do not select a visual SDL cannot name | 8-bit |
| A6 | `video/x11/SDL_x11modes.c` | stop discarding screens whose mode is indexed | 8-bit |

**A2, A4, A5 and A6 are one chain, not four independent fixes.** Each was hidden
behind the one before it, and each intermediate state failed in a way that named
something else entirely:

| with | symptom |
| --- | --- |
| none of them | `Couldn't find matching render driver` |
| A2 | same message, different cause (visual chosen was 8-bit TrueColor) |
| A2 + A5 | `No available displays` — *looks like a regression*, is actually progress |
| A2 + A5 + A6 | works, but every colour wrong / unsettable without A4 |

So **reverting any one of them breaks 8-bit output in a way that points at the
wrong layer.** If 8-bit ever stops working after touching this tree, check all
four before believing any single error message. Note also that A5 and A6 are
*different edits to the same file*.

Two of them are worth stressing separately: **A3 is not about 8-bit at all** and
is required on every display depth and on real hardware — it was the cause of
every unexplained freeze in this port. **A1 is required to build.**

**Guiding principle used throughout** (from PORTING.md §0b): generic fixes that
benefit any build of SDL go **into the vendored tree**; anything IRIX/N32-specific
goes into the disposable working copy that `build-sdl2.sh` creates under
`build/sdl2/src/`, so it can never contaminate the vendored sources.

After changing anything here, rebuild **all three stages** — and note that
`build-sdl2.sh` wipes `lib/`, so Stage 1b must follow it:

```sh
./build-sdl2.sh && ./build-sdl2_net.sh && make
```

`make` alone is not enough even for a pure SDL change, and also not the whole
story: `$(TARGET)` depends on `$(SDL2_LINK_LIBS)` precisely so that a rebuilt
`libSDL2.a` forces a relink. Before that dependency existed, an SDL fix could be
built and deployed while the running binary still contained the old SDL.

---

## A. Permanent changes in the vendored tree

### A1. `build-scripts/mkinstalldirs`, `build-scripts/updaterev.sh` — recreated

**Missing outright.** `Makefile.in` references both, but neither survived
whatever export produced this tree, so `make install` fails.

Recreated from upstream SDL2 conventions: `mkinstalldirs` is a portable
`mkdir -p`; `updaterev.sh` is a no-op outside a git checkout, leaving the
already-committed `include/SDL_revision.h` alone.

Generic missing infrastructure, needed by every build regardless of target.
*(PORTING.md §0b #1.)*

### A2. `src/video/x11/SDL_x11modes.c` — wrong enum for 8-bit indexed visuals

`X11_GetPixelFormatFromVisualInfo()` returned **`SDL_PIXELTYPE_INDEX8`** for
`case 8:` — a member of the small `SDL_PixelType` enum, used only as a *component*
inside the packed `SDL_PixelFormatEnum` encoding, not a pixel format at all. The
neighbouring `case 4:`/`case 1:` branches were correct.

```c
case 8:
    return SDL_PIXELFORMAT_INDEX8;   /* was: SDL_PIXELTYPE_INDEX8 */
```

The only sanity check downstream is `if (*format == SDL_PIXELFORMAT_UNKNOWN)`,
which this bogus non-zero value sails through, so it propagated until renderer
setup failed with the generic *"Couldn't find matching render driver"*.

Hit on the very first run inside the emulator, whose default visual was depth-8
PseudoColor. *(PORTING.md Bug #7.)*

### A3. `src/timer/unix/SDL_systimer.c` — `SDL_GetTicks()` on a wrapping clock

**The worst bug in this port.** Upstream picks `CLOCK_MONOTONIC_RAW`, else
`CLOCK_MONOTONIC`. IRIX 6.5 has *neither* — `sys/ptimers.h` defines exactly
`CLOCK_REALTIME`, `CLOCK_SGI_CYCLE` and `CLOCK_SGI_FAST` — and the port had been
pointed at `CLOCK_SGI_CYCLE`, which reads like the obvious "monotonic" choice.

It is the free-running **hardware cycle counter**, and it **wraps**; its width is
a runtime property (`syssgi(SGI_CYCLECNTR_SIZE)`) and narrow on Indy-class
hardware. `SDL_GetTicks()` subtracts a stored start timespec, so every wrap makes
the difference negative and the `Uint32` result jump arbitrarily:

- forward → every frame deadline already past → the pacing loop spins;
- backward → the next deadline far in the future → everything stalls.

Both look like hangs, in opposite directions, and because the audio thread is
also on `SDL_GetTicks()` the music kept playing throughout — which is why this
was mistaken for a video problem for days.

```c
#if HAVE_CLOCK_GETTIME
#ifdef CLOCK_MONOTONIC_RAW
#define SDL_MONOTONIC_CLOCK CLOCK_MONOTONIC_RAW
#elif defined(CLOCK_MONOTONIC)
#define SDL_MONOTONIC_CLOCK CLOCK_MONOTONIC
#else
#define SDL_MONOTONIC_CLOCK CLOCK_REALTIME   /* CLOCK_SGI_CYCLE wraps */
#endif
#endif
```

`CLOCK_REALTIME` is settable in principle, so not strictly monotonic — but
nothing sets the clock during a run, and a rare step beats a guaranteed periodic
wrap. **Still required on real hardware:** `CLOCK_SGI_CYCLE` wraps there too.

Verify (the whole bug is one macro expanding to the wrong constant, and
`CLOCK_REALTIME` is 1):

```sh
mips-sgi-irix6n32-objdump -d build/sdl2/src/build/SDL_systimer.o | grep -c "li.*a0,1"
# expect 6 -- SDL_TicksInit, SDL_GetTicks and SDL_GetPerformanceCounter each
# reach clock_gettime from two paths. Measured: 6.
```

*(PORTING.md Bug #8.)*

### A4. `src/video/x11/SDL_x11window.c` + `SDL_x11window.h` + `SDL_x11framebuffer.c` — writable colormap for PseudoColor

An indexed window is useless without a writable colormap, and SDL2 never gives it
one. `X11_CreateWindow()` created the colormap `AllocAll` **only for
`DirectColor`** (the class whose gamma ramp SDL implements by rewriting colormap
entries); everything else, PseudoColor included, got read-only `AllocNone`.

Fine for TrueColor, fatal for PseudoColor: `X11_CreateWindowFramebuffer` hands
back an `SDL_PIXELFORMAT_INDEX8` surface with an `SDL_Palette` attached, an
application may call `SDL_SetPaletteColors` on it all it likes — and **no path
anywhere in SDL2 pushes that palette to the X colormap**, which could not have
accepted it anyway.

Three parts:

1. **`SDL_x11window.c`** — create the colormap `AllocAll` for `PseudoColor` as
   well as `DirectColor`. The ramp-filling loop below stays DirectColor-only: it
   is built from that class's separate per-channel masks and is meaningless for
   PseudoColor, whose entries are arbitrary RGB triples. A PseudoColor colormap
   is left uninitialised and filled by the first palette update.
   `X11_SetWindowFullscreen`'s `XInstallColormap`/`XUninstallColormap` pair is
   extended the same way.
2. **`SDL_x11window.h`** — new `Uint32 colormap_palette_version` in
   `SDL_WindowData`, the last palette version pushed out.
3. **`SDL_x11framebuffer.c`** — new `X11_SyncFramebufferPalette()`, called at the
   top of `X11_UpdateWindowFramebuffer()`. It compares the window surface's
   `SDL_Palette::version` against that cache and, when it moved, reissues
   `XStoreColors` for all 256 entries. Using the version field keeps the
   no-change case (ordinary gameplay) down to two integer loads while still
   catching a palette rewritten every single frame, which is what fades do.

This matters on **real hardware**, not just as an optimisation: depth-8
PseudoColor is the default visual on a stock Indy, so without this the 8-bit path
does not work at all. *(PORTING.md Bug #9; the game side is "8-bit palette
output" in CLAUDE.md, which selects itself at runtime.)*

### A5. `src/video/x11/SDL_x11modes.c` — do not pick a visual SDL cannot describe

`get_visualinfo()` matches by class, deepest colour first:
DirectColor → TrueColor → PseudoColor → StaticColor. Right from 15 bpp up,
actively harmful at depth 8: the SGI X server exports an 8-bit **TrueColor**
visual (`0x25`) beside the PseudoColor one, TrueColor is tried first and wins —
and SDL has exactly one 8-bit packed format, `RGB332`, so unless that visual's
masks are precisely `0xE0`/`0x1C`/`0x03`, `X11_GetPixelFormatFromVisualInfo`
returns `SDL_PIXELFORMAT_UNKNOWN`. Nothing downstream reconsiders, so the
unusable visual reached `X11_CreateWindowFramebuffer` and failed there.

New `match_usable_visual()` wraps `X11_XMatchVisualInfo` and additionally
requires the result to map to a known pixel format. Kept general rather than
special-casing depth 8, so any future class/depth/mask combination SDL cannot
represent is skipped too.

**With a fallback second pass** that repeats upstream's unchecked matching. A
first version without it turned a late, specific failure into
`No available displays` at `SDL_Init` — strictly worse and far more confusing.
*A filter must never leave things worse than no filter at all.*

Workaround without rebuilding, useful for confirming a diagnosis:
`get_visualinfo()` honours `SDL_VIDEO_X11_VISUALID`, so
`SDL_VIDEO_X11_VISUALID=0x23 ./opentyrian2000.bin` forces a specific visual.

*(PORTING.md Bug #10.)*

### A6. `src/video/x11/SDL_x11modes.c` — stop discarding screens with indexed modes

The one that actually blocked 8-bit output, and the reason A5 alone made things
*look* worse. `X11_InitModes()` contained:

```c
mode.format = X11_GetPixelFormatFromVisualInfo(data->display, &vinfo);
if (SDL_ISPIXELFORMAT_INDEXED(mode.format)) {
    /* We don't support palettized modes now */
    SDL_free(displaydata);
    continue;
}
```

So SDL2 rejects indexed displays during screen enumeration. On a machine whose
only usable visual is indexed — a stock 8-bit Indy — that discards every screen
and `SDL_Init` fails with **"No available displays"**, which names nothing.

The sequence was instructive: before A5, SDL picked the unusable 8-bit TrueColor
visual, the screen survived this check, and the failure appeared later as
"Unknown window pixel format". After A5 correctly chose PseudoColor, the screen
hit *this* line instead and vanished. The fix looked like a regression when it
was actually uncovering the next layer.

The rejection is now removed. Upstream's comment predates this tree having any
palette support; with A4's writable colormap and surface-palette push, and the
INDEX8 mapping from A2, an indexed display mode is usable. Anything that
genuinely cannot cope now fails where the error names the cause, instead of the
whole screen disappearing at init.

Note this also documents a distinction worth remembering: the **display mode**
format and the **window surface** format are not the same thing, which is why
`compat/sgi_sdl_hooks.c` deliberately reads the window surface rather than
`SDL_GetWindowPixelFormat()`.

---

## B. Diagnostics currently compiled in

Not bug fixes. They exist because the failures above are invisible from outside —
`SDL_CreateRenderer` overwrites the real error with its own generic one, so
without these the actual cause never reaches the user. **Remove or gate these
before any upstream submission**, and reconsider them once the 8-bit path is
settled; they cost a little startup output and nothing per frame.

| file | what it prints | why |
| --- | --- | --- |
| `SDL_x11framebuffer.c` | `x11: window framebuffer WxH, MIT-SHM in use` / `... NOT in use` | The only way to tell: SDL `shmctl(IPC_RMID)`s the segment right after attaching, so `ipcs -m` shows nothing either way. Settled whether frames cross the X socket. |
| `SDL_x11framebuffer.c` | `x11: window visual id …, class N, depth N -> FORMAT` | Identifies the visual/format disagreement behind A5 at a glance. Class 3 is PseudoColor, 4 is TrueColor. |
| `SDL_x11framebuffer.c` | `x11: framebuffer failed: …` | Distinguishes the three early failure returns, which otherwise all surface identically. |
| `SDL_x11modes.c` | `x11: default depth N, M visual(s)` + one line per visual with masks and mapped format | One-time inventory. Which visual SDL lands on decides the whole rendering path. |
| `SDL_video.c` | `framebuffer: driver CreateWindowFramebuffer failed: …`, `no masks for …`, `CreateRGBSurfaceFrom(...) failed: …` | Recovers the real error that `SDL_CreateRenderer` throws away. |

To find them all: `grep -rn 'SDL_Log(' src/video/x11/ src/video/SDL_video.c`. The
two in `SDL_x11framebuffer.c`'s MIT-SHM paths predate the rest and answer a
question nothing else can (see the table); the others were added to diagnose A5
and A6 and can go once those are settled. The one-time visual inventory in
`get_visualinfo()` is the most useful of them on unfamiliar hardware — it prints
every visual the server offers with its masks and the format SDL maps it to,
which is the first thing worth knowing on a machine this port has not run on.

---

## C. Applied only to the disposable working copy

These live in [`build-sdl2.sh`](build-sdl2.sh) as `sed` patches or `configure`
overrides against `build/sdl2/src/`, **not** in the vendored tree, because they
are IRIX/N32-specific and would be wrong for any other target. Nothing to check
in `Library/sdl2-irix` for these — check `build-sdl2.sh` instead.

| what | why |
| --- | --- |
| **In-tree build** (`build-sdl2.sh` copies the tree and builds inside it) | SDL2's public headers `#include "SDL_config.h"` with *quotes*, and GCC searches the including file's own directory first — so an out-of-tree build always found the tree's stale committed `SDL_config.h` from some earlier native run, silently reintroducing macOS/BSD `HAVE_*` results. Confirmed with `gcc -H`. *(§0b #2.)* |
| `src/events/SDL_quit.c`: cast handlers to `void (*)(void)` | The sysroot's `sys/signal.h` declares `signal()`/`sa_handler` K&R-style under `_SGIAPI`, not POSIX's `void (*)(int)`. A hard compile error. The MIPS ABI passes the `int` in a register regardless, so the cast is safe and standard on IRIX. *(§0b #3.)* |
| `src/stdlib/SDL_getenv.c`: guard `unsetenv()` with `#if defined(HAVE_UNSETENV)` | The fallback path calls it unconditionally, inconsistently with every other `HAVE_*` use in the file. Safe to skip: the following `putenv("name=value")` replaces an existing entry per POSIX. *(§0b #4.)* |
| `ac_cv_func_{copysignf,scalbn,scalbnf,wcslen,wcsstr,wcscmp,wcsncmp,_ltoa,_ultoa,iconv}=no` | `AC_CHECK_FUNCS` is a **link-only** probe with no header, so it found symbols that exist in `libc.so`/`libm.so` but whose prototypes IRIX's headers do not expose under this build's feature-test macros — every one an "implicit declaration" error later. Forcing `no` makes SDL use its own bundled portable versions, which is exactly what those `HAVE_*` guards are for. *(§0b #5.)* |

---

## D. Reverted — do not reintroduce

**`XSync` → `XFlush` in `X11_UpdateWindowFramebuffer`** (was
`-DSDL_X11_FLUSH_NO_SYNC`). Implemented, measured, reverted; the knob no longer
exists in `build-sdl2.sh`.

The guest is **uniprocessor**, so the X server's drawing happens on the same CPU
either way — only the blocking hand-off disappears, worth a few percent at best.
Against that it opens a real tearing window: `XShmPutImage` has the server read
the shared image directly, so without the sync frame N+1 can be written while
frame N is still being read. Doing it properly needs
`XShmPutImage(..., send_event=True)` plus waiting for `ShmCompletion` at the top
of the function, which also needs `XShmGetEventBase` and `XIfEvent` added to
`SDL_x11sym.h`. Not worth it.

---

## E. Checklist after a rebase or a fresh copy

```sh
S=../../Library/sdl2-irix        # adjust to taste
test -f $S/build-scripts/mkinstalldirs && echo "A1 ok"
grep -q "SDL_PIXELFORMAT_INDEX8" $S/src/video/x11/SDL_x11modes.c        && echo "A2 ok"
grep -q "CLOCK_SGI_CYCLE"        $S/src/timer/unix/SDL_systimer.c       && echo "A3 ok"
grep -q "colormap_palette_version" $S/src/video/x11/SDL_x11window.h     && echo "A4 ok"
grep -q "X11_SyncFramebufferPalette" $S/src/video/x11/SDL_x11framebuffer.c && echo "A4 ok"
grep -q "match_usable_visual"    $S/src/video/x11/SDL_x11modes.c        && echo "A5 ok"
grep -q "We don't support palettized modes now" $S/src/video/x11/SDL_x11modes.c \
  || echo "A6 ok"
```

Run it from this project's directory. Two of these greps are weak and need a
human look: A3's matches the explanatory comment as well as the fix, so confirm
with the `objdump` count above, and A2's symbol appears in several unrelated
places — read the `case 8:` branch itself. A5 and A6 are separate edits to the
same file, so passing one says nothing about the other.

**If 8-bit output breaks, check all of A2/A4/A5/A6 before trusting the error
message** — see the chain in the Index.

All of A2, A4 and A5 are **generic X11-backend bugs**, not IRIX-specific, and are
candidates for upstream once the diagnostics in section B are stripped.
