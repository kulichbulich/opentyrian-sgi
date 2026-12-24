# Benchmark on a real SGI O2

Measured on 24 December 2026 with [tools/bench/](../tools/bench/).

## Results

Frames per second, in a window. Higher is better; the game caps itself at about 60
here.

| scaler | picture | previous 1.0 | **this version** | this version, hardware zoom off |
| --- | --- | --- | --- | --- |
| 1x | 320×200 | 54.7 | **56.1** | 56.8 |
| 2x (default) | 640×400 | 21.4 | **56.0** | 54.5 |
| 3x | 960×600 | 9.9 | **46.1** | 23.3 |
| 4x | 1280×800 | 6.0 | **36.6** | 17.5 |

"Previous 1.0" is the first build published under that number, on 18 December
2026. With the real sound driver it does not run on this machine at all, it
crashes at startup; see [SDL-CHANGES.md](../SDL-CHANGES.md) §A10.

CPU time per frame in milliseconds, the game and the X server together:

| scaler | previous 1.0 | **this version** | hardware zoom off |
| --- | --- | --- | --- |
| 1x | 16.9 | **13.9** | 14.2 |
| 2x | 44.2 | **13.5** | 17.5 |
| 3x | 89.4 | **14.3** | 34.3 |
| 4x | 148.5 | **14.6** | 45.8 |

With the hardware zoom the CPU does the same work at every size. What still slows
4x down is the graphics hardware: a frame takes 27 ms and the CPU is busy for 15
of them.

Other settings, this version:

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

**Three reasons why.** The previous version got a visual with 256 fixed colours
on this desktop, and converted every pixel for it (SDL-CHANGES.md §A11). With
that fixed, the game writes palette indices straight into the window, the
"hardware zoom off" column. And the graphics hardware now does the enlarging on
an O2 even when its desktop is 8-bit, which used to need a 24-bit one.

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
| New version | built from this repository with GCC 16.2.0 (SGI_Toolchain 16.2.0-2), `-O2`, MIPS III, N32 ABI, default `make` settings |
| Previous version | `opentyrian2000.bin` from the first 1.0 archive (commit 2026-12-18), GCC 16.2.0 (SGI_Toolchain 16.2.0-1) |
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
with the scripts from `tools/bench/`, the game's binary or binaries, and its
`data/`:

```sh
for p in otkey otmon; do
  $TOOL/bin/mips-sgi-irix6n32-gcc -mabi=n32 -O2 -o $p tools/bench/$p.c -lX11
done
```

There, on the machine's own desktop, with nobody else using it:

```sh
sh run.sh test opentyrian2000.bin 2 window 5 60 SDL_AUDIODRIVER=dummy   # one run
nohup sh matrix.sh new.bin old.bin > /dev/null 2>&1 < /dev/null &       # all of them
```
