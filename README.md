# opentyrian-sgi

[OpenTyrian2000](https://github.com/KScl/opentyrian2000) — an open-source
recreation of the DOS shooter Tyrian 2000 — cross-compiled for **SGI Indy /
IRIX 6.5, MIPS N32 ABI**, big-endian.

![OpenTyrian2000 running in the iris Indy emulator, with the startup log
showing the 8-bit indexed display path](doc/images/emulator-screen.png)

![The same build on a real SGI O2 — the hardware every performance
number in this repository was measured on](doc/images/o2-hardware.jpg)


The deployment target is a **real Indy**. The `iris` emulator is a test
platform, not the goal, and its frame rates are not predictive of hardware in
either direction. The most visible consequence: the 8-bit indexed display path,
exotic on a modern 24-bit desktop, is the *native* one on the machine this is
actually for.

Everything needed to build lives in this repository. Nothing is read from a
sibling directory at build time except the cross toolchain itself.

---

## Requirements

| what | where | notes |
| --- | --- | --- |
| `mips-sgi-irix6n32-*` toolchain | `$SGI_ROOT/SGI_GCC/irix-gcc/irix-gcc65n32-cross` | not in this repo; override with `TOOL=` |
| GNU make, autotools-capable shell | host | the build runs entirely on Linux |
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
git clone --recurse-submodules <this repo>
```

If you already cloned without `--recurse-submodules`:

```sh
git submodule update --init external/sdl2-irix
```

## Building

Three stages, all producing MIPS/IRIX artifacts:

```sh
./build-sdl2.sh        # Stage 1  -> lib/lib/libSDL2.a
./build-sdl2_net.sh    # Stage 1b -> lib/lib/libSDL2_net.a
make                   # Stage 2  -> opentyrian2000.bin
```

**`build-sdl2.sh` wipes all of `lib/`, so Stage 1b must run after it, never
before.** `make` then fails its `check-sdl2` test if you get the order wrong.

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

A clean build is expected to produce **zero warnings**. `make clean` removes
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
git tag -a 0.2 -m "release 0.2"
make release
```

Produces two archives in `release/`, named after the tag:

```
release/opentyrian2000_v0.2.zip          binary, config, data, INSTALL.txt, COPYING
release/opentyrian2000_v0.2-nodata.zip   the same without the 11 MB of game data
```

Each unpacks into a single directory of its own name, and carries a generated
`INSTALL.txt`. The executable inside stays `opentyrian2000.bin`, which is what
every instruction in this project refers to.

The version is taken from the tag and compiled in, so a running binary says what
it is:

```
sgi: opentyrian-sgi 0.2 (release), commit 2026-08-25
sgi: SDL2 2.0.14, submodule 1f1ae65
```

`release` refuses to run on an untagged commit, a dirty tree, or a submodule that
does not match the recorded pointer — a release nobody can rebuild is worse than
no release. `ALLOW_DIRTY=1` overrides for a dry run, and the resulting version
carries git's `-dirty` suffix so the archive cannot be mistaken for a real one.

### CD images

Either archive can be turned into a disc an SGI will mount:

```sh
tools/mkiso-irix.sh release/opentyrian2000_v0.2.zip     # -> release/…v0.2.iso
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
├── sdl2-irix/            submodule -> our fork of the IRIX SDL2 port
└── sdl2_net/             vendored, frozen (see its PROVENANCE.md)
compat/                   IRIX shims, force-included into the game via -include
opentyrian2000-master/    vendored game source; NEVER patched
config/                   ready-made opentyrian.cfg variants for perf testing
data/tyrian2000/          freeware Tyrian 2000 data (79 files)
tools/                    guest profiling helpers for iris, and mkiso-irix.sh
release/                  INSTALL.txt template, and where the archives land
doc/                      research notes
lib/, build/              generated; both gitignored
```

**The game source is never patched.** Every IRIX-specific change is isolated
into `compat/` — missing libc prototypes via a force-included header, and a
handful of SDL calls redirected through wrappers with function-like macros.
That is why `opentyrian2000-master/src` can stay byte-identical to upstream.

SDL2 could not be handled that way — some of its bugs are inside static
functions no macro can reach — so it is a submodule pointing at our fork, one
commit per fix.

## Documentation

Read these before changing anything:

| file | what it is |
| --- | --- |
| [CLAUDE.md](CLAUDE.md) | the operational summary: every build knob, what it costs, how to verify it took effect |
| [PORTING.md](PORTING.md) | the narrative: design rationale, every bug found and its fix |
| [SDL-CHANGES.md](SDL-CHANGES.md) | what was changed in SDL2 and why, including which fixes form one chain |

Three things in there that repeatedly cost time and are worth knowing up front:

- **A build can succeed with your change missing.** Every knob is a `-D`, and
  flags are not files. `build/obj/.build-flags` and a dependency on the
  `Makefile` guard this now, but when a change seems to have no effect, verify
  with `nm`/`objdump` before believing the source.
- **Frame rates depend on a setting in `tyrian.cfg`, not on the machine.**
  `gameSpeed` caps the renderer between 14.0 and 48.6 fps. `make deploy` does
  not ship that file, so it persists across runs and silently differs between
  measurements. A reading pinned within ~1 fps of a cap is measuring the
  throttle.
- **Changing SDL2 takes two commits.** The build uses the submodule's working
  tree, so a fix is live locally the moment you save it — while the pointer
  recorded here still names the previous commit. Commit in
  `external/sdl2-irix`, then commit the moved pointer in this repository, or a
  fresh clone builds without your fix and says nothing.

## Licensing

OpenTyrian2000 is GPL-2.0; SDL2 and SDL_net are zlib. The Tyrian 2000 data
files in `data/` are distributed as freeware by permission of the original
author. Nothing here redistributes the commercial Tyrian 2.1 data set — and
`make deploy` refuses to stage one.
