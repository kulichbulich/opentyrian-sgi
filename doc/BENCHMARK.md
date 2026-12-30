# Benchmark on a real SGI O2

Measured with [tools/bench/](../tools/bench/). Release 1.0 on 24 December 2026,
unless a section says otherwise.

## Results

Frames per second, in a window. Higher is better; the game caps itself at about 60
here.

| scaler | picture | **release 1.0** | hardware zoom off |
| --- | --- | --- | --- |
| 1x | 320×200 | **56.1** | 56.8 |
| 2x (default) | 640×400 | **56.0** | 54.5 |
| 3x | 960×600 | **46.1** | 23.3 |
| 4x | 1280×800 | **36.6** | 17.5 |

"Hardware zoom off" is the same binary with `SGI_NO_GL_ZOOM=1`.

CPU time per frame in milliseconds, the game and the X server together:

| scaler | **release 1.0** | hardware zoom off |
| --- | --- | --- |
| 1x | **13.9** | 14.2 |
| 2x | **13.5** | 17.5 |
| 3x | **14.3** | 34.3 |
| 4x | **14.6** | 45.8 |

With the hardware zoom the CPU does the same work at every size. What still slows
4x down is the graphics hardware: a frame takes 27 ms and the CPU is busy for 15
of them.

Other settings:

| | 1x | 2x | 3x | 4x |
| --- | --- | --- | --- | --- |
| fullscreen | | 56.3 | 46.3 | 36.2 |
| fullscreen with `--modeswitch` | 56.9 | 56.0 | 47.2 | |
| video mode it switched to | 640x480 | 640x480 | 1024x768 | |
| Game Speed Normal (cap 34.8) | | 33.2 | | 33.5 |
| no sound at all (`-s`) | | 61.0 | | 37.6 |

After each `--modeswitch` run the desktop was back in 1280x1024.

**Spread.** Repeats of one variant differed by 1 fps or less, except 2x in a
window (53.9 to 56.1) and 2x without sound (59.0 to 61.1).

**Where the speed comes from.** The graphics hardware does the enlarging, on an
O2 even when its desktop is 8-bit. Without it the game writes palette indices
straight into the window, one byte a pixel, which is what the "hardware zoom off"
column measures.

## Release 1.2

The released binary of 1.1 against 1.2, measured on 30 December 2026 on another O2:
200 MHz MIPS R5000 rev. 2.1, 1 MB secondary cache, 256 MB of memory, CRM graphics,
IRIX 6.5.22m, 1280x1024, 8-bit default desktop. The figures are for comparing with
each other and not with those of the R10000 above and below. 1.2 is built by GCC
16.2.0 (SGI_Toolchain 16.2.0-3) with the flags of 1.1.

Mean of three rounds, the two releases taking turns. CPU time is that of the game and
the X server together:

| | CPU ms per frame | | frames per second |
| --- | --- | --- | --- |
| 2x in a window | 19.00 → 15.81 | −17 % | 49.7 → 53.8 |
| 3x in a window | 24.38 → 20.56 | −16 % | 39.3 → 46.5 |
| 4x in a window | 30.66 → 26.70 | −13 % | 31.2 → 35.7 |
| 2x, hardware zoom off | 19.59 → 15.37 | −22 % | 48.7 → 53.9 |
| 4x, hardware zoom off (two rounds) | 43.43 → 39.34 | −9 % | 17.8 → 19.4 |
| 2x fullscreen | 19.52 → 15.89 | −19 % | 48.8 → 53.7 |
| 2x, sound played by the O2 | 20.43 → 16.69 | −18 % | 45.2 → 51.0 |
| 2x, level with water | 23.34 → 17.48 | −25 % | 41.0 → 52.8 |
| 2x, level with lava | 31.06 → 19.87 | −36 % | 30.9 → 48.1 |
| 2x, level with lava, Game Speed Normal (cap 34.8, two rounds) | 31.41 → 21.55 | −31 % | 30.1 → 32.0 |

The CPU times of a release differ by less than 5 % between the rounds, and the ranges of
the two releases never overlap.

- **Water and lava** are filters over the whole picture, on at the default Detail
  Level, High. The demo's level has none, so these runs play a copy of `demo.1` whose
  level byte (the twelfth) is 16 for lava and 17 for water: the same keys on another
  level.
- **Sound** is SDL's dummy output as in the other tables, except in the row that says
  the O2 played it: this machine has an AV card.
- Hardware zoom off is where SDL draws the picture into the window itself. Its 2x
  zoom for 8-bit windows is new in 1.2 as well.

## Release 1.1

Release 1.1 draws the same way as 1.0 but is built with other compiler flags
(`opt-flags.sh`). Measured on 25 December 2026 on the same O2, this
time with a 1024x768 desktop, so these figures are for comparing with each other
and not with the tables above. All at 3x.

CPU time per frame of the game and the X server, mean of four rounds in a window.
Everything is built by GCC 16.2.0 for MIPS III, and all but release 1.0 with LTO:

