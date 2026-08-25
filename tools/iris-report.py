#!/usr/bin/env python3
"""Turn iris `dt file` traceback dumps into a PC profile of the guest.

Each dump line looks like

    0x0000000010016480 <main+0x0>: 0x27bdffd0 addiu sp,sp,-48

so the profile is a histogram of the first field. Addresses are attributed via
the game binary's symbol table (nm), which covers the statically linked SDL2 as
well -- SDL is inside the game's .text here, and its objects carry no DWARF, so
symbols beat addr2line for it. Anything outside the binary's text is bucketed by
address range: kseg0/kseg1 is the IRIX kernel, everything else is a shared
library (libX11, libc, ...) or another process, most likely the X server.

usage: iris-report.py <opentyrian2000.bin> <dumpdir> [top-n]
"""
import bisect
import collections
import os
import re
import subprocess
import sys

# Default to the cross toolchain in its usual place relative to this project:
# tools/ -> project root -> Game/ -> SGI_ROOT. Override with NM=... or
# SGI_ROOT=... if the toolchain lives elsewhere.
_PROJECT_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
_SGI_ROOT = os.environ.get(
    "SGI_ROOT", os.path.abspath(os.path.join(_PROJECT_ROOT, "..", ".."))
)
_TOOL = os.environ.get(
    "TOOL", os.path.join(_SGI_ROOT, "SGI_GCC", "irix-gcc", "irix-gcc65n32-cross")
)

NM = os.environ.get("NM", os.path.join(_TOOL, "bin", "mips-sgi-irix6n32-nm"))
READELF = NM.replace("-nm", "-readelf")

PC_RE = re.compile(r"^0x([0-9a-f]{16}):?", re.I)


# "  [ 9] .text  PROGBITS  10016480 016480 175f20 00  AX  0 0 16" -- note the
# section index is "[ 9]", i.e. two whitespace-separated tokens, so match rather
# than split.
SECTION_RE = re.compile(
    r"^\s*\[\s*\d+\]\s+(\S+)\s+\S+\s+([0-9a-f]+)\s+([0-9a-f]+)\s+([0-9a-f]+)", re.I
)


def text_range(binary):
    """(start, end) covering .init/.text/.fini from readelf section headers."""
    out = subprocess.run([READELF, "-SW", binary], capture_output=True, text=True).stdout
    lo, hi = None, None
    for line in out.splitlines():
        m = SECTION_RE.match(line)
        if not m or m.group(1) not in (".init", ".text", ".fini"):
            continue
        addr, size = int(m.group(2), 16), int(m.group(4), 16)
        lo = addr if lo is None else min(lo, addr)
        hi = addr + size if hi is None else max(hi, addr + size)
    if lo is None:
        sys.exit(f"could not read .text range from {binary}")
    return lo, hi


def symbols(binary):
    """Sorted (address, name) of defined function/object symbols."""
    out = subprocess.run(
        [NM, "-n", "--defined-only", binary], capture_output=True, text=True
    ).stdout
    addrs, names = [], []
    for line in out.splitlines():
        parts = line.split()
        if len(parts) < 3 or parts[1].upper() not in ("T", "W"):
            continue
        try:
            addr = int(parts[0], 16)
        except ValueError:
            continue
        addrs.append(addr)
        names.append(parts[2])
    return addrs, names


def resolve(addrs, names, pc):
    i = bisect.bisect_right(addrs, pc) - 1
    return names[i] if i >= 0 else "?"


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    binary, dumpdir = sys.argv[1], sys.argv[2]
    topn = int(sys.argv[3]) if len(sys.argv) > 3 else 25

    lo, hi = text_range(binary)
    addrs, names = symbols(binary)

    per_symbol = collections.Counter()
    per_bucket = collections.Counter()
    total = 0
    files = sorted(
        os.path.join(dumpdir, f) for f in os.listdir(dumpdir) if f.startswith("dump-")
    )
    if not files:
        sys.exit(f"no dump-*.txt in {dumpdir}")

    for path in files:
        with open(path, errors="replace") as fh:
            for line in fh:
                m = PC_RE.match(line)
                if not m:
                    continue
                pc = int(m.group(1), 16)
                total += 1
                if pc >= 0xFFFFFFFF80000000:
                    per_bucket["IRIX kernel"] += 1
                elif lo <= pc < hi:
                    per_bucket["game + static SDL2"] += 1
                    per_symbol[resolve(addrs, names, pc)] += 1
                else:
                    per_bucket["shared libs / other process"] += 1

    if not total:
        sys.exit("no PCs parsed -- did the dump format change?")

    print(f"{len(files)} dumps, {total} instructions sampled\n")
    print("By address range:")
    for name, n in per_bucket.most_common():
        print(f"  {100.0 * n / total:6.2f}%  {n:>10}  {name}")

    game = per_bucket["game + static SDL2"]
    if game:
        print(f"\nInside the game binary (top {topn} of {len(per_symbol)} symbols,")
        print(f"percentages of the {100.0 * game / total:.2f}% that is game code):")
        for sym, n in per_symbol.most_common(topn):
            print(f"  {100.0 * n / game:6.2f}%  {n:>10}  {sym}")


if __name__ == "__main__":
    main()
