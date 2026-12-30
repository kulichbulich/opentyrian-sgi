# Porting OpenTyrian2000 to SGI / IRIX 6.5 (MIPS N32)

> **This describes the port up to release 1.1, which used SDL 2.0.14.** Since
> 2026-12-30 it uses SDL3; `external/sdl2-irix`, `external/sdl2_net` and the
> `build-sdl2*.sh` scripts are gone (they are in the tag `1.1`). What was found
> out about IRIX still holds.

This directory holds the recipe and build scaffolding for running **OpenTyrian2000**
on an SGI Indy (IRIX 6.5) under the MAME emulator in this repository.

The port is a **two-stage cross-compilation** performed on the Linux host with the
`mips-sgi-irix6n32` toolchain (the same one used by [`Develop/test`](../../Develop/test/Makefile)):

1. **Stage 1**  — cross-build the IRIX SDL2 port in [`Library/sdl2-irix`](../../Library/sdl2-irix)
   into a static `libSDL2.a`.
1. **Stage 1b** — cross-build `libSDL2_net.a` (network multiplayer) from the bundled
   net sources.
2. **Stage 2**  — cross-build the game, linking it against both static libs.

The resulting `opentyrian2000.bin` is an IRIX N32 MIPS executable that runs inside
the emulated Indy (or on real hardware).

**Status: implemented and built successfully end-to-end** (all three stages run
clean from scratch, 0 errors/0 warnings on the final game compile). Verified with
`readelf`:

```
Class:   ELF32
Data:    2's complement, big endian
Machine: MIPS R3000
Type:    EXEC (Executable file)
NEEDED:  libsocket.so libnsl.so libX11.so.1 libXext.so libaudio.so
         libdmedia.so libpthread.so libm.so libc.so.1
```

Every dependency matches the design in §0 exactly — no unexpected shared libraries.

---

## Directory layout

This project is **self-contained**: the game source, the game's data files, the
final build artifacts, and every intermediate/disposable build tree all live
under `Game/opentyrian-sgi/` — nothing is read from or written to sibling `Game/`
directories at build time (`Library/sdl2-irix` and
`Game/opentyrian2000-master-esp` are the only external read-only sources, used
once by Stage 1/1b to seed local copies).

```
opentyrian-sgi/
├── cross-env.sh              # toolchain + path config, sourced by every script
├── build-sdl2.sh             # Stage 1  -> lib/lib/libSDL2.a
├── build-sdl2_net.sh         # Stage 1b -> lib/lib/libSDL2_net.a
├── Makefile                  # Stage 2  -> opentyrian2000.bin
├── PORTING.md
├── compat/
│   └── sgi_compat.h          # missing libc/libm prototypes (§0b #6)
├── opentyrian2000-master/    # game SOURCE (self-contained, not read from Game/opentyrian2000-master)
│   └── src/*.c, *.h
├── data/
│   └── tyrian21/             # host-side copy of the freeware Tyrian 2000 data files
├── lib/                      # FINAL build artifacts consumed by the game build
│   ├── include/SDL2/*.h
│   ├── lib/libSDL2.a, libSDL2_net.a, ...
│   └── bin/sdl2-config
├── build/                    # ALL intermediate/auxiliary build trees (disposable)
│   ├── sdl2/src/             # in-tree SDL2 working copy (Stage 1, see bug #2 in §0b)
│   ├── sdl2_net/             # vendored + compiled SDL2_net sources (Stage 1b)
│   └── obj/                  # game object files (Stage 2)
├── opentyrian2000.bin         # final deliverable: IRIX N32 executable
└── opentyrian2000.lst         # its disassembly listing
```

**Rule of thumb:** `lib/` holds things Stage 2 links against; `build/` holds
everything either stage produces along the way; nothing outside `compat/` and
the scripts/Makefile themselves is meant to be hand-edited.

---

## 0. Why this shape

| Concern | Decision | Reason |
|---|---|---|
| SDL provider | Cross-build `Library/sdl2-irix` (SDL 2.0.14, IRIX port) | It already has an **x11 video** backend and a **dmedia audio** backend written for IRIX. No hand-written shim needed. |
| Game sources | Local `opentyrian2000-master/src`, standard (non-ESP) tree | Clean SDL2 code path, compiles out of the box; kept inside this project so it's self-contained (see Directory layout above). |
| Network | Cross-build `SDL2_net` from the bundled net sources | `network.c` uses the classic `SDLNet_*` / `UDPpacket` API; the bundled sources implement exactly that over portable SDL calls + BSD sockets (see §2b). |
| OpenGL | **Disabled** | GLEW is required for GL under IRIX per SDL's `configure`, and it is **not** in the sysroot. The game renders through SDL's **software renderer**, so GL is unnecessary. |
| Threads | SDL's **pthread** backend | `src/thread/irix` is empty; `libpthread.so` is present in the sysroot. |
| ABI / endianness | `-mabi=n32`, **big-endian** | IRIX N32 libraries live in `lib32`; MIPS/IRIX is big-endian (matters for Tyrian's little-endian data — SDL's `SDL_SwapLE*` handle it). |

Verified toolchain / sysroot facts (`SGI_GCC/irix-gcc/irix-gcc65n32-cross/sysroot/usr`):

- `lib32/`: `libX11`, `libXext`, `libaudio`, `libdmedia`, `libpthread`, `libm`,
  `libsocket`, `libnsl` ✔
- `include/X11/Xlib.h` ✔, `include/dmedia/audio.h` ✔, socket headers
  (`sys/socket.h`, `netinet/{in,tcp}.h`, `arpa/inet.h`, `netdb.h`, `net/if.h`) ✔
- No `libSDL2`, no `libSDL2_net`, no `libGLEW` (hence Stages 1/1b, and GL disabled)

**Static linking is only partial, and cannot go further with this sysroot.**
`SGI_GCC/irix-gcc/irix-gcc65n32-cross/sysroot/usr/lib32` ships static `.a`
archives for almost nothing IRIX-system-side — checked directly: `libXext.a`
exists, but `libX11`, `libaudio`, `libdmedia`, `libpthread`, `libm`, `libsocket`,
`libnsl`, and even **`libc` itself** are present only as `.so`/`.so.1`, with no
`.a` counterpart anywhere in the sysroot. A fully static `opentyrian2000.bin`
(no dynamic linker at all) is therefore not buildable from this sysroot,
independent of any Makefile flags — it would require static archives that
simply don't exist here.

What *is* static today: `libSDL2.a` and `libSDL2_net.a` (Stage 1/1b install only
`.a` files into `lib/lib/`, so `-lSDL2 -lSDL2_net` in the game Makefile always
pick the static archive — nothing to change there). Everything else the game
links against (`-lX11 -lXext -laudio -ldmedia -lpthread -lm -lsocket -lnsl`)
resolves to the sysroot's shared objects, `libXext.a` being the only one for
which a static alternative even exists.

---

## 0b. Bugs found and fixed while actually building this

The plan in §0 was correct, but getting Stage 1/2 to actually compile surfaced six
real bugs — none hypothetical, all hit during the real build. Each is fixed either
in a disposable working copy (target-specific, keeps vendored sources pristine) or,
for two of them, directly in the vendored tree (generic, benefits every build of
that library, not just this target).

