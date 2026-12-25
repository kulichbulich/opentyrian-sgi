# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Working agreement

**Do not `git commit` unless explicitly asked to.** Make the change, build it,
verify it, report — and then stop and leave the working tree dirty. The reason
is specific to this project rather than a general preference: a fix here is not
finished when it compiles. It is finished when it has run on a real SGI, and
that round trip belongs to the person with the machine. Bug #11 took three
separate hardware runs to close, and each intermediate state built cleanly and
looked correct.

This applies to the SDL2 submodule too, where committing early is worse: the
superproject records a pointer, so a commit there that the superproject does not
follow is a fresh clone that silently builds without the fix.

## Project Overview

This is a self-contained cross-compilation project that ports **OpenTyrian2000** (an
open-source recreation of the DOS shooter Tyrian 2000) to **SGI Indy / IRIX 6.5 (MIPS
N32 ABI)**.

**The deployment target is a real Indy; the `iris` emulator in the parent `SGI/`
repo is a test platform.** That distinction decides several things below, most
importantly that emulator frame rates are *not* predictive of hardware and that
the 8-bit display path — exotic on the 24-bit test guest — is the native one on
the machine this is actually for.

Two companion documents, both worth reading before changing anything:
[PORTING.md](PORTING.md) is the narrative (design rationale, every bug found and
its fix, runtime risks) and [SDL-CHANGES.md](SDL-CHANGES.md) explains what was
changed in SDL2, why, and which of those fixes form one chain. This file only
summarises what is needed to act quickly.

**This project is a git repository and SDL2 is a submodule.** That is recent, and
it changed how the SDL fixes are carried: they used to be direct edits to a
sibling `Library/sdl2-irix` tree with no `.git` at all, plus two `sed -i` patches
in `build-sdl2.sh`. Both mechanisms are gone. The submodule at
`external/sdl2-irix` points at our fork and carries fifteen commits on top of
upstream, one logical fix each (C1 is two) — so `git diff upstream/main...irix-opentyrian` is
now the authoritative answer to "what did we change", and a rebase reports
conflicts instead of silently dropping work.

The build is a **three-stage cross-compilation** run entirely on the Linux host using
the `mips-sgi-irix6n32` toolchain from `SGI_GCC/` (sibling directory in the parent
repo). Nothing here targets the host — every build artifact is a MIPS/IRIX binary
meant to run inside the emulated (or real) Indy.

## Build Commands

Run from this directory (`Game/opentyrian-sgi/`):

```sh
git submodule update --init external/sdl2-irix   # once, if not cloned --recursive
./build-sdl2.sh        # Stage 1  -> lib/lib/libSDL2.a       (cross-built IRIX SDL2)
./build-sdl2_net.sh    # Stage 1b -> lib/lib/libSDL2_net.a   (network multiplayer)
make                   # Stage 2  -> opentyrian2000.bin      (the game, network enabled)
make debug             #          -> opentyrian2000-debug.bin (-O0 -g3, asserts on)
make deploy            # Stage 3  -> stages binary + config + data into build/deploy/
make sgi_deploy        #          -> pushes that tree to the iris NFS share (implies deploy)
make release           #          -> a .zip, .tar.gz and .tardist in release/ (needs a tag)
```

`build-sdl2.sh` fails with the exact `git submodule` command to run if the
submodule is missing, rather than dying somewhere inside `tar`.

- `make WITH_NETWORK=0` — build single-player-only, skips the SDL2_net dependency
  entirely (no need to run Stage 1b first).
- `make TYRIAN_DIR=/some/irix/path` — override where the built binary looks for game
  data at runtime (default `/usr/local/share/games/opentyrian2000`).
- `make GAME_SRC=<path>` — point Stage 2 at a different game source tree (e.g. the
  `-esp` variant's gameplay sources); see PORTING.md §5 for the caveats (must exclude
  ESP-only/`_vita.c`/`macos-bundle.*` files).
- `make CONFIG_IN_CWD=0` — restore stock `$XDG_CONFIG_HOME`/`$HOME` lookup for
  `opentyrian.cfg`/`tyrian.cfg`/`tyrian.sav`. Default (`=1`) keeps them in the
  directory the game is started from; see "Config and save file location" below.
