#!/bin/bash
# Turn a release .zip into a CD-ROM image an SGI running IRIX can mount.
#
#   tools/mkiso-irix.sh release/opentyrian2000_v0.2.zip
#
# The result is a *pure* ISO9660 image with Rock Ridge extensions and nothing
# else -- no Joliet by default, no HFS, no EFS partition, no boot record. Every
# one of those is a deliberate omission:
#
#   * Rock Ridge is what gives IRIX the real filenames, the case, and the
#     execute bit. IRIX 6.5's cdfs reads it; without it the mount still works
#     but you get MANGLED.NAM;1 in uppercase and nothing is executable.
#   * Hybrid images are the known failure mode on this setup. iris/HELP.md
#     records that hybrid ISO9660 CDs (Hot Mix 19 and friends) fail to
#     automount -- mediad and the kernel fight over the device block size --
#     while pure ISO9660 works. So: do not add a second filesystem here to make
#     the image nicer to read on a Mac. It is not worth breaking the target.
#   * Bootable is a different problem entirely (an SGI volume header with sash
#     in it, not El Torito) and this is a data disc.
#
# Joliet is available behind -J because it costs only a second directory tree
# that IRIX ignores outright, and it makes the image pleasant on Windows. It is
# off by default because "readable on IRIX" is the requirement and every
# additional structure is another thing that can confuse mediad.
#
# usage: mkiso-irix.sh [-o out.iso] [-V VOLID] [-J] [-d] [-f] [-k] <archive.zip>
set -u

usage() {
	cat <<'EOF'
usage: mkiso-irix.sh [options] <archive.zip>

Builds an ISO9660 + Rock Ridge CD image from a zip archive, aimed at
SGI/IRIX 6.5 (and readable anywhere else that speaks Rock Ridge).

options:
  -o FILE   output image (default: the archive path with .zip -> .iso)
  -V ID     ISO9660 volume ID, i.e. the name IRIX shows for the disc
            (default: derived from the archive; sanitised either way)
  -J        also write a Joliet tree -- IRIX ignores it, Windows likes it
  -d        keep the archive's single top-level directory instead of
            hoisting its contents to the root of the disc
  -f        overwrite an existing output file
  -k        keep the staging directory and say where it is
  -h        this text

environment:
  MKISOFS   override the backend (default: first of xorrisofs, genisoimage,
            mkisofs found on PATH)
EOF
}

OUT=""
VOLID=""
JOLIET=0
KEEP_TOPDIR=0
FORCE=0
KEEP_STAGE=0

while getopts ":o:V:Jdfkh" opt; do
	case "$opt" in
		o) OUT="$OPTARG" ;;
		V) VOLID="$OPTARG" ;;
		J) JOLIET=1 ;;
		d) KEEP_TOPDIR=1 ;;
		f) FORCE=1 ;;
		k) KEEP_STAGE=1 ;;
		h) usage; exit 0 ;;
		:) echo "ERROR: -$OPTARG needs an argument" >&2; exit 2 ;;
		\?) echo "ERROR: unknown option -$OPTARG" >&2; usage >&2; exit 2 ;;
	esac
done
shift $((OPTIND - 1))

