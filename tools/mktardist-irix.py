#!/usr/bin/env python3
"""mktardist-irix.py -- turn a release .zip into a .tardist for IRIX's inst.

    tools/mktardist-irix.py release/opentyrian2000_v1.1.zip
                                    # -> release/opentyrian2000_v1.1.tardist

and on the SGI, as root:

    inst -a -f opentyrian2000_v1.1.tardist

`make release` runs it on the zip it has just written. It takes any other
release zip too, so a release made before this script existed can be packed
without building anything: the files inside are the published ones, unchanged.

What gets installed:

    /usr/bin/opentyrian2000   the start script, release/opentyrian2000.sh.in
    TYRIAN_DIR                the game, its data, config/, the texts

A .tardist is a tar of what SGI's gendist(1M) writes: a binary product
descriptor, a text list of the files (.idb) and one file with their contents
(.sw), each compressed the way compress(1) does it. gendist runs on IRIX only
and its formats are not documented. What is written here was worked out from the
output of gendist 1.5 (IRIX 6.5.22) and is identical to it, byte for byte, for
the same files, spec and date, except for three things:

  * The name of Tyrian's "shapes).dat" is in double quotes in the .idb. gendist
    wants the quotes in its input and leaves them out of its output, and inst
    then stops at that file with "Archive opentyrian2000.sw is corrupt".
  * The game is not marked needrqs. inst would run rqs on it, which rewrites the
    file, and then it is no longer the binary that was released and tested.
  * Files of several megabytes compress to a few bytes more or less, because the
    code table is not always cleared at the same place. They unpack the same.

That holds for what this package uses and nothing more: no links, no prereqs, no
exitops, one image.
"""

import argparse
import io
import re
import struct
import sys
import tarfile
import time
import zipfile
from calendar import timegm
from pathlib import Path

HERE = Path(__file__).resolve().parent
TEMPLATES = HERE.parent / "release"

PRODUCT = "opentyrian2000"
BINARY = "opentyrian2000.bin"
LAUNCHER = "usr/bin/opentyrian2000"
FORMAT = b"001V630P00\0"  # what gendist 1.5 calls the version of its formats


def die(message):
    sys.exit(f"ERROR: {message}")


# --- the pieces of gendist ----------------------------------------------------

