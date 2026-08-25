# Scaled output on real Indy hardware: what the Newport ASICs actually offer

Working notes from an audit of the Newport datasheets, prompted by the question
"is there a blitter or a hardware zoom that would give us cheap 2x/4x?".

**Short answer.** No — not in REX3, not on the scanout path. But there *is* a
software-reachable integer zoom that upstream's SDL path is leaving on the table:
IRIS GL's `rectzoom` + `lrectwrite` with `pixmode(PM_SIZE, 8)`, which takes a
packed 8-bit colour-index image and replicates it 2x/4x without the CPU ever
materialising the magnified pixels in main memory.

> **STATUS, added after this note led somewhere.** §4's conclusion was right and
> `rectzoom` is now implemented — `compat/sgi_glzoom.c`, measured on an O2 at
> 22.9 → 9.1 ms/frame (2x) and 106.0 → 20.4 ms/frame (4x). See CLAUDE.md
> "Hardware zoom" for the shipped design.
>
> **But read the rest of this file as an Indy document, because that is what it
> is.** §1–3 and §5 rest on the Newport ASICs — REX3, VC2, XMAP9, `TOPSCAN`,
> `FASTCLEAR`, the 32 hardware palettes — and an O2 has none of them; it has CRM
> graphics and a unified memory architecture where the framebuffer *is* main
> memory. §4's traffic table ends "the magnified pixel count still crosses GIO
> into REX3", which on an O2 is not a thing that happens.
>
> Three of §7's open questions are now answered, all on an O2 and all by
> `tools/spike/`:
>
> - **Q2 (does `GLXlink` work against a foreign window):** yes — but *only* on
>   `GLXgetconfig`'s own visual. It refused the screen's default visual of the
>   same depth and class. That single result decided the shape of the
>   integration.
> - **Q3 (measured rate):** 4.66 ms of hardware time at 2x, 16.0 ms at 4x.
> - The colour-index route of §4's sketch is **not** what shipped: it needs a
>   depth-12 visual SDL cannot name, so the port converts the palette on the CPU
>   at 320×200 (~4.4 ms, flat across zoom levels) and lets the hardware do only
>   the replication.
>
> Where this note is still worth reading: §1 (REX3 genuinely cannot scale), §4's
> API details and gotchas — `dither(DT_OFF)` is as mandatory as it says — and §6,
> which lists what was rejected and why.

This file is a research note, not a design doc, and predates the hardware it now
partly describes.

---

## 0. Reproducing the citations

Every `file:line` below refers to `pdftotext -layout` output from the datasheets
linked at <https://erikarn.github.io/sgi/indy/notes> (that page is only an index;
the content is in the PDFs). To regenerate:

```sh
mkdir -p /tmp/indy-ds && cd /tmp/indy-ds
for f in sgi_indy_rex3 sgi_indy_rb2 sgi_indy_ro1 sgi_indy_vc2 sgi_indy_xmap9; do
  curl -sfLO "https://erikarn.github.io/sgi/indy/datasheets/$f.pdf"
  pdftotext -layout "$f.pdf" "$f.txt"
done
```

Man pages are IRIX 5.3 from techpubs.jurassic.nl (needs a browser UA; `WebFetch`
gets a 403, plain `curl -A 'Mozilla/5.0 …'` works).

---

## 1. REX3 has a blitter. It cannot scale.

`SCR2SCR` is a genuine VRAM→VRAM block copy (rex3.txt:1266, §3.5.6 at
rex3.txt:1874-1885) with a signed destination offset in `XYMOVE`, right-to-left
spans in BLOCK mode, and logic ops. What it has no field for, anywhere, is a
destination stride.

Evidence that this is exhaustive rather than "I didn't find it":

- The strings `stretch`, `zoom`, `magnif`, `expand` appear **zero** times in the
  7706-line REX3 spec.
- `replicat` appears 4×, none of them positional: fastclear *column mask*
  replication (rex3.txt:1488), double-buffer *write mask* replication
  (rex3.txt:3344), and the host replicating a colour value into `HOSTRW`/`COLORI`
  *fields* (rex3.txt:7597, 7600).
