# Changes made to SDL2 (`external/sdl2-irix`)

> **This describes the port up to release 1.1, which used SDL 2.0.14.** Since
> 2026-12-30 it uses SDL3; `external/sdl2-irix`, `external/sdl2_net` and the
> `build-sdl2*.sh` scripts are gone (they are in the tag `1.1`). What was changed
> in SDL3 is in `external/SDL/docs/README-irix.md` and its commits.

Every modification this port relies on in SDL2, and why it exists.

**Why this file exists.** The changes themselves live in the
`external/sdl2-irix` submodule as fifteen commits on branch `irix-opentyrian`,
one logical fix each (C1 is two, see §C1), and `git diff upstream/main...irix-opentyrian` will always tell
you exactly what they are. What a diff *cannot* tell you is that A2, A4, A5 and
A6 are one chain rather than four independent fixes, that each was hidden behind
the one before it, and that every intermediate state fails by naming the wrong
layer. That is what this document is for. PORTING.md tells the story of how each
bug was found.

**This used to be a checklist, and no longer is.** Before the migration to git,
SDL2 lived in a sibling `Library/sdl2-irix` tree with **no `.git`** — no diff to
consult, no history to blame — so this file ended in a list of `grep` commands
for confirming the fixes had survived a re-copy. That list is gone: a
hand-maintained checklist drifts from reality, and two of its greps were already
weak enough to need a human second opinion. The submodule is now the record.

**Scope.** Only SDL2 is covered. Changes to the game live in `compat/`, and the
game's own sources are never touched — see CLAUDE.md.

## Index

Commit prefixes match the section headings below. Paths are relative to the
submodule root.

| # | file(s) | change | needed for |
| --- | --- | --- | --- |
| A1 | `build-scripts/mkinstalldirs`, `updaterev.sh` | recreated; they were missing outright | any build at all |
| A2 | `video/x11/SDL_x11modes.c` | `case 8:` returned a `SDL_PixelType`, not a pixel format | 8-bit |
| A3 | `timer/unix/SDL_systimer.c` | `SDL_GetTicks()` was on IRIX's wrapping cycle counter | **everything** — random freezes |
| A4 | `video/x11/SDL_x11window.{c,h}`, `SDL_x11framebuffer.c` | writable colormap for PseudoColor + push the surface palette when it changes | 8-bit |
| A5 | `video/x11/SDL_x11modes.c` | do not select a visual SDL cannot name | 8-bit |
| A6 | `video/x11/SDL_x11modes.c` | stop discarding screens whose mode is indexed | 8-bit |
| A7 | `video/x11/SDL_x11window.{c,h}` | legacy fullscreen: undecorate and move/resize, instead of a reparent the WM answers by unmapping the window | fullscreen under a non-EWMH WM |
| A8 | `configure{.ac,}` | `dlopen` `libX11.so.1`, the name the game links, not `libX11.so` | one copy of Xlib in the process instead of two |
| A9 | `video/x11/SDL_x11modes.{c,h}`, `SDL_x11dyn.{c,h}`, `SDL_x11sym.h`, `configure{.ac,}`, `SDL_config.h.in` | display modes and refresh rate through SGI-VIDEO-CONTROL | `--modeswitch` |
| A10 | `audio/dmedia/SDL_irixaudio.c` | report a sound device that cannot be opened instead of playing into a port that does not exist | **a machine without audio hardware** — crash at startup |
| A11 | `video/x11/SDL_x11modes.c` | at 8 bpp prefer a palette to RGB332 | 8-bit on an O2 |
| B | `video/x11/*`, `video/SDL_video.c` | startup diagnostics, not fixes — see §B | debugging |
| C1 | `events/SDL_quit.c` | cast signal handlers to the handler type of IRIX's headers | any C23 build on IRIX (GCC 15 and later default to it) |
| C2 | `stdlib/SDL_getenv.c` | guard `unsetenv()` with `#if defined(HAVE_UNSETENV)` | any build on IRIX |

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
wrong layer.** If 8-bit ever stops working, check all four before believing any
single error message. Note also that A5 and A6 are *different edits to the same
file*, so a conflict resolved in one says nothing about the other.