| # | Where | Bug | Fix | Fixed in |
|---|---|---|---|---|
| 1 | `Library/sdl2-irix/build-scripts/` | `mkinstalldirs` and `updaterev.sh` are referenced by `Makefile.in` but missing from the tree (lost when it was vendored/exported — no `.git` present). | Recreated both from upstream SDL2 conventions (`mkinstalldirs`: portable `mkdir -p`; `updaterev.sh`: no-op outside a git checkout, leaving the already-committed `include/SDL_revision.h` alone). | **Directly in the vendored tree** — generic autotools infra, not IRIX-specific; every future build needs it. |
| 2 | Out-of-tree `configure` | SDL2's public headers (`SDL_assert.h`, `SDL_stdinc.h`, …) `#include "SDL_config.h"` with **quotes**. GCC's quote-include search checks the *including file's own directory* before any `-I` path. Since those public headers live only in the source tree, they always find the tree's own `include/SDL_config.h` — a **stale copy committed from a previous native (non-IRIX) `configure` run** — instead of the freshly generated one in a separate build dir. Confirmed with `gcc -H`. This silently reintroduced macOS/BSD-only `HAVE_*` results (e.g. `HAVE_SYSCTLBYNAME`) that don't apply to IRIX. | Build **in-tree** instead: `build-sdl2.sh` copies `Library/sdl2-irix` into a disposable working copy (`build/sdl2/src/`, via `tar`) and runs `configure`/`make` there, so `configure` overwrites that copy's `include/SDL_config.h` in the same directory the public headers search first. The original `Library/sdl2-irix` is never touched. | Working copy only (`build-sdl2.sh`). |
| 3 | `src/events/SDL_quit.c` | The sysroot's `sys/signal.h` declares `signal()`/`sa_handler` with a K&R-style `void (*)(void)` handler type by default (`_SGIAPI` mode), not POSIX's `void (*)(int)`. Real compile error, not a warning. | Local casts to `(void (*)(void))` at the two call sites — the MIPS ABI passes the `int` arg in a register regardless of the declared prototype, so this is safe and is the standard fix used by portable Unix software on IRIX. | Working copy only (`sed` patch in `build-sdl2.sh`). |
| 4 | `src/stdlib/SDL_getenv.c` | The `HAVE_GETENV && HAVE_PUTENV && !HAVE_SETENV` fallback path calls `unsetenv()` **unconditionally**, with no `#if defined(HAVE_UNSETENV)` guard — inconsistent with every other `HAVE_*` use in the file. `configure` correctly detects `unsetenv` as unavailable; the `.c` file just doesn't check. | Wrapped the call in `#if defined(HAVE_UNSETENV) ... #endif`. Safe: the following `putenv("name=value")` replaces an existing entry per POSIX semantics anyway. | Working copy only (`sed` patch in `build-sdl2.sh`). |
| 5 | `configure`'s `AC_CHECK_FUNCS` | `copysignf`, `scalbn`, `scalbnf`, `wcslen`, `wcsstr`, `wcscmp`, `wcsncmp`, `_ltoa`, `_ultoa`, `iconv` all reported `yes` — but `AC_CHECK_FUNCS` is a **link-only** probe with no header included, so it found real symbols in `libc.so`/`libm.so` that exist but whose prototypes IRIX's headers don't expose under this build's default feature-test macros. Every one produced "implicit declaration" errors when SDL's code actually tried to use them under `#if defined(HAVE_X)`. | Forced each `ac_cv_func_X=no` so SDL falls back to its own bundled portable implementations (already present in the source, guarded by the same `HAVE_X` macros — exactly the mechanism this scenario exists for). | `configure` environment overrides in `build-sdl2.sh` (no source patch needed). |
| 6 | `opentyrian2000-master/src/*.c` (game, not SDL2) | `snprintf`/`vsnprintf` (11 files) and `roundf` (`destruct.c`) are **not declared at all** in the sysroot's `stdio.h`/`math.h`, though both exist as linkable symbols in `libc.so`/`libm.so` (`nm -D`). | Added a small compatibility header ([`compat/sgi_compat.h`](compat/sgi_compat.h)) force-included into every game translation unit via `-include` in the game `Makefile`. | New file, game `Makefile` only — the game's `src/*.c` files themselves are untouched. |