- `scale` appears only in the dither section (rex3.txt:3446-3488, "Scale P[7:0] by
  128/255") — intensity, not geometry.
- Every register with increment/slope/step semantics was checked against Table 7
  (rex3.txt:1128-1220). `BRESD`/`BRESOCTINC1`/`BRESRNDINC2` are Bresenham error
  terms; `SLOPERED`/`SLOPEGRN`/`SLOPEBLUE`/`SLOPEALPHA` are the Gouraud shading
  DDA; `XYMOVE` is a single offset, not a per-pixel increment; `STEPZ` is a Z-test
  enable. The X and Y iterators are fixed-step — rex3.txt:1625-1628 lists
  `+/-1, +2, +/-4, +32` as *parallelism* factors (addresses emitted per clock),
  not programmable strides.
- `YSTRIDE` (DRAWMODE0 bit 23, rex3.txt:1257) is the near-miss: "Enables Y axis
  increment/decrement by 2", added in Rev 1 for the video option
  (rex3.txt:7684). It *skips* rows for field-interleaved video. It does not
  duplicate them.

`dblsrc` is double-**buffer** read-source select, confirmed four ways:
rex3.txt:1309 (register table), 3346-3349 (§3.7 prose), 5975 (pin list
`DM1_DBLSRC`), 6257 (`DBLSRC — Read source buffer for double buffer mode`).

### The one real replication mechanism, and why it's useless here

`LSREPEAT` (rex3.txt:1402) genuinely replicates each source element 1–255×
horizontally. But rex3.txt:3385-3388 is explicit: the source elements are **1-bit
stipple bits**, producing a two-colour image, and *"The LSREPEAT function is for
linedraw only, and must be set to '1' by host otherwise."* Linedraw runs at
1 px/clk (rex3.txt:1629) — the slowest path in the chip.

Same verdict for the 32-bit `ZPATTERN`/`LSPATTERN` bit expansion (rex3.txt:1819-1821,
3378-3407): one host word → 32 screen pixels, but two colours. Decomposing an
8-bit image into 8 bitplane passes costs `8 × N/4` clocks against packed CI's
`N/2`. **4× slower.** Rejected.

### The designers agree

rex3.txt:7655-7657, on X11 tiling:

> unfortunately REX3 does not provide support for arbitrary tiling, other than the
> primitive approach of host sending packed pixels and GO for each HOSTRW write.
> […] (an easy thing to add "next time").

---

## 2. Throughput: the numbers that decide everything

Table 1, rex3.txt:265-274:

| operation | rate |
| --- | --- |
| Fastclear | 400 M pixels/sec |
| Flat-filled spans | 100 M pixels/sec |
| Shaded spans | 50 M pixels/sec |
| **DMA / host blit** | **50 M pixels/sec** |
| **Screen to Screen copy** | **40 M pixels/sec** |
| Depthcued/constant-colour linedraw | 20 M pixels/sec |
| Random points | 6 M points/sec |

Two consequences:

**SCR2SCR loses to the host path on throughput alone** (40 vs 50 Mpix/s), before
you reach the fact that horizontal expansion would need one blit per column, or
that overlap-destructive copies are explicitly the host's problem and undefined
(rex3.txt:1878-1879) across four independently-clocked banks with separate
read/write FIFOs.

**Frame budgets at 8bpp**, against the game's 28.75 ms tick:

| output | pixels | transfer time @ 50 Mpix/s | ceiling |
| --- | --- | --- | --- |
| 320×200 | 64 000 | 1.28 ms | — |
| **640×400** | 256 000 | **5.12 ms** | ~195 fps |
| **1280×800** | 1 024 000 | **20.5 ms** | ~48.8 fps |

So on real hardware **2x is comfortable and 4x is at the edge** — 20.5 ms of a
28.75 ms tick spent purely moving pixels, before any game logic. This is the
single most important number in these notes, and it is independent of which API
we use, because it is the REX3 write rate.

### Per-clock detail (why packing ≠ free speed)

rex3.txt:1630-1631: *"host/DMA reads, one to four/clk, and writes, one or two/clk,
depending on packed number of values per bus transfer"*. Iterators run at 33 MHz
(rex3.txt:244-245). So packing 8 CI pixels into a 64-bit word saves **bus** cycles,
not **pipe** cycles — 2 px/clk × 33 MHz ≈ 66 Mpix/s theoretical, 50 Mpix/s in
Table 1. "8 pixels per clock" would be a myth.

---

## 3. There is no scanout-side zoom either

### The "RO1 scale" claim is wrong (this was in our CLAUDE.md)

erikarn's index page describes RO1 as handling *"pixel overlay and scale/rotating
data between the VRAM ICs and the XMAP3"*. That is his paraphrase, and it is
wrong twice over: the word **`scale` does not occur in the RO1 datasheet at all**,
and the part is XMAP9, not XMAP3 (xmap9.txt:26).

RO1's own statement of what it does, ro1.txt:15-19:

> It then performs **two main functions** on the data before it sends it out to the
> XMAPs. The first one is to extract the overlay and the normal color for each
> pixel and combine them into a single stream. The second function is to rotate
> every 8 pixels by an amount that is decided by the scanline number for the
> pixels. **This is to compensate for the scanline staggering technique that is
> used by REX3 to draw into the frame buffer.**

Table 1 (ro1.txt:133-142) is a 4-entry barrel rotate — `A0 B0 C0 D0` → `B0 C0 D0
A0` → … — **bijective**. Four pixels in, the same four out, reordered. It undoes
REX3's `Y MOD 4` bank rotation (rex3.txt:6131-6143), driven by the pin
rex3.txt:583 `RO_Y_DISP[1:0] — Scanline (modulo-4) for staggering the frame buffer`.

RO1 has no host interface at all (pinout ro1.txt:52-86, 269-308: clocks, two
enables from VC2, `SCANLINE[1:0]`, data). It is ~10K gates (ro1.txt:13). There is
no room for a scaler and no trace of one.

The only two `Scale` hits in the whole five-document corpus are in XMAP9's video
*dither* block diagram — `CMAP_Data[23:0] (Scales Each Color by 15/16ths)`
(xmap9.txt:1374, 1390) — headroom for adding a dither offset without overflow
(xmap9.txt:1220). Intensity, not geometry.

### Vertical replication via the VC2 line table: expressible, but dead

Tempting, because VC2's frame table really does have a repeat count
(vc2.txt:829-834) and the VRAM transfer request really is just a programmable
timing channel (vc2.txt:924: *"TX_REQ_REX_N … To skip a line in the frame (for
interlaced modes) 2 transfer requests are executed"*), with REX3 incrementing its
line counter on each pulse (rex3.txt:6926-6928, 7151-7155). Zero pulses would
hold the counter.

It fails on VRAM geometry. rex3.txt:6033-6034: 2 Mbit VRAMs are a 512×512×8 array,
*"there are two scan lines in each row of the Vram"* — and the address formula
(rex3.txt:6092-6100) puts **Y2** as the top column-address bit. So the two
scanlines sharing a VRAM row are **Y and Y+4**, laid out at columns 0-239 and
256-495 (Table 28, rex3.txt:6144-6168). Consecutive display lines live in
*different rows*. Suppressing a transfer leaves the SAM tap at column 240,
shifting into off-screen slack and then into scanline Y+4 — garbage, then the
wrong line. There is no tap value from which shifting 240 more times returns the
same 240 columns.

Also worth recording, since it looks like a counter-argument: the revision note at
vc2.txt:2308 that *"The line repeat count from in the DID frame table has been
eliminated"* is about the **DID** table, not the video timing table. The VT
line-sequence repeat count survives and has a live register (`0x0A VT Lines in
Run`, vc2.txt:422). It just repeats *timing*, not content.

### Horizontal replication: nothing anywhere

VC2 *receives* the pixel clock (both `PCLK_DIV2` pins are inputs, vc2.txt:253-256;
rate is set in the RAMDAC, vc2.txt:711) and has **2-pixel timing granularity**
throughout (vc2.txt:43-44, 2313-2314). RO1's rates are hard-wired fractions of the
dot clock — 1/5 in, 1/8 out (ro1.txt:156-159, 310-311). No divider, no repeat
count, no "pixel lasts N clocks" field.

---

## 4. The actual lever: IRIS GL `rectzoom`

Not in the datasheets — in the sysroot and the man pages.

### It is present and it is integer-only on Indy, which is exactly what we want

`libgl.so` in the cross sysroot exports `rectzoom`, `lrectwrite`, `rectwrite`,
`pixmode`, and — critically — `GLXlink` / `GLXwinset`, the mixed-model entry
points that bind IRIS GL to an existing X11 window. Prototypes in
`include/gl/gl.h:1183, 1185, 1221, 1288, 1360, 1361`. `libGLcore.so` separately has
`glPixelZoom` / `glDrawPixels` if the OpenGL route is ever preferred.

`rectzoom(3G)` NOTES:

> IRIS-4D G, GT, and GTX models, the Personal Iris, Iris Entry, **Indy**, XL, XS,
> XS24, XZ, Elan, and Extreme systems do not support fractional zoom.

and DESCRIPTION:

> These systems round each floating point zoom factor to the nearest integer
> value. Systems that do support fractional zoom replicate source image pixels
> when the zoom factor is greater than 1.0 […]

So on Indy, zoom *is* integer pixel replication and nothing else — precisely the
2x/4x case, with no interpolation to worry about (which also means it composes
with the indexed colour space, unlike Scale2x/hqNx). Indy is **not** in the
separate list of machines capped at zoom factors ≤ 255.

The `rectzoom` DESCRIPTION spells out the semantics with a worked example:
`rectzoom(2.0, 3.0)` turns a 2×2 source into a 4×6 destination by replication.

### The source array stays unmagnified

This is the whole point, from `lrectwrite(3G)`:

> The number of pixels in parray is always (x2-x1+1) \* (y2-y1+1). If the zoom
> factors set by rectzoom are both 1.0, the screen region x1 through x2, y1
> through y2, are filled. **Other zoom factors result in filling past x2 and/or
> past y2** (x1,y1 is always the lower-left corner of the filled region).

We hand it 320×200 and it fills 640×400.

And from the same page, on pixel size:

> Based on the current pixmode, lrectwrite can draw pixels of 1, 2, 4, 8, 12, 16,
> 24, or 32 bits each. Use it to write packed RGB or RGBA values, **color index
> values**, or z values.

`pixmode(3G)` confirms `PM_SIZE` accepts 8 ("Number of bits per pixel. Used for
packing during reads and writes"), that Indy supports it (the restriction to
`PM_SIZE` ∈ {8,16,32} is Personal Iris only; the 4-multiple-width bug is also
Personal Iris only), and gives the pipeline order:

> write unpack→shift→expand→add24→**zoom**→fbpack

### Sketch

```c
#include <gl/gl.h>

/* once, after the X window exists */
GLXconfig *cfg = GLXgetconfig(dpy, screen, want);
GLXlink(dpy, cfg);

/* per frame */
GLXwinset(dpy, win);
pixmode(PM_SIZE,   8);        /* packed 8-bit colour index                    */
pixmode(PM_STRIDE, pitch/4);  /* 32-bit CPU words per source scanline         */
pixmode(PM_TTOB,   1);        /* top-to-bottom: matches our surface order     */
dither(DT_OFF);               /* MANDATORY — see gotcha below                 */
rectzoom(2.0, 2.0);
lrectwrite(0, 0, 319, 199, (unsigned long *)surface->pixels);
```

### What it buys, honestly stated

REX3 cannot zoom (§1), so the expansion must happen in libgl's pixel pipeline,
which means **the magnified pixel count still crosses GIO into REX3**. The
REX3-side cost is unchanged at 5.12 ms for 640×400. What changes is main memory:

| path | main-memory traffic per frame @ 2x |
| --- | --- |
| current: CPU scaler → SHM → `XShmPutImage` → server → REX3 | 64 kB read + 256 kB write + 256 kB read ≈ **576 kB** |
| `pixmode`+`rectzoom`+`lrectwrite` | 64 kB read ≈ **64 kB** |

At 4x the gap is ~2 MB against ~64 kB. Plus: no X protocol round-trip per frame,
no server-side intermediate, and SGI's own hand-tuned MIPS code for exactly this
operation. On an Indy sustaining roughly 100–150 MB/s that is the difference
between ~20 MB/s of scaler traffic and ~2 MB/s.

### Gotchas found while reading, all real

1. **Dithering is on by default and Indy dithers `lrectwrite` output.**
   `lrectwrite(3G)` NOTES: *"On IRIS Indigo, Indy, and XL graphics the pixels
   written by rectwrite and lrectwrite will be dithered if dithering is enabled.
   To write undithered pixels the dither command must be used to turn dithering
   off."* In colour-index mode this would corrupt indices outright. `dither(DT_OFF)`
   is not optional.
2. **`rectzoom` is immediate-mode only** — cannot be captured in a display list.
3. **`rectwrite` (no `l`) takes 16-bit `Colorindex[]`** and ignores `pixmode`
   entirely. We want `lrectwrite`, whose `unsigned long *` is just the buffer
   pointer; `PM_SIZE` decides the real pixel width.
4. **Y is bottom-up** in IRIS GL screen coordinates; `PM_TTOB` handles the source
   image, `y1` is the *lower-left* corner of the filled region.
5. **Align destination X to a multiple of 8.** rex3.txt:3887 names *"a double-word
   of packed 8b or 4b data, unaligned in VRAM"* as the worst case for memory
   cycles, because the framebuffer is an 8-way interleave (rex3.txt:170-173,
   6038-6044).

---

## 5. Other levers the datasheets do offer

Ordered by payoff for this game.

### 5a. 32 hardware palettes — attacks the fade cost directly

Newport's CMAP is **8K entries = 32 × 256** (xmap9.txt:892-896, 1001-1002), and in
8-bit CI mode the top 5 address bits come from `MSB_CMAP[4:0]` in the XMAP9 mode
register, per DID:

> in 8-bit CI mode, the 5 most significant bits come from the mode register
> (MSB_CMAP[4:0]) and the other 8 bits come from the pixel data. One can think of
> the mode register bits as a location for a 256 entry color map.

Writes are applied during blanking (xmap9.txt:623-624). So a fade could preload N
palette banks once and then switch with **one DCB register write per frame**
instead of `XStoreColors` over 256 entries — which CLAUDE.md currently records as
an inherent cost of the 8-bit path. Caveats: the mode FIFO is only 3–4 deep
(xmap9.txt:581-592) and there is a 10-cycle write→RAM latency (xmap9.txt:715-718).

Reachability from X11 is unverified — this is an XMAP9 register, so it likely
needs the server's colormap code or a private path.

### 5b. `TOPSCAN` — free vertical pan

rex3.txt:1213: `0x1320 TOPSCAN — Y address for top of screen scan line,
(0,1023=top,bottom of framebuffer)`. One 10-bit write scrolls the entire display
with zero pixel traffic. Vertical only.

### 5c. Lower video resolution — a crop, not a zoom, but still useful

VC2 has no fixed mode list; it is a table interpreter (vc2.txt:39-41) with
programmable channel functions and polarities (vc2.txt:961-962). Dot clock ranges
12.27 MHz (NTSC) to 140 MHz (vc2.txt:1284-1288; ro1.txt:150-151), scanline ≤ 2046
pixels (vc2.txt:656-658), 2-pixel granularity, 16-deep VTG FIFO.

The sysroot has `libXsgivc.so` and `XSGIvcLoadVideoFormatByName()` — the
programmatic form of `/usr/gfx/setmon -x` — so a game could switch modes itself.

**But a lower mode crops the 1280×1024 framebuffer, it does not magnify it**
(inference from the timing model, not a quoted claim): horizontal extent is how
long `SER_EN`/`DSPLY_EN` stay asserted, vertical is `TOPSCAN` + transfer count. A
640×400 window at a 640×480 video format is nearly fullscreen and still one
framebuffer pixel per screen pixel — the CRT just draws bigger dots. Worth it for
*appearance*, not for pixel count.

Minor side benefit: fewer scanlines/sec means fewer VRAM transfer cycles stolen
from REX3.

### 5d. `FASTCLEAR` for borders

400 Mpix/s (rex3.txt:268), 32 px/clk (rex3.txt:1631), via a VRAM block write
(rex3.txt:6334-6345). Flat fill of one `COLORVRAM` value only — no per-pixel
operations at all (rex3.txt:1852-1866). Cannot be abused to write an image; the
`FB_TYPE` column mask (rex3.txt:1487-1489) selects *which* columns get the value,
not different values. Useful for letterboxing around a scaled rect.

Note it is mutually exclusive with CID checking (rex3.txt:7588), which is how X11
confines drawing to a window — so this may not be reachable through the server.

### 5e. Double buffering needs 24 planes

Table 23 (rex3.txt:3663-3693): the only 8-plane CI double-buffered format is
**`CI-DB 4+4`** — two 4-bit buffers, i.e. 16 colours. There is no 8+8. A 24-plane
Indy gets `CI-DB 12+12`, which holds our indices comfortably. So **check whether
the target Indy is 8-plane or 24-plane** before assuming a hardware page flip is
available.

---

## 6. Rejected, with reasons (so these are not re-investigated)

| idea | why not |
| --- | --- |
| REX3 scaled blit | No stretch field exists; exhaustive register audit in §1 |
| `dblsrc` as pixel doubling | Double-*buffer* select, confirmed 4× |
| SCR2SCR self-overlapping "smear" to expand in place | Overlap-destructive behaviour explicitly undefined (rex3.txt:1878); 4 banks with separate FIFOs make depth non-deterministic; and 40 < 50 Mpix/s anyway |
| RO1 scanout zoom | No `scale` in the datasheet; the rotate is a bijective de-stagger |
| VC2 line-repeat for vertical 2x | Repeats timing, not content; VRAM row holds Y and Y+4 |
| `FASTCLEAR`/`WRMASK` to write many different pixels at once | One `COLORVRAM` for all 32; `WRMASK` is per-plane and uniform across pixels |
| `ZPATTERN` bitplane decomposition | 8 passes → 4× slower than packed CI |
| `LSREPEAT` | Stipple bits only, linedraw only, 1 px/clk |
| Xv (XVideo) scaled `XvPutImage` | Headers are in the sysroot but **`libXv.so` is not**; on Indy the Xv adaptor is a Vino video *input* path. Verify with `xvinfo` on hardware before spending time |
| XIE scaled photoflo | Headers present, but XIE on Indy is software in the server |

One idea was **not** rejected, only parked: REX3 stride-block DMA with a
**negative stride** would re-send the same main-memory row for consecutive
framebuffer rows — free vertical 2x. rex3.txt:3751-3771 documents the address
recurrence and explicitly allows stride 0. REX3 is indifferent (it is a GIO64
*slave*, rex3.txt:4023 — the DMA master is the write buffer/MC). Whether the MC's
stride register is signed is **not specified** in any of these documents, and it is
kernel-mediated (*"A single kernel call initiates the stride block DMA"*), so it
is not reachable from userland regardless. Recorded for completeness only.

---

## 7. Open questions for real hardware

1. Is the target Indy 8-plane or 24-plane? Decides `CI-DB 4+4` vs `12+12` (§5e).
2. Does `GLXlink` against an SDL-created X window actually work, and does IRIS GL
   get the direct-rendering path (vs. falling back through the server)? The whole
   main-memory saving in §4 depends on this.
3. Measured `lrectwrite` + `rectzoom(2,2)` rate vs. the predicted 5.12 ms.
4. `xvinfo` — is there any Xv image port at all?
5. Is `MSB_CMAP` bank switching (§5a) reachable without patching the X server?

The emulator can answer 2 and 3 approximately: `iris` implements the full REX3
host-blit path (`HOSTRW0/1/64`, `RWPACKED`, `RWDOUBLE`, `hostdepth` incl. 8bpp,
`COLORHOST`, `SCR2SCR`) plus the MC's VDMA worker that feeds `HOSTRW`. But per
CLAUDE.md's standing warning, **emulator timings are not predictive of the Indy in
either direction** — use it for correctness, not for accept/reject.

---

## 8. Sources

- Newport datasheets index: <https://erikarn.github.io/sgi/indy/notes>
  (REX3, RB2, RO1, VC2, XMAP9, and the MS622424 CMAP part)
- `rectzoom(3G)`: <https://techpubs.jurassic.nl/manpages_0530/cat3/pas/rectzoom.html>
- `lrectwrite(3G)`: <https://techpubs.jurassic.nl/manpages_0530/cat3/pas/lrectwrite.html>
- `pixmode(3G)`: <https://techpubs.jurassic.nl/manpages_0530/cat3/pas/pixmode.html>
- `rectcopy(3G)`: <https://techpubs.jurassic.nl/manpages_0530/cat3/pas/rectcopy.html>