- `make VIDEO_INFO=0` — drop the startup graphics-mode report (see "Graphics mode
  report" below).
- `make NATIVE_TEX_FORMAT=0` — build the render texture as hardcoded RGB888 like
  upstream, instead of the window's own format. Default (`=1`) avoids a per-pixel
  channel swap on IRIX's BGR888 visual; see "Graphics mode report" below.
- `make FPS_COUNTER=0` — leave out the frame rate counter. Default (`=2000`) is the
  reporting interval in milliseconds. **Compiled in but silent: it reports only
  when the game is run with `--fps`** (or a bare `fps`), because a line every two
  seconds forever is what you want while measuring and noise while playing. Its
  output, like every other `video:`/`audio:`/`sgi:` line, goes to **stdout** so that
  `./opentyrian2000.bin --fps > dump.log` captures a session; see "Measuring frame
  rate" below.
- `make GL_ZOOM=0` — drop the IRIS GL hardware-zoom path. Default (`=1`) lets the
  graphics hardware do the 2x/4x pixel replication instead of the CPU: measured
  on an O2, 2x went 22.9 → 9.1 ms/frame and 4x went 106.0 → 20.4 ms/frame.
  Selected at **runtime**, on truecolor displays and on any O2; `SGI_NO_GL_ZOOM=1` in the
  environment turns it off without a rebuild. See "Hardware zoom" below.
- `make MAX_FPS=0` — restore the game's stock speed caps, which top out at
  Pentium Hyper's 48.6 fps. Default (`=60`) pins the fast Game Speed modes to
  60 fps and slows anything above it. Note this changes gameplay speed, not just
  the draw rate; see "Measuring frame rate" below.
- `make VERSION_BANNER=0` — drop the two `sgi:` startup lines reporting the port
  version, build type and SDL revision; see "Versioning and releases" below.
- `make SUBMODULE_CHECK=error` — refuse to build when the SDL2 submodule is not
  at the commit this repository records, or has uncommitted changes. Default
  (`=warn`) prints it and carries on, because that state is a normal stage of the
  edit/build/test-on-hardware loop; `=off` says nothing. See stale-build trap #5.
- `make TRIM_SCALERS=0` — restore upstream's nine-entry Scaler menu. Default
  (`=1`) offers 1x/2x/3x/4x and nothing else, because the other five interpolate
  colours: meaningless on an indexed Indy, and on a truecolor machine picking one
  silently costs the 4.1× that hardware zoom is worth at 4x. See "The scaler
  list" below.
- **8-bit palette output has no build switch** — it turns itself on at runtime
  when the X display is indexed, which is the default on real Indy hardware, and
  stays off on a 24-bit desktop. One binary covers both; see "8-bit palette
  output" below. It needs the A4/A5 commits in the SDL2 submodule, so rebuild
  all three stages if coming from an older checkout.
- `make FAST_NN_SCALER=0` — use `video_scale.c`'s stock `nn_32()` instead of the
  MIPS-tuned replacement in `compat/sgi_video_scale.c`. Default (`=1`) hoists the
  palette lookup out of the replication loop, pairs output pixels into 64-bit
  stores, and writes both doubled rows in one pass; see "The replaced
  nearest-neighbour scaler" below.
- **Note that `build-sdl2.sh` wipes all of `lib/`, so Stage 1b
  (`./build-sdl2_net.sh`) has to be re-run after it** or `make` fails its
  `check-sdl2` test.
- `make SKIP_REDUNDANT_CLEAR=0` — keep upstream's unconditional per-frame
  `SDL_RenderClear()`. Default (`=1`) skips it when the picture already covers the
  whole window, saving a `w*h*4` byte fill per frame.
- `make AUDIO_RATE=44100` — restore upstream's audio rate. Default is `11025`
  because OPL2 synthesis at 44.1 kHz starves everything else on an emulated Indy;
  `AUDIO_RATE=0` only reports the negotiated spec without changing it. See "Audio
  rate and the frozen-picture livelock" below.
- `make deploy` — builds, then stages everything the Indy needs onto the host side
  of the NFS share. Overridable variables:
  `DEPLOY_TARGET_DIR` (default `build/deploy/`), `DEPLOY_GUEST_DIR` (that
  same directory as IRIX sees it, default `/shared/<basename>`, used only for the
  instructions printed at the end), `DEPLOY_DATA_DIR` (default `data/tyrian2000`),
  `DEPLOY_CFG` (default `config/opentyrian-B-2x-center.cfg`; see the config table
  below for what each one costs). It refuses to deploy a Tyrian 2.1 data set or a
  non-big-endian binary.
- `make clean` — removes `build/obj/`, `opentyrian2000.bin`, `opentyrian2000.lst`.
  Does **not** clean Stage 1/1b (`build/sdl2/`, `build/sdl2_net/`, `lib/`).
- `make sdl-patches` — writes `patches/sdl2-irix/` from the submodule branch with
  `git format-patch`. The output is **gitignored and generated on demand**: nothing
  reads or applies it, the submodule is the record. It exists for sending A2/A4/A5
  upstream. See "Where the SDL2 changes live" below for why it is not committed.

**Paths are derived, not hardcoded.** `PROJECT_ROOT` comes from the location of
`cross-env.sh` / the `Makefile`, and `SGI_ROOT` defaults to two levels above it —
this project's usual home being `<SGI_ROOT>/Game/opentyrian-sgi`. Both `SGI_ROOT`
and `TOOL` are overridable, so the tree can be cloned anywhere:

```sh
make TOOL=/opt/cross/irix-gcc65n32
SGI_ROOT=/srv/sgi ./build-sdl2.sh
```

`SGI_ROOT` is only ever used to reach things *outside* the repository — the cross
toolchain and the emulator's shared directory. `cross-env.sh` checks the toolchain
exists up front and fails naming the variable to set, rather than producing a
hundred confusing compiler errors later.

One wrinkle worth knowing before editing `cross-env.sh`: it is *sourced*, so `$0`
is the calling script and `dirname "$0"` cannot find it. There is no portable
POSIX equivalent of `${BASH_SOURCE[0]}`, so it takes `PROJECT_ROOT` from `$HERE`,
which every script that sources it already computes, and falls back to `$PWD`.

There is no test suite; correctness is verified by building cleanly (0
warnings expected at `-O2`, see "Optimisation flags" for LTO) and running the resulting binary inside the
emulator (see "Deploying and running" below).

## Architecture / Directory Layout

Everything needed lives inside this repository. Nothing outside it is read at
build time except the cross toolchain itself:

```
external/sdl2-irix/        # SUBMODULE -> our fork of the IRIX SDL2 port,
                            # branch irix-opentyrian, 15 commits over upstream
external/sdl2_net/         # vendored + frozen SDL_net sources (see its
                            # PROVENANCE.md); Stage 1b copies these
cross-env.sh              # toolchain + path config, sourced by the two SDL scripts
opt-flags.sh              # the optimisation flags for a given compiler, one place
                            # for all three stages -- see "Optimisation flags"
build-sdl2.sh              # Stage 1  -> cross-builds static libSDL2.a into lib/
build-sdl2_net.sh          # Stage 1b -> vendors + cross-builds static libSDL2_net.a into lib/
Makefile                   # Stage 2  -> compiles opentyrian2000-master/src against lib/
compat/sgi_compat.h        # missing libc/libm prototypes (snprintf/vsnprintf/round/roundf)
                            # + macros redirecting a handful of libc/SDL calls;
                            # force-included into every game translation unit via -include
compat/sgi_sdl_hooks.c     # the wrappers those macros point at (graphics-mode report,
                            # native texture format, redundant-clear skip, FPS counter,
                            # audio rate cap) -- a real TU, built by its own Makefile
                            # rule *without* the -include above
compat/sgi_scalers.c       # the scalers[] table: 1x/2x/3x/4x instead of
                            # upstream's nine, five of which interpolate colours.
                            # Installed by renaming video_scale.c's table with -D
compat/sgi_video_scale.c   # MIPS-tuned replacement for video_scale.c's nn_32()
                            # (see FAST_NN_SCALER); another real TU, same rule
compat/sgi_libc.c          # libm functions an older IRIX 6.5 does not export
                            # (round/roundf) -- see "Symbols the target does not have"
compat/sgi_timing.c        # frame rate ceiling: wraps the game's setDelaySpeed()
                            # so the fast Game Speed modes land on MAX_FPS
compat/sgi_glzoom.c        # IRIS GL rectzoom: hardware does the 2x/4x pixel
                            # replication. dlopen'd, never linked -- see GL_ZOOM
compat/sgi_hooks.h         # shared between the two compat TUs only (not the game):
                            # sgi_palette_direct_active(), which the scaler and the
                            # SDL hooks must agree on -- the 8/32-bit decision.
SDL-CHANGES.md             # what each SDL2 commit changes and why; which of them
                            # form one chain that must not be split up
compat/sgi_modeswitch.c    # --modeswitch: fullscreen in a lower video mode, and the
                            # child process that gives the desktop its own back
compat/sgi_version.c       # the startup version banner; the only TU that includes
                            # the generated build/obj/sgi_version.h
release/                   # templates of the texts and the .tardist start script
                            # (*.in, tracked) AND the archives
                            # `make release` writes here (gitignored by pattern).
                            # The archives are deliverables, so they deliberately do
                            # not live under build/; only their staging tree does.
config/                    # ready-made opentyrian.cfg variants for video perf testing
tools/iris-sample.sh       # samples the guest's instruction traceback from a running
                            # iris (freezes the guest per sample -- see "Profiling")
tools/iris-report.py       # turns those dumps into a symbol-attributed PC histogram
tools/mkiso-irix.sh        # any release zip -> ISO9660+Rock Ridge CD image for IRIX
                            # (standalone; not called by `make release`)
tools/mktardist-irix.py    # any release zip -> .tardist for IRIX's inst, made on the
                            # PC without gendist (called by `make release`)
tools/bench/               # one measured run of the game's demo on an SGI (run.sh),
                            # the whole matrix (matrix.sh) and their two helpers;
                            # results and exact configuration in doc/BENCHMARK.md
rse/                       # RPM package for SGUG-RSE: spec, launcher and the scripts
                            # to fetch, check, build and time it (rse/README.md).
                            # Builds from the GitHub archives of a tag, not from
                            # this tree: a change here needs a release first
tools/check-target-symbols.sh # binary's undefined symbols vs. the REAL machine's
                            # libraries -- the only way to catch `rld:
                            # unresolvable symbol` before it happens
opentyrian2000-master/src/ # game source (self-contained copy; standard SDL2 code path)
data/tyrian2000/           # host-side copy of the freeware Tyrian 2000 data files
                            # (79 files; NOT the Tyrian 2.1 set -- see below)
lib/                       # (generated) Stage 1/1b install prefix: staged SDL2/SDL2_net
                            # headers + static libs — what Stage 2 links against
build/                     # (generated) all disposable intermediate trees:
                            #   build/sdl2/src/   - in-tree SDL2 working copy (Stage 1)
                            #   build/sdl2_net/   - vendored SDL2_net sources (Stage 1b)
                            #   build/obj/        - game .o files (Stage 2)
                            #   build/deploy/     - staged tree for the target
                            #                       (Stage 3; survives `make clean`)
opentyrian2000.bin          # final deliverable: IRIX N32 MIPS executable
opentyrian2000.lst          # its objdump disassembly (for debugging)
```

**Rule of thumb:** `lib/` is what Stage 2 links against; `build/` is disposable
working state for all three stages; **every IRIX-specific fix for the game is
isolated into `compat/`**, never patched into `opentyrian2000-master/src`. SDL2
is the one thing that could not be handled that way, so it is a submodule you
edit and commit to normally.

**The exception, and it is a narrow one.** That rule is about *fixes* — anything
that exists because the target is IRIX. It keeps them legible as a set and
means a newer game release can be dropped in without hunting for them. It is
not a rule about **fork decisions**: choices this port makes about what the game
*is*, which have no compat-layer equivalent because there is nothing to
intercept. Removing a menu item is the clear case — `setupMenu()`'s table is a
`static const` local, so no macro, no symbol and no wrapper can reach it, and
the alternative is a menu entry that is present and does nothing.

Four such edits exist, all in the "this port only does Center" decision below
(a fifth is a bug of the game itself, see the paragraph after the table):

| file | edit |
| --- | --- |
| `opentyr.c` | the Scaling Mode menu item, its enum member, its three `case`s and its two picker helpers |
| `video.c` | `scaling_mode` defaults to `SCALE_CENTER`, and `set_scaling_mode_by_name()` ignores its argument |
| `config.c` | the built-in default scaler is `"2x"`, not the `"Scale2x"` this build no longer has |

The fifth is a fix with no seam either: ten loops in `mainint.c`, `menus.c`,
`opentyr.c`, `tyrian2.c` and `xmas.c` kept the last mouse position in a `Uint16`
local, which is wrong as soon as the pointer is left of or above the picture
(PORTING.md, Bug #14).

Keep it that way: a *fix* that could live in `compat/` and does not is a
regression, and `git diff` on that directory should stay short enough to read
in one go.

## Where the SDL2 changes live

`external/sdl2-irix` is a submodule on branch `irix-opentyrian`, fifteen commits
over upstream `a6deda6`, one logical fix each (C1 is two, see SDL-CHANGES.md §C1):

| commit | what |
| --- | --- |
| A1 | recreate the missing `build-scripts/mkinstalldirs`, `updaterev.sh` |
| A3 | stop `SDL_GetTicks()` reading IRIX's wrapping cycle counter |
| A2 | return a pixel *format*, not a pixel *type*, for depth-8 indexed visuals |
| A5 | do not select a visual whose pixel format SDL cannot name |
| A6 | stop discarding screens whose display mode is indexed |
| A7 | legacy (non-EWMH) fullscreen: undecorate and move/resize, instead of a reparent the WM answers by unmapping the window |
| A4 | writable colormap for PseudoColor + push the surface palette |
| B | startup diagnostics for the visual/pixel-format path |
| C1 | cast signal handlers to `__typeof__(SIG_DFL)`, the handler type of whichever IRIX headers are in use (stock or C23-fixed) |
| C2 | guard the `unsetenv()` call in `SDL_setenv`'s putenv fallback |
| A8 | `dlopen` `libX11.so.1`, the name the game links |
| A9 | display modes through the X server's SGI-VIDEO-CONTROL, for `--modeswitch` |
| A10 | a sound device that cannot be opened is an error, not a crash |
| A11 | at 8 bpp prefer PseudoColor to RGB332 |

**To change SDL2: edit in the submodule, commit there, then commit the new
pointer in the superproject.** Both commits, or a fresh clone gets a dangling
reference.

Three things about this arrangement are worth internalising:

- **C1 and C2 used to be `sed -i` in `build-sdl2.sh`**, applied to the working
  copy. They moved because **sed exits 0 when its pattern matches nothing**, so
  `set -e` never noticed a failed patch — and C2's pattern was anchored `^`/`$`
  and depended on exactly twelve spaces of indentation. Upstream reformatting
  would have dropped the fix in silence. As a commit, the same drift is a rebase
  conflict. Do not reintroduce build-time `sed` patching of SDL.
- **A2/A5/A6/A4 are one chain**, not four independent fixes; each was hidden
  behind the one before it and every intermediate state fails by naming the wrong
  layer. SDL-CHANGES.md has the table. If 8-bit output breaks, check all four
  before believing any single error message.
- **B sits deliberately at the tip** so the diagnostics can be dropped or gated
  in one step before submitting A2/A4/A5 upstream — those three are generic X11
  backend bugs, not IRIX-specific.

`make sdl-patches` regenerates a `format-patch` series into `patches/`, which is
gitignored on purpose. A generated artefact committed to a repo goes stale the
first time someone commits to the submodule and forgets to regenerate, and then
it lies — the same flaw that made this file's older grep-based checklists
untrustworthy. The submodule is the record; generate the patches when you
actually need to send them somewhere.

### Why things are shaped this way (condensed from PORTING.md §0)

- **SDL2 provider**: the IRIX port of SDL 2.0.14 by IRIXNet-Development
  (upstream on Codeberg), carried as the `external/sdl2-irix` submodule — it
  already has X11 video + dmedia audio backends for IRIX, no hand-written shim
  needed. Submoduled rather than vendored because upstream is actively tracked
  and a rebase to 2.0.24 is the declared goal; `git rebase` is the right tool for
  that, patch files are not.
- **OpenGL disabled**: GLEW isn't in the sysroot; the game renders via SDL's software
  renderer instead. This is about *upstream's* GL renderer only — the sysroot does
  ship `libGL.so`/`libGLcore.so` and IRIS GL (`libgl.so`).
- **Network**: `SDL2_net` is vendored in `external/sdl2_net/` — sources that
  implement the classic SDL_net 2.x API `network.c` actually calls; only the
  `#include <SDL3/SDL.h>` line needed rewriting, and that is already applied to
  the vendored copy. Vendored rather than submoduled because it is frozen: one
  line was ever changed and no upstream is tracked. It also had to come in-repo
  because the sibling tree Stage 1b used to copy from **was deleted**, which broke
  network builds silently — a build step reaching outside the repository is a
  dependency nobody versions. See `external/sdl2_net/PROVENANCE.md`.
- **ABI**: `-mabi=n32`, big-endian MIPS. IRIX N32 libs live in `lib32`. Tyrian's data
  files are little-endian — anything bypassing SDL's `SDL_SwapLE*` helpers when
  reading raw game data would misbehave on this target (see "Known risks" below).
- **`compat/sgi_compat.h`**: the sysroot's `stdio.h`/`math.h` don't declare
  `snprintf`/`vsnprintf`/`round`/`roundf` even though the symbols exist in
  `libc.so`/`libm.so`; the header is force-included (`-include`) rather than patching
  the 11+ game source files that use them.

Six real build bugs (autotools infra, header include-order shadowing a stale
`SDL_config.h`, a K&R-style `signal()` prototype, a missing `HAVE_UNSETENV` guard,
`AC_CHECK_FUNCS` false positives, and the missing libc prototypes above) were found
and fixed while getting this to build; PORTING.md §0b has the full table with root
causes and exact fixes — consult it before re-debugging any of these from scratch,
especially if bumping the vendored SDL2 version.

A seventh, **runtime** bug was found on first actual launch inside `iris`: IRIX's
default X11 visual is 8-bit PseudoColor (confirmed via `xdpyinfo`), and
`src/video/x11/SDL_x11modes.c`'s `X11_GetPixelFormatFromVisualInfo` returned the
wrong enum (`SDL_PIXELTYPE_INDEX8` instead of `SDL_PIXELFORMAT_INDEX8`) for that
case, which surfaced several layers up as SDL's generic
`Couldn't find matching render driver` renderer error. Fixed in the submodule as
commit A2 (see PORTING.md "Bug #7") since it's a generic X11-backend bug, not
IRIX/N32-specific — **rebuild all three stages** after touching that file.

## Versioning and releases

The build reports itself at startup, right after the game's own welcome banner:

```
sgi: opentyrian-sgi 0.1 (release), commit 2026-08-25
sgi: SDL2 2.0.14, submodule 1f1ae65
```

The game's own `v2.1.???` on the line above is upstream's placeholder and is
deliberately left alone — it is the version of Tyrian, not of this port.

**The version comes from a generated header, not a `-D`.** `PORT_VERSION` is
`git describe --tags --always --dirty`; the Makefile writes it into
`build/obj/sgi_version.h` and only `compat/sgi_version.c` includes it. Upstream
uses `-DOPENTYRIAN_VERSION` instead (`opentyrian2000-master/Makefile:59`), which
would be wrong here: every `-D` lands in `.build-flags`, so a version in
`CPPFLAGS` means recompiling all ~50 game objects on **every commit**. A header
is a file, so make rebuilds the one translation unit that reads it. The header is
rewritten only when its contents actually change, for the same reason the flags
stamp is.

**The date is the commit date (`%cs`), never the build date.** A build timestamp
would make two builds of one commit differ, and byte-identical rebuilds are a
property this project has already leaned on — it is how the git migration was
shown to have changed no code.

**`--tags` is load-bearing in every `git describe` here.** This project's tags are
lightweight, and without `--tags` git considers only *annotated* ones and reports
`no tag exactly matches <sha>` for a tag that is plainly there. That failure reads
as "you forgot to tag" when you did not. Annotated tags (`git tag -a`) are
slightly preferable for releases since they carry a message and a tagger, but
lightweight ones work fine.

### `make release`

Builds, stages via `deploy`, and packs the same tree into `release/` three times,
as `opentyrian2000_v<ver>.zip`, `.tar.gz` and `.tardist`: the binary, config, data,
INSTALL.txt and COPYING. There is no archive without the data any more. The `.tar.gz` is for
the SGI itself: IRIX 6.5.22 has `gzip` and `tar` in `eoe.sw.base`, but no `unzip`
(`gzcat x.tar.gz | tar xf -`). The one attached to release 1.0 was repacked from
the zip by hand, because the Makefile at that tag makes only the zip.

The zip and the tar.gz carry a single top-level directory of the same name, so unpacking cannot
scatter 80 files into someone's working directory. `INSTALL.txt` is generated
from `release/INSTALL.txt.in` with the version substituted in.

The executable inside keeps the plain name `opentyrian2000.bin` — every
instruction in this project and in INSTALL.txt refers to it, and versioning the
executable itself would leave all of them wrong.

`RELEASE_VERSION` always carries exactly one `v`: it strips any the tag already
has, so tags of either `0.2` or `v0.2` produce `opentyrian2000_v0.2.zip` and
never `vv0.2`.

Note the split of directories: the archives land in `release/` while the tree
they are built from stays in `build/release/`. That follows this project's own
rule that `build/` holds disposable working state and never a final deliverable.

It is **strict on purpose**, and refuses to run unless:

- HEAD sits exactly on a tag — a release must be reproducible from a name;
- the working tree is clean;
- the SDL2 submodule is clean **and** at the commit this repository records.

That last check matters more than it looks: a binary built from an uncommitted
submodule state cannot be rebuilt by anyone, including you next month.
`ALLOW_DIRTY=1` skips all of them for a dry run — the version then carries git's
own `-dirty` suffix, so a test archive can never be mistaken for a real one.

### `tools/mktardist-irix.py` — a zip into a package for `inst`

```sh
tools/mktardist-irix.py release/opentyrian2000_v1.1.zip  # -> release/…v1.1.tardist
inst -a -f opentyrian2000_v1.1.tardist                   # on the SGI, as root
inst -a -R opentyrian2000                                # removes it again
```

`make release` calls it, and it packs older release zips as well; the 1.1 package
was made that way, after the tag. The files are those of the zip. Added are a
start script, `/usr/bin/opentyrian2000`, which gives every user their own settings
in `~/.config/opentyrian2000` (the binary uses the current directory), and
`README.txt`. inst knows two subsystems, `opentyrian2000.sw.base` and `.sw.data`,
and an integer version: 1.1 is 10100, 1.1.2 would be 10102.

- **The formats were worked out from gendist's output**, and the script's own
  docstring says where it deviates. To check a change, run gendist (`inst_dev`) on
  the same files, spec and `.idb` with `-nostrip` and compare.
- **`shapes).dat` is the trap.** gendist skips it with one line of error, or, if
  its name is quoted, writes a package at which inst stops: "Archive
  opentyrian2000.sw is corrupt". After any change, install the package and compare
  all files with the zip's; that the game starts proves nothing, because this file
  is only read in some levels.
- **The binary must not get `needrqs`**, which gendist adds by itself: `rqs` would
  rewrite it after the installation.

### `tools/mkiso-irix.sh` — a zip into a CD the Indy will mount

```sh
tools/mkiso-irix.sh release/opentyrian2000_v0.2.zip      # -> release/…v0.2.iso
```

Deliberately **not** wired into `make release`: it takes any zip, and a disc
image is a different deliverable with a different lifetime from the archive it
came from. `-o` picks the output, `-V` the volume ID, `-J` adds a Joliet tree,
`-d` keeps the archive's top-level directory, `-f` overwrites, `-k` leaves the
staging tree behind. `MKISOFS=` overrides the backend (tried in order:
`xorrisofs`, `genisoimage`, `mkisofs`; verified working with the first two).

Four decisions in it, all about the target rather than the format:

- **Pure ISO9660, never hybrid.** `iris/HELP.md` records hybrid discs (Hot Mix
  19 and the like) failing to automount on this setup — mediad and the kernel
  disagree about the device block size — while pure ISO9660 mounts fine. So no
  HFS, no EFS partition, no boot record. Joliet is offered because IRIX ignores
  it outright, but it is off by default for the same reason: fewer structures,
  fewer things for mediad to trip over.
- **`-r`, not `-R`.** Rationalised Rock Ridge zeroes uid/gid, clears the write
  bits (it is a CD) and spreads any single execute bit to all three — so
  `opentyrian2000.bin` arrives as `-r-xr-xr-x` whatever the umask was when the
  zip was packed. Without Rock Ridge at all, IRIX still mounts the disc, but
  with uppercase mangled names and nothing executable.
- **`-iso-level 2`**, so the fallback ISO9660 tree allows 31-character names
  instead of 8.3 — `OPENTYRIAN2000.BIN` rather than a hash, for anything that
  cannot read Rock Ridge.
- **The single top-level directory is hoisted to the root.** A disc is already
  that container; keeping it would bury the game one level deeper for nothing.

It verifies rather than trusting exit 0: `isoinfo -d` must report a Rock Ridge
signature, and the entry count walked through `isoinfo -f -R` must match what
was staged. It warns (without refusing) about names over 31 characters and
directories nested past ISO9660's eight levels, both of which are fine over Rock
Ridge and degrade badly without it.

Checks worth repeating by hand if a disc misbehaves — the second one proved the
binary survives the round trip byte-for-byte:

```sh
isoinfo -l -R -i out.iso | grep opentyrian2000.bin   # expect -r-xr-xr-x, uid/gid 0
isoinfo -i out.iso -R -x /opentyrian2000.bin | md5sum
```

### `make debug`

`-O0 -g3`, and **without `-DNDEBUG`**. It re-enters make with `BUILD_TYPE=debug`,
which selects `build/obj-debug/` and `opentyrian2000-debug.bin`, so switching
between debug and release costs no rebuild and a debug binary cannot be deployed
by mistake. Each object directory carries its own `.build-flags`.

Dropping `NDEBUG` does two things beyond enabling `assert()` in 19 of the game's
files: `opentyr.c:844` wraps `intro_logos()` in `#ifdef NDEBUG`, so **a debug
build skips the intro** and goes straight to the menu. That is upstream's
deliberate choice, not a side effect — and convenient, but worth knowing before
you conclude the intro is broken.

`make clean` removes both build types, not just the currently selected one.

## Deploying and running

**Current emulator: `iris`** (a Rust SGI Indy emulator — replaced the older
MAME-based setup PORTING.md §4 describes; that section is now historical).
It runs from **`SGI/iris_kulich/`** — the fork, which is now both the build tree
and the emulator's data home. `SGI/iris/` is the retired checkout; nothing reads
from it any more.
Deployment is two steps, deliberately split:

```sh
make deploy       # stage  -> build/deploy/{opentyrian2000.bin,opentyrian.cfg,config/,data/}
make sgi_deploy   # push   -> $(SGI_DEPLOY_DIR), the iris NFS share (implies `deploy`)
```

**`make deploy` stages inside this project**, not into the emulator's machine
directory: the emulator is only one way to reach a target, the real Indy being the
other, so staging must not depend on the emulator being set up at all. `make
clean` deliberately leaves `build/deploy/` alone — it is what the guest is
currently running from.

**`make sgi_deploy` is the emulator-specific half.** It copies that tree into
`SGI_DEPLOY_DIR` (default
`…/SGI_Emu/sgi_irix_machine/host_shared/opentyrian`) and prints the matching
in-guest paths. It *copies*, it does not mirror: anything else already in that
directory is left alone and merely reported, since it is not the Makefile's to
delete.

The alternative, if the extra step is not wanted, is to point iris's own NFS
export at this project's `build/` and use `make deploy` only:

```toml
[nfs]
shared_dir = "/media/kulich/data/Emulation/SGI/Game/opentyrian-sgi/build"
```

which makes the staged tree `/shared/deploy` in the guest, matching
`DEPLOY_GUEST_DIR`. Changing `shared_dir` needs an emulator restart.

Then inside IRIX (gateway defaults to `192.168.0.1`; see `iris/HELP.md` "NFS file
sharing" if `nat_subnet` was changed) — paths below are for the `sgi_deploy`
route; `make deploy`/`make sgi_deploy` each print the ones that apply to it:

```sh
mkdir -p /shared
mount 192.168.0.1:/ /shared
mkdir -p /usr/local/share/games/opentyrian2000
cp /shared/opentyrian/opentyrian2000.bin /shared/opentyrian/opentyrian.cfg \
   /shared/opentyrian/data/* /usr/local/share/games/opentyrian2000/
cd /usr/local/share/games/opentyrian2000
chmod +x opentyrian2000.bin
./opentyrian2000.bin
```

Copy into `TYRIAN_DIR` rather than running straight off the NFS mount — the game
does read/write in that directory (config, saves).

If IRIX reports `cannot execute binary file`, the copied file is not a valid
IRIX/MIPS binary (wrong arch, truncated, or a stale copy) — rebuild with `make`
and sanity-check before redeploying:

```sh
$TOOL/bin/mips-sgi-irix6n32-readelf -h opentyrian2000.bin   # expect: ELF32, big-endian, MIPS R3000, EXEC
```

## Config and save file location

By default this build reads and writes `opentyrian.cfg`, `tyrian.cfg`, `tyrian.sav`
and demo recordings in **the directory the game was started from** — not in
`$HOME/.config/opentyrian2000`. Upstream's `get_user_directory()`
(`config.c`) derives that path from `$XDG_CONFIG_HOME`, then `$HOME`, and only falls
back to `"."` when neither is set; `compat/sgi_compat.h` hides those two variables
from `getenv()` (guarded by `-DSGI_CONFIG_IN_CWD`, set by the Makefile's
`CONFIG_IN_CWD ?= 1`) so the `"."` branch is always taken. That keeps
`opentyrian2000-master/src` pristine, and avoids the silent failure the stock path
has on IRIX: `config.c` only `mkdir()`s the *last* path component, so with a
nonexistent `$HOME/.config` nothing could ever be saved. Build with
`make CONFIG_IN_CWD=0` for stock behaviour. Verify it took effect with
`mips-sgi-irix6n32-objdump -d build/obj/config.o` — `get_user_directory` should
contain no `getenv` call at all (gcc folds it to a store of `'.'`).

`config/` holds three ready-made `opentyrian.cfg` variants for measuring the
software-render cost (copy one next to the binary, as `opentyrian.cfg`, or point
`make deploy DEPLOY_CFG=` at it):

| file | scaler | window | 32bpp, `iris` | 32bpp, `iris_jit` | **8bpp, `iris_jit`** |
| --- | --- | --- | --- | --- | --- |
| `opentyrian-A-1x-center.cfg` | 1x | 320×200 | **32.4** | not measured | 33.5 (capped) |
| `opentyrian-B-2x-center.cfg` | 2x | 640×400 | 20.5 (was 18) | 31 | **38–44.8** |
| `opentyrian-D-4x-center.cfg` | 4x | 1280×800 | not measured | 10 (was 9) | **~31** |

There used to be a fourth, `opentyrian-C-scale2x-integer.cfg`, measuring the
Scale2x filter at `Integer` scaling — always worse than B and unusable on an
indexed display. It went when `TRIM_SCALERS` removed the interpolating scalers
from the build; a config naming one now silently means the plain zoom of the
same size (see "The scaler list" below).

The last column is the same binary on an 8-bit guest, where the palette path
switches itself on, and it is the one that matters for real hardware. **Mind the caps**: the 1x figure sat within 1 fps of
the 34.8 fps Normal-speed throttle for thirty consecutive intervals, so it is a
lower bound, not a measurement — see "Fix `gameSpeed` before comparing anything"
below. The 2x and 4x figures are genuinely renderer-limited. It is worth **3.1× at 4x** (10 → 31 fps), which makes
a native 1280×800 picture viable for the first time — with no host-side scaling,
which does not exist on a real Indy anyway.

The "was" figures are before `FAST_NN_SCALER`. Read fps from the **interval**
readings once the demo is running, not from `avg` — `avg` includes the title
screen, where presents happen only on input, and takes thousands of frames to
shed it.

> **These numbers are emulator numbers, and the deployment target is a real
> Indy.** `iris`'s cost model is not an R4400's — its dominant cost is the
> simulated memory path, which is why halving `nn_32`'s instruction count bought
> only +14% there. Emulator fps are **not predictive of real hardware in either
> direction** and must not be used to accept or reject a change for the Indy. Two
> things that follow: the host-side `scale = 2` trick below exists only in the
> emulator, and the 8-bit path matters far more on hardware than these numbers
> suggest. What does transfer is the byte-traffic arithmetic — see "8-bit palette
> output".

fps measured with `FPS_COUNTER` during the attract-mode demo. The game throttles
itself to **34.8 fps** (`setDelay(frameCountMax)`, `pitPeriod = 0.000838 ms`,
`delaySpeed = 0x4300` → 14.375 ms tick, `frameCountMax = 2`), so A on the
interpreter is already at full speed and there is nothing above that to win.

**The CPU JIT is the single largest lever: ~1.7× (18 → 30 fps at 2x).** It is a
separate binary, `iris_jit` (`SGI_Emu/iris_jit_run.sh`), not a flag on `iris`. It
does accept `--gdb-port`, though the launch script does not pass it. Caveat from
use: it is less reliable than the interpreter.

That measurement is also the cleanest proof of where the bottleneck is. Swapping
the CPU core gained 1.7× on a workload where the graphics engine had ~8× headroom
(see "Be precise about what the hardware can and cannot do" below) — so *in the
emulator* the limit is the emulated CPU, and only CPU-side or pixel-count changes
can move it. That conclusion does not carry to the Indy, where the host→VRAM
crossing costs real time.

**Two routes to a 640×400 picture, both at full speed — pick either:**

| route | fps | notes |
| --- | --- | --- |
| config A + `scale = 2` in `iris.toml`, interpreter | 32.4 | sharp; runs on the more reliable core; needs the `iris.toml` edit below |
| config B, `iris_jit` | 31, peaks 32.8 | native 640×400, no config change; JIT is less reliable |

Both figures are for the 32-bit output path. **An indexed display beats both**:
2x under `iris_jit` measured 38–44.8 fps on the 8-bit guest — see "8-bit palette
output". On real Indy hardware the host-scaling route does not exist at all, so
palette mode is the only one of these that transfers.

**Don't use the in-game scalers on this target — magnify in the emulator.** The
guest renders 320×200 and iris upscales for free, pixel-exact. In the machine's
`iris.toml`:

```toml
scale = 2

[graphics]
resolution = "1024x768"
```

That gives 640×400 sharp physical pixels at 32.4 fps, versus config B's 640×400
at ~18. Two constraints from `iris/src/ui.rs` make the resolution line necessary
rather than cosmetic: the unfiltered integer `texelFetch` shader is used **only
at exactly 1× and 2×** (anything else falls back to a trilinear sampler, i.e.
blurry), and `letterbox()` budgets `min(win_w/indy_w, win_h/(indy_h + 16))` — so
2× of the Indy's default 1280×1024 desktop needs 2080 px of host display height.
1024×768 needs only 1568. The mode is applied at VM start, so it needs an
emulator restart. C is strictly slower than B, not faster: same output size but
an expensive filter instead of pixel doubling, and `Integer` mode also defeats
`SKIP_REDUNDANT_CLEAR`.

`Center` is what makes the 2x/4x modes usable: it keeps `SDL_RenderCopy`
unscaled, so on the 24-bit TrueColor visual the present is a row memcpy. The `2x`
and `4x` scalers are plain pixel doubling/quadrupling (`nn_32`), not filters.

The file format is *not* INI: it is `section 'video'` followed by tab-indented
`item 'key' 'value'` lines (see `config_file.c`'s `config_write`). Lines starting
with `#` are silently skipped as invalid directives, so they work as comments — but
the game rewrites the whole file on exit, which drops them.

Why the variants matter: `scale_and_flip()` (`video.c`) runs a software scaler into
a 32-bit RGB888 texture (`int bpp = 32; // TODOSDL2`), then `SDL_RenderClear` +
`SDL_RenderCopy` over the whole window through SDL's software renderer. With
`scaling_mode = Integer` — upstream's default, and the reason this port no longer
offers the setting at all (see "Scaling mode: Center, always") — the destination
rect grows with the window (`calc_dst_render_rect`), so cost scales with window
*area*; this is why a maximised window crawled. The IRIX guest now runs a **24-bit** X visual, so the
hardcoded 32-bit texture format matches the window surface and no per-pixel colour
conversion happens (it used to be RGB888 → INDEX8 on the old 8-bit PseudoColor
visual, which is what made everything crawl).

**That does not make the 8-bit path moot** — an earlier version of this file said
it did, on the grounds that there is no colour conversion left to remove. That
reasoning only covers *conversion*, and the measured evidence (see "The replaced
nearest-neighbour scaler") says iris's cost is dominated by **bytes moved**. Byte
traffic per frame at 2x, as the path stands:

| step | traffic |
| --- | --- |
| scaler → texture | reads 64 kB, writes 1 MB |
| `SDL_RenderCopy` texture → window surface | **reads 1 MB, writes 1 MB** |
| `XShmPutImage` → VRAM | reads 1 MB, writes 1 MB |
| total | **~6.1 MB** |

So `SDL_RenderCopy` is an entire redundant copy: every pixel is written to memory
twice before the X server ever sees it. Two candidate changes, in the order they
should be attempted:

- **A — scale straight into the window surface** (`SDL_GetWindowSurface` +
  `SDL_UpdateWindowSurfaceRects`), still 32bpp: **6.1 → 3.1 MB**. No visual
  change, no colormap, no palette work. Best risk/reward by a wide margin.
- **B — A plus an 8-bit visual**: **3.1 → 0.83 MB**. `SDL_x11window.c:394` can
  already force a visual via `SDL_VIDEO_X11_VISUALID` and creates an `AllocAll`
  colormap for it at line 460, so the X11 plumbing exists. But the **software
  renderer cannot carry INDEX8 textures** (`SDL_render_sw.c:878-885` lists only
  ARGB/ABGR/RGBA/BGRA8888, RGB/BGR888, RGB565, RGB555), which is precisely why B
  requires A first. Two real costs: the game repalettes constantly (the fades in
  `palette.c`), so every fade frame means an `XStoreColors` of 256 entries through
  the emulated XMAP/CMAP; and a private colormap brings back 8-bit desktop colour
  flashing on focus change.

**Both are implemented, and A had to be done separately after all.** B (see
"8-bit palette output" below) subsumes A on an *indexed* display: writing indices
straight into the window surface removes the redundant `SDL_RenderCopy` as a side
effect. Measured 38–44.8 fps at 2x under `iris_jit`, against 31 for the 32-bit
path.

An earlier revision of this file concluded from that "A on its own was never
implemented and no longer needs to be". **That was wrong, and a real O2 proved
it**: B only engages when the X server hands SDL an INDEX8 surface, and an O2's
desktop is 24-bit. On that machine the game ran the full stock path with the
redundant copy intact — the very thing A exists to remove — because the only
implementation of "write the surface directly" was gated on the depth.

A is now the same code path: `direct_surface_target()`
(`compat/sgi_sdl_hooks.c`) accepts either an INDEX8 surface **or** a 32-bit one
whose format equals the texture format, which `native_texture_format()` has
already made the window's own. `sgi_palette_direct_active()` remains the
indexed-only sub-case, because only `nn_32`'s store width and the palette sync
care about depth. So the byte traffic at 2x is now ~3.1 MB on a 24-bit desktop
and ~0.83 MB on an indexed one, and the startup report says which:

```
video: window surface SDL_PIXELFORMAT_RGB888, texture SDL_PIXELFORMAT_RGB888 -- direct 32-bit, texture unused, no RenderCopy
```

**Confirmed on the O2**, which is the first performance change in this project
whose result comes from the deployment target rather than the emulator:
reported as running "significantly faster". That is an impression, not a
measurement, and this file has been wrong before by treating the two as
interchangeable — see the `FAST_NN_SCALER` entry, where +11% measured was
reported as *visibly* much smoother, and the fps table's warnings about readings
pinned to a `gameSpeed` cap. **No number is recorded here yet, deliberately.**
To get one worth writing down: set Game Speed to Pentium Hyper (or delete
`tyrian.cfg`) so the throttle is out of the way, and read the *interval* lines
from the built-in counter during the attract-mode demo, not `avg`.

**The generalisable lesson:** a runtime-gated optimisation is only as good as
the gate, and "the emulator and the target both benefit" was an assumption that
went unchecked because the emulator was reconfigured to 24-bit precisely to
*avoid* the indexed path. Two different machines, two different gates, and the
one nobody could test took the slow branch in silence.

## There is no ~32.5 fps ceiling — that hypothesis was wrong

Earlier revisions of this file claimed a "practical ceiling of ~32.5 fps"
because two very different configurations both peaked there (1x on the
interpreter at 32.4, 2x under `iris_jit` at 32.8) and blamed `SDL_GetTicks()`
granularity. **The 8-bit path refuted it**: the same 2x/JIT workload then
measured 38–44.8 fps. Both earlier numbers were limited by the 32-bit rendering
path, and the agreement between them was a coincidence of two different costs
happening to land close together.

Two lessons worth keeping:

- **A plateau shared by two configurations is not evidence of a common limit**
  unless the two differ in the thing being blamed. Both of those configurations
  used the same output path, which is what actually capped them.
- Treat the frame counter as measuring *this build's* limit, not the machine's.

**The game's own pacing is also not a fixed 34.8 fps.** `nortsong.c` waits until
`setDelay(frameCountMax)`'s deadline, where
`delayPeriod = 0x4300 * pitPeriod = 14.375 ms`, so `frameCountMax == 2` gives
28.75 ms — the 34.8 fps figure quoted elsewhere. But `frameCountMax` is not a
constant: `config.c` sets 2, 3 or 4 from the detail setting, and `fonthand.c`
sets it to **0** in places, which means no wait at all. Measured rates above
34.8 fps are therefore expected in some phases, not a bug.

## Hardware zoom (IRIS GL `rectzoom`) — the top rung

**Measured on a real O2** with `tools/spike/`, which is the only reason any of
this is in the tree:

| zoom | CPU path | gl-zoom | of which palette | of which hardware |
| --- | --- | --- | --- | --- |
| 2x | 22.9 ms | **9.05 ms** | 4.40 | 4.66 |
| 4x | 106.0 ms → 9.4 fps | **20.4 ms → 49.1 fps** | 4.34 | 16.0 |

The palette pass is flat at ~4.4 ms because it is always 320×200 whatever the
zoom — everything the zoom factor multiplies now happens in hardware. At 4x that
is the difference between a native 1280×800 picture being unusable and being
playable.

### Confirmed in the game, on the O2

**Newer figures, from an O2 with its default 8-bit desktop, are in
[doc/BENCHMARK.md](doc/BENCHMARK.md)**, with the exact configuration: 56 fps at
2x and 37 at 4x, against 55 and 18 without the hardware zoom. The ones below are
from August 2026 and a 24-bit desktop, at Normal speed. Nobody wrote down which
CPU that O2 had, so do not compare the two sets.

A/B on one machine, 2x/Center, attract-mode demo, steady-state interval readings
(`SGI_NO_GL_ZOOM=1` for the off run, so it is one binary and one session):

| scaler | gl-zoom off | gl-zoom on | |
| --- | --- | --- | --- |
| 2x (640×400) | 24.9 fps / 40.2 ms | **31.6 fps / 31.6 ms** | +27%, 8.6 ms/frame |
| 4x (1280×800) | 7.2 fps / 139 ms | **29.4 fps / 34.0 ms** | **4.1×, 105 ms/frame** |

Neither 2x run is near the 34.8 fps Normal cap, so both measure the renderer
rather than the throttle. The 4x software figure is as flat as a reading gets --
7.1, 7.2, 7.2, 7.1, 7.3 for thirty consecutive intervals -- which is what being
comprehensively renderer-bound looks like.

**Fullscreen, once it worked**, on the same machine: 3x (960×600 centred on a
1280×1024 desktop), attract-mode demo, ~4700 consecutive frames --
**30.3 to 32.8 fps, sitting on 31**. That is the first sustained fullscreen
number from the target, and the spread is the interesting part: 2.5 fps across
eighty intervals. Read it as a floor rather than a ceiling, though -- it is
close enough to the 34.8 fps Normal cap that some of the gap may be the
throttle, and `gameSpeed` was not pinned for that run. To get a number that
means something, set Pentium Hyper first; see "Fix `gameSpeed` before comparing
anything" below.

Two things fall out of it, and the second matters more than the headline:

- The spike predicted 13.9 ms saved and the game got 8.6. The difference is
  `FAST_NN_SCALER`: the spike's baseline used a naive scaler, the game uses the
  MIPS-tuned `nn_32`. Working backwards, the game's software path costs ~17.7 ms
  where the spike's cost 22.9 — so the hand-tuned scaler is worth ~23% on real
  hardware, against the +11% the emulator reported. Emulator figures understate
  it, as this file has said all along for a different reason.
- **At 2x the frame is no longer display-bound.** ~9 ms display against ~22.5 ms
  of game logic and OPL2 synthesis: even a *free* renderer would only reach
  ~44 fps. Further display work at this scale has almost nowhere to go, and the
  next real lever is the audio/game side.
- **4x is where this actually pays off.** Note what the table above says across
  its rows rather than down its columns: with gl-zoom, 4x costs 34.0 ms against
  2x's 31.6. **Four times the pixels for 2.4 ms a frame.**

That last figure is the real result, and it follows from the shape of the work
rather than from luck: the CPU's share is the palette pass, which is 320×200 and
therefore the same at every scale, and the game logic does not care about
resolution either. Only the hardware blit grows with the pixel count, and the
hardware is good at it. Resolution is close to free now.

**A native 1280×800 picture on an O2 is the headline outcome of all of this** —
a mode the spike's software baseline ran at 9.4 fps.

The display path is now a three-rung ladder, chosen per frame at runtime:

1. **gl-zoom** — `nn_32` only converts the palette into a 320×200 staging
   buffer; `rectzoom` + `lrectwrite` replicate and deliver it. Truecolor
   displays, and an O2 whatever its desktop depth.
2. **direct surface** — the scaler writes into the window surface, 8-bit indices
   or 32-bit pixels, and `SDL_RenderCopy` becomes a no-op.
3. **stock** — texture, `SDL_RenderCopy`, `SDL_RenderPresent`.

The startup report names which one is live:

```
video: window surface SDL_PIXELFORMAT_RGB888, texture … -- gl-zoom, hardware replication, texture unused
```

### Three things that were measured, not assumed

- **IRIS GL will not bind to an arbitrary window.** `GLXlink` failed on the
  screen's default visual (`0x32`, depth 24, TrueColor) while succeeding on
  `GLXgetconfig`'s (`0x36`, depth 24, TrueColor). Same depth, same class, still
  refused. That is why `sgi_glzoom_probe()` has to run on a private X connection
  **before** `SDL_CreateWindow` and set `SDL_VIDEO_X11_VISUALID` — SDL offers no
  other way to choose. It only ever forces a visual SDL can name (depth-24/32
  TrueColor): `SDL_x11modes.c:81` takes a forced visual *without* running it past
  `match_usable_visual`, so an unnameable one would sail through selection and
  fail later in `X11_CreateWindowFramebuffer` with "Unknown window pixel format",
  which surfaces as `SDL_CreateRenderer` failing and the game exiting.
- **The channel order is `0xAABBGGRR`**, IRIS GL's own `cpack()` order with red
  in the low byte — not what `rgb_palette[]` holds (`0x00RRGGBB` on this
  target). Hence a second 256-entry table, rebuilt only when a 1 kB `memcmp`
  says the game's palette actually changed. Confirmed on hardware with reference
  colour bars in the spike, because a swapped R and B looks entirely plausible
  in a noise pattern.
- **`GL_COLOR_INDEX` is a driver software path.** `glDrawPixels` with
  `GL_MAP_COLOR` measured **106.6 ms/frame** — 4.6× *worse* than doing it on the
  CPU. It would have eliminated the palette pass entirely, so it was worth
  testing; it is not worth using.

### Two Xlibs, and why the probe runs where it does

**IRIS GL must be loaded before SDL initialises video.** Not before the window —
before SDL loads Xlib. Measured with `tools/spike/zoom_sdlorder.c`, three runs of
one program:

| order | `GLXgetconfig` |
| --- | --- |
| IRIS GL alone | returns |
| SDL video init, then IRIS GL | **hangs** |
| IRIS GL, then SDL video, then IRIS GL again | both return |

and the same program says why:

```
libX11.so   -> fbdf6f4
libX11.so.1 -> fbdf62c   DIFFERENT -- two Xlibs in this process!
```

SDL `dlopen`s `"libX11.so"` (`SDL_VIDEO_DRIVER_X11_DYNAMIC`) while the binary
links `libX11.so.1` through DT_NEEDED. The same file under two names, and IRIX's
`rld` loads it **twice**, with two sets of global state. A `libgl.so` opened
after that binds its Xlib calls to the second copy, is then handed a `Display`
belonging to the first, and wedges — no error, no crash, just a process that
never returns.

**That explanation is incomplete.** With SDL-CHANGES.md A8 SDL opens
`libX11.so.1` as well and there is one Xlib, yet the middle run above still hangs
in iris. The ordering rule below is measured and stands; its cause is open.

So `sgi_glzoom_probe()` hangs off `SDL_InitSubSystem`, not `SDL_CreateWindow`:
`video.c:69` is the call that pulls in SDL's Xlib. One hook satisfies both
constraints, since it is also still ahead of the window and therefore of
`SDL_VIDEO_X11_VISUALID` being read. The probe's X connection is then **never
closed**, on any path — the run that proved this ordering works left it open,
and closing a connection a library has just bound itself to is exactly the kind
of untested difference that caused this in the first place.

Three earlier explanations were proposed and killed by measurement, which is the
reason this section cites runs rather than reasoning: "GLXlink needs its own
visual" (true, but a different problem), "the second X connection breaks it"
(the working spike opens one too), and "SDL's `XInitThreads` enables Xlib
locking" — `XInitThreads` returns **0** on this machine, so Xlib here has no
threading at all and SDL's call does nothing.

### Constraints and how it gives up

`rectzoom` is integer pixel replication, so only 1x/2x/3x/4x qualify;
Scale2x/Scale3x/hqNx interpolate. With `TRIM_SCALERS` (the default) those are
not in the menu at all, so this is now a defence rather than a live path — but
it stays, because `TRIM_SCALERS=0` puts them back. If the player picks one,
`sgi_glzoom_release()` calls `GLXunlink` and stays on the software path **for the
rest of the session** — SDL drawing into a window IRIS GL is still bound to is a
combination nobody has tested, and a one-way surrender means the failure modes
do not depend on the order things were pressed in.

**The window may be larger than the picture, and usually is in fullscreen** —
`lrectwrite` then draws at a centred offset and the area around it is cleared
once, on the geometry change. Note what `sgi_glzoom_active()` deliberately does
*not* test: the window size. It did, briefly, and that cost a whole session of
hardware zoom on the O2 — SDL's size is stale for a moment at the fullscreen
switch, the predicate went false, and the caller took that for a player choice
and surrendered permanently. Geometry belongs in `reconfigure()`, which asks the
X server; a window genuinely smaller than the picture just clamps the offset to
zero and lets GL clip, which is what `SDL_RenderCopy` would have done with a
negative `dst_rect.x` anyway.

**Both the window size and the zoom change at run time, and both have to be
pushed back into IRIS GL.** `SDL_SetWindowSize()` resizes the X window under a
window `GLXlink` is already bound to, and GL keeps drawing into the extent it
was given at bind time. That was the Scaler menu item looking broken: 2x → 4x
delivered a quadruple-size picture into a rectangle still the size of the old
window, and 4x → 2x left three quarters of the old frame on screen.
`reconfigure()` in `compat/sgi_glzoom.c` re-runs `GLXwinset`, resets
`viewport`/`scrmask`, re-issues `rectzoom` and clears — and it takes the size
from `XGetWindowAttributes`, not from SDL, because the drawable is what GL clips
against and SDL's idea of it is the one that can be wrong. The *trigger* is
still SDL's size, which is free to read; the X round trip happens only on a
change.

`viewport`, `scrmask`, `cpack` and `clear` are looked up as **optional**
symbols. They matter only for the borders, and giving up the whole hardware path
because one of them is missing would trade a large win for a cosmetic one.

Two knobs, and they mean different things: `make GL_ZOOM=0` removes the code;
`SGI_NO_GL_ZOOM=1` in the environment disables it at runtime. The second exists
because the probe changes the visual before any window exists, so a machine
where `GLXlink` misbehaves would otherwise need a rebuild to recover.

**`libgl.so` is `dlopen`ed, never linked.** `-lgl` makes this project's cross
linker (GNU ld 2.20.1, the last binutils with IRIX support) **segfault**, even
linking an empty `main()` — verified against `--no-keep-memory`,
`--traditional-format`, `-z muldefs`, `--hash-style=sysv` and `--no-add-needed`.
`readelf -dW opentyrian2000.bin` must therefore show no `libgl.so`. The side
benefit is the better failure mode: a missing function is a named log line
instead of an `rld` abort.

**An 8-bit desktop gets hardware zoom on an O2 only.** CRM graphics have 24-bit
visuals beside the 8-bit default one, and IRIS GL names one of them, so the probe
goes ahead when `gversion()` starts with `GL4DCRM`. A stock Indy (`GL4DNP`) keeps
rung 2, which writes palette indices straight into the window surface: there is
no Indy here to test a change against, and the IRIS GL colour-index route needs a
depth-12 visual SDL cannot name.

**An O2's own default desktop is 8-bit.** Until this was tried on one, every O2
figure in this file came from a machine set to a 24-bit desktop, while on the
default one the game took the slowest path there is, in 256 fixed colours, until
SDL-CHANGES.md A11.

## Graphics mode report

The build prints what SDL actually negotiated, right before the window is shown.
Measured on the current 24-bit guest:

```
video: display 0: 1280x1024 @ 0 Hz, SDL_PIXELFORMAT_BGR888, 16777216 colors
video: window 640x400, SDL_PIXELFORMAT_BGR888: 32 bpp, 16777216 colors (R=0x000000ff G=0x0000ff00 B=0x00ff0000)
video: renderer 'software', software, output 640x400
video: 320x200 -> scaler '2x' (640x400), scaling mode 'Center', windowed
```

Colour counts come from the channel masks (2^(R+G+B bits), or 2^bpp when
indexed), not from the bit depth — so XRGB8888 reports 16.7 M, not 2^32. `0 Hz` is
normal: the IRIX X server has no XRandR/XF86VidMode, so SDL cannot report a
refresh rate.

**The visual is BGR888, not RGB888** — matching the emulated Newport framebuffer
(iris describes its `rgb.bin` dump as "24-bit BGR"). Upstream's `init_texture()`
hardcodes `SDL_PIXELFORMAT_RGB888`, which would make every `SDL_RenderCopy()` swap
channels per pixel on the way to the window surface. `NATIVE_TEX_FORMAT=1`
(default) instead builds the texture in the window's own format, so SDL blits
same-format to same-format. Colours stay correct because `palette.c` derives
`rgb_palette[]` with `SDL_MapRGB(main_window_tex_format, ...)`; the other pixel
consumers are format-agnostic too (`yuv_palette[]` comes from `rgb_to_yuv()` on
raw components, `scale2x`/`3x` only compare and copy whole pixels, and hqNx's
`0x00FF00`/`0xFF00FF` interpolation masks treat both outer channels identically).

Implementation: `video.c` calls `SDL_ShowWindow()` exactly once, at the very end of
`init_video()` once window/renderer/texture/scaler all exist, and
`SDL_AllocFormat()`/`SDL_CreateTexture()` exactly once each, in `init_texture()`.
`compat/sgi_compat.h` rewrites those three calls with `#define`s pointing at
wrappers in `compat/sgi_sdl_hooks.c`, which do their work and then call the real
SDL functions — so nothing in `opentyrian2000-master/src` is touched. That file is
the one exception to "everything in `compat/` is a header": it is a real
translation unit, listed in the Makefile's `COMPAT_SRCS` and compiled by its own
rule with `COMPAT_CPPFLAGS` — the same flags *minus* the `-include` of
`sgi_compat.h`, so it sees the genuine SDL entry points it wraps, plus
`-I$(GAME_SRC)` so it can read the game's `main_window`/`scaler`/`scaling_mode`
externs. To check the hooks survived a change, `mips-sgi-irix6n32-nm
build/obj/video.o` should show `U sgi_show_window_verbose`,
`U sgi_alloc_native_format` and `U sgi_create_native_texture`.

## Measuring frame rate

`FPS_COUNTER` (default: every 2000 ms) wraps `scale_and_flip()`'s
`SDL_RenderPresent()` and reports to **stdout** — but only when asked:

```sh
./opentyrian2000.bin --fps        # or: ./opentyrian2000.bin fps
```
```
fps: 31.4  (avg 29.8 over 1204 frames)
```

**`--fps` is added without touching `params.c`.** Its option table is a
`const Options options[]` *local to `JE_paramCheck()`*, so nothing can reach it
— the same dead end as the Setup menu. `JE_paramCheck()` itself is a function
with a parameter list, so the `nn_32` redirect applies:
`-D'JE_paramCheck(a,b)=sgi_stock_param_check(a,b)'` on `params.o` renames its
definition and the declaration it picks up from `params.h`, while `opentyr.c`
— built without that `-D` — still calls `JE_paramCheck` and lands in
`compat/sgi_args.c`. That takes the port's own options out of `argv` and hands
the rest to the game's parser, which never learns they were there. Rewriting
`argv` in place is safe: `parse_args()` already permutes it.

`-h` prints the port's extra options in a labelled block *before* upstream's
usage, because the game's help handler ends in `exit(0)` and there is no
"after". `-fps` is deliberately rejected: the game's short options are single
letters, so it would read as `-f -p -s`, and silently disabling sound while
enabling something else is worse than an error.

**Every diagnostic this port emits goes to stdout, flushed per line**, so a run
on a machine you are not sitting at can simply be redirected:

```sh
./opentyrian2000.bin --fps > dump.log 2>&1
```

That is `sgi_report()` in `compat/sgi_sdl_hooks.c` — the `video:`, `audio:` and
`fps:` lines — plus the `sgi:` version banner, which already used `printf`. The
per-line `fflush` is load-bearing, not tidiness: stdout is fully buffered when
it is a file, so without it the counter's output would arrive in 4 kB batches
and a run that is killed rather than quit — the usual end of a wedged session —
would leave an empty log. The game's own messages (`warning: failed to open
'tyrian.cfg'`, upstream's errors) still go to stderr; redirect both with
`> dump.log 2>&1` if you want them interleaved.

**For a figure worth writing down use `tools/bench/run.sh`** on the machine itself:
it starts the demo by itself, sets Game Speed, and measures the same demo frames
in every run, with the CPU time of the game and of the X server. The latter is
what still tells two builds apart when both sit on the frame rate cap.

Interval rate plus the running average since the first frame. No on-screen
overlay on purpose — drawing into the game's 8-bit surface would cost frame time
and skew the number being measured. Note the game throttles itself (`setDelay`/
`getDelayTicks` in `nortsong.c`), so above roughly 35 fps the counter measures the
target rate, not the headroom; the interesting case is when it sits *below* that.

Things worth A/B-ing with it, and what to expect:

**Fix `gameSpeed` before comparing anything.** The frame-rate cap is a *game
setting*, not a property of the machine: `config.c:550` maps it to `fastPlay`,
which picks `delaySpeed` and `frameCountMax`, and `nortsong.c` waits on the
resulting deadline.

| gameSpeed | `fastPlay` | speed | frameCountMax | stock cap | with `MAX_FPS=60` |
| --- | --- | --- | --- | --- | --- |
| Slug Mode | 3 | 0x5300 | 4 | 14.0 fps | unchanged |
| Slower | 4 | 0x4300 | 3 | 23.2 fps | unchanged |
| Slow / **Normal** | 5 / 0 | 0x4300 | 2 | **34.8 fps** | unchanged |
| **Pentium Hyper** | 1 | 0x3000 | 2 | 48.6 fps | **60.0 fps** |
| (hotkey turbo, `mainint.c:3378`) | 2 | 0x2000 | 2 | 72.8 fps | **60.0 fps** |

**`MAX_FPS` (default 60) replaces Pentium Hyper's ceiling with its own.** Any
mode asking to run faster than Normal is pinned to exactly `MAX_FPS`, and any
mode that would exceed it is slowed to it; Normal and below are otherwise left
alone, because "cap the maximum" must not turn Slug Mode into 60 fps.
`compat/sgi_timing.c` holds the wrapper and the arithmetic, reached by the same
definition-renaming redirect as `nn_32` (`setDelaySpeed` is a game function, so
its definition and its two call sites have to be told apart). `MAX_FPS=0`
restores stock.

Two things about it that are easy to get wrong:

- **It changes how fast the game *plays*, not just how often it draws.** In
  Tyrian both come off the same PIT tick, which is exactly what the Game Speed
  menu has always adjusted — so the fastest setting is now 23% faster than
  Pentium Hyper was, not merely smoother. Bounding the presentation rate without
  touching gameplay would be a different change, in the `SDL_RenderPresent` hook.
- **It cannot reach `frameCountMax == 0`.** `fonthand.c` sets that in two places,
  meaning "do not wait at all", and no limit expressed as a `delaySpeed` can
  scale a period of zero. Those are sub-second text effects. A sleep in the
  present hook would cover them and was rejected: `SDL_Delay`'s granularity here
  is coarse enough that rounding a 16.67 ms budget up would cost more frames
  elsewhere than the text paths ever gain.

`gameSpeed` lives in **`tyrian.cfg`**, not `opentyrian.cfg` — read at
`config.c:789`, written back at `:1139`, defaulting to Normal only when the file
is absent (`:824`). `make deploy` does **not** ship `tyrian.cfg`, so it persists
in the game's working directory across runs and silently differs between
measurements. This already invalidated one comparison here: 1x measured 33.5 fps
against 2x's 38–44.8, which looks like more pixels running faster, and was
actually 1x sitting on the 34.8 cap while 2x had Pentium Hyper's 48.6.

So: **to measure rendering, put the cap out of the way** — set Pentium Hyper, or
delete `tyrian.cfg` for a known Normal. A reading pinned within ~1 fps of a cap
is measuring the throttle, not the renderer; that near-total lack of variance is
itself the tell.

**Which phase you measure decides the number.** Menu, attract-mode demo and real
gameplay have completely different profiles — the menu presents only on input, so
its rate is erratic *and higher* than gameplay (3.8 to 24.2 fps within one run
here). Only a reading taken while the demo or a level is actually running means
anything, and only after enough frames for `avg` to settle; a hundred-odd frames
is still startup. Two conclusions in this project were wrong because of this.

Things worth A/B-ing with it, and what to expect:

| change | how | expectation |
| --- | --- | --- |
| emulator CPU JIT | `./iris_jit_run.sh` vs `./iris_run.sh` | **largest lever: ~1.7×** (18 → 30 fps at 2x); JIT less reliable |
| scaler / scaling mode | `make deploy DEPLOY_CFG=config/…` | large: 32.4 fps at 1x vs ~18 at 2x (interpreter) |
| `AUDIO_RATE` | `make AUDIO_RATE=44100` | large; 1.8× on the audio share, not 4× (see below) |
| `NATIVE_TEX_FORMAT` | `make NATIVE_TEX_FORMAT=0` | removes a per-pixel channel swap |
| `SKIP_REDUNDANT_CLEAR` | `make SKIP_REDUNDANT_CLEAR=0` | removes a `w*h*4` fill per frame |

**Do not bother with the X11 present path.** `X11_UpdateWindowFramebuffer()` ends
with `XSync(display, False)` — a full round trip per presented frame. Replacing
it with `XFlush()` was implemented here and then reverted, because the guest is
**uniprocessor**: the X server's drawing happens on the same CPU either way, so
only the blocking hand-off goes away (a few percent at best), while it opens a
real tearing window — `XShmPutImage()` has the server read the shared image
directly, so without the sync frame N+1 can be written while the server is still
reading frame N. Doing it properly needs `XShmPutImage(..., send_event=True)`
plus waiting for `ShmCompletion` at the top of the function, which also needs
`XShmGetEventBase` and `XIfEvent` added to `SDL_x11sym.h`. Not worth it.

**MIT-SHM is already in use** — do not re-investigate this either. Verified with
an `SDL_Log` in `X11_CreateWindowFramebuffer`'s success path, which is the only
way to tell: SDL `shmctl(IPC_RMID)`s the segment immediately after attaching, so
`ipcs -m` shows nothing either way. (That log line appears **twice** at startup:
`init_scaler()` calls `SDL_SetWindowSize()` after `init_texture()`, invalidating
the window surface, and the graphics-mode report then asks for it again. Startup
only, harmless.)

## 8-bit palette output (automatic, no build switch)

**This is the mode that matters for real Indy hardware.** A base Indy's default X
visual is depth-8 PseudoColor — exactly what Bug #7 found — so on target hardware
this is not an optimisation, it is the native path. The emulator's guest was
reconfigured to 24-bit, which is why everything else in this file describes a
32-bit path.

The stock path is doubly wasteful on indexed hardware: it expands the game's
8-bit surface into a 32-bit texture, and then `SDL_RenderCopy` copies that texture
into the window surface, so **every pixel is written to memory twice, at four
times the width it needs**. Per frame at 2x that is ~6.1 MB where ~0.83 MB would
do; at 4x, ~20 MB against ~3 MB. A real Indy's memory bus sustains roughly
100–150 MB/s, so 4x at 32bpp (~700 MB/s at 35 fps) is not reachable at all.

**How the mode is chosen.** Entirely at runtime, from what the X server actually
handed SDL: `sgi_palette_direct_active()` (`compat/sgi_hooks.h`) asks whether the
window surface is INDEX8. There is deliberately **no build switch** — the
deployment target is indexed and the test emulator is not, so a compile-time
choice would mean shipping the wrong binary to one of them. Every wrapper in
`compat/sgi_sdl_hooks.c` forwards to the SDL function it shadows when the answer
is no, and `nn_32` carries both inner loops (verifiable: the linked `nn_32`
contains `sb` for the indexed path and `sd` for the 32-bit ones).

**How it works.** `SDL_LockTexture` hands the scaler the *window surface's* pixels,
`nn_32` writes palette indices one byte each, and `SDL_RenderCopy` becomes a no-op
because the pixels are already where they belong. `SDL_RenderPresent` needs no
hook — the software renderer's `SW_RenderPresent` is `SDL_UpdateWindowSurface()`
already (`SDL_render_sw.c:779`).

**Colours, without touching `palette.c`.** `native_texture_format()` rejects
INDEX8 as a texture format (`SDL_BYTESPERPIXEL != 4`) and falls back to RGB888, so
`rgb_palette[]` keeps holding recoverable true-colour values. The `SDL_RenderCopy`
hook `memcmp`s that 1 kB array against a cached copy and, on change, unpacks it
into the window surface's `SDL_Palette`. That bumps `SDL_Palette::version`, which
the patched `X11_UpdateWindowFramebuffer` notices and pushes out with
`XStoreColors` (PORTING.md Bug #9). Ordinary gameplay never changes the palette;
fades change it every frame, which is inherent.

**Measured** on the 8-bit guest under `iris_jit`: 2x went 31 → **38–44.8 fps**,
4x went 10 → **~31 fps**. The 4x figure is the important one — it is a native
1280×800 picture at close to full speed, reached without any host-side scaling,
which is the only thing that transfers to real hardware. The gain at 4x (3.1×) is
larger than at 2x because the byte traffic it removes scales with the pixel count.

**Runtime fallback.** `sgi_palette_direct_active()` (`compat/sgi_hooks.h`) requires
the window surface to actually be INDEX8 **and** `scaling_mode == SCALE_CENTER`
with the window at least the scaler's size — writing into the surface ignores the
`dst_rect` that `SDL_RenderCopy` would have honoured, and the only one this can
reproduce is Center's. Any other case falls back to
the stock 32-bit path automatically, so the same binary is safe on a 24-bit
desktop; it simply behaves like the stock build. **This is why there is no build
switch:** the target hardware is indexed and the test emulator is not, and a
compile-time choice would mean shipping the wrong binary to one of them.

**A larger window is handled by offsetting, not by giving up.** `sgi_lock_texture()`
hands the scaler `pixels + y0*pitch + x0*Bpp`, and the scaler walks rows by that
same pitch, so it stays inside its rectangle without knowing anything about the
offset. This is what makes fullscreen keep the fast path — the alternative was
falling back to the double-copy texture route on the machine and the mode where
it hurts most.

**Borders are painted once per geometry change, not per frame.** They never move
between frames, and repainting them is not cheap: fullscreen at 2x on a
1280×1024 desktop leaves (1280·1024 − 640·400)·4 = **4.2 MB** of border, more per
frame than the picture. `repaint_borders()` remembers the window size and the
scaler and does four `SDL_FillRect`s only when either changed. Running it after
the scaler has already written the frame is safe precisely because it touches
only the four rectangles around the picture — which is also why it cannot be an
`SDL_RenderClear`.

**Constraint:** `Scale2x`/`Scale3x`/`hqNx` interpolate colours, which is
meaningless in an indexed space. With `TRIM_SCALERS=1` (the default) they are
not offered; see "The scaler list" below.

## Scaling mode: Center, always

Setup -> Graphics offers **Display** and **Scaler**, and nothing else. The
"Scaling Mode" item is gone, and `scaling_mode` is `SCALE_CENTER` from start to
finish.

It is not a preference. Center is the only mode in which the picture is the
scaler's own size at the scaler's own pixels, and that is the precondition for
both fast display paths: `direct_surface_target()` and `sgi_glzoom_active()`
each require it, because writing the window surface -- or handing a rectangle to
`lrectwrite` -- cannot reproduce a `dst_rect` that stretches. Integer and the two
Fit modes drop the game to the texture path, and picking one used to release
the hardware zoom **for the rest of the session**. A menu item whose only effect
is to silently cost most of the port's performance is not worth having.

Three edits carry it, and they are in the game tree rather than `compat/`
because there is no seam -- see "Rule of thumb" above:

- `opentyr.c`: the menu item, its enum member, its three `case`s and the two
  picker helpers.
- `video.c`: `scaling_mode` is initialised to `SCALE_CENTER` instead of
  `SCALE_INTEGER`.
- `video.c`: `set_scaling_mode_by_name()` ignores its argument and sets Center.
  **That one is load-bearing, not tidiness**: an `opentyrian.cfg` written before
  this change -- or by hand -- would otherwise put the game into Integer with the
  menu item gone, i.e. no way back short of editing the file. Since `config.c`
  writes the mode out again on exit, one run repairs the file.

`scaling_mode_names[]` and the `ScalingMode` enum are deliberately left intact:
the startup report and `report_geometry()` print the name, and `config.c` still
writes it.

**The default scaler is 2x.** `config.c`'s built-in default said `"Scale2x"`,
which this build no longer has; it now says `"2x"` outright. The alias table in
`compat/sgi_scalers.c` would have mapped it anyway, but a default that only
works because of a compatibility shim for a removed name is a trap for whoever
changes the shim.

## The scaler list

Setup → Graphics → Scaler offers **1x, 2x, 3x, 4x**. Upstream's table
(`video_scale.c`) has nine entries; the other five — Scale2x, Scale3x, hq2x,
hq3x, hq4x — interpolate colours, and on this target that is not a matter of
taste:

- On a stock Indy the window surface is INDEX8 and the game writes palette
  *indices* into it. Interpolating two indices yields a third whose colour has
  nothing to do with either, so they cannot work at all there.
- On a truecolor machine picking one disqualifies `rectzoom`, silently giving up
  the 4.1× hardware zoom is worth at 4x. That is a large loss behind an
  innocuous-looking menu item.
- hqNx is also the most expensive scaler in the table, on a machine whose
  display path is already the bottleneck.

**How the table is replaced without touching `opentyrian2000-master/src`:**
`video_scale.c` is compiled with `-Dscalers=sgi_stock_scalers` (likewise
`scalers_count`, and `set_scaler_by_name` as a function-like macro), so its
definitions and the `extern`s it sees in `video_scale.h` are renamed, while
every other translation unit — the menu in `opentyr.c`, `config.c`, `video.c` —
still says `scalers` and links to the four-entry table in
`compat/sgi_scalers.c`. Same mechanism as the `nn_32` redirect. Verify:

```sh
mips-sgi-irix6n32-nm build/obj/video_scale.o | grep scalers   # D sgi_stock_scalers
mips-sgi-irix6n32-nm build/obj/opentyr.o     | grep scalers   # U scalers
```

Two details that are easy to get wrong:

- **The scaler functions are read out of the stock table at run time**
  (`sgi_stock_scalers[0].scaler32`), not named directly. `nn_32` is a global only
  when `FAST_NN_SCALER=1`; at `=0` it is `static` inside `video_scale.c` and
  unreachable. One indirect call per frame keeps the two knobs independent.
- **Removed names are aliased, not rejected.** `set_scaler_by_name` maps
  Scale2x/hq2x → 2x, Scale3x/hq3x → 3x, hq4x → 4x, None → 1x. Without that, an
  older `opentyrian.cfg` — or upstream's own default, which `config.c:215` sets
  to `"Scale2x"` before reading the file — would match nothing, leave `scaler` at
  0 and silently drop the player to 1x.
- **`TRIM_SCALERS` needs its own `-D` in `CPPFLAGS`** even though nothing reads
  it: the `-D` that does the work is per-object, and `.build-flags` records only
  the global flags. Stale-build trap #1, designed out in advance this time.

Upstream's 1x is called "None", which reads oddly in a list of 2x/3x/4x, so this
table calls it "1x". The alias above covers configs written before the rename.

## Fullscreen

Setup → Graphics → Display switches between "Window" and a display. The picture
keeps whatever size the scaler gives it and is centred on black — so 4x fills
far more of the screen than 1x, and the borders are what is left over.

**This was a black screen, and the bug was in SDL.** IRIX's 4Dwm is not
EWMH-aware, so `videodata->net_wm` is false and `X11_SetWindowFullscreen()`
takes its **legacy** path: create an override-redirect black window covering the
display, then reparent the real window into it. That path predates
`FULLSCREEN_DESKTOP` and left the window at its old size, merely centring it —
while `SDL_UpdateFullscreenMode()` went on to send `SDL_WINDOWEVENT_RESIZED`
with the *display* dimensions. So `window->w/h` became 1280×1024 while the
drawable stayed 640×400: `SDL_GetWindowSize()` lied, `X11_CreateWindowFramebuffer`
allocated 1280×1024, the game centred its picture at (320, 312) inside that, and
`XShmPutImage` clipped everything past 640×400 away. What survived was a corner
sliver, which reads as a black screen.

Nothing corrected it afterwards either, and the reason is worth remembering:
`SDL_x11events.c`'s `ConfigureNotify` handler compares against
`data->last_xconfigure`, **not** against `window->w`. The reparent's
ConfigureNotify carries unchanged width and height, so it matched the previous
one and no corrective `RESIZED` was ever generated. A self-healing mechanism that
happens to be keyed off the wrong thing is worse than none, because it looks
like it should have worked.

**Two more attempts failed before it worked, both the same way.** Making the
resize take effect was not enough — with the drawable genuinely 1280×1024 the
screen was still black:

```
video: geometry -- SDL window 1264x800, X drawable 1280x1024 at (0,112) UNMAPPED;
       ... path 'texture + RenderCopy'   *** SDL AND X DISAGREE ***
```

**UNMAPPED.** The reparent takes the window out of 4Dwm's frame, 4Dwm sees the
`ReparentNotify`, concludes the window is no longer its business, and unmaps it
— after the `MapNotify` SDL waits for has already arrived, so nothing notices.
Every frame was going into a window that was not on screen.

Withdrawing the window properly and making it **override-redirect** did not help
either, and why is worth keeping: override-redirect stops the server from
*redirecting* map and configure requests to the window manager; it does not stop
the window manager from calling `XUnmapWindow` on a window whose ID it still
has. `XWithdrawWindow` asks the WM to withdraw, the WM finishes doing so a few
milliseconds later, and its unmap lands on top of our map.

**Both were negotiations with the window manager, and both were lost, so A7 does
not negotiate.** It never unmaps, never reparents and never touches
override-redirect: it drops the `_MOTIF_WM_HINTS` decoration hint — 4Dwm being
Motif-based, that is exactly what it reads — and asks for a move and a resize.
The failure mode is the reason: if the WM ignores a decoration change on a
mapped window, the picture comes out offset by the frame rather than not at all.
After two invisible failures that is worth more than elegance. Details in
SDL-CHANGES.md §A7, including why the Map/UnmapNotify events have to be consumed
without blocking.

**Confirmed on the O2**, with the modes switched back and forth repeatedly:
fullscreen works, and the picture is centred with black around it at every zoom.

There was briefly a safety net alongside it — if the window came up fullscreen
and not viewable, `report_geometry()` mapped it again, a bounded number of times,
saying so each time. **It never fired once, so it is gone.** Carrying code that
works around a problem which no longer exists is worse than not having it: the
next person cannot tell whether it is load-bearing. What it left behind is
worth keeping, though — `report_geometry()` still re-checks for a second after
every change rather than once, because 4Dwm's reply does not arrive with the
change (the unmap came milliseconds later, and a single check saw a perfectly
good window).

**Clamping was the other thing that log exposed, and it was never a fullscreen
problem:** `SDL window 1280x800, X drawable 1264x800` in an ordinary window.
4Dwm reserves screen edge for the frame, so a 1280-wide request on a 1280-wide
desktop comes back 16 px short and the 4x picture quietly loses a strip — and had
been doing so all along. Undecorated, the frame is the client and the size asked
for is the size given.

That also killed a rule this port had just introduced. `sgi_glzoom_active()`
used to require the window to hold the picture, and at the moment of the
fullscreen switch SDL's stale 1264×800 made that false — which the caller read
as *the player chose something incompatible* and surrendered the hardware path
for the whole session. **Sizes are transient and SDL's copy of them is not even
reliable**, so the predicate now tests only what the player chose, scaler and
scaling mode, and geometry lives entirely in `reconfigure()`, which asks the X
server and clamps the offsets. The general lesson: a one-way surrender must be
keyed on a deliberate choice, never on a value that is briefly wrong during a
transition.

**A reparent is not a resize, and IRIS GL has to be told.** `GLXlink` binds GL to
a drawable *in a place*, not to an ID, so a binding made before the window moved
is to where the window used to be — which looks exactly like nothing being
drawn. `reconfigure()` therefore watches the window's parent (`XQueryTree`) and
does a full `GLXunlink` + `GLXlink` + `GLXwinset` when it changes, while a plain
resize — what the Scaler menu does, and what is measured working — keeps the
cheap `GLXwinset`. In practice the parent changes once, at startup, when 4Dwm
frames the window; the fullscreen path no longer reparents anything, so it goes
through `GLXwinset` like a scaler change. A plain move is covered by that too:
`init_scaler()` re-centres the window on every scaler change and the measured
2x↔4x switching works. Every winset also re-applies
`dither`/`pixmode`, because whether that state is per-drawable is undocumented
and losing it is invisible until the picture comes out stippled.

The compat side also has to cope with a window larger than the picture, which is
what the offset in `sgi_lock_texture()` is for; see "8-bit palette output" and
"Hardware zoom" above. All three rungs of the display ladder stay available in
fullscreen — the alternative was falling back to the double-copy texture path
exactly where the pixel count is highest.

### `--modeswitch`: fullscreen in a lower video mode

With `--modeswitch`, `compat/sgi_modeswitch.c` turns the game's `SDL_WINDOW_FULLSCREEN_DESKTOP` into a
real mode change, to the smallest video format the scaler's picture fits in and
the refresh rate nearest 60 Hz. SDL does the switch through the X server's
SGI-VIDEO-CONTROL extension (SDL-CHANGES.md A9). Without the option nothing in
this section runs.

- **An O2 has 640x480.** Run on one: 2x goes to 640x480 and 3x to 1024x768, both at
  60 Hz with the picture centred, and the desktop's 1280x1024 comes back.
- **An Indy gets 1024x768 at best.** Newport has no progressive format below it,
  so 1x to 3x switch and 4x stays in the desktop's mode.
- **The format belongs to the X server and outlives the game**, which often ends
  in a bare `exit(0)` (`keyboard.c`) or a crash, without `SDL_Quit()`. A child
  forked during argument parsing waits on a pipe only the game holds open, and
  restores the format when it closes. It waits as `/bin/sh`, because IRIX's
  `killall` sends SIGKILL by default and would take a namesake with the game.
  Tested with SIGTERM, SIGKILL, SIGSEGV and `killall opentyrian2000.bin`.
- **`SDL_VIDEO_X11_SGIVC=all`** also offers formats the server cannot confirm the
  monitor accepts; `=0` turns the extension off. iris needs `all`, because its X
  server does not know its monitor.
- `_SGI_SOURCE` at the top of that file is load-bearing: `XSGIvc.h` sizes its
  structures with `NAME_MAX`, which `<limits.h>` hides under `-std=c99`.

**When fullscreen misbehaves, the log now answers it in one line.**
`report_geometry()` prints on every change of window size, scaler, scaling mode
or fullscreen state, and asks *both* SDL and the X server how big the window is:

```
video: geometry -- SDL window 1280x1024, X drawable 1280x1024 at (0,0) viewable;
       picture 640x400 at (320,312), mode 'Center', fullscreen, path 'gl-zoom'
```

A `*** SDL AND X DISAGREE ***` on the end of that line is the A7 failure mode
returning, and it points at the X side; the same line with matching sizes and
`path 'gl-zoom'` points at IRIS GL instead, which `SGI_NO_GL_ZOOM=1` separates in
one run without a rebuild. That pair of checks is the whole diagnosis, and it
exists because the first attempt at this bug was two rounds of reasoning about a
machine nobody could look at.

## Stale-build traps (six of them — check when confused)

Every one of these ends the same way: the build succeeds, the binary looks fine,
and the change simply is not in it. All five have actually happened here.

1. **Flags are not files.** Every knob is a `-D`, and toggling one on the command
   line (`make FAST_NN_SCALER=0`) changes nothing on disk, so make would relink
   objects built with the *previous* flags. Fixed with `$(OBJDIR)/.build-flags`,
   which records the exact flag set, is rewritten only when it differs, and is a
   prerequisite of every object. A change prints
   `build flags changed -- rebuilding all objects`.
2. **Editing the Makefile.** Same class; objects also depend on the `Makefile`.
3. **Rebuilding SDL.** `libSDL2.a` is linked statically, so a rebuilt Stage 1
   changes the binary — but make cannot infer that from `-lSDL2`. Running
   `./build-sdl2.sh` and then `make` used to leave the old binary untouched,
   because no `.o` got newer. The most misleading of the three, since Stage 1
   takes minutes and clearly *did* do something. Fixed by making `$(TARGET)`
   depend on `$(SDL2_LINK_LIBS)`.
4. **Moving the tree leaves absolute paths behind.** `build/` and `lib/` are full
   of them: `lib/lib/*.la`, `lib/bin/sdl2-config`, pkgconfig and cmake files, and
   every `build/obj/*.d`. After relocating the checkout, 184 files still named the
   old location. **`rm -rf build lib` and rebuild all three stages** after any
   move — not `make clean`, which deliberately spares Stage 1/1b.
5. **The submodule's working tree is not the recorded pointer.** The build uses
   whatever is checked out in `external/sdl2-irix`, not the commit this
   repository records, so both of these silently change what you are building:
   committing in the submodule without committing the pointer here, and simply
   **leaving the submodule on another branch**. The second one bit after
   preparing the upstream PR — the tree was left on `upstream-pr`, which is
   `irix-opentyrian` minus the diagnostics commit, and the game then built
   without them.

   **`make` now says so**, which is the one trap in this list the build catches
   by itself:

   ```
   warn: the SDL2 submodule is not at the commit this repository records.
            recorded 1c0a60a  <- what a fresh clone would build
            checked out 6307dc8 on branch 'upstream-pr'  <- what THIS build uses
   ```

   **The test is the commit, not the branch name.** A fresh clone and
   `git submodule update` both leave the submodule in *detached HEAD*, which is
   correct and has no branch at all — a branch-name check would reject exactly
   the right setup, and wave through a stale commit on the expected branch.

   **It warns rather than fails**, because the disagreement is a normal stage of
   this project's workflow: edit the submodule, build, deploy, run it on the real
   machine, and only then commit. A7 took three such rounds. `make release` does
   refuse, which is where refusing belongs — an unreproducible build only matters
   once it leaves this machine. `SUBMODULE_CHECK=error` makes it fatal here too;
   `=off` silences it.

6. **Editing a header used to rebuild nothing.** Objects depended on their `.c`
   file, the `Makefile` and `.build-flags` — and on no header at all. Changing
   `compat/sgi_compat.h`, which is force-included into every game translation
   unit, therefore linked stale objects against a renamed function and failed
   with `undefined reference`. Fixed with `-MMD -MP` and
   `-include $(wildcard $(OBJDIR)/*.d)`, so this is the one trap in the list the
   build now handles by itself. Verify it still works: `touch
   compat/sgi_compat.h && make` must recompile ~49 objects, not zero.

When in doubt, compare timestamps (`ls -la lib/lib/libSDL2.a opentyrian2000.bin`
— the binary must be newer) and verify the symbols with `nm` as described below.
For the submodule, check that the recorded pointer and the actual HEAD agree:

```sh
git ls-tree HEAD external/sdl2-irix          # what the superproject records
git -C external/sdl2-irix rev-parse HEAD     # where it actually stands
```
Deployment has no such trap: `make deploy` and `make sgi_deploy` copy
unconditionally, and the `md5sum` of the built, staged and shared copies should
match.

## The replaced nearest-neighbour scaler

`FAST_NN_SCALER` (default `1`) swaps `video_scale.c`'s `nn_32()` for the
MIPS-tuned one in `compat/sgi_video_scale.c`. Stock `nn_32` was the single
largest consumer of frame time during gameplay — 44% of sampled instructions at
the 2x scaler. Three fixes, all in that one file:

1. **Palette lookup hoisted out of the replication loop.** Stock does
   `*(Uint32 *)dst = rgb_palette[*src]` *inside* the `for (z = scale; ...)` loop.
   The compiler cannot lift it: `dst` is a `Uint8 *`, which aliases everything,
   so the store may clobber `rgb_palette[]` or `*src` and both must be reloaded
   after it. That is 2× the needed loads at 2x, 4× at 4x.
2. **Paired 64-bit stores.** Horizontal doubling writes two *identical* pixels,
   and N32 has 64-bit registers, so `p |= p << 32` plus one `sd` replaces two
   `sw`. Endian-neutral because both halves hold the same pixel.
3. **Both output rows written in one pass** instead of `memcpy`ing row 1 into
   row 2, which dropped a whole read-back pass.

Memory operations per 320-pixel source row at 2x: **2560 → 1280**.

The generic path (any scale but 2) keeps the stock structure but still gets fix 1,
so 3x/4x benefit too. Build `FAST_NN_SCALER=0` for the stock routine.

**How it is installed without touching the game sources.** `video_scale.c` is
compiled with `-D'nn_32(a,b)=sgi_stock_nn_32(a,b)'`. Being *function-like*, the
macro rewrites that file's forward declaration and its definition — both carry a
parameter list — but not the bare `nn_32` tokens in its `scalers[]` table, so the
table binds to the replacement. Two traps this walked into, both now guarded:

- The declaration in `sgi_compat.h` must be written `(nn_32)(...)` — parenthesised,
  so the macro cannot fire on it. Without that it gets renamed too and collides
  with video_scale.c's own prototype.
- **`make` does not track `-D` changes**, so toggling the knob relinked a stale
  `video_scale.o` and the new routine sat there as dead code while the game kept
  calling the old one. Objects now depend on the `Makefile`.

Verifying it actually took, which is worth doing because both failure modes above
are silent:

```sh
mips-sgi-irix6n32-nm build/obj/video_scale.o | grep nn_32   # expect: U nn_32
mips-sgi-irix6n32-nm opentyrian2000.bin | grep nn_32        # expect one T nn_32
# and that nn_32 must contain sd / dsll32 / lwu:
mips-sgi-irix6n32-objdump -d opentyrian2000.bin | grep -A40 "<nn_32>:" | grep -c sd
```

The `scalers[]` table lives in `.data.rel.ro`, not `.rodata`, and should hold
that address exactly 4 times (None, 2x, 3x, 4x).

**Measured effect: +11%** (2x on the interpreter, 18 → 20 fps; 4x, 9 → 10 fps).
That is far less than predicted, and the reason matters more than the gain:

The prediction assumed emulator time tracks **instruction count** — the rewrite
cuts it 2.4× (88 → 36 instructions per 4 source pixels at 2x), and stock `nn_32`
was 44% of samples. But that 44% is a share of *executed instructions*, not of
time, and what the rewrite does **not** change is the number of **bytes moved**:
640×400×4 = 1 MB per frame, whether written as eight `sw` or four `sd`. The
evidence says iris's cost is dominated by the memory path (cache simulation,
per-cache-line access), not by instruction decode. Two independent changes both
landing on exactly +11% points the same way.

**Consequence: further instruction-level tuning of the pixel path is not worth
it.** Pairing two *different* pixels into one `sd` at 1x, for instance, would
again save instructions and not bytes. The lever is the pixel count, and the
answer to that is host-side scaling (above), not a better inner loop.

One caveat on that +11%: it was reported as *visibly* much smoother than the
number suggests, which is plausible but unproven. The scaler is a **fixed**
per-frame cost — it always converts the whole 320×200 regardless of what is on
screen — so making it cheaper shortens every frame by the same number of
milliseconds, improving the worst frames as much as the best. Since the game
paces itself to 34.8 fps and at 18 fps was missing that deadline on every frame,
shaving a constant cost lets *some* frames land on a regular tick instead of
whenever they finish: small gain in mean, larger drop in variance. Dropping the
per-row `memcpy` also removed a periodic burst of memory traffic that could evict
cache and cause occasional long frames. If this matters, measure the **spread of
consecutive interval readings**, not the average — that is what perceived
smoothness tracks.

## Profiling the guest

Three approaches, in increasing order of intrusiveness. Full write-up in
PORTING.md §7.

**1. `perf snapshot` rate counters — non-invasive.** The iris monitor
(`telnet 127.0.0.1 8888`) answers this without taking the executor lock, so the
guest keeps running. Sample twice and difference:

```sh
snap() { { printf 'perf snapshot\n'; sleep 1.0; } | nc -N 127.0.0.1 8888; }
a=$(snap); sleep 30; b=$(snap)
```

Use **`fastticks` as the clock, not host wall time** — it is a real-time
~994.7 Hz counter inside the guest, so the unknown latency in each `nc` call
stops mattering. `HAL2 underruns` must be 0. `cycles`/`fastticks` gives effective
emulated CPU speed (~140–148 MHz measured).

**`REX3 GO` is not an fps proxy** — it counts REX3 *commands* (spans, blits), not
pixels, and the ratio does not transfer between scales. A "≈1 op per output
pixel" calibration predicted 15–17 fps where the game's own counter said 32.4.
Use it only to distinguish drawing from not drawing: idle desktop is tens of
thousands per 6 s, gameplay ~1M/s, tens of millions per 6 s means something is
spinning. Also keep the whole window **inside one demo run** — readings that
straddled the demo's end came out ~35% low.

**2. Instruction histogram — `tools/iris-sample.sh` + `tools/iris-report.py`.**
iris keeps a ring buffer of the last 1M executed instructions (`dt file <path>
<n>`). One dump is only ~6 ms of guest time, so it catches whichever phase of the
frame was running — take many small dumps and pool them (`ENTRIES=65536` by
default, not the full 1M, which would write ~50 MB and stop the CPU for seconds).

```sh
tools/iris-sample.sh 12 3 /tmp/iris-prof      # 12 samples, 3 s apart
tools/iris-report.py opentyrian2000.bin /tmp/iris-prof
```

**`dt` needs the executor lock, so the guest freezes for a few seconds per
sample — say so before running it, and expect to restart the game afterwards.**
Stopping the CPU does not stop the wallclock the emulated HAL2 codec is anchored
to, so on resume it thinks seconds of samples are owed, the audio thread is
re-entered back-to-back to catch up, OPL2 cannot produce them in a hurry, and the
main thread starves. That state is self-sustaining and looks exactly like the
livelock below. Profile with the game's `-s` flag when audio is not the subject.
The script `trap`s on exit so being killed mid-sample still leaves the CPU
running, and it prints a health check afterwards (both a zero and a
tens-of-millions `REX3 GO` reading mean trouble).

`iris-report.py` buckets PCs into IRIX kernel (`>= 0xFFFFFFFF80000000`),
game + statically linked SDL2 (`.init`/`.text`/`.fini` from `readelf -SW`), and
everything else (shared libs, most likely the X server), resolving game symbols
via `nm -n`. Static SDL2 carries no DWARF, so symbols beat `addr2line` there.

**3. GDB PC sampling** — see "How this was diagnosed" below. Attaching stops the
CPU and detaching leaves it stopped.

For freeze-free profiling, iris built with `--features developer` offers
`trace start <path>` instead, which needs no stopping at all — worth building if
much more profiling is planned.

## Audio rate and the frozen-picture livelock

Symptom: music keeps playing, the picture is frozen solid, input dead. It is not a
crash and not a machine-level hang — the emulated CPU is running flat out.

Root cause: `loudness.c` asks for `11025 * OUTPUT_QUALITY` = **44100 Hz**
(`#define OUTPUT_QUALITY 4`), sets `audioSampleRate` from what it got, and
`opl.h`'s `opl_init()` hands that to `adlib_init()`. So the OPL2/AdLib emulator in
`opl.c` synthesises 44 100 samples per second inside the SDL audio callback —
`adlib_getsample()` walking every channel's operators through `operator_output()`
and `operator_advance()`. The emulated Indy cannot do that in real time, and
`DMEDIA_WaitDevice()` (`sdl2-irix/src/audio/dmedia/SDL_irixaudio.c`) only sleeps
while the device queue is *ahead*, so once synthesis falls behind, the audio thread
is re-entered immediately, forever. It then starves the main thread, which never
gets to draw. Audio keeps coming out, which is exactly why it looks like a video
bug.

The default `AUDIO_RATE=11025` cuts that cost 4× via the `SDL_OpenAudioDevice`
hook in `compat/sgi_sdl_hooks.c`, which also clears
`SDL_AUDIO_ALLOW_FREQUENCY_CHANGE` so the driver cannot hand 44100 straight back.
11025 Hz is the rate the game's own sound effects are stored at (`nortsong.c`), so
their conversion degenerates to an 8→16-bit widening. `ask.samples` is left alone,
so the same buffer now covers 4× as much time and the audio thread wakes less
often. Startup then reports:

```
audio: capping requested rate 44100 -> 11025 Hz (OPL synthesis cost, ...)
audio: driver 'AL', asked 11025 Hz / 1024 samples, got 11025 Hz / 1024 samples / 1 ch, 16-bit
```

Runtime escape hatches if it ever bites again: `./opentyrian2000.bin -s` disables
audio entirely, and the in-game options menu can toggle music off on its own
(`music_disabled`, `opentyr.c`), which skips the OPL work while keeping sound
effects.

### How this was diagnosed (repeatable)

**Attaching stops the emulated CPU, and detaching leaves it stopped** — so this
procedure freezes the guest repeatedly while it runs. It looks exactly like the
bug being hunted. Never run it while someone is using the machine; say what you
are doing first, and resume with `start` on the monitor when finished.

The whole-machine GDB stub gives one PC per attach, so *sample* it. With the
emulator running under `iris_gdb_run.sh`:

```sh
# 1. Is the machine alive at all, and is anything being drawn?
{ printf 'perf snapshot\n'; sleep 1.5; } | nc 127.0.0.1 8888
```

`CPU running: true` with `cycles` climbing but **`REX3 GO` not moving at all**
means the CPU is busy while nothing is drawing — i.e. a userspace spin, not a
hang. (`HAL2 underruns` in the millions is the audio-starvation fingerprint.)

```sh
# 2. Sample the PC: attach, print, detach, resume, repeat.
#    Detaching leaves the CPU stopped -- 'start' on the monitor resumes it.
gdb-multiarch -batch -nx -ex 'set endian big' -ex 'set architecture mips:isa64' \
  -ex 'set mips abi n64' -ex 'set mips mask-address off' \
  -ex 'target remote localhost:1234' -ex 'printf "PC=%#lx RA=%#lx\n", $pc, $ra' \
  opentyrian2000.bin
{ printf 'start\n'; sleep 0.7; } | nc 127.0.0.1 8888

# 3. Turn the addresses into source lines (the binary is built with -g).
mips-sgi-irix6n32-addr2line -f -i -e opentyrian2000.bin 0x1004f2f8
```

Game code lives at `0x10016480` + ~0x176000 (`readelf -SW`), so a PC of
`0xffffffff88……` is the IRIX kernel and anything around `0x022……` is a shared
library. Eight samples were enough here: seven landed in `opl.c`.

## Static linking status

`libSDL2.a` and `libSDL2_net.a` are already fully static (Stage 1/1b install only
`.a` files into `lib/lib/`, so `-lSDL2 -lSDL2_net` always pick them). Nothing more
can be done: the cross toolchain's sysroot (`SGI_GCC/.../sysroot/usr/lib32`) ships
static `.a` archives for almost none of the remaining system libraries the game
links against (`-lX11 -lXext -laudio -ldmedia -lpthread -lm -lsocket -lnsl`) — only
`libXext.a` exists; `libX11`, `libaudio`, `libdmedia`, `libpthread`, `libm`,
`libsocket`, `libnsl`, and even `libc` itself are `.so`-only in this sysroot. A
fully static binary is therefore not achievable from this sysroot regardless of
Makefile flags. See PORTING.md §0 for the verified `ls`/`nm` evidence.

## Optimisation flags

`opt-flags.sh <compiler>` prints them, for all three stages: `cross-env.sh` asks it
for SDL2 and SDL_net, the Makefile for the game. `OPT_FLAGS` overrides it, in the
environment of the two scripts and on make's command line. What it prints depends
on the compiler:

- **GCC 16 with LTO** ([SGI_Toolchain](https://github.com/kulichbulich/SGI_Toolchain)):
  `-O3 -funroll-loops`, LTO and R5000 tuning, still MIPS III. This is what release
  1.1 is built with.
- **Anything else**: `-O2`, what release 1.0 used. The default `TOOL` is such a
  compiler: its GCC 15.2 is configured with `--disable-lto`, and its binutils
  2.20.1 has no plugin support, so LTO could not see into `libSDL2.a` anyway.

**So a release needs `TOOL=` set for all three stages**, or it is quietly an `-O2`
build. `cross-env.sh` prints the flags it uses.

Measured on the R10000 O2 on 2026-12-25, CPU time per frame of the game and the X
server at 3x against release 1.0 (14.00 ms), GCC 16.2, LTO in every row:

| flags | CPU time |
| --- | --- |
| `-O2` | −2.6 % |
| `-O3` | −2.4 % |
| `-O2 -funroll-loops` | −6.0 % |
| `-O3 -funroll-loops`, no `-mtune` | −8.0 % |
| `-O3 -funroll-loops -mtune=r5000 -fno-schedule-insns` | **−9.2 %** |

- **Unrolling is what helps**; `-O3` without it is no better than `-O2`.
- **`-march=mips4` gained nothing measurable**, and does not run on an R4x00 Indy.
- **The palette path gains nothing** (3x without the hardware zoom: 33.95 against
  33.69 ms). Its cost is bytes moved, not instructions, as "The replaced
  nearest-neighbour scaler" says.
- PGO is not used, by decision.

With LTO the link prints some fifty warnings, nearly all `-Wmaybe-uninitialized` in
SDL. The two in the game, `-Wstringop-overflow` on `mapPlanet[]` in `tyrian2.c`, are
about a count that comes from the data files. "0 warnings" is what the game's own
files compile with at `-O2`; SDL never did.

## Debugging with GDB (via iris's GDB stub) in VS Code

`iris` includes a built-in GDB Remote Serial Protocol stub (`iris/src/gdb_stub.rs`,
documented in `iris/HACKING.md` §9).

**Launch the emulator like this** — from `SGI/SGI_Emu/`, which holds the `iris` /
`iris_jit` binaries, the `iris_*_run.sh` launchers, and the machine directory
`sgi_irix_machine/` (`iris.toml`, `irix65.chd`, `nvram.bin`, `eeprom.bin`,
`host_shared/`). This is what the launch scripts do and what `make deploy` targets:

```sh
cd /media/kulich/data/Emulation/SGI/SGI_Emu
./iris --config sgi_irix_machine/iris.toml --gdb-port 1234
```

`iris_gdb_run.sh` is exactly that line. `iris_run.sh` / `iris_jit_run.sh` are the
same without `--gdb-port` (the JIT binary does accept the flag — the script just
does not pass it).

Launch from `SGI_Emu/` rather than passing an absolute config path from elsewhere:
`saves/` (snapshots) is hardcoded relative to the **current working directory** in
`iris/src/ci.rs`, so launching from a different cwd silently starts a fresh
snapshot store somewhere else. Everything else in `iris.toml` uses absolute
paths, so only `saves/` depends on cwd.

Without `--gdb-port` nothing listens on 1234 and the VS Code attach just fails
(easy to hit: a plain `./iris --config sgi_irix_machine/iris.toml` looks identical
in every other way — or uncomment `gdb_port = 1234` in the machine `iris.toml` and stop
worrying about the flag). Confirm with `ss -tlnp | grep 1234`, or look for
`GDB stub: listening on 127.0.0.1:1234` in the startup output. The port must
match `miDebuggerServerAddress` in `.vscode/launch.json`.

Rebuilding `iris` needs the project's real feature set — from `iris_kulich/`,
`cargo build --release --bin iris --features rex-jit,chd`. A bare
`cargo build --release` silently
drops CHD support and `iris` then refuses to attach the `.chd` disk
(`CHD image support not compiled in`). Cross-check the `iris: build features:`
line in the startup output against the previous run's.

**`iris-gui` does not take CLI flags at all** (`iris-gui/src/main.rs` has no
argument parser) — `iris-gui --gdb-port 1234` is a no-op/error. Set the port
instead via `gdb_port = 1234` in `iris.toml`, or in the running GUI:
Configuration → **Debug** tab → "GDB stub port". Also: if `iris-gui` was built
with `--features lightning`, the GDB stub is disabled entirely (the Debug tab
shows a "Lightning build" warning instead of the port field) — rebuild without
that feature if you need to debug.

Setup on the host side (this project):
- `Makefile` `CFLAGS` includes `-g` so `opentyrian2000.bin` carries DWARF debug info
  matching the current sources.
- Requires a MIPS-capable gdb: `sudo apt install gdb-multiarch` (the stock Ubuntu
  `gdb` package has no MIPS target support — confirmed: `set architecture
  mips:isa64` fails on it).
- `.vscode/launch.json` has an "Attach to iris" `cppdbg` config pointing
  `miDebuggerServerAddress` at `localhost:1234`, loading symbols from the local
  `opentyrian2000.bin`, with the MIPS/n64 `setupCommands` iris's docs require
  (`set architecture mips:isa64`, `set mips abi n64`, `set mips mask-address off`)
  **plus `set endian big`** — IRIX/MIPS is big-endian and this is *not* in
  `iris/HACKING.md`'s own example; without it, every register/memory value GDB
  shows comes out byte-swapped garbage (looked like `0x4cb60188ffffffff` instead
  of the real `0xffffffff8801b64c` in testing) even though the connection itself
  works fine — easy to mistake for a broken stub when it's just wrong endianness.

Rebuild (`make`) and redeploy to `sgi_shared/` after any source change — GDB needs
the local `opentyrian2000.bin` used for symbols to exactly match what's actually
running in the emulator, or line/variable info will be wrong.

**Verified working**: `gdb-multiarch` attaches to a live
`iris --config iris.toml --gdb-port 1234`, reads registers correctly (with
`set endian big`), and `stepi` advances the PC — cross-checked against the
emulator's own monitor console.

### Known stub quirks (see `iris_kulich/bug_report.md` for the full writeup)

- **Detaching freezes the guest.** Ending the VS Code debug session (or any
  GDB `detach`) leaves the emulated CPU *stopped* — the IRIX desktop goes
  unresponsive and looks like the emulator crashed. Resume it from the monitor
  console: `telnet 127.0.0.1 8888`, then `start`.
- **`status` on the monitor says `Error: CPU thread holds the executor lock`
  while the CPU is simply running.** That's normal, not a deadlock (same for
  `locks` showing `cpu::executor LOCKED`). Stop the CPU first if you need to
  inspect state.
- GDB's MIPS backend **always** uses software single-step: it reads the
  instruction at PC, computes the next PC, plants a breakpoint there and
  continues (no `s`/`vCont;s` packet is ever sent). So stepping depends on both
  breakpoint matching and memory reads being exact — which is why the bugs below
  all surfaced as "stepping does nothing".

Local fixes applied to `iris` — now **committed** on the `gdb-stepping-fixes`
branch of the `iris_kulich` fork, one commit per fix, awaiting a PR upstream
(raw investigation log in `iris_kulich/bug_report.md`;
`iris_kulich/pull-request_debug.md` is the upstream-ready write-up — one section per
fix, plus the split into separate commits that `iris/README.md`'s contribution
policy asks for, and the long-form rationale that was kept out of the source
comments). Rebuild with `cargo build --release --bin iris --features
rex-jit,chd` after pulling upstream changes, or these are lost:

- **`mips_exec.rs` — breakpoint address aliasing (the root cause).**
  `check_breakpoint` masked addresses with `0x1FFF_FFF8`, clearing bit 2, so
  adjacent instructions in one doubleword compared equal — GDB's step
  breakpoint at `PC+4` matched at `PC` and broke before the instruction ran.
  Replaced with `bp_match_key()`, which word-aligns and folds only kseg0/kseg1
  onto their physical address.
- **`mips_exec.rs` — `EXEC_RETRY` now retried** in both `step_one` and
  `run_debug_loop` (bus-busy means "nothing retired, try the same PC again",
  per `validate.rs`'s documented contract).
- **`mips_exec.rs` — PC breakpoints deferred while the instruction isn't
  fetchable**, so a stop is never reported on a page the debugger can't read.
- **`mips_exec.rs` — stale `last_bp_hit` cleared** (caused phantom `SIGTRAP`s).
- **`gdb_stub.rs` — failed memory reads return an RSP error** instead of zeros
  (GDB used to decode the zeros as a valid `nop` and step from fabricated code).

## Known runtime risks (see PORTING.md §6)

Still open:

- **Symbols the sysroot has and the target does not** — see the section below.
  Two were found and fixed on a real O2; the rest cannot be enumerated from here.
- Endianness bugs in any data-reading code path that bypasses SDL's byte-swap helpers.
- X11 is `dlopen`'d at runtime, not link-time bound — a missing/renamed `.so` on the
  target fails at first use, not at link time.
- `compat/sgi_compat.h`'s prototypes are hand-written; an ABI mismatch would show up
  as a segfault inside `snprintf`/`vsnprintf`/`round`/`roundf`.

## Symbols the target does not have (`rld: unresolvable symbol`)

**The one bug class the emulator cannot find, and the build cannot warn about.**
A real O2 died with:

```
1114:./opentyrian2000.bin: rld: Fatal Error: attempted access to unresolvable
symbol in ./opentyrian2000.bin: strlcpy
```

after printing both startup banners. `strlcpy`/`strlcat` are late IRIX 6.5
additions; this sysroot is newer than that machine. SDL's `AC_CHECK_FUNCS`
link-probed them successfully, IRIX's linker does not require undefined symbols
in a dynamic executable to resolve, `rld` binds lazily — so it built clean,
linked clean, ran clean under `iris`, and aborted at the first call on hardware.

Fixing that one moved the crash to `roundf`. All of them are now handled:

| symbol | source | fix |
| --- | --- | --- |
| `strlcpy`, `strlcat` | `SDL_string.o` | `ac_cv_func_…=no` in `build-sdl2.sh` |
| `vsscanf` | `SDL_string.o` | `ac_cv_func_vsscanf=no` — not hit yet, nothing had called it |
| `round`, `roundf` | game code, 58 call sites | `compat/sgi_libc.c` + macro in `compat/sgi_compat.h` |

### How the candidates were found: `#pragma optional`

**This is the test to use; the obvious ones are wrong.** "Is it declared in the
sysroot's headers?" does not discriminate — `strlcpy` is declared perfectly
well, because the headers are as new as the libc beside them.

SGI marks every function that may be absent from an older runtime with
`#pragma optional` in its own headers (`internal/string_core.h`,
`internal/math_core.h`, …). MIPSpro turns that into a **weak** reference a
program can test; **GCC does not implement the pragma**, so it emits a strong
one and `rld` aborts instead. The candidate set is therefore not a heuristic —
it is SGI's own statement about its own libc.

Intersecting the binary's strong-undefined symbols with all 548 `#pragma
optional` names gave exactly five, **four of which were the confirmed crashes**.
It cleared `trunc`, `truncf`, `strtoll`, `strtoull` and the whole `*f` math
family, which are base API — so they were left alone rather than replaced with
SDL's hand-rolled parsers for no reason.

```sh
tools/check-target-symbols.sh              # the intersection; needs only the sysroot
tools/check-target-symbols.sh /path/to/target-libs   # exhaustive, needs a copy off the machine
```

The second mode reads DT_NEEDED plus every **strong** undefined symbol (weak
ones — `__register_frame_info`, `_ITM_*` — are skipped, which is what `rld` does
too) and lists what the given libraries do not provide. `-h` prints the `cp`
line to run on the IRIX box. **Run the first mode after any SDL rebuild or new
libc call**: it is a two-second host-side check for a bug class that otherwise
only appears on hardware, minutes into a session.

Anything added to `compat/sgi_libc.c` must itself avoid optional symbols, or it
just moves the crash. `sgi_round()` depends on `floor()` alone.

Closed:

- ~~Software-renderer performance~~ — confirmed slow, and dealt with: render at
  320×200 and let iris magnify (32.4 fps vs ~18 with the in-game `2x` scaler).
  See the config table above.
- ~~dmedia (HAL2) audio wiring unverified~~ — works (driver `AL`, 11025 Hz / 1024
  samples / 1 ch / 16-bit). It produced two real bugs, both fixed: the OPL2
  livelock (below) and `SDL_GetTicks()` on a wrapping clock (PORTING.md Bug #8),
  the latter being the cause of every unexplained freeze in this port. A third
  showed up only on a machine with *no* audio hardware, an O2 without its AV card:
  a crash at startup, right after the `audio: driver` line (SDL-CHANGES.md A10).
  `iris --noaudio` reproduces that situation.