**Guiding principle applied throughout:** genuinely missing, generic infrastructure
(#1) gets fixed in the vendored tree, since it's needed regardless of target.
Everything IRIX/N32-specific (#2–6) is patched into a disposable copy or an
`-include` shim, so `Library/sdl2-irix` and this project's own
`opentyrian2000-master/src/*.c` stay untouched.

### Bug #7 (runtime, found after §6's "unverified" flag came true): wrong enum in X11 8bpp PseudoColor pixel-format mapping

The build-time bugs above were all the issues found getting `opentyrian2000.bin`
to *compile and link*. The first actual run inside `iris` surfaced a genuine
runtime bug in `Library/sdl2-irix` itself: the game printed IRIX's default X
keysym table (proof `SDL_Init`/`SDL_CreateWindow` succeeded), then failed with

```
error: failed to create renderer: Couldn't find matching render driver
```

That message is misleading — `SDL_CreateRenderer` tried the (only) available
driver, software, and it failed inside `X11_CreateWindowFramebuffer`, which asks
`X11_GetPixelFormatFromVisualInfo` (`src/video/x11/SDL_x11modes.c`) to map the
window's X11 visual to an `SDL_PixelFormatEnum`. `xdpyinfo` inside IRIX confirmed
the X server's default visual (id `0x23`) is **8-bit PseudoColor** (`depth of root
window: 8 planes`) — normal for a stock Indy console, not something MAME's
`-gio64_gfx xl24` forced away, and `iris` has no equivalent flag (depth is purely
an IRIX/X-server-side setting).

The `case 4:`/`case 1:` branches right next to it correctly return
`SDL_PIXELFORMAT_INDEX4LSB/MSB` / `SDL_PIXELFORMAT_INDEX1LSB/MSB`, but `case 8:`
returned **`SDL_PIXELTYPE_INDEX8`** — a different, much smaller enum (`SDL_PixelType`,
used only as a component inside the packed `SDL_PixelFormatEnum` encoding), not a
valid pixel format at all. `X11_CreateWindowFramebuffer`'s only sanity check is
`if (*format == SDL_PIXELFORMAT_UNKNOWN)`, which this bogus non-zero value doesn't
trip, so it propagates a garbage format downstream until the framebuffer/renderer
setup ultimately fails — surfacing as the generic "Couldn't find matching render
driver" several layers up.

**Fix** (generic bug in the X11 backend itself, not IRIX/N32-specific — fixed
directly in the vendored tree per the guiding principle above):

`Library/sdl2-irix/src/video/x11/SDL_x11modes.c`, `X11_GetPixelFormatFromVisualInfo`:
```c
case 8:
    return SDL_PIXELFORMAT_INDEX8;   /* was: SDL_PIXELTYPE_INDEX8 */
```

After this fix, re-run **all three stages** (Stage 1 rebuilds `libSDL2.a` from the
corrected vendored tree; Stage 1b/2 just need to relink against it):

```sh
./build-sdl2.sh && ./build-sdl2_net.sh && make
```

### Bug #8 (runtime): `SDL_GetTicks()` built on IRIX's wrapping cycle counter

By far the worst bug in this port, and the hardest to see, because it does not
look like one bug. It presents as **two** unrelated-looking failures, both
intermittent, both after minutes of correct play:

- **Frozen picture, music still playing, input dead.** The emulated CPU is
  running flat out (`perf snapshot` on the iris monitor shows `cycles` climbing)
  but `REX3 GO` is enormous — tens of millions of draw ops per 6 s, a thousand
  times a healthy rate.
- **Everything stalls for a very long time**, with `REX3 GO` at *zero*.

Both are the same root cause pointing in opposite directions.

`SDL_TicksInit()` stores a start `timespec` and `SDL_GetTicks()` subtracts it
from a fresh reading of `SDL_MONOTONIC_CLOCK`. Upstream picks that clock as
`CLOCK_MONOTONIC_RAW`, else `CLOCK_MONOTONIC`. **IRIX 6.5 has neither** —
`sys/ptimers.h` defines exactly `CLOCK_REALTIME`, `CLOCK_SGI_CYCLE` and
`CLOCK_SGI_FAST` — so the port had been pointed at `CLOCK_SGI_CYCLE`, which
reads like the obvious "monotonic" choice.

It is not. `CLOCK_SGI_CYCLE` is the **free-running hardware cycle counter**, and
it **wraps**. Its width is not even fixed: it is a runtime property queried with
`syssgi(SGI_CYCLECNTR_SIZE)`, and on Indy-class hardware it is narrow. Every
wrap makes `now - start` negative, and the `Uint32` result then jumps by an
arbitrary amount:

- jump **forward** → every frame deadline is already in the past → the pacing
  loop never sleeps and spins as fast as it can. That is the huge `REX3 GO`.
- jump **backward** → the next deadline is now far in the future → everything
  waits. That is the zero `REX3 GO`.

Because `nortsong.c`'s `setDelay`/`getDelayTicks` frame pacing *and* the audio
path both sit on `SDL_GetTicks()`, and audio runs on its own thread, the music
kept playing through the spin — which is exactly what made this look like a
video or renderer problem for so long, and sent the first several days of
investigation into the software scaler and the X11 present path.

**Fix** (in `Library/sdl2-irix/src/timer/unix/SDL_systimer.c` — a target
property, but the file is already `#if`-laddered per platform, so it belongs
here rather than in a patch):

```c
#if HAVE_CLOCK_GETTIME
#ifdef CLOCK_MONOTONIC_RAW
#define SDL_MONOTONIC_CLOCK CLOCK_MONOTONIC_RAW
#elif defined(CLOCK_MONOTONIC)
#define SDL_MONOTONIC_CLOCK CLOCK_MONOTONIC
#else
/* IRIX 6.5 has neither; CLOCK_SGI_CYCLE wraps -- see above. */
#define SDL_MONOTONIC_CLOCK CLOCK_REALTIME
#endif
#endif
```

`CLOCK_REALTIME` does not wrap. It is settable in principle, so it is not a
strictly correct monotonic clock — but nothing sets the clock on this target
during a run, and a rare one-off step is enormously less harmful than a
guaranteed periodic wrap.

Verify the fix took, since the whole bug is one macro expanding to the wrong
constant — `CLOCK_REALTIME` is 1, so every `clock_gettime` call site must load
`1` into `a0`:

```sh
mips-sgi-irix6n32-objdump -d build/sdl2/src/build/SDL_systimer.o | grep -c "li.*a0,1"
# expect 6 -- SDL_TicksInit, SDL_GetTicks and SDL_GetPerformanceCounter each
# reach clock_gettime from two paths (the !ticks_started re-init and the main
# body). Measured: 6.
```

Rebuild **all three stages** afterwards. Confirmed fixed in play: the freezes
stopped, and `HAL2 underruns` — which had been in the hundreds of millions —
now stays at **exactly 0** over minute-long measurement windows.

### Bug #9 (runtime): PseudoColor windows get a colormap nothing can write

Found while adding the 8-bit output path (§7). An indexed window is useless
without a writable colormap, and SDL2 never gives it one.

`X11_CreateWindow` (`src/video/x11/SDL_x11window.c`) creates the window's
colormap with `AllocAll` — i.e. writable — **only when the visual class is
`DirectColor`**, because that is the class whose gamma ramp SDL implements by
rewriting colormap entries. Every other class, `PseudoColor` included, falls to
the `else` branch and gets `AllocNone`: a read-only colormap.

That is fine for TrueColor, where there is nothing to write. It is fatal for
PseudoColor. `X11_CreateWindowFramebuffer` will happily hand back an
`SDL_PIXELFORMAT_INDEX8` surface (that is what Bug #7's fix made work), and
`SDL_CreateRGBSurfaceFrom` gives it an `SDL_Palette`, so an application can call
`SDL_SetPaletteColors` on it all it likes — but **no code path anywhere in SDL2
pushes that palette into the X colormap**, and the colormap could not accept it
anyway. The result is an indexed window stuck with whatever the default colormap
happened to contain.

This matters here because depth-8 PseudoColor is the *default* visual on a stock
Indy — exactly what Bug #7 ran into — so on base target hardware the 8-bit path
is not an optimisation but the only path there is.

**Fix**, in two parts, both directly in the vendored tree since this is a generic
X11-backend gap rather than anything IRIX-specific:

- `SDL_x11window.c`: create the colormap with `AllocAll` for `PseudoColor` as
  well as `DirectColor`. The existing ramp-filling loop right below stays
  DirectColor-only — it is built from that class's separate per-channel masks and
  is meaningless for PseudoColor, whose entries are arbitrary RGB triples. A
  PseudoColor colormap is therefore left uninitialised and filled by the first
  palette update. `X11_SetWindowFullscreen`'s `XInstallColormap`/
  `XUninstallColormap` pair is extended the same way.
- `SDL_x11framebuffer.c`: `X11_UpdateWindowFramebuffer` now calls a new
  `X11_SyncFramebufferPalette()` first, which compares the window surface's
  `SDL_Palette::version` against a copy cached in `SDL_WindowData` and, when it
  moved, reissues `XStoreColors` for all 256 entries. Using the version field
  makes the no-change case — ordinary gameplay — two integer loads, while still
  catching a palette rewritten every single frame, which is what fades do.

Rebuild all three stages afterwards.

### Bug #10 (runtime): SDL picks an 8-bit TrueColor visual it cannot describe

Found immediately after Bug #9, on the first run against an 8-bit desktop. The
game died with the same misleading message as Bug #7 —
`failed to create renderer: Couldn't find matching render driver` — but for a
different reason, and only diagnosable after adding a log line, because
`SDL_CreateRenderer` overwrites the real error:

```
x11: window visual id 0x25, class 4, depth 8 -> SDL_PIXELFORMAT_UNKNOWN
framebuffer: driver CreateWindowFramebuffer failed: Unknown window pixel format
```

Class 4 is TrueColor. `xdpyinfo` reports the *default* visual as `0x23`,
PseudoColor, depth 8 — so SDL had chosen a different one.

`get_visualinfo()` (`src/video/x11/SDL_x11modes.c`) picks by class, deepest
colour first:

```c
X11_XMatchVisualInfo(display, screen, depth, DirectColor, vinfo) ||
X11_XMatchVisualInfo(display, screen, depth, TrueColor,   vinfo) ||
X11_XMatchVisualInfo(display, screen, depth, PseudoColor, vinfo) ||
X11_XMatchVisualInfo(display, screen, depth, StaticColor, vinfo)
```

That order is right from 15 bpp up. At depth 8 it is actively harmful: the SGI X
server exports an 8-bit **TrueColor** visual (`0x25`) alongside the PseudoColor
one, TrueColor is tried first and wins — and SDL has exactly one 8-bit packed
format, `RGB332`, so unless that visual's masks are precisely
`0xE0`/`0x1C`/`0x03`, `X11_GetPixelFormatFromVisualInfo` returns
`SDL_PIXELFORMAT_UNKNOWN`. The PseudoColor visual standing right beside it would
have mapped cleanly to `SDL_PIXELFORMAT_INDEX8` and given a full 256-entry
palette as well.

Nothing downstream reconsiders the choice, so the unusable visual travelled all
the way to `X11_CreateWindowFramebuffer`.

**Fix** (again generic, so again in the vendored tree): rather than reordering
the classes, refuse any visual SDL cannot name.

```c
static SDL_bool
match_usable_visual(Display * display, int screen, int depth, int class,
                    XVisualInfo * vinfo)
{
    if (!X11_XMatchVisualInfo(display, screen, depth, class, vinfo)) {
        return SDL_FALSE;
    }
    return X11_GetPixelFormatFromVisualInfo(display, vinfo) !=
           SDL_PIXELFORMAT_UNKNOWN;
}
```

used in place of the four `X11_XMatchVisualInfo` calls above. Keeping the check
general rather than special-casing depth 8 means any future
class/depth/mask combination SDL cannot represent is skipped too.

Workaround without rebuilding, useful for confirming the diagnosis:
`get_visualinfo()` honours `SDL_VIDEO_X11_VISUALID`, so
`SDL_VIDEO_X11_VISUALID=0x23 ./opentyrian2000.bin` forces the PseudoColor visual.

---

### Bug #11 (runtime, real hardware only): a libc function the target does not have

The first bug in this port that the emulator could not have found. On a real O2
the binary printed both banners and then:

```
sgi: opentyrian-sgi 0.1-2-g57214a3-dirty (release), commit 2026-08-25
sgi: SDL2 2.0.14, submodule 1f1ae65
1114:./opentyrian2000.bin: rld: Fatal Error: attempted access to unresolvable
symbol in ./opentyrian2000.bin: strlcpy
```

`strlcpy` is an OpenBSD function SGI added to IRIX libc late in the 6.5 series.
The cross toolchain's sysroot is from a **newer** 6.5 than that machine runs, so:

- `AC_CHECK_FUNCS(strlcpy)` link-probed it and set `HAVE_STRLCPY 1`;
- `SDL_string.c:616` compiled `return strlcpy(dst, src, maxlen);` instead of its
  own fallback;
- the link succeeded, because IRIX's linker does not require every undefined
  symbol in a dynamic executable to be resolvable;
- the binary ran perfectly under `iris`, whose IRIX image is new enough;
- and `rld`, which binds lazily, aborted at the first actual call on the O2.

**Every stage was individually behaving correctly.** That is what makes this
class worth a section of its own: there is no warning to enable, and the build
host's opinion — the thing every other check in this project rests on — is
precisely what is wrong.

**Fix**, using the mechanism `build-sdl2.sh` already had for a different reason:

```sh
ac_cv_func_strlcpy=no \
ac_cv_func_strlcat=no \
```

`strlcat` was undefined too and would have been the next crash. SDL's fallbacks
(`SDL_string.c:616`, `:682`) are complete and semantically identical. No source
patch, in SDL or the game.

Verify with `nm -u opentyrian2000.bin | grep strl` — nothing.

Fixing those two only moved the crash: the next run died the same way on
`roundf`. Which raised the real question — **how many more are there, and can
they be found without crashing into each one?**

#### The discriminator: `#pragma optional`

Two guesses were tried and both were wrong, which is worth recording because
they are the obvious ones:

- *"Is it declared in the sysroot's headers?"* — no. `strlcpy` is declared
  perfectly well in `internal/string_core.h`. The headers are as new as the
  libc beside them.
- *"Is it in `math62.h`, the IRIX 6.2-era API?"* — closer, and it does separate
  `roundf` (absent) from `sinf`/`cosf`/`floorf`/`sqrtf` (present). But it only
  covers `math.h`, and it is an inference rather than a statement.

The actual answer was sitting in the headers all along. SGI marks every function
that may be missing from an older runtime with its own pragma:

```c
/* Copying and concatenation functions from OpenBSD */
extern size_t strlcat(char *, const char *, size_t);
extern size_t strlcpy(char *, const char *, size_t);
#if !defined(_SGI_COMPILING_LIBC)
#pragma optional strlcat
#pragma optional strlcpy
#endif
```

and, in `internal/math_core.h`:

```c
#if defined(__c99)
extern double round(double);
extern float  roundf(float);
#pragma optional round
#pragma optional roundf
```

`#pragma optional` makes **MIPSpro** emit a *weak* reference, which a program can
test before calling. **GCC does not implement the pragma**, so it emits an
ordinary strong reference and `rld` kills the process instead. That mismatch is
the whole bug, and it means the candidate set is not a guess at all — it is
SGI's own statement about its own libc.

Intersecting the binary's strong-undefined symbols with every `#pragma optional`
name in the sysroot (548 of them) gave exactly five: `strlcpy`, `strlcat`,
`round`, `roundf`, `vsscanf`. **Four of those five were the confirmed crashes,
in order.** It equally *cleared* `trunc`, `truncf`, `strtoll`, `strtoull` and the
entire single-precision math family, none of which are marked optional — so they
were left alone, rather than swapping in SDL's hand-rolled parsers for functions
that are not the problem.

`tools/check-target-symbols.sh` with no arguments performs that intersection;
nothing but the sysroot is required.

#### Fixes

| symbol | source | fix |
| --- | --- | --- |
| `strlcpy`, `strlcat` | `SDL_string.o` | `ac_cv_func_…=no`; SDL's fallbacks |
| `vsscanf` | `SDL_string.o` | `ac_cv_func_vsscanf=no`; not yet hit, but only because nothing had called it |
| `round`, `roundf` | game code, 58 call sites in 6 files | `compat/sgi_libc.c` + a function-like macro in `compat/sgi_compat.h` |

The shim is not a wrapper — there is nothing to wrap — so it is a real
implementation, and it depends on `floor()` alone (in `math62.h`, not optional).
Getting it exactly right needed one non-obvious detail:

```c
a = (x < 0.0) ? -x : x;
t = floor(a + 0.5);
if (t - 0.5 > a) {        /* NOT: if (t - a > 0.5) */
    t -= 1.0;
}
return (x < 0.0) ? -t : t;
```

`floor(x + 0.5)` is wrong for the largest double below 0.5, where the addition
rounds up to 1.0. The correction must compare `x` against the midpoint. Written
the other way round — `t - a > 0.5`, which reads as the same statement — it
fails on precisely that input: `1.0 - 0.49999999999999994` is half an ulp above
0.5 and rounds back to exactly 0.5, so the test never fires. Both forms were
compiled natively and compared against glibc over several million values plus
the special cases; the tempting form reports two mismatches, this one none.
Working on the magnitude is what keeps `round(-0.4999…)` at `-0.0`.

#### The exhaustive check

`#pragma optional` covers what SGI documents as optional. For everything else,
compare against the target's own libraries — a one-time copy off the machine:

```sh
tools/check-target-symbols.sh /path/to/libs-copied-off-the-O2
```

That mode reads DT_NEEDED and reports every strong-undefined symbol the given
libraries do not provide. Run once per target machine; the answer changes only
when IRIX is patched.

---

### Bug #12 (runtime): no audio hardware, no game

On an O2 without the AV card, which carries the audio codec, the game died at
startup: the last line is `audio: driver 'AL', … got 11025 Hz`, then a core file
and `process or stack limit exceeded` on the console. That message is IRIX's for
any access near address 0. The port pointer in SDL's audio driver had never been
set: the driver took a failed `alSetParams()` for success and skipped opening the
port.

**Fix** in SDL (SDL-CHANGES.md A10): report the failure. The game then prints why
and runs without sound.

It had been seen before, under `iris --noaudio`, and put down to the emulator.

### Bug #13 (runtime): 256 fixed colours on an O2's default desktop

The follow-up to Bug #10. An O2 exports an 8-bit TrueColor visual too, but with
masks SDL *can* name, RGB332, so it was accepted and won over PseudoColor. The
picture was right apart from its colours, and slow: 21 fps at 2x.

**Fix**: at depth 8 SDL tries PseudoColor first (A11), and on an O2 the hardware
zoom no longer needs a 24-bit desktop, since its graphics offer 24-bit visuals
beside the 8-bit one. 2x runs at 55 fps.

### Bug #14 (runtime): a menu never goes idle with the pointer in the border

In fullscreen the title menu sometimes never started its next demo. It also redrew
itself 33 times a second instead of not at all.

The menus wait for input by comparing the pointer's position with the one before,
which they kept in a `Uint16`. Left of or above the picture the position is
negative, so −2 became 65534 and every comparison said the mouse had moved. A
window has no such border, which is why it took a fullscreen test on an O2 to see it.
The bug is the game's own, not the port's: ten loops in five files.

**Fix**: keep the position in a `Sint32`, the type it has. It is an edit in the
game's sources because the variables are local and nothing in `compat/` can reach
them. Release 1.0 has the bug.

---

## 1. Prerequisites

- The cross toolchain at
  `SGI_ROOT/SGI_GCC/irix-gcc/irix-gcc65n32-cross/bin/mips-sgi-irix6n32-*`
- The SDL2 source at `SGI_ROOT/Library/sdl2-irix` (external, read-only — Stage 1
  copies it into `build/sdl2/src/`, see §2)
- The game data files (freeware Tyrian 2000 data) — already staged in
  `data/tyrian21/`; see §4 for deploying them to the emulated Indy.
- Host tools: `make`, a POSIX `sh`. (`configure` is prebuilt in the SDL2 tree.)

`SGI_ROOT` = `/media/kulich/data/Emulation/SGI` throughout.

All paths are centralised in [`cross-env.sh`](cross-env.sh); the scripts and the
`Makefile` read from there. If you move the toolchain, edit that one file.

---

## 2. Stage 1 — build SDL2 for IRIX N32

```sh
cd SGI_ROOT/Game/opentyrian-sgi
./build-sdl2.sh
```

What it does:

- Sources `cross-env.sh` (toolchain, `-mabi=n32`, sysroot include/lib32 paths).
- Copies `Library/sdl2-irix` into a disposable working tree, `build/sdl2/src/`
  (excluding `test/`, `visualtest/`, `wayland-protocols/`, `android-project/` —
  not needed for this target). **Must build in-tree** (see bug #2 in §0b) —
  the original vendored tree is never modified.
- Applies two target-specific one-line patches to that working copy only
  (bugs #3 and #4 in §0b): the `signal()`/`sa_handler` cast in `SDL_quit.c`,
  and the missing `HAVE_UNSETENV` guard in `SDL_getenv.c`.
- Runs SDL2's `configure` **inside the working copy** with:
  - `--host=mips-sgi-irix6n32` (so autoconf derives the `mips-sgi-irix6n32-*` tools
    and enters **cross mode** — it will not try to run target binaries),
  - `--enable-static --disable-shared` (a static lib is simplest to deploy into the VM),
  - `--enable-video-x11` with explicit `--x-includes`/`--x-libraries` pointing at the sysroot,
  - `--disable-video-opengl --disable-video-opengles --disable-video-vulkan`,
  - `--disable-{pulseaudio,alsa,jack,esd,arts,sndio,pipewire}` (only **dmedia** should win),
  - pre-seeded `ac_cv_c_bigendian=yes` plus the ten `ac_cv_func_*=no` overrides
    from bug #5 in §0b.
- `make && make install` into `lib/` (the install prefix, separate from the
  disposable working copy in `build/sdl2/`).

**Verify the backends actually selected** (critical — a silent fallback to `dummy`
would give a black screen and no sound):

```sh
grep -E 'SDL_AUDIO_DRIVER_DMEDIA|SDL_VIDEO_DRIVER_X11' lib/include/SDL2/SDL_config.h
```

Both must be `1`. If `SDL_VIDEO_DRIVER_X11` is missing, X11 was not detected — check
the `--x-includes/--x-libraries` paths and re-run.

### Cross-configure troubleshooting

Autotools cannot execute MIPS test programs on the host, so some checks are decided
by cached results, and `AC_CHECK_FUNCS` link-only probes can find symbols whose
prototypes aren't actually usable under IRIX's default feature-test macros (bug #5
in §0b). If a *new* function turns up as an "implicit declaration" build error that
isn't already in the `ac_cv_func_*=no` list in `build-sdl2.sh`:

1. Confirm it's the same class of bug: `nm -D $SYSROOT/lib32/lib{c,m}.so | grep <name>`
   (symbol exists) vs. `grep <name> $SYSROOT/include/*.h` (no declaration).
2. If confirmed, add `ac_cv_func_<name>=no` to the `env` block and re-run — check
   the affected `.c` file has a `#if defined(HAVE_<NAME>) ... #else` fallback first
   (all current entries do; SDL ships portable fallbacks for exactly this case).
3. If the function has no fallback path, add a prototype to `compat/sgi_compat.h`
   instead (same approach used for the game's `snprintf`/`roundf`, bug #6).

Other checks:
- `ac_cv_c_bigendian=yes` — already set (MIPS/IRIX is big-endian).
- If `configure` aborts demanding GLEW, make sure the three `--disable-video-*gl*`
  flags are present (they are, by default).

Artifacts after Stage 1:

```
lib/lib/libSDL2.a
lib/include/SDL2/*.h
lib/bin/sdl2-config
```

---

## 2b. Stage 1b — build SDL2_net

```sh
cd SGI_ROOT/Game/opentyrian-sgi
./build-sdl2_net.sh
```

There is no standalone SDL2_net tree in the repo, but
`opentyrian2000-master-esp/components/SDL3_net` contains net sources that
implement the **classic SDL_net 2.x API** — `UDPpacket`, `SDLNet_UDP_Send/Recv`,
`SDLNet_AllocPacket`, `SDLNet_Write16/Read16` — which is exactly what
`opentyrian2000-master/src/network.c` calls. Verified: the `.c` files use only
portable SDL functions (`SDL_malloc/free/memset/memcpy/GetError/SetError`, present
in both SDL2 and SDL3) plus plain BSD sockets. The only SDL3-ism is the header's
`#include <SDL3/SDL.h>`.

[`build-sdl2_net.sh`](build-sdl2_net.sh) therefore:

- **vendors** a local copy of `SDLnet.c SDLnetUDP.c SDLnetTCP.c SDLnetselect.c`
  (+ `SDLnetsys.h`, `SDL_net.h`) into `build/sdl2_net/` (leaving the `-esp` tree untouched),
- rewrites the header include `<SDL3/SDL.h>` → `"SDL.h"` (resolved against the
  staged SDL2 headers),
- cross-compiles a static `libSDL2_net.a` and installs it + `SDL_net.h` **into
  `lib/`** (the same SDL2 staging prefix from Stage 1), so `-lSDL2_net` and
  `#include "SDL_net.h"` just work in Stage 2.

At link time the static net lib needs IRIX's socket libraries; the game Makefile
adds `-lsocket -lnsl` automatically when `WITH_NETWORK=1`.

---

## 3. Stage 2 — build the game

```sh
cd SGI_ROOT/Game/opentyrian-sgi
make                      # builds opentyrian2000.bin (with network) against lib/
```

Network multiplayer is **on by default** (`WITH_NETWORK=1`, `-DWITH_NETWORK`,
linking `-lSDL2_net -lsocket -lnsl`). For a single-player-only binary that does not
need Stage 1b: `make WITH_NETWORK=0`.

The [`Makefile`](Makefile):

- compiles every `*.c` in `$(GAME_SRC)` (default: local `opentyrian2000-master/src`),
  writing objects to `build/obj/` (never mixed with the source tree),
- defines `-DTARGET_UNIX`, `-DTYRIAN_DIR="…"`, and (by default) `-DWITH_NETWORK`,
- force-includes [`compat/sgi_compat.h`](compat/sgi_compat.h) into every translation
  unit via `-include` (bug #6 in §0b: the sysroot's `stdio.h`/`math.h` declare
  neither `snprintf`/`vsnprintf` nor `roundf`, though all three exist in
  `libc.so`/`libm.so`) — the game's `src/*.c` files are not modified,
- links **static libs followed by their dependencies in order**:
  `-lSDL2_net -lsocket -lnsl -lSDL2 -lX11 -lXext -laudio -ldmedia -lpthread -lm`
  (`SDL2_net` precedes `SDL2`; `socket`/`nsl` satisfy the net lib's syscalls),
- emits a disassembly `opentyrian2000.lst` (same convenience as `Develop/test`).

Override the data directory as needed:

```sh
make TYRIAN_DIR=/usr/people/guest/tyrian2000
make WITH_NETWORK=0                 # single-player only, skips SDL2_net
```

---

## 4. Deploy into the emulated Indy

1. **Game data** — already staged on the host in `data/tyrian21/` (the freeware
   Tyrian 2000 data, `https://www.camanis.net/tyrian/tyrian2000.zip`). This is
   the same set of files that must end up in the directory you pass as
   `TYRIAN_DIR` on the IRIX side.
2. **Get `opentyrian2000.bin` and `data/tyrian21/` onto the disk image** —
   options, easiest first:
   - Copy both over the network. `MAME_VM` already has `init_network.sh` /
     `nfs_mount.sh` for exactly this (NFS mount the host).
   - Or build a small ISO (like `MAME_VM/test_image.iso`) containing both and
     mount it as `-cdrom`.
3. **Run inside IRIX**:
   ```sh
   chmod +x opentyrian2000.bin
   ./opentyrian2000.bin
   ```
   Make sure `DISPLAY` is set to the local X server; the game opens a window through
   the Indy's X11 (the `-gio64_gfx xl24` framebuffer configured in
   [`MAME_VM/indy_IRIX65.sh`](../../MAME_VM/indy_IRIX65.sh)).

---

## 5. Optional: using the `-esp` variant's sources

The user's original intent was to port `opentyrian2000-master-esp`. Its **gameplay**
code (`components/OpenTyrian/*.c`) is the same game, but the tree carries extra
`#ifdef`s for ESP32 hardware and a bundled SDL. To build it against desktop IRIX SDL2:

- Point the Makefile at it: `make GAME_SRC=…/components/OpenTyrian`.
- **Exclude** ESP-only / alternate-API translation units so they don't fight the SDL2
  build, notably:
  - `network.c` unless you also cross-build `SDL2_net` (it pulls `SDL3_net`/`SDL2_net`),
  - `*_vita.c` (`keyboard_vita.c`, `video_vita.c`),
  - `macos-bundle.*`.
- Ensure the **SDL2 code path** is selected: do **not** define `WITH_SDL` (SDL 1.2 path)
  or `WITH_SDL3`. The default path uses `SDL_CreateWindow` + `SDL_CreateRenderer` +
  streaming `SDL_Texture`, which matches this SDL 2.0.14 library.
- `app_main.c` (the FreeRTOS entry point) is **not** compiled — the standard `main()`
  in `opentyr.c` is the entry point on IRIX.

Because that filtering is fiddly, the default `GAME_SRC` stays on the local, clean
`opentyrian2000-master/src`. Switch only if you specifically need changes that live
solely in the `-esp` gameplay sources.

---

## 6. Known risks / things to watch

Build-time risks (§0b) are fixed and verified; these are the remaining **runtime**
unknowns — the binary has not yet been run inside the emulated Indy:

- **Endianness bugs**: any code reading raw data files that bypasses `SDL_SwapLE*`
  will misbehave on big-endian MIPS. Tyrian's original data is little-endian.
- ~~**Software renderer performance**~~ — **confirmed and resolved**, see §7. It is
  slow, badly enough that the in-game scalers are unusable: 640×400 via the `2x`
  scaler runs at ~18 fps against a 34.8 fps target. Render at 320×200
  (`SCALE_CENTER`, no scaler) for 32.4 fps and magnify on the host instead.
- ~~**dmedia audio**~~ — **confirmed working** (driver `AL`, 11025 Hz / 1024 samples /
  1 ch / 16-bit). Two real problems came out of it, both fixed: OPL2 synthesis at
  44.1 kHz starves the main thread into a livelock (§7, `AUDIO_RATE`), and
  `SDL_GetTicks()` on a wrapping clock destroyed runs outright (Bug #8).
- **X11 is dlopen'd, not linked**: `SDL_VIDEO_DRIVER_X11_DYNAMIC` is set (SDL calls
  `dlopen("libX11.so.1")`/`dlopen("libXext.so")` at runtime instead of linking them
  directly). `dlopen` itself resolves against `libc.so` (confirmed via `configure`:
  "checking for dlopen in -lc... yes"), so no extra link flag is needed, but this
  means the target's runtime library path must actually contain those `.so` files
  (they do, per the Indy's IRIX 6.5 install) — a missing/renamed one would fail at
  first use, not at link time.
- **`compat/sgi_compat.h` prototypes are hand-written**: if `snprintf`/`vsnprintf`/
  `roundf`'s real signatures in this libc ever differ from the standard ones
  assumed here, it would be an ABI mismatch. Low risk (these are extremely
  standard signatures) but worth remembering if a segfault ever traces back to one
  of these three calls.
- **Cross-configure drift**: if you later rebase the SDL2 port to 2.0.24+ (the port's
  stated roadmap), re-check every fix in §0b — new/removed source files could shift
  which functions need `ac_cv_func_*=no` overrides or compat prototypes.

---

## 7. Performance: what was measured, and what actually mattered

The game ran, but slowly, and the slowness scaled with window size — which sent
the investigation straight at the renderer. That was half right, and the half
that was wrong cost the most time. Recorded here so it does not get re-derived.

### The result

Target frame rate is set by the game itself, not the hardware: `nortsong.c`'s
`setDelay(frameCountMax)` with `pitPeriod = 0.000838 ms` and
`delaySpeed = 0x4300` gives a 14.375 ms tick, and `frameCountMax = 2` →
**34.8 fps**. There is no point chasing anything above that.

Measured in-guest with the built-in counter (`FPS_COUNTER`, default every
2000 ms), during the attract-mode demo, on the 24-bit visual with the audio rate
already capped to 11025 Hz:

| in-game scaler | picture | fps, `iris` (interpreter) | fps, `iris_jit` (CPU JIT) |
|---|---|---|---|
| `2x`, Center (config B) | 640×400 | 18 → **20.5** with `FAST_NN_SCALER` | 30 → **31, peaks 32.8** |
| `None`, Center (config A) | 320×200 | **32.4** | not measured |
| `4x`, Center (config D) | 1280×800 | not measured | 9 → 10 |

Read these off the **interval** readings during the demo, never off `avg` — `avg`
carries the title screen, where presents happen only on input, and needs
thousands of frames to shed it.

**Every figure above is for the 32-bit output path.** On an 8-bit guest, where
the palette path switches itself on, under the JIT: 2x measured **38–44.8 fps** (was 31) and 4x
**~31 fps** (was 10). That 3.1× at 4x is the result that matters — a native
1280×800 picture at close to full speed, with no host-side scaling, which is the
only form of the win that exists on real hardware.

That also killed a hypothesis recorded here earlier: that ~32.5 fps was a
"practical ceiling", because 1x on the interpreter peaked at 32.4 and 2x under
the JIT at 32.8, and timer granularity looked like the common cause. It was not —
both were limited by the 32-bit rendering path they shared, and the agreement was
coincidence. **A plateau shared by two configurations is only evidence of a common
limit if the two differ in the thing being blamed.** They did not.

The game's pacing is not a fixed cap either: `setDelay(frameCountMax)` with
`delayPeriod = 0x4300 * pitPeriod = 14.375 ms` gives 34.8 fps only when
`frameCountMax == 2`. `config.c` sets 2, 3 or 4 from the detail setting and
`fonthand.c` sets 0 (no wait at all) in places, so rates above 34.8 are expected
in some phases.

So on the interpreter at 1x the port is effectively at full speed; the remaining
~7% is the throttle, not headroom. At 2x it is not, and the deficit is almost
exactly the extra pixels — the software scaler `nn_32` alone was 44% of gameplay
samples.

**The CPU JIT is worth ~1.7×** and is a separate binary (`iris_jit`, via
`SGI_Emu/iris_jit_run.sh`), not a flag on `iris`. It accepts `--gdb-port`, though
the launch script does not pass it. In use it is less reliable than the
interpreter, which is the only reason it is not simply the default answer.

That number is also the cleanest available proof of *where* the bottleneck is:
swapping only the CPU core bought 1.7× on a workload where the graphics engine
had ~8× headroom. The limit is the emulated CPU. Nothing on the graphics side —
blitter included, see below — can move it.

Two routes therefore reach a 640×400 picture at close to full speed: config A
with host-side `scale = 2` on the interpreter (32.4), or config B under the JIT
(30). Both levers together (A + host scaling + JIT) should sit pinned at the
34.8 cap with real headroom, which matters because 32.4 is a demo *average* — the
floor in explosion-heavy frames is lower.

### Getting a big picture anyway — do it on the host, not in the guest

The right move is to render 320×200 and let the **emulator** magnify, which
costs the guest nothing. Two details in `iris/src/ui.rs` decide whether that is
free and sharp or blurry:

- `letterbox()` computes `scale = min(win_w/indy_w, win_h/(indy_h + 16))` — note
  the 16 px status bar is included in the height budget.
- The unfiltered integer `texelFetch` shader is used **only at exactly 1× and
  2×**. At any other scale iris falls back to a trilinear/mipmap sampler, so
  merely dragging the window bigger gives a soft picture, not a crisp one.

Exact 2× therefore needs a window `2 × (indy_h + 16)` tall, and with the Indy's
default 1280×1024 desktop that is 2080 px — more than many host displays have.
iris can switch the emulated Newport mode (`src/vc2_timings.rs`), which fixes it:

| guest desktop | window needed for `scale = 2` |
|---|---|
| 1280×1024 (Indy default) | 2560×2080 |
| 1280×960 | 2560×1952 |
| **1024×768** | **2048×1568** |

In the machine's `iris.toml`:

```toml
scale = 2

[graphics]
resolution = "1024x768"
```

That yields 320×200 shown as 640×400 sharp physical pixels at 32.4 fps —
the same size and sharpness as the in-game `2x` scaler, at nearly double the
frame rate. The mode is applied at VM start, so it needs an emulator restart.

**Consequence: the in-game `2x`/`4x` scalers are the wrong tool on this target.**
Deploy config A (`opentyrian-A-none-center.cfg`) and scale on the host.

### Wins that were real, in order of size

1. **`SDL_GetTicks()` on a wrapping clock** (Bug #8) — not a throughput win at
   all, but it was destroying whole runs and masquerading as a renderer problem.
2. **Audio rate 44100 → 11025 Hz.** `loudness.c` asks for
   `11025 * OUTPUT_QUALITY` = 44100, and `opl.c` then synthesises OPL2 at that
   rate inside the audio callback. Native A/B put OPL at 58% of CPU. The cap
   measured **1.8×** cheaper, not 4× — because `opl.c`'s envelope stepping runs
   at the chip's own `INTFREQU` (14318180/288 = 49716 Hz) regardless of output
   rate, so ~74% of what remains is rate-independent. Going below 11025 buys
   about 7% more and costs sample quality: 11025 is what the game's own effects
   are stored at, so conversion degenerates to an 8→16-bit widening.
3. **Texture in the window's own format** (`NATIVE_TEX_FORMAT`). The IRIX visual
   is **BGR888**, while upstream's `init_texture()` hardcodes `RGB888` — so every
   `SDL_RenderCopy` swapped channels per pixel. The in-guest profile found it as
   `Blit_3or4_to_3or4__inversed_rgb` at 20% of game instructions.
4. **`SKIP_REDUNDANT_CLEAR`** — drops a `w*h*4` fill per frame when the picture
   already covers the window. Only applies in `Center` mode.
5. **The replaced `nn_32` scaler** (`FAST_NN_SCALER`, `compat/sgi_video_scale.c`).
   Stock `nn_32` was 44% of gameplay samples at 2x. Three separate losses: the
   palette lookup sits *inside* the replication loop and the compiler cannot lift
   it (`dst` is a `Uint8 *`, so the store may alias `rgb_palette[]`/`*src` and both
   are reloaded after every store); each output pixel is its own 32-bit store when
   horizontal doubling writes two *identical* pixels and N32 has 64-bit registers
   (`p |= p << 32` + one `sd`); and the second output row was a `memcpy` of the
   first, i.e. a read-back pass. Memory operations per 320-pixel source row at 2x:
   2560 → 1280. **Measured: +14%** at 2x on the interpreter (18 → 20.5), +11% at
   4x under the JIT (9 → 10), and roughly +3% at 2x under the JIT (30 → 31),
   where the 32-bit output path was already the limit.

   That is much less than predicted, and the reason is the useful part: the
   prediction assumed emulator time tracks **instruction count**, which the
   rewrite cuts 2.4× (88 → 36 instructions per 4 source pixels at 2x), and stock
   `nn_32` was 44% of samples. But that 44% is a share of *executed instructions*,
   not of time, and the rewrite does not change the **bytes moved** — 1 MB per
   frame at 2x whether written as eight `sw` or four `sd`. iris's cost is
   dominated by the memory path, not instruction decode. Consequence: further
   instruction-level tuning of the pixel path is not worth doing; only fewer
   bytes are. It was also reported as *visibly* much smoother than +14% suggests,
   which is plausible — the scaler is a fixed per-frame cost, so making it cheaper
   shortens every frame equally and lets more of them meet the pacing deadline —
   but unproven, since no before/after variance was captured.

   Installed without touching the game sources by compiling `video_scale.c` with
   `-D'nn_32(a,b)=sgi_stock_nn_32(a,b)'`: the *function-like* macro rewrites that
   file's declaration and definition of `nn_32` (both carry a parameter list) but
   not the bare tokens in its `scalers[]` table, which therefore bind to the
   replacement. Two silent failure modes, both now guarded — the declaration in
   `sgi_compat.h` must be parenthesised as `(nn_32)(...)` or the macro renames it
   too, and `make` does not track `-D` changes, so the first build relinked a stale
   `video_scale.o` and the new routine was dead code while the old one still ran
   (objects now depend on the `Makefile`). Verify with
   `nm build/obj/video_scale.o | grep nn_32` → `U nn_32`, and check the linked
   `nn_32` contains `sd`/`dsll32`/`lwu`.

### Things that looked promising and were not

- **Hardware acceleration**, including the blitter. Newport genuinely has one, so
  state the reason precisely or this gets re-investigated. REX3's four opcodes are
  `NOOP`/`READ`/`DRAW`/`SCR2SCR` (`iris/src/rex3.rs:313`), and `SCR2SCR` is a real
  VRAM→VRAM block copy with logic ops and `SPAN`/`BLOCK`/`I_LINE`/`F_LINE`/`A_LINE`
  addressing. It simply cannot **scale** — no stretch field exists anywhere in
  `DrawMode0`/`DrawMode1`, and `dblsrc`, which looks like pixel doubling, is not:
  its shift is derived from `drawdepth` (`rex3_jit/compiler.rs:506`), so it picks
  the packed-pixel slot at sub-24bpp depths. Doubling with 1:1 copies would take a
  blit per column.

  The **RO1** ASIC's datasheet does advertise "scale/rotating data between the VRAM
  ICs and the XMAP3" — a free zoom on the scanout path, which is the one genuinely
  attractive lead here. It is unreachable: iris does not emulate it (only VC2's two
  enable bits to RO1 exist, `src/vc2.rs:73-74`), and core X11 has no scaled blit at
  all (`XCopyArea`/`XPutImage` are 1:1), so nothing below SDL could request it
  without going around the X server entirely.

  **And none of it would matter, because the emulated REX3 has ~8× headroom**:
  gameplay at 1x draws ~1.0M REX ops/s against 8.6M measured in the menu, with
  `perf snapshot` reporting `JIT 99%` — blits are host-JIT-compiled and cheap. The
  bottleneck is the emulated CPU. Structurally, a blitter accelerates copies
  *within* video memory and this game makes none: the CPU recomputes every pixel in
  main memory each frame, so every frame crosses the host→screen boundary no matter
  what. Only the pixel count is a lever. IRIX GL on an Indy is software-rendered
  too, so OpenGL is not a route either.
- **MIT-SHM.** Already in use — verified with an `SDL_Log` in
  `X11_CreateWindowFramebuffer`'s success path, which is the only way to tell:
  SDL `shmctl(IPC_RMID)`s the segment immediately after attaching, so `ipcs -m`
  shows nothing either way. Frames are read by the X server straight out of
  shared memory; there is no socket copy to eliminate.
- **`XSync` → `XFlush` in the present path** (`SDL_X11_FLUSH_NO_SYNC`,
  implemented and then reverted). The guest is **uniprocessor**, so the X
  server's drawing happens on the same CPU either way — only the blocking
  hand-off goes away, worth a few percent at best, and it opens a tearing window
  on the `XShmPutImage` path.
- **Config C (`Scale2x`, Integer scaling) being faster than config B.** It is
  strictly slower: same output size, but an expensive filter instead of pixel
  doubling, and `Integer` mode also defeats `SKIP_REDUNDANT_CLEAR`. Native
  timing: 0.47 vs 0.26.

### Profiling method

Three tools, in increasing order of intrusiveness.

**1. Non-invasive rate counters.** `perf snapshot` on the iris monitor
(`telnet 127.0.0.1 8888`) does not need the executor lock, so the guest keeps
running. Sample it twice and difference the counters:

```sh
snap() { { printf 'perf snapshot\n'; sleep 1.0; } | nc -N 127.0.0.1 8888; }
a=$(snap); sleep 30; b=$(snap)
```

Use **`fastticks` as the clock, not host wall time** — it is a real-time
~994.7 Hz counter in the guest, which removes the unknown latency inside each
`nc` call. `HAL2 underruns` is the audio-health signal (must be 0);
`cycles`/`fastticks` gives effective emulated CPU speed (~140–148 MHz here).

**`REX3 GO` is not an fps proxy.** It counts REX3 *commands* — spans and blits,
not pixels. A calibration of "≈1 op per output pixel" predicted 15–17 fps where
the game's own counter said 32.4; the real figure is ~30 900 ops/frame at
320×200, i.e. ~0.48 per pixel, and it does not transfer between scales. Use it
only to tell *drawing* from *not drawing*: an idle desktop is tens of thousands
of ops per 6 s, active gameplay ~1M/s, and tens of millions per 6 s means
something is spinning.

Also make sure the measurement window sits **entirely inside** one demo run —
two of the readings taken here straddled the demo's end and came out ~35% low.

**2. Instruction-histogram profiling** — [`tools/iris-sample.sh`](tools/iris-sample.sh)
plus [`tools/iris-report.py`](tools/iris-report.py). iris keeps a ring buffer of
the last 1M executed instructions; `dt file <path> <n>` dumps it. One dump is
only ~6 ms of guest time, so it captures whichever phase of the frame happened
to be running — take many small dumps and pool them. `dt` needs the executor
lock, so **the guest freezes for a few seconds per sample**, and worse, the
emulated HAL2 codec is anchored to wallclock: on resume it believes seconds of
samples are owed, the audio thread is re-entered back-to-back to catch up, OPL2
cannot produce them in a hurry, and the main thread starves. That state is
self-sustaining — **expect to restart the game afterwards**. Profile with `-s`
(no audio) when audio is not what is being measured.

`iris-report.py` buckets PCs into IRIX kernel (`>= 0xFFFFFFFF80000000`),
game + statically linked SDL2 (the `.init`/`.text`/`.fini` range from
`readelf -SW`), and everything else (shared libs / the X server), then resolves
game symbols via `nm -n`. Two parsing traps: `readelf`'s section index prints as
`[ 9]`, i.e. two whitespace-separated tokens, so match with a regex rather than
splitting; and static SDL2 carries no DWARF, so symbols beat `addr2line` for it.

**3. GDB PC sampling** — see CLAUDE.md's "Audio rate and the frozen-picture
livelock" for the recipe. **Attaching stops the emulated CPU and detaching
leaves it stopped**, so this looks exactly like the freeze being hunted; resume
with `start` on the monitor. Eight samples were enough to pin the OPL livelock.

For freeze-free profiling, iris built with `--features developer` has
`trace start <path>` instead, which needs no stopping at all.

### Interpreting profiles: check which phase you sampled

Two conclusions here were wrong because of this, so it is worth stating plainly.
Menu, attract-demo and gameplay have completely different profiles: the menu
presents only on input, so its frame rate is both erratic and *higher* than
gameplay (measured 3.8 to 24.2 fps in one run), and a menu-phase profile said
`nn_32` was negligible when during gameplay it is the single largest item at
44%. Of 12 gameplay dumps taken here, 3 were 100% kernel idle — post-demo.
Always confirm what was on screen for the window you sampled.

---

## File index

| File | Purpose |
|---|---|
| [`cross-env.sh`](cross-env.sh) | Single source of truth for toolchain + sysroot + `lib/`/`build/`/`data/` paths. |
| [`build-sdl2.sh`](build-sdl2.sh) | Stage 1: copies `Library/sdl2-irix` to `build/sdl2/src/`, patches it (§0b #2–5), cross-builds IRIX SDL2 → `lib/`. |
| [`build-sdl2_net.sh`](build-sdl2_net.sh) | Stage 1b: vendors net sources into `build/sdl2_net/`, cross-builds `libSDL2_net.a` → `lib/`. |
| [`compat/sgi_compat.h`](compat/sgi_compat.h) | Missing libc/libm prototypes (`snprintf`, `vsnprintf`, `round`, `roundf`) force-included into the game build only (§0b #6), plus the `#define`s that redirect a handful of libc/SDL calls at the wrappers below. |
| [`compat/sgi_sdl_hooks.c`](compat/sgi_sdl_hooks.c) | Those wrappers: graphics-mode report, native texture format, redundant-clear skip, FPS counter, audio-rate cap. A real translation unit, compiled *without* the `-include` above so it sees the genuine SDL entry points. |
| [`Makefile`](Makefile) | Stage 2: cross-build `opentyrian2000-master/src` against `lib/`, objects in `build/obj/`; also `make deploy` (Stage 3). |
| `opentyrian2000-master/` | Game source (self-contained copy, not read from sibling `Game/` dirs). |
| `config/` | Four ready-made `opentyrian.cfg` variants for video performance testing (§7). Deploy default is `A` (1x). |
| `data/tyrian2000/` | Host-side copy of the freeware Tyrian **2000** data files (79 files), ready to deploy (§4). Not the Tyrian 2.1 set — that one has 29 entries in `tyrian.snd` where the game expects `SFX_COUNT` 31, and fails at startup with "Unexpected data was read from a file." |
| [`tools/iris-sample.sh`](tools/iris-sample.sh) | Samples the guest's executed-instruction traceback out of a running iris (§7). Freezes the guest per sample. |
| [`tools/iris-report.py`](tools/iris-report.py) | Turns those dumps into a PC histogram attributed to game/SDL2 symbols, kernel, or other (§7). |
| `lib/` | (generated) staged SDL2 + SDL2_net libs and headers — Stage 2's link inputs. |
| `build/` | (generated) all intermediate trees: `build/sdl2/src/` (disposable in-tree SDL2 working copy), `build/sdl2_net/` (vendored net sources), `build/obj/` (game objects). |

See **Directory layout** near the top of this document for the full tree.

Two generic, non-target-specific fixes were also made **directly** in the vendored
`Library/sdl2-irix/build-scripts/` (see §0b #1: `mkinstalldirs`, `updaterev.sh` were
missing from that tree for any build, not just this one).

## Build order, at a glance

```sh
cd SGI_ROOT/Game/opentyrian-sgi
./build-sdl2.sh        # Stage 1  -> lib/lib/libSDL2.a
./build-sdl2_net.sh    # Stage 1b -> lib/lib/libSDL2_net.a
make                   # Stage 2  -> opentyrian2000.bin (network enabled)
```