def lzw(data):
    """compress(1): LZW with 9 to 16 bit codes, the table cleared when the
    ratio drops."""
    clear, first, table_size, gap = 256, 257, 1 << 16, 10000
    out = bytearray(b"\x1f\x9d\x90")
    if not data:
        return bytes(out)
    bits, limit = 9, 511
    acc = filled = 0            # the group of 8 codes being collected
    written, checkpoint, ratio = 3, gap, 0
    table, free, clearing = {}, first, False

    def emit(code):
        nonlocal bits, limit, acc, filled, written, clearing
        acc |= code << filled
        filled += bits
        if filled == bits * 8:
            out.extend(acc.to_bytes(bits, "little"))
            written += bits
            acc = filled = 0
        if free > limit or clearing:
            if filled:          # codes change width only on a group boundary
                out.extend(acc.to_bytes(bits, "little"))
                written += bits
                acc = filled = 0
            if clearing:
                bits, limit, clearing = 9, 511, False
            else:
                bits += 1
                limit = table_size if bits == 16 else (1 << bits) - 1

    prefix = data[0]
    for count, byte in enumerate(memoryview(data)[1:], 2):
        key = prefix << 8 | byte
        code = table.get(key)
        if code is not None:
            prefix = code
            continue
        emit(prefix)
        prefix = byte
        if free < table_size:
            table[key] = free
            free += 1
        elif count >= checkpoint:
            checkpoint = count + gap
            if count > 0x7FFFFF:
                now = count // (written >> 8) if written >> 8 else 0x7FFFFFFF
            else:
                now = (count << 8) // written
            if now > ratio:
                ratio = now
            else:
                ratio, free, clearing = 0, first, True
                table.clear()
                emit(clear)
    emit(prefix)
    out.extend(acc.to_bytes((filled + 7) // 8, "little"))
    return bytes(out)


def checksum(data):
    """The 16-bit rotating sum of `sum -r`."""
    total = 0
    for byte in data:
        total = ((total >> 1 | (total & 1) << 15) + byte) & 0xFFFF
    return total


def string(text):
    raw = text.encode("ascii")
    return struct.pack(">H", len(raw)) + raw


def disk_usage(files):
    """What the subsystem takes on disk, for inst's space check: a line for each
    file above 500000 bytes and one for everything else, in bytes and in blocks
    of 512, 1024, 2048 and 4096. Files of a small remainder count towards /usr,
    which is where gendist puts them as well."""
    def line(path, sizes):
        blocks = [sum(-(-size // block) for size in sizes)
                  for block in (512, 1024, 2048, 4096)]
        return "T/" + "\x01".join([path] + [str(n) for n in [sum(sizes)] + blocks])

    big = [f for f in files if len(f.data) > 500000]
    small = [f for f in files if len(f.data) <= 500000]
    lines = [line(f.path, [len(f.data)]) for f in sorted(big, key=lambda f: f.path, reverse=True)]
    if small:
        sizes = [len(f.data) for f in small]
        folder = small[-1].path.rpartition("/")[0] if sum(sizes) > 500000 else "usr"
        lines.append(line(folder, sizes))
    return lines


def descriptor(spec, files, created):
    """The product descriptor, the file named like the product itself."""
    out = bytearray(b"pd" + FORMAT)
    out += struct.pack(">HHHH", 0x07C4, 1, 0x07C3, 8)
    out += string(PRODUCT) + string(spec["id"])
    out += struct.pack(">HIIH", 0x0050, created, 0, 1)
    out += string(f"P{created}_{spec['version']}")
    out += struct.pack(">H", 1)                                 # images
    out += struct.pack(">H", 0x0058) + string("sw") + string(spec["image"])
    out += struct.pack(">HHIIH", 2, 9999, spec["version"], 0, 0)
    out += struct.pack(">H", len(spec["subsystems"]))
    for name, title in spec["subsystems"]:
        full = f"{PRODUCT}.sw.{name}"
        out += struct.pack(">H", 0x0852)                        # 0x0800: default
        out += string(name) + string(title) + string(full)
        # "replaces self": every older version, and patches to one
        out += struct.pack(">IH", 0, 3)
        for parts in (("patch*", f"{PRODUCT}_sw", name),
                      ("maint*", f"{PRODUCT}_sw", name),
                      (PRODUCT, "sw", name)):
            out += b"".join(string(p) for p in parts)
            out += struct.pack(">II", 0, spec["version"] - 1)
        usage = disk_usage([f for f in files if f.subsystem == name and f.data is not None])
        out += struct.pack(">IIH", 0, 0, len(usage))
        out += b"".join(string(line) for line in usage)
    return bytes(out)


class File:
    """One line of the .idb. data is None for a directory."""

    def __init__(self, path, subsystem, data, mode=0o644):
        self.path, self.subsystem, self.data, self.mode = path, subsystem, data, mode


def quoted(path):
    """A path as the parser of the .idb, which takes ( and ) for its own, needs it."""
    return path if re.fullmatch(r"[@\w./+-]+", path, re.ASCII) else f'"{path}"'


def distribution(spec, files, created):
    """[(name, contents)] of the three files gendist would have written."""
    files = sorted(files, key=lambda f: f.path.encode())
    image = bytearray(b"im" + FORMAT)
    idb = []
    for f in files:
        kind = "d" if f.data is None else "f"
        name = quoted(f.path)
        line = f"{kind} {f.mode:04o} root sys {name} {name} {PRODUCT}.sw.{f.subsystem}"
        if f.data is not None:
            packed = lzw(f.data)
            smaller = len(packed) < len(f.data)
            line += (f" sum({checksum(f.data)}) size({len(f.data)}) off({len(image)})"
                     f" cmpsize({len(packed) if smaller else 0})")
            image += string(f.path) + (packed if smaller else f.data)
        idb.append(line + "\n")
    return [(PRODUCT, descriptor(spec, files, created)),
            (f"{PRODUCT}.idb", "".join(idb).encode("ascii")),
            (f"{PRODUCT}.sw", bytes(image))]


# --- this package -------------------------------------------------------------

def read_release(archive):
    """The files of a release zip without its top-level directory, the version
    from that directory's name, and the time of the newest file."""
    try:
        with zipfile.ZipFile(archive) as z:
            members = [i for i in z.infolist() if not i.is_dir()]
            contents = {i.filename: z.read(i) for i in members}
    except (OSError, zipfile.BadZipFile) as e:
        die(f"{archive}: {e}")
    tops = {name.partition("/")[0] for name in contents}
    if len(tops) != 1:
        die(f"{archive} does not have a single top-level directory -- not a release archive?")
    match = re.fullmatch(r"opentyrian2000_v(.+)", tops.pop())
    if not match:
        die(f"the directory in {archive} is not named opentyrian2000_v<version>")
    # A zip stores no time zone. Reading it as UTC is what makes the result
    # the same everywhere.
    created = timegm(max(i.date_time for i in members) + (0, 0, 0))
    return {n.partition("/")[2]: d for n, d in contents.items()}, match.group(1), created


def inst_version(version):
    """inst compares versions as integers: 1.1 -> 10100, 1.1.2 -> 10102."""
    match = re.match(r"(\d+)\.(\d+)(?:\.(\d+))?(?!\d)", version)
    if not match:
        die(f"cannot make a number for inst out of version '{version}'")
    major, minor, patch = (int(n or 0) for n in match.groups())
    if minor > 99 or patch > 99:
        die(f"version '{version}' does not fit major * 10000 + minor * 100 + patch")
    return major * 10000 + minor * 100 + patch


def package(release, version, game_dir):
    binary = release.get(BINARY)
    if binary is None:
        die(f"no {BINARY} in the archive")
    if "data/tyrian1.lvl" not in release:
        die("no game data in the archive")
    # The game looks for its data in the directory it was compiled with, and the
    # package installs them there.
    if game_dir.encode() + b"\0" not in binary:
        die(f"{BINARY} was not built with TYRIAN_DIR={game_dir}; see --tyrian-dir")

    def template(name):
        text = (TEMPLATES / name).read_text(encoding="ascii")
        return text.replace("@TYRIAN_DIR@", game_dir).replace("@VERSION@", version).encode("ascii")

    home = game_dir.strip("/")
    files = [
        File(home, "base", None, 0o755),
        File(f"{home}/config", "base", None, 0o755),
        File(LAUNCHER, "base", template("opentyrian2000.sh.in"), 0o755),
        File(f"{home}/README.txt", "base", template("README.txt.in")),
    ]
    for name, data in release.items():
        if name.startswith("data/"):
            files.append(File(f"{home}/{name[5:]}", "data", data))
        elif name == "opentyrian.cfg":
            pass        # one of config/; the start script gives each user a copy
        else:
            files.append(File(f"{home}/{name}", "base", data,
                              0o755 if name == BINARY else 0o644))
    paths = [f.path for f in files]
    if len(set(paths)) != len(paths):
        die("two files of the archive would be installed under one name")
    return files


def write_tar(path, members, created):
    with tarfile.open(path, "w", format=tarfile.USTAR_FORMAT) as tar:
        for name, data in members:
            info = tarfile.TarInfo(name)
            info.size, info.mtime, info.mode = len(data), created, 0o644
            info.uname, info.gname = "root", "sys"
            tar.addfile(info, io.BytesIO(data))


def main():
    parser = argparse.ArgumentParser(description="Turn a release .zip into a .tardist for IRIX's inst.")
    parser.add_argument("archive", type=Path, help="a release .zip")
    parser.add_argument("-o", "--output", type=Path, help="default: next to the archive")
    parser.add_argument("-f", "--force", action="store_true", help="overwrite the output")
    parser.add_argument("--tyrian-dir", default="/usr/local/share/games/opentyrian2000",
                        help="the TYRIAN_DIR the game was built with (default: %(default)s)")
    args = parser.parse_args()

    output = args.output or args.archive.with_suffix("")
    if args.output is None:
        # with_suffix() would take the 1 of v1.1 for a suffix
        output = output.with_name(output.name + ".tardist")
    if output.suffix != ".tardist":
        die(f"{output}: inst recognises the format by the name, it must end in .tardist")
    if output.exists() and not args.force:
        die(f"{output} exists; -f overwrites it")

    release, version, created = read_release(args.archive)
    number = inst_version(version)
    spec = {
        "id": f"OpenTyrian2000 {version} for IRIX 6.5",
        "image": "OpenTyrian2000 Software",
        "version": number,
        "subsystems": [("base", "OpenTyrian2000 Game"), ("data", "Tyrian 2000 Game Data")],
    }
    files = package(release, version, args.tyrian_dir)
    write_tar(output, distribution(spec, files, created), created)
    count = sum(f.data is not None for f in files)
    print(f"{output}: {PRODUCT} {number}, {count} files, "
          f"{output.stat().st_size} bytes, dated {time.strftime('%Y-%m-%d', time.gmtime(created))}")


if __name__ == "__main__":
    main()
