# Hardware-zoom spike

Two throwaway IRIX binaries that answer one question: **can the graphics
hardware do the 2x/4x pixel replication that `nn_32` currently does on the
CPU, and is it faster on this machine?**

They have nothing to do with the game and link against none of it, so a broken
Stage 1/1b cannot block them and a crash here cannot affect the build.

Background and the reasoning being tested: [doc/scale_accel.md](../../doc/scale_accel.md)
§4 and §7. **That document is written for an Indy**; if the target is an O2 the
Newport-specific parts of it (§1–3, §5) do not apply and `zoom_gl` is likely the
more relevant of the two programs.

## Build and stage

```sh
make -C tools/spike            # -> build/spike/zoom_{irisgl,gl}
make -C tools/spike deploy     # copies both into build/deploy/
```

Then get them onto the machine however the game gets there, `chmod +x`, and run
from an X session (they open a window — they will not work over a plain serial
console).

## Run

Both take `[zoom] [frames] [mode]`, defaulting to `2 300`.

**Round 2 — the two runs that decide the integration:**

```sh
./zoom_irisgl 2 300 defvis > irisgl-2x-defvis.log 2>&1   # <- the important one
./zoom_irisgl 4 300 rgb    > irisgl-4x-rgb.log    2>&1
```

`defvis` builds the window from the screen's **default** visual — the one SDL
would pick — instead of the one `GLXgetconfig` recommends, and reports whether
`GLXlink` still binds. If it does, the game can bind to SDL's own window and
that is the end of it. If it does not, the integration additionally has to probe
and force `SDL_VIDEO_X11_VISUALID` before `SDL_CreateWindow` runs, which is
noticeably more machinery.

The rest, for completeness:

```sh
./zoom_gl 2 300 > gl-2x.log 2>&1
./zoom_irisgl 2 300 rgb > irisgl-2x-rgb.log 2>&1
```

Every run opens a window, measures, prints, and leaves the picture up for three
seconds. Each program measures **the current CPU path first**, in the same
process, so every log is self-comparing — no need to trust that the machine was
in the same state between runs.

Round 1 measured the CPU-assisted modes unfairly: the palette pass used three
separate byte arrays where the game uses one packed 32-bit table. That is fixed,
so the `palette pass` figures here should be lower than the ones already
reported and are now directly comparable to the baseline's scaler.

## What to send back

The whole log of each. The lines that decide things:

- `direct rendering: YES` / `no` in `zoom_gl` — if it says no, everything after
  it is going through the X server and the numbers mean something else.
- `GLXlink + GLXwinset OK`, or the `*** GLXlink FAILED` message — this is
  doc §7 question 2, open since the document was written. A failure here kills
  the IRIS GL approach as designed.
- The `ms/frame` column for the baseline versus each accelerated path.
- `(palette pass N ms)` — the part the CPU still does. In the `ci` modes it
  should be absent, because the CPU hands over the 8-bit surface untouched.

- `DEFAULT visual is ... SAME/DIFFERENT` in the `defvis` run, and whether
  `GLXlink` succeeded after it.

**And what the window looked like.** Every frame now carries three reference
bars across the top, and the program prints what they should be:

```
  * three bars across the TOP: RED, then GREEN, then BLUE
```

- Bars in a **different order or wrong colours** → the 32-bit channel packing is
  wrong. `lrectwrite`'s packing for `PM_SIZE 32` is not documented anywhere we
  could find; the default here is `0xAABBGGRR` because that is what IRIS GL's own
  `cpack()` takes. Re-run with `ZOOM_PACK=rgb ./zoom_irisgl 2 300 rgb` to try
  `0x00RRGGBB` and say which one looks right.
- Bars at the **bottom** → the image is flipped vertically (`PM_TTOB`).
- **Blurry** rather than sharp blocks → an interpolating filter got involved,
  which is useless for this game.

## What each mode is worth if it wins

At zoom 2 the CPU currently writes 1 MB per frame; at zoom 4, 4 MB.

| mode | CPU writes per frame | why |
| --- | --- | --- |
| baseline | 1 MB @2x, 4 MB @4x | palette lookup *and* replication |
| `rgb` / `rgba` / `tex` | 256 kB, both zooms | hardware replicates; CPU still does the palette |
| `ci` | nothing | hardware does the palette lookup too |

So `ci` is worth roughly 4x at zoom 2 and 16x at zoom 4 — **if** it is not
quietly a software path inside the driver, which is exactly what the timings
will show. A `ci` result no better than `rgba` means it is.

## Two things found while building this, both worth knowing

- **The cross linker segfaults on `libgl.so`.** GNU ld 2.20.1 — the last
  binutils with IRIX support — dies with SIGSEGV linking `-lgl`, reproducibly,
  even for an empty `main()`. `--no-keep-memory`, `--traditional-format`,
  `-z muldefs`, `--hash-style=sysv` and `--no-add-needed` all fail the same way.
  `zoom_irisgl` therefore `dlopen`s IRIS GL instead, which is also the friendlier
  failure mode: a missing function is a named message rather than an `rld`
  abort.
- **`libGLcore.so` has an undefined `gl_INTERPRET_END`** that nothing in this
  sysroot defines — it comes from a hardware-specific driver library that is not
  part of the cross sysroot. `-Wl,--allow-shlib-undefined` lets the link
  proceed and leaves it to `rld` on the target. If `zoom_gl` dies at startup
  with `unresolvable symbol: gl_INTERPRET_END`, that is this, and it means the
  OpenGL route needs a library the machine does not have.
