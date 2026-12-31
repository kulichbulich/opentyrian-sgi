# opentyrian-sgi

[OpenTyrian2000](https://github.com/KScl/opentyrian2000) — an open-source
recreation of the DOS shooter Tyrian 2000 — cross-compiled for **SGI Indy /
IRIX 6.5, MIPS N32 ABI**, big-endian.

![OpenTyrian2000 running in the iris Indy emulator, with the startup log
showing the 8-bit indexed display path](doc/images/emulator-screen.png)

![The game in a window on a real SGI O2](doc/images/o2-hardware.png)

**Current release: [1.2](https://github.com/kulichbulich/opentyrian-sgi/releases/tag/1.2)**
(2026-12-30). Install the `.tardist` on the SGI as root, and start the game as any
user:

```sh
inst -a -f opentyrian2000_v1.2.tardist
opentyrian2000
```

`inst -a -R opentyrian2000` removes it. To install by hand instead, unpack the
`.tar.gz` with what IRIX comes with and follow the `INSTALL.txt` in the new
directory:

```sh
gzcat opentyrian2000_v1.2.tar.gz | tar xf -
```

The `.zip` holds the same files, for unpacking on another machine (IRIX comes
without `unzip`) or for making a [CD image](#cd-images).

It was tested, with sound, on a real SGI O2 (R5000, IRIX 6.5.22m) and on an Indy
emulated by [iris](https://github.com/techomancer/iris) (R4400, IRIX 6.5.22m, 24-bit
and 8-bit desktop). The
[release notes](https://github.com/kulichbulich/opentyrian-sgi/releases/tag/1.2)
list what was checked on each.

The deployment target is a **real Indy**. The `iris` emulator is a test
platform, not the goal, and its frame rates are not predictive of hardware in
either direction. The most visible consequence: the 8-bit indexed display path,
exotic on a modern 24-bit desktop, is the *native* one on the machine this is
actually for.

Everything needed to build lives in this repository. Nothing is read from a
sibling directory at build time except the cross toolchain itself.

## Performance

Frame rates of release 1.0 on a real SGI O2 (R10000 at 195 MHz, default 8-bit
desktop), in the attract-mode demo at the fastest Game Speed, which caps the game
at 60 fps:

| scaler | picture | hardware zoom | palette mode |
| --- | --- | --- | --- |
| 1x | 320×200 | 56.1 fps | 56.8 fps |
| 2x (default) | 640×400 | 56.0 fps | 54.5 fps |
| 3x | 960×600 | 46.1 fps | 23.3 fps |
| 4x | 1280×800 | 36.6 fps | 17.5 fps |

- **Hardware zoom** is what an O2 uses, whatever the depth of its desktop: the
  graphics hardware enlarges the picture.
- **Palette mode** is for other machines with an 8-bit desktop, such as a base
  Indy: the CPU enlarges the picture and writes palette indices into the window.
  The column shows the same O2 with the hardware zoom turned off
  (`SGI_NO_GL_ZOOM=1`).

The game picks the mode by itself when it starts; IRIX needs no setting for it.

At the default Game Speed the cap is 34.8 fps, and 2x and 4x both hold more than
33 with the hardware zoom. Fullscreen is as fast as a window. The exact
configuration, the method and more results are in
[doc/BENCHMARK.md](doc/BENCHMARK.md).

There are no numbers from an Indy yet. To take your own, run the game with
`--fps`, or use the scripts in [tools/bench/](tools/bench/).

### Release 1.2 against 1.1

Release 1.2 draws backgrounds and full-screen filters (water, lava, blur) eight
pixels at a time, with
[mips-pseudo-simd](https://github.com/kulichbulich/mips-pseudo-simd): ordinary
64-bit MIPS III instructions, no newer processor needed. It runs on SDL3 instead of
SDL2. Both releases on an O2 with a 200 MHz R5000 and an 8-bit desktop, at the
fastest Game Speed:

| | CPU time per frame, 1.1 → 1.2 | frame rate, 1.1 → 1.2 |
| --- | --- | --- |
| 2x (default) | 19.0 → 15.8 ms | 49.7 → 53.8 fps |
| 3x | 24.4 → 20.6 ms | 39.3 → 46.5 fps |
| 4x | 30.7 → 26.7 ms | 31.2 → 35.7 fps |
| 2x in palette mode | 19.6 → 15.4 ms | 48.7 → 53.9 fps |
| 2x, level with water | 23.3 → 17.5 ms | 41.0 → 52.8 fps |
| 2x, level with lava | 31.1 → 19.9 ms | 30.9 → 48.1 fps |

[doc/BENCHMARK.md](doc/BENCHMARK.md#release-12) has the details.

### Release 1.1 against 1.0

Release 1.0 was compiled with `-O2`. Release 1.1 needs 6–9 % less CPU time per
frame on the O2: the game, SDL2 and SDL_net are built by the same compiler, GCC
16.2.0 of [SGI_Toolchain](https://github.com/kulichbulich/SGI_Toolchain), but with
link-time optimisation and these flags:

```
-march=mips3 -mtune=r5000 -fno-schedule-insns -O3 -funroll-loops
-mno-shared -flto -ffp-contract=off -mno-branch-likely
```

| | release 1.0 | with the flags of 1.1 |
| --- | --- | --- |
| 2x, CPU time per frame | 13.2 ms | 12.4 ms |
| 2x, frame rate | 56.1 fps | 56.5 fps |
| 3x, CPU time per frame | 13.9 ms | 12.7 ms |
| 3x, frame rate | 47.1 fps | 50.0 fps |
| 3x in palette mode, frame rate | 23.5 fps | 23.7 fps |

At 2x the frame rate is already close to the cap, and palette mode gains nothing
worth mentioning. A MIPS IV build was no faster, so the release stays with MIPS
III, the instruction set of the R4400 Indy.

Both columns were measured on 25 December 2026 on a 1024x768 desktop; compare
them with each other, not with the table above, which comes from a 1280x1024 one.

---

## Requirements

| what | where | notes |
| --- | --- | --- |
| `mips-sgi-irix6n32-*` toolchain | `$SGI_ROOT/SGI_GCC/irix-gcc/irix-gcc65n32-cross` | not in this repo; override with `TOOL=`. Release 1.2 was built with GCC 16.2 from [SGI_Toolchain](https://github.com/kulichbulich/SGI_Toolchain), with [these flags](#release-11-against-10) |
| GNU make, CMake 3.16 or newer | host | the build runs entirely on Linux; CMake is for SDL and SDL_net |
| `gdb-multiarch` | host, optional | for debugging; the stock `gdb` has no MIPS target |

`SGI_ROOT` defaults to two directory levels above this repository and is only
used to find things *outside* it. If your toolchain lives elsewhere:

```sh
export TOOL=/opt/cross/irix-gcc65n32
```

Both `cross-env.sh` and the `Makefile` derive their own location, so the tree
can be cloned anywhere.

## Getting the sources

```sh
git clone --recurse-submodules https://github.com/kulichbulich/opentyrian-sgi.git
```

Add `--branch 1.2` to get the sources of the release.

If you already cloned without `--recurse-submodules`:

```sh
git submodule update --init --recursive
```

## Building

Three stages, all producing MIPS/IRIX artifacts:

```sh
./build-sdl3.sh        # Stage 1  -> lib/lib/libSDL3.a
./build-sdl3_net.sh    # Stage 1b -> lib/lib/libSDL3_net.a
make                   # Stage 2  -> opentyrian2000.bin
```

**`build-sdl3.sh` wipes all of `lib/`, so Stage 1b must run after it, never
before.** `make` then fails its `check-sdl` test if you get the order wrong.

The compiler is GCC 16.2 of
[SGI_Toolchain](https://github.com/kulichbulich/SGI_Toolchain); give its directory in
`TOOL`, for the scripts in the environment and for `make` on the command line. SDL3
has not been tried with an older one. Release 1.1 and before used SDL 2.0.14 and
`build-sdl2.sh`.

Single-player only, skipping Stage 1b entirely:

```sh
make WITH_NETWORK=0
```

An unoptimised build for debugging, with assertions enabled:

```sh
make debug        # -> opentyrian2000-debug.bin, -O0 -g3, no NDEBUG
```

It uses its own object directory, so switching between debug and release costs
no rebuild. Note that dropping `NDEBUG` also **skips the intro** — `opentyr.c`
gates `intro_logos()` on it — which is upstream's choice and usually welcome.

The optimisation flags come from `opt-flags.sh`: GCC 16 with LTO gets the
[faster set](#release-11-against-10), any other compiler `-O2`. To choose your own,
set `OPT_FLAGS` for the two scripts and give it to `make`:

```sh
export OPT_FLAGS=-O2
./build-sdl3.sh && ./build-sdl3_net.sh && make OPT_FLAGS="$OPT_FLAGS -g"
```

At `-O2` the game is expected to compile with **zero warnings**; SDL prints a few,
and with LTO the final link repeats and adds to them. `make clean` removes
Stage 2 output only; Stage 1/1b live in `build/` and `lib/` and are not touched.

## Deploying

```sh
make deploy       # stage into build/deploy/
make sgi_deploy   # push that to the iris NFS share (implies deploy)
```

The split is deliberate: staging must not require the emulator to be set up,
because the real Indy is reached a different way entirely. Both targets print
the in-guest paths that apply to them.

Copy the files into `TYRIAN_DIR` on the target rather than running off the NFS
mount — the game reads and writes config and saves in its working directory.

## Releases

```sh
git tag -a 1.2 -m "release 1.2"
make release
```

Produces three archives with the same files in `release/`, named after the tag:

```
release/opentyrian2000_v1.2.zip          binary, config, data, INSTALL.txt, COPYING
release/opentyrian2000_v1.2.tar.gz       the same, for unpacking on IRIX
release/opentyrian2000_v1.2.tardist      a package for IRIX's own installer, inst
```

The first two unpack into a single directory of their own name, and carry a
generated `INSTALL.txt`. The executable inside stays `opentyrian2000.bin`, which is what
every instruction in this project refers to.

The version is taken from the tag and compiled in, so a running binary says what
it is:

```
sgi: opentyrian-sgi 1.2 (release), commit 2026-12-30
sgi: SDL3 3.5.0, submodule dfa2e4976
```

`release` refuses to run on an untagged commit, a dirty tree, or a submodule that
does not match the recorded pointer — a release nobody can rebuild is worse than
no release. `ALLOW_DIRTY=1` overrides for a dry run, and the resulting version
carries git's `-dirty` suffix so the archives cannot be mistaken for real ones.

### inst packages

`make release` makes the `.tardist` from the zip, on the PC. The script takes the
zip of an older release as well:

```sh
tools/mktardist-irix.py release/opentyrian2000_v1.0.zip     # -> release/…v1.0.tardist
```

The package installs the game and its data into
`/usr/local/share/games/opentyrian2000` and a start script,
`/usr/bin/opentyrian2000`, that keeps settings and saved games in each user's
`~/.config/opentyrian2000`. A newer package upgrades an older one.

### CD images

The zip can be turned into a disc an SGI will mount:

```sh
tools/mkiso-irix.sh release/opentyrian2000_v1.2.zip     # -> release/…v1.2.iso
```

Pure ISO9660 with Rock Ridge and nothing else — the extensions are what give
IRIX the real filenames and the execute bit, and a *hybrid* image is the one
thing known to break here (`iris/HELP.md` records hybrid discs failing to
automount while pure ISO9660 works). `-J` adds a Joliet tree for Windows if you
want it; IRIX ignores it. The archive's single top-level directory is hoisted to
the root of the disc, since the disc is already that container — `-d` keeps it.

Feed the result to the emulator's CD drive with `iris --cdrom4 <file>`, or press
Ctrl+F12 in a running one. The script prints the IRIX mount commands when it
finishes.

## Layout

```
external/
├── SDL/                  submodule -> kulichbulich/SDL (SDL3), branch SDL3-irix
└── SDL_net/              submodule -> kulichbulich/SDL_net (SDL3_net), branch irix
compat/                   IRIX shims, force-included into the game via -include
opentyrian2000-master/    vendored game source; almost untouched, see below
config/                   ready-made opentyrian.cfg variants for perf testing
data/tyrian2000/          freeware Tyrian 2000 data (79 files)
tools/                    benchmark for a real SGI, guest profiling helpers for iris,
                          mktardist-irix.py and mkiso-irix.sh
release/                  templates for the archives, and where the archives land
rse/                      RPM package for SGUG-RSE: spec, launcher, scripts
doc/                      benchmark results, research notes
lib/, build/              generated; both gitignored
```

**Fixes for IRIX never go into the game source.** They are isolated in `compat/`
— missing libc prototypes via a force-included header, and a handful of SDL
calls redirected through wrappers with function-like macros. The edits in
`opentyrian2000-master/src` are the port from SDL2 to SDL3, and `opentyr.c`,
`video.c` and `config.c`, where this port offers just the centred scaling mode and
defaults to the 2x scaler; no macro could reach those.

SDL could not be handled that way — some of its bugs are inside static
functions no macro can reach — so it is a submodule pointing at the fork
[kulichbulich/SDL](https://github.com/kulichbulich/SDL/tree/SDL3-irix), one commit per fix.

## Documentation

Read these before changing anything:

| file | what it is |
| --- | --- |
| [CLAUDE.md](CLAUDE.md) | the operational summary: every build knob, what it costs, how to verify it took effect |
| [PORTING.md](PORTING.md) | the narrative: design rationale, every bug found and its fix |
| [SDL-CHANGES.md](SDL-CHANGES.md) | up to release 1.1: what was changed in SDL2 and why |
| [doc/BENCHMARK.md](doc/BENCHMARK.md) | frame rates on a real O2, the exact configuration, and how to repeat them |
| [rse/README.md](rse/README.md) | the RPM package for SGUG-RSE: building, installing, what was tested |

Three things in there that repeatedly cost time and are worth knowing up front:

- **A build can succeed with your change missing.** Every knob is a `-D`, and
  flags are not files. `build/obj/.build-flags` and a dependency on the
  `Makefile` guard this now, but when a change seems to have no effect, verify
  with `nm`/`objdump` before believing the source.
- **Frame rates depend on a setting in `tyrian.cfg`, not on the machine.**
  `gameSpeed` caps the renderer between 14.0 and 60 fps. `make deploy` does
  not ship that file, so it persists across runs and silently differs between
  measurements. A reading pinned within ~1 fps of a cap is measuring the
  throttle.
- **Changing SDL takes two commits.** The build uses the submodule's working
  tree, so a fix is live locally the moment you save it — while the pointer
  recorded here still names the previous commit. Commit in
  `external/SDL`, then commit the moved pointer in this repository, or a
  fresh clone builds without your fix and says nothing.

## Licensing

OpenTyrian2000 is GPL-2.0; SDL and SDL_net are zlib, and mips-pseudo-simd in SDL is MIT. The Tyrian 2000 data
files in `data/` are distributed as freeware by permission of the original
author. Nothing here redistributes the commercial Tyrian 2.1 data set — and
`make deploy` refuses to stage one.
