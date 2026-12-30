# RPM package for SGUG-RSE

Everything needed to build the game as an RPM for
[SGUG-RSE](https://github.com/sgidevnet/sgug-rse) 0.0.7beta (IRIX 6.5, N32,
MIPS III). Built and tested on an O2 on 24 December 2026, from release 1.0 of
the port. The package has not been published.

| file | what it is |
| --- | --- |
| `opentyrian2000.spec` | the spec file |
| `opentyrian2000.sh` | launcher, installed as `/usr/sgug/bin/opentyrian2000` |
| `README.SGUG` | readme for the package's users |
| `fetch-sources.sh`, `sources.sha256` | downloads the two source archives and checks them |
| `check-on-pc.sh` | compiles the same sources on the PC in half a minute |
| `build-on-sgi.sh` | builds the package on the SGI |
| `compare.sh` | speed of the installed package against another binary |

The archives and the built packages are not kept in git.

The spec builds a tag that uses SDL2 (1.1 and before). It has not been adapted to
SDL3 yet, which needs CMake instead of `configure` and a second source archive.

## Building

```sh
rse/fetch-sources.sh                                             # on the PC
rse/check-on-pc.sh <GCC 9.2 tool prefix> <IRIX sysroot>/usr      # optional
```

Copy `rse/` to the SGI. Install the tools as root, in the SGUG environment, and
build as an ordinary user:

```sh
tdnf install rpm-build make gcc
sh build-on-sgi.sh                # packages end up in /usr/tmp/ot-rpm/RPMS and SRPMS
```

The build takes about two hours on a 195 MHz R10000: a quarter of an hour for
SDL2's `configure`, an hour for SDL2 and three quarters for the game. About 25
minutes of that are one file, `video_scale_hqNx.c`. The build has not hung.

## Installing

As root, in the SGUG environment:

```sh
rpm -ivh opentyrian2000-1.0-1.sgug.mips.rpm
rpm -e opentyrian2000             # leaves only the users' settings behind
```

Then `/usr/sgug/bin/opentyrian2000`, from any shell. Settings and saved games are
in `~/.config/opentyrian2000`.

## Why it is built this way

- **SDL2 and SDL_net are linked statically.** The game needs the changes in
  kulichbulich/sdl2-irix, and SGUG's own SDL2 packages do not have them. The package neither
  uses nor replaces those.
- **IRIX's own X11, not SGUG's.** SGUG's compiler searches `/usr/sgug` first and
  its environment sets `LD_LIBRARYN32_PATH`, so the game could end up with SGUG's
  libXext and lose the hardware zoom. The spec puts IRIX's headers and libraries
  first and the launcher sets the library path.
- **`libdmedia.so` is filtered from the requirements.** It is part of IRIX, but
  SGUG's list of IRIX libraries (`initial-sgug`) does not have it, and `rpm`
  would refuse to install the package.
- **SGUG's compiler and flags**, GCC 9.2.0 with `-O3 -g`, as for every SGUG
  package. That costs some speed against the release, see
  [doc/BENCHMARK.md](../doc/BENCHMARK.md#sgug-rse-package).

For a new version change `Version`, `sdl2_commit`, `sdl2_short` and `port_date`
in the spec, and `sources.sha256`.

## Tested

On the O2, as user `guest`, with SGUG's library path set:

- installing, `rpm -V`, removing and installing again; nothing stays in `/usr/sgug`
- the hardware zoom is active, all five demos play, also with `--xmas`
- settings are saved on exit

Not tested: sound (this O2 has no audio hardware), a real keyboard, mouse or
joystick (the keys were synthetic), and machines other than the O2.