| flags | CPU ms per frame | against 1.0 | frames per second |
| --- | --- | --- | --- |
| release 1.0 (`-O2`, no LTO) | 14.00 | | 46.9 |
| `-O2` | 13.62 | −2.6 % | 47.5 |
| `-O3` | 13.66 | −2.4 % | 47.6 |
| `-O2 -funroll-loops` | 13.15 | −6.0 % | 48.9 |
| `-O3 -funroll-loops`, generic tuning | 12.88 | −8.0 % | 49.7 |
| **`-O3 -funroll-loops`, R5000 tuning: release 1.1** | **12.71** | **−9.2 %** | **50.0** |

The flags of 1.1 against release 1.0 in other modes, mean of two rounds:

| | CPU ms per frame | frames per second |
| --- | --- | --- |
| window | 13.93 → 12.84 | 47.1 → 49.7 |
| fullscreen | 13.71 → 12.94 | 47.6 → 49.3 |
| hardware zoom off | 33.95 → 33.69 | 23.5 → 23.7 |

These runs measured the demo's frames 80 to 700, with a start at 80 so that every
build begins at the same line of the counter (`FIRST=80` for `run.sh`).

## SGUG-RSE package

The RPM package in [rse/](../rse/) against the release, on the same machine and
the same day. Both are release 1.0 of the port, but the compiler and the flags
differ:

| | compiler | flags |
| --- | --- | --- |
| release | GCC 16.2.0, cross-compiled | `-O2 -g` |
| package | GCC 9.2.0 of SGUG-RSE, on the O2 | `-O3 -g` |

Median of three alternating rounds, in a window, range in brackets:

| scaler | | release 1.0 | package | difference |
| --- | --- | --- | --- | --- |
| 2x | fps | **55.4** (55.1–55.7) | 52.6 (51.6–52.9) | −5 % |
| 2x | CPU ms per frame | **13.7** (13.6–13.8) | 15.9 (15.7–16.2) | +16 % |
| 4x | fps | **36.7** (36.3–36.8) | 33.3 (33.2–33.4) | −9 % |
| 4x | CPU ms per frame | **14.4** (14.4–14.4) | 17.0 (17.0–17.0) | +18 % |

The ranges do not overlap, so the package really is slower. How much of it is the
compiler and how much the flags was not measured.

The runs are those of `rse/compare.sh`, with the settings and the method below.

## Configuration

| | |
| --- | --- |
| Machine | SGI O2 (IP32), `hinv`: 195 MHz MIPS R10000 rev. 2.7, FPU R10010 |
| Caches | 32 KB instruction, 32 KB data, 1 MB secondary |
| Memory | 256 MB |
| Graphics | CRM, 32 bitplanes, 1280x1024 at 60 Hz |
| Sound | none: this O2 has no AV card, which carries the audio codec |
| System | IRIX 6.5.22m, PROM 4.18 |
| X server | SGI Xsgi, X11R6.6, **8-bit default desktop** (the O2's default, no `-depth` or `-class` in `/var/X11/xdm/Xservers`), 4Dwm |
| Game | release 1.0, built from this repository with GCC 16.2.0 (SGI_Toolchain 16.2.0-2), `-O2`, MIPS III, N32 ABI, default `make` settings |
| Load | nobody at the machine, no logins during the runs, load average about 0, screen saver off |

Game settings, the same in every run unless a table says otherwise:

- **Game Speed is Pentium Hyper**, the fastest, whose cap is 60 fps. At the
  default Normal the cap is 34.8 fps.
- Everything else in `tyrian.cfg` is the game's default. Scaling mode Center.
- **Sound synthesis is on, sound output is not.** `SDL_AUDIODRIVER=dummy` makes
  SDL ask for samples at the usual 11025 Hz and drop them, so the emulated OPL2
  chip costs what it always does. On this machine the real driver would switch
  sound off and the figures would flatter the game.

## Method

- Each run plays the first attract-mode demo (`demo.1`, episode 1, level TYRIAN)
  and measures its frames 100 to 700: always the same pictures, however long they
  take. The exact edges vary, because the game reports every two seconds.
- `tools/bench/otmon` reads the frame count from the game's `--fps` output and the
  CPU times of the game and of the X server from `/proc`.
- The variants take turns, in two or three rounds. The tables give the median, or
  the mean of two.

To repeat it, build the two helpers and put them on the SGI in one directory
with the scripts from `tools/bench/`, the game's binary and its `data/`:

```sh
for p in otkey otmon; do
  $TOOL/bin/mips-sgi-irix6n32-gcc -mabi=n32 -O2 -o $p tools/bench/$p.c -lX11
done
```

There, on the machine's own desktop, with nobody else using it:

```sh
sh run.sh test opentyrian2000.bin 2 window 5 60 SDL_AUDIODRIVER=dummy   # one run
nohup sh matrix.sh opentyrian2000.bin > /dev/null 2>&1 < /dev/null &    # all of them
```

A second binary after the first makes `matrix.sh` measure that one too, for
comparison.