if [ $# -ne 1 ]; then
	echo "ERROR: expected exactly one archive, got $#" >&2
	usage >&2
	exit 2
fi
ZIP="$1"

[ -f "$ZIP" ] || { echo "ERROR: no such file: $ZIP" >&2; exit 1; }
command -v unzip >/dev/null || { echo "ERROR: unzip not found (apt install unzip)" >&2; exit 1; }

# Backend. All three understand the same handful of options used below;
# xorrisofs is the maintained one, so it goes first. genisoimage and mkisofs
# are frequently the same binary under two names, which is harmless.
if [ -n "${MKISOFS:-}" ]; then
	command -v "$MKISOFS" >/dev/null || { echo "ERROR: MKISOFS=$MKISOFS not found" >&2; exit 1; }
else
	for c in xorrisofs genisoimage mkisofs; do
		command -v "$c" >/dev/null && { MKISOFS="$c"; break; }
	done
	[ -n "${MKISOFS:-}" ] || {
		echo "ERROR: none of xorrisofs, genisoimage, mkisofs found" >&2
		echo "       apt install xorriso   (or genisoimage)" >&2
		exit 1
	}
fi

# unzip -t before unpacking: a truncated download produces a half-populated
# staging tree that would otherwise be silently burned into a valid-looking ISO.
if ! unzip -qt "$ZIP" >/dev/null 2>&1; then
	echo "ERROR: $ZIP is not a readable zip archive (unzip -t failed)" >&2
	exit 1
fi

ZIPBASE="$(basename "$ZIP")"
ZIPSTEM="${ZIPBASE%.zip}"
[ "$ZIPSTEM" = "$ZIPBASE" ] && ZIPSTEM="${ZIPBASE%.ZIP}"

[ -n "$OUT" ] || OUT="$(dirname "$ZIP")/$ZIPSTEM.iso"
if [ -e "$OUT" ] && [ "$FORCE" -ne 1 ]; then
	echo "ERROR: $OUT exists -- pass -f to overwrite" >&2
	exit 1
fi

STAGE="$(mktemp -d "${TMPDIR:-/tmp}/mkiso-irix.XXXXXX")" || exit 1
cleanup() {
	if [ "$KEEP_STAGE" -eq 1 ]; then
		echo "staging kept: $STAGE"
	else
		rm -rf "$STAGE"
	fi
}
trap cleanup EXIT INT TERM

UNPACK="$STAGE/unpack"
mkdir -p "$UNPACK"
# -X restores nothing of the archive's uid/gid (we do not want the packer's),
# but the permission bits do come through, which is how the executable bit on
# the game binary survives. -r below normalises the rest.
if ! unzip -q "$ZIP" -d "$UNPACK"; then
	echo "ERROR: unzip failed" >&2
	exit 1
fi

# Where the disc's root comes from. Our release archives (and most sanely built
# ones) hold exactly one top-level directory so that unpacking cannot scatter
# files -- but a CD *is* that container already, so keeping the directory would
# just bury everything one level deeper for no reason. Hoist it, unless -d.
shopt -s dotglob nullglob
top=("$UNPACK"/*)
shopt -u dotglob nullglob

SRC="$UNPACK"
HOISTED=""
if [ "$KEEP_TOPDIR" -ne 1 ] && [ "${#top[@]}" -eq 1 ] && [ -d "${top[0]}" ]; then
	SRC="${top[0]}"
	HOISTED="$(basename "$SRC")"
fi

if [ -z "$(ls -A "$SRC" 2>/dev/null)" ]; then
	echo "ERROR: the archive unpacked to nothing" >&2
	exit 1
fi

# Volume ID: what IRIX prints for the disc and what mediad names the mount
# point after. ISO9660 allows 32 d-characters -- A-Z 0-9 _ -- and a backend
# left to its own devices will either mangle or reject anything else, so do it
# here where the result can be reported.
if [ -z "$VOLID" ]; then
	VOLID="${HOISTED:-$ZIPSTEM}"
fi
VOLID_RAW="$VOLID"
VOLID="$(printf '%s' "$VOLID" | tr 'a-z' 'A-Z' | tr -c 'A-Z0-9_' '_' | cut -c1-32)"

# Two things that are legal but degrade badly if the reader ignores Rock Ridge,
# which is the fallback everything here rests on. Warn, do not refuse.
deep="$(cd "$SRC" && find . -type d 2>/dev/null | awk -F/ 'NF-1 > 8' | head -3)"
if [ -n "$deep" ]; then
	echo "WARNING: directories nested deeper than ISO9660's 8 levels:"
	printf '  %s\n' $deep
	echo "         They will be relocated into RR_MOVED, which only Rock Ridge"
	echo "         readers can follow back to the right place."
fi
longnames="$(cd "$SRC" && find . -mindepth 1 -printf '%f\n' 2>/dev/null | awk 'length($0) > 31' | head -3)"
if [ -n "$longnames" ]; then
	echo "WARNING: names longer than 31 characters, e.g.:"
	printf '  %s\n' $longnames
	echo "         Fine over Rock Ridge; truncated for anything reading the"
	echo "         bare ISO9660 tree."
fi

# -r, not -R: rationalised Rock Ridge zeroes uid/gid, makes everything
# world-readable, drops the write bits (it is a CD) and, crucially, spreads any
# single execute bit to all three -- so the game binary stays runnable whatever
# the umask was when the zip was packed.
# -iso-level 2 raises the bare-ISO9660 name limit from 8.3 to 31 characters, so
# even a Rock-Ridge-blind reader sees OPENTYRIAN2000.BIN rather than a hash.
ARGS=(-quiet -o "$OUT" -V "$VOLID" -A "$ZIPSTEM" -r -iso-level 2)
[ "$JOLIET" -eq 1 ] && ARGS+=(-J)

LOG="$STAGE/mkisofs.log"
if ! "$MKISOFS" "${ARGS[@]}" "$SRC" >"$LOG" 2>&1; then
	echo "ERROR: $MKISOFS failed:" >&2
	sed 's/^/  /' "$LOG" >&2
	rm -f "$OUT"
	exit 1
fi
# Backends warn on stderr about things worth seeing (name mangling, oversized
# fields) while still exiting 0. xorrisofs prints its version banner there
# regardless of -quiet, which is not a warning; drop it and any blank lines so
# that anything left over is genuinely worth reading.
notes="$(grep -v -e '^[[:space:]]*$' -e '^xorriso [0-9]' -e 'libburnia project' "$LOG" 2>/dev/null)"
if [ -n "$notes" ]; then
	printf '%s\n' "$notes" | sed 's/^/note: /'
fi

# --- verification ------------------------------------------------------------
# The whole point of this file is a disc that mounts on a machine which is not
# in front of you, so check the image rather than trusting exit 0.

src_files="$(cd "$SRC" && find . -type f | wc -l)"
# Directories count here too: `isoinfo -f` lists them alongside files, so the
# two sides of the comparison below have to be counting the same thing.
src_entries="$(cd "$SRC" && find . -mindepth 1 | wc -l)"
iso_entries=""
rr="unknown"
if command -v isoinfo >/dev/null; then
	info="$(isoinfo -d -i "$OUT" 2>/dev/null)"
	if printf '%s' "$info" | grep -qi "Rock Ridge signatures.*found"; then
		rr="present"
	else
		rr="ABSENT"
	fi
	# -R makes isoinfo walk the Rock Ridge tree rather than the ISO9660 one,
	# so this also proves the names IRIX will see are the real ones.
	iso_entries="$(isoinfo -f -R -i "$OUT" 2>/dev/null | grep -vc '^$')"
fi

size="$(du -h "$OUT" | cut -f1)"

echo
echo "ISO:        $OUT  ($size)"
echo "backend:    $MKISOFS, ISO9660 level 2 + Rock Ridge$([ "$JOLIET" -eq 1 ] && echo " + Joliet")"
echo "volume ID:  $VOLID$([ "$VOLID" != "$VOLID_RAW" ] && echo "   (from '$VOLID_RAW')")"
if [ -n "$HOISTED" ]; then
	echo "root:       contents of '$HOISTED/' (hoisted; -d keeps the directory)"
else
	echo "root:       the archive as it stands"
fi
echo "files:      $src_files ($src_entries entries with directories)"
echo "Rock Ridge: $rr${iso_entries:+, $iso_entries entries readable through it}"

if [ "$rr" = "ABSENT" ]; then
	echo
	echo "WARNING: no Rock Ridge signature in the image. IRIX will mount it, but"
	echo "         with uppercase 8.3-ish names and no execute bits."
fi
if [ -n "$iso_entries" ] && [ "$iso_entries" -ne "$src_entries" ] 2>/dev/null; then
	echo
	echo "WARNING: $src_entries entries went in, $iso_entries came out."
	echo "         Check the image before handing it to anyone:"
	echo "           isoinfo -f -R -i $OUT"
fi

cat <<EOF

Put it in the emulator's drive (SCSI ID 4 is the Indy's internal CD-ROM):

  cd \$SGI_ROOT/SGI_Emu
  ./iris --config sgi_irix_machine/iris.toml --cdrom4 "$OUT"

or swap the disc in a running iris with Ctrl+F12 (RCtrl+F12 in the standalone
window) and pick the file.

Then in IRIX:

  mkdir -p /CDROM
  mount -t iso9660 /dev/rdsk/dks0d4vol /CDROM
  ls /CDROM
  umount /CDROM

Mount it explicitly like that rather than waiting for mediad -- iris/HELP.md
records automount trouble on this setup, and the explicit mount is what is known
to work. A CD is read-only and this game writes its config and saved games in
the directory it is started from, so copy the files onto disk before playing.
EOF