Two of them are worth stressing separately: **A3 is not about 8-bit at all** and
is required on every display depth and on real hardware — it was the cause of
every unexplained freeze in this port. **A1 is required to build.**

**Commit order matters and is not the numeric order.** The branch runs
A1, A3, A2, A5, A6, A4, B, C1, C2, A7, C1, A8, A9, A10, A11: infrastructure first, then the bug that
affects everything, then the 8-bit chain in the order each uncovered the next,
then the non-fixes. Keep that shape when rebasing — it is what makes the chain
legible, and B stays ahead of C1/C2 so the diagnostics can be dropped in one
step. A7 touches none of the others. After it come the second C1 commit, the C23
follow-up, and A8 to A11 in numeric order.

**A7 is not part of that chain** and is not about 8-bit either: it is fullscreen
under any window manager that does not advertise `_NET_WM_STATE`, which on this
target means 4Dwm. Like everything else here it was committed only after it had
run on the real machine — two earlier attempts had not, and both were wrong.

**Generic versus IRIX-specific.** A2, A4, A5 and A11 are generic X11 backend bugs
and are the real upstream candidates; C1 and C2 are IRIX-only and belong to nobody
else; B is neither. The distinction used to be expressed structurally — generic
fixes in the vendored tree, IRIX-specific ones as `sed -i` against a working copy
— and is now simply recorded per commit. See §C for why that changed.

## Working on the submodule

Edit in `external/sdl2-irix`, commit there, **then commit the moved pointer in
the superproject**. Both, or a fresh clone silently builds without your fix while
your own tree has it.

After changing anything here, rebuild **all three stages** — and note that
`build-sdl2.sh` wipes `lib/`, so Stage 1b must follow it:

```sh
./build-sdl2.sh && ./build-sdl2_net.sh && make
```

`make` alone is not enough even for a pure SDL change, and also not the whole
story: `$(TARGET)` depends on `$(SDL2_LINK_LIBS)` precisely so that a rebuilt
`libSDL2.a` forces a relink. Before that dependency existed, an SDL fix could be
built and deployed while the running binary still contained the old SDL.

To rebase onto a newer upstream:

```sh
git -C external/sdl2-irix fetch upstream
git -C external/sdl2-irix rebase upstream/main
```

Expect conflicts in A4 (three files) and in A5/A6/A9/A11 (separate edits to one
file). That is the point: they surface as conflicts instead of vanishing.

---

## A. The fixes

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

### A7 — legacy fullscreen resizes the window instead of only centring it

`src/video/x11/SDL_x11window.c`, `X11_BeginWindowFullscreenLegacy()` and
`X11_EndWindowFullscreenLegacy()`. **In the working tree, not yet committed** —
this port does not commit until a change has run on a real machine.

4Dwm is not EWMH-aware, so `videodata->net_wm` is false and
`X11_SetWindowFullscreen()` takes its legacy path: create an override-redirect
black window covering the display, then reparent the real window into it. That
path predates `SDL_WINDOW_FULLSCREEN_DESKTOP` and left the window at its old
size:

```c
    /* Center actual window within our cover-the-screen window. */
    X11_XReparentWindow(display, data->xwindow, data->fswindow,
                    (rect.w - window->w) / 2, (rect.h - window->h) / 2);
```

Meanwhile `SDL_UpdateFullscreenMode()` in `SDL_video.c` goes on to send
`SDL_WINDOWEVENT_RESIZED` with the *fullscreen mode* dimensions. So `window->w/h`
became the size of the display while the drawable stayed as it was, and
everything that follows from `window->w` was wrong with it: `SDL_GetWindowSize()`,
and the framebuffer `X11_CreateWindowFramebuffer()` allocates. Anything drawn
outside the old rectangle was then silently clipped by the X server. For a
centred picture — the game's `SCALE_CENTER` — what reaches the screen is a corner
sliver, which reads as a black screen.

**Nothing corrected it afterwards, and that part is worth remembering.** The
`ConfigureNotify` handler in `SDL_x11events.c` compares against
`data->last_xconfigure`, not against `window->w`:

```c
    if (xevent.xconfigure.width  != data->last_xconfigure.width ||
        xevent.xconfigure.height != data->last_xconfigure.height) {
        SDL_SendWindowEvent(data->window, SDL_WINDOWEVENT_RESIZED, ...);
    }
```

A reparent's ConfigureNotify carries unchanged width and height, so it matched
the previous one and no corrective event was ever generated. A self-healing
mechanism keyed off the wrong reference is worse than none: it looks like it
should have worked.

**Two attempts failed before this one, both the same way, and the history is
the useful part.** The first kept the cover window and only made the resize
work. From the O2:

```
video: geometry -- SDL window 1264x800, X drawable 1280x1024 at (0,112) UNMAPPED;
       ... path 'texture + RenderCopy'   *** SDL AND X DISAGREE ***
```

The resize had taken — the drawable really was 1280×1024 — and the screen was
still black, because the window was **UNMAPPED**. The reparent takes the window
out of 4Dwm's frame, 4Dwm sees the `ReparentNotify`, concludes the window is no
longer its business, and unmaps it, after the `MapNotify` this function waits
for has already arrived. Nothing notices, and the game draws every frame into a
window that is not on screen.

The second withdrew the window properly (`XWithdrawWindow`, whose synthetic
`UnmapNotify` to the root is ICCCM's way of telling the WM to stop managing it)
and made the window itself **override-redirect**, on the theory that a window
the WM does not manage cannot be interfered with. It came out `UNMAPPED` too,
and the reason is worth writing down: **override-redirect stops the server from
*redirecting* map and configure requests to the window manager; it does not stop
the window manager from calling `XUnmapWindow` on a window whose ID it still
has.** The WM finishes the withdraw it was asked for — unmap client, reparent to
root, drop `WM_STATE` — some milliseconds later, by which time the window has
been mapped fullscreen, and its unmap lands on top of that map.

Both are negotiations with the window manager and both were lost. **So this
version does not negotiate.** It never unmaps, never reparents and never touches
override-redirect: it drops the decoration hint (`_MOTIF_WM_HINTS`, which 4Dwm
being Motif-based is exactly what it reads) and asks for a move and a resize.
That is the least a WM can be asked for and the only part of the exchange that
has ever worked here.

The failure mode is the point. If 4Dwm ignores a decoration change on a mapped
window, the picture comes out offset by the frame rather than not at all — a
result you can see and measure. After two invisible failures that property is
worth more than elegance.

**Clamping was the second thing that log exposed, and it was never a fullscreen
problem:** `SDL window 1280x800, X drawable 1264x800` in an ordinary window.
4Dwm reserves screen edge for the frame, so a 1280-wide request on a 1280-wide
desktop comes back 16 px short and a 1280-wide picture quietly loses a strip.
Undecorated, the frame is the client and the size asked for is the size given.

**The Map/UnmapNotify events have to be consumed, and that is correctness rather
than tidiness.** The original code consumed the same two and the reason is not
obvious: SDL turns `UnmapNotify` into `SDL_WINDOWEVENT_HIDDEN`, and
`SDL_OnWindowHidden()` calls `SDL_UpdateFullscreenMode(window, SDL_FALSE)`. Left
in the queue, an unmap would undo the fullscreen being established and the map
after it would redo it, forever. Nothing here unmaps deliberately any more, but
a WM rebuilding its frame may, so `X11_DrainMapEvents()` stays — using `XSync`
plus *non-blocking* `XCheckIfEvent` rather than the blocking `XIfEvent` the
original used, because an event that never comes would otherwise hang the game.
`ConfigureNotify` is deliberately **not** drained: SDL needs it to learn the size
the window actually ended up.

`X11_GetDisplayBounds()` returns the fullscreen mode in both cases — the desktop
mode for `FULLSCREEN_DESKTOP`, and the window's own size for exclusive
fullscreen, where `SDL_SetDisplayModeForDisplay()` has just switched to it — so
this produces the same geometry as the modern WM path.

`data->fswindow` keeps its role as the "in legacy fullscreen" flag that
`X11_IsWindowLegacyFullscreen()` tests, and now holds the window itself rather
than a cover window. The colormap install the cover window used to carry moved
to the real window, which matters on an indexed display: a private colormap is
what makes the window's own colours appear, and windowed it is the WM that
installs it on focus.

The comments in the source are deliberately short — four lines at most, saying
what the code does and pointing here. The reasoning above is what a diff cannot
show, and it belongs in one place rather than duplicated into a file that is
meant to rebase cleanly onto upstream.

**Generic, not IRIX-specific**: any window manager without `_NET_WM_STATE`
support takes this path. An upstream candidate alongside A2, A4 and A5.

### A8. `configure.ac`, `configure` — one Xlib in the process, not two

SDL loaded `libX11.so` while the game's own DT_NEEDED says `libX11.so.1`. It is
one file, but IRIX's `rld` goes by name and loads it twice, each copy with its
own globals: `dlopen` of the two names gives two `XOpenDisplay` addresses and two
`_Xdebug` addresses, 0x168000 apart. Everything else in the process, `libgl.so`,
`libXext.so` and `libXsgivc.so` included, asks for `libX11.so.1`.

**This does not cure the IRIS GL hang** described in CLAUDE.md ("Two Xlibs").
With A8 there is one Xlib, and `GLXgetconfig` after SDL's video initialisation
still never returns (`tools/spike/zoom_sdlorder sdl` in iris, with and without
the program's own `dlopen("libX11.so")`). So the second copy is not the cause, or
not the only one, and the game must keep probing IRIS GL before SDL starts.

`configure` is edited by hand to match `configure.ac`; it is not regenerated, so
that the diff stays readable.

### A9. `src/video/x11/SDL_x11modes.c` — display modes through XSGIvc

IRIX has neither XRandR nor XF86VidMode, so SDL knew one mode, the desktop's, at
0 Hz. The X server's own interface is the SGI-VIDEO-CONTROL extension
(`libXsgivc.so`, what `xsetmon` uses). It is a separate `SGIVC` module in
`SDL_x11sym.h`, so a machine without the library loses modes and nothing else.

The idea and the choice of calls come from technomancer's SDL2-irix branch
(github.com/techomancer/SDL, commit `6972ad003`, zlib licence). The code is
separate: that branch is SDL 2.33, whose mode handling is different.

What is not obvious from the diff:

- **The X screen keeps its size.** Loading a format changes the video timing, so
  a smaller format shows a *part* of the screen, and the window has to be there.
- **On Newport that part is the bottom one.** For a 768-line format the server
  sets the TOPSCAN register to 255 and scanout starts at line 256, while the
  channel's source rectangle still claims 0,0 1280x1024. Hence the `ng1` special
  case. Measured in iris, on SGI's X server driving an emulated Newport.
- **Interlace is recognised by its rate.** Newport's NTSC and PAL formats report
  one field per frame, but 30 and 25 Hz; anything under 45 Hz is left out.
- **Only formats the monitor is known to accept are offered.** A server that does
  not know its monitor offers none. `SDL_VIDEO_X11_SGIVC=all` lifts the filter,
  `=0` turns the whole thing off.
- **The format belongs to the X server and outlives the program.** SDL restores
  it in `SDL_Quit()`; the game does not always get there, which is what the
  child process in `compat/sgi_modeswitch.c` is for.

Formats on Newport (`ng1`, XSGIvc 1.3): 1024x768 at 60 and 70 Hz, 1280x1024 at
50, 60, 72 and 76 Hz. There is no 640x480.

### A10. `src/audio/dmedia/SDL_irixaudio.c` — a sound device that cannot be opened

An O2 has its audio codec on the AV card, and the card may be missing (`hinv`
then says `Video: MVP … with no AV Card or Camera` and lists no audio
processor). `alSetParams()` fails there, and `DMEDIA_OpenDevice()` recorded that
failure as

```c
valid = (alSetParams(AL_DEFAULT_OUTPUT, &audio_param, 1) < 0);
```

that is, as success. The loop that opens the port was skipped, the function
returned 0, and the audio thread called `alWriteFrames()` on whatever `malloc()`
had left in the port's place. The game died that way, right after the
`audio: driver 'AL'` line. It is an error now, and the game goes on without
sound:

```
error: SDL failed to open audio device: Couldn't set the audio output rate: unable to access audio driver
```

The console and the core file both mislead. IRIX prints `process or stack limit
exceeded` for *any* access near address 0, because it first tries to grow the
stack down to it; and the main thread is usually inside `sbrk()`, which has
nothing to do with it. `iris --noaudio` reproduces the crash.

Three more in the same function:

- A port that could not be opened was retried forever in the same sample format.
- The private structure was not cleared. When a later step fails, SDL calls
  `DMEDIA_CloseDevice()`, which closes a port and frees a buffer.
- `AL_RATE` is a 32.32 fixed-point number, and only its integer half was set. The
  fraction came from the stack. Now `alIntToFixed()`.

The last two are right in technomancer's version of the file, which is how they
were noticed.

### A11. `src/video/x11/SDL_x11modes.c` — at 8 bpp a palette beats RGB332

A5 skips a visual SDL cannot name, which was enough on Newport: its 8-bit
TrueColor visual has BGR233 masks. An O2 (CRM graphics) also offers an 8-bit
TrueColor visual on its default 8-bit desktop, and there the masks *are* RGB332,
so A5 lets it through and TrueColor still wins over PseudoColor. The game then
ran in 256 fixed colours, and on its slowest path, a colour conversion of every
pixel.

At depth 8 the PseudoColor visual is now tried first. The game itself does not
get that far on an O2 any more, since `compat/sgi_glzoom.c` picks a 24-bit visual
there, but `SGI_NO_GL_ZOOM=1` and every other SDL program do.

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

## C. IRIX-specific fixes — and why they stopped being `sed`

### C1. `src/events/SDL_quit.c` — cast handlers for IRIX's unprototyped `sa_handler`

IRIX 6.5's headers declare both `signal()` and `struct sigaction::sa_handler`
K&R-style rather than POSIX's `void (*)(int)`. `<sys/signal.h>` builds
`sa_handler` and `SIG_DFL` from `__sigargs`, which expands to **nothing** under
`_SGIAPI` — the default, since the compiler predefines `_SGI_SOURCE` — and
`<internal/signal_core.h>` spells `signal()`'s the same way:

```c
#define __sigargs                       /* empty under _SGIAPI */
typedef __sigret_t (*SIG_PF)(__sigargs);   /* SIG_DFL's type */
__sigret_t (*sa_handler1)(__sigargs);
extern void (*signal(int, void (*)( )))( );
```

Up to C17, `void (*)()` accepts SDL's `void (*)(int)` without a cast. **C23
reads the empty list as `(void)`**, GCC 15 defaults to C23, and since GCC 14
passing a `void (*)(int)` where a `void (*)(void)` is wanted is a hard error —
in three places. The MIPS ABI passes the `int` in a register regardless of how
the callee was declared, so a cast at the call site is safe.

**The cast is to `__typeof__(SIG_DFL)`, not to a spelled-out type.** The first
version cast to `void (*)(void)`, which is right only for the stock headers.
SGI_Toolchain's sysroot (GCC 16.2) fixes the headers for C23 so that
`signal (SIGINT, handler)` compiles as written: there the handler type is
`void (*)(int)`, and a `void (*)(void)` cast became the same hard error the
other way round. `SIG_DFL` has the handler type of whichever headers are in
use, so one cast fits both, and pre-C23 too. The two handler comparisons
(`sa_sigaction == SIG_DFL`, `sa_handler == SDL_HandleSIG`) go through the same
macro, which removes the two "comparison of distinct pointer types" warnings the
stock headers gave under C23. `SDL_quit.c` now compiles with no diagnostics
under GCC 15.2 (stock headers) and GCC 16.2 (fixed headers), each in its
default C23 and in `-std=gnu17`.

Introduced as `SDL_SIGHANDLER()`, **guarded on `__sgi` and `__GNUC__`**
(`__typeof__`; MIPSpro predates C23 and needs no cast) and expanding to nothing
elsewhere — on every other platform the POSIX prototype is right and a blanket
cast would hide a real mismatch. *(PORTING.md §0b #3.)*

**C1 is two commits**: `4c9ef7c` with the `void (*)(void)` cast, and the
`__typeof__(SIG_DFL)` follow-up at the tip of the branch. They were not squashed
because release 0.2 records `1c0a60a`, the tip before the follow-up, and
rewriting the published branch would leave that release without its SDL commit.
Any rewrite does that, a rebase onto upstream included: before one, push a tag
on the old tip so the releases recording it can still fetch it, and squash the
two C1 commits then.

### C2. `src/stdlib/SDL_getenv.c` — guard `unsetenv()`

The `(HAVE_GETENV && HAVE_PUTENV && !HAVE_SETENV)` implementation of
`SDL_setenv()` calls `unsetenv()` unconditionally, with no `HAVE_UNSETENV` guard
— inconsistent with every other `HAVE_*` use in the file, and with the branch
condition above it, which exists precisely because the platform's environment API
is incomplete. A platform lacking `setenv()` may well lack `unsetenv()`, and IRIX
is one: configure reports both absent, then this branch is selected and fails to
compile. Skipping the call is safe — the following `putenv("name=value")`
replaces an existing entry per POSIX. *(PORTING.md §0b #4.)*

### Why these are commits now

**Both used to be `sed -i` in `build-sdl2.sh`**, applied to the disposable
working copy so they could not contaminate the vendored tree. They moved into the
submodule for one reason:

**`sed` exits 0 when its pattern matches nothing.** The `set -e` at the top of
that script never saw a failed patch. C2's pattern was anchored with `^` and `$`
and depended on exactly twelve spaces of indentation — any upstream reformatting
would have dropped the fix in silence, and the failure would have surfaced
somewhere naming neither the file nor the reason. That is the same class as the
"stale-build traps" in CLAUDE.md: the build succeeds, the binary looks fine, the
change is not in it.

As commits, the same drift is a rebase conflict. **Do not reintroduce build-time
`sed` patching of SDL.**

The structural separation they used to provide — generic in the tree,
IRIX-specific in the working copy — is now recorded per commit instead. Nothing
is lost: cherry-pick A2/A4/A5 when submitting upstream and leave C1/C2 behind.

### Still applied only to the working copy

Two things genuinely belong in [`build-sdl2.sh`](build-sdl2.sh) rather than in
the submodule, because they are properties of *how this target is built* and not
edits to any source file:

| what | why |
| --- | --- |
| **In-tree build** (`build-sdl2.sh` copies the tree and builds inside it) | SDL2's public headers `#include "SDL_config.h"` with *quotes*, and GCC searches the including file's own directory first — so an out-of-tree build always found the tree's stale committed `SDL_config.h` from some earlier native run, silently reintroducing macOS/BSD `HAVE_*` results. Confirmed with `gcc -H`. *(§0b #2.)* |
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

## E. Checking the changes are all there

This section used to be a list of `grep` commands, because the tree had no
`.git` and there was no diff to consult. **Do not reintroduce that list.** It had
to be maintained by hand, it drifted, and two of its greps were already too weak
to trust on their own — A3's matched the explanatory comment as well as the fix,
and A2's symbol occurs in several unrelated places.

Ask git instead:

```sh
git -C external/sdl2-irix log --oneline upstream/main..HEAD   # expect 9
git -C external/sdl2-irix diff upstream/main...HEAD           # exactly what changed
```

If the two disagree with what this document describes, this document is wrong;
the submodule is the record.

The one thing git cannot check for you is that the superproject points at the
right commit. That is its own failure mode — the build uses the submodule's
working tree, so a fix can be live locally while the recorded pointer still names
the previous commit, and a fresh clone silently builds without it:

```sh
git ls-tree HEAD external/sdl2-irix          # what the superproject records
git -C external/sdl2-irix rev-parse HEAD     # where it actually stands
```

**If 8-bit output breaks, check all of A2/A4/A5/A6 before trusting the error
message** — see the chain in the Index. That remains the one piece of knowledge
no tool will hand you.

All of A2, A4 and A5 are **generic X11-backend bugs**, not IRIX-specific, and are
candidates for upstream once the diagnostics in section B are stripped.
In release 1.1, `make sdl-patches` produces the `format-patch` series for sending them.
