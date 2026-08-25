#!/bin/bash
# Check every symbol the binary needs against the libraries of the machine it
# will actually run on.
#
#   tools/check-target-symbols.sh /path/to/o2-libs
#
# WHY THIS EXISTS, and why the build cannot do it for you:
#
# IRIX links dynamic executables without requiring every undefined symbol to be
# resolvable, and rld binds lazily at run time. So a symbol that is in the
# cross-toolchain's sysroot but NOT on the target machine produces a clean
# build, a clean link, a binary that runs perfectly under the emulator -- and
# then, on the real hardware:
#
#   rld: Fatal Error: attempted access to unresolvable symbol
#        in ./opentyrian2000.bin: strlcpy
#
# That was a real failure on an O2 (2026-08-25). strlcpy/strlcat are late IRIX
# 6.5 additions; the sysroot here is newer than that machine, SDL's configure
# link-probed them successfully, and nothing downstream had any reason to doubt
# it. The class is nastier than a missing library, because the binary starts,
# prints its banners, and dies at the first call -- which can be minutes in.
#
# There is no way to detect this from the build host alone: the build host's
# view is precisely what is wrong. It needs the target's own libraries. Copy
# them off the machine once (see "HOW TO GET THE LIBRARIES" below) and keep
# them around; they change only when IRIX is patched.
#
# usage: check-target-symbols.sh [-b BINARY] [-q] <libdir> [libdir...]
set -u

BINARY=""
QUIET=0

usage() {
	cat <<'EOF'
usage: check-target-symbols.sh [-b BINARY] [-q] [libdir...]

Finds the symbols that will kill BINARY at run time with

    rld: Fatal Error: attempted access to unresolvable symbol

Two modes:

  no libdir given   Intersect what the binary needs with every function SGI's
                    own headers mark `#pragma optional`, i.e. declare may be
                    absent from an older runtime. Needs nothing but the
                    sysroot. Catches the known cases; not exhaustive.

  libdir given      Compare against the target machine's actual libraries.
                    Exhaustive, and needs a one-time copy off that machine.

options:
  -b BINARY   what to check (default: opentyrian2000.bin beside this repo)
  -q          only print problems
  -h          this text

HOW TO GET THE LIBRARIES

Run this on the IRIX machine, with the deploy share mounted, and copy the
result back. It only needs the libraries the binary actually names:

    mkdir -p /shared/targetlibs
    cp /lib32/libc.so.1 /usr/lib32/libsocket.so /usr/lib32/libnsl.so \
       /usr/lib32/libX11.so.1 /usr/lib32/libXext.so /usr/lib32/libaudio.so \
       /usr/lib32/libdmedia.so /usr/lib32/libpthread.so /usr/lib32/libm.so \
       /shared/targetlibs/

Paths vary between IRIX installs; the script prints the exact DT_NEEDED list
and says which of them it could not find, so a wrong guess is reported rather
than silently passing.
EOF
}

while getopts ":b:qh" opt; do
	case "$opt" in
		b) BINARY="$OPTARG" ;;
		q) QUIET=1 ;;
		h) usage; exit 0 ;;
		:) echo "ERROR: -$OPTARG needs an argument" >&2; exit 2 ;;
		\?) echo "ERROR: unknown option -$OPTARG" >&2; usage >&2; exit 2 ;;
	esac
done
shift $((OPTIND - 1))

HERE="$(cd "$(dirname "$0")/.." && pwd)"
. "${HERE}/cross-env.sh" >/dev/null 2>&1 || true
READELF="${TOOL:-}/bin/${HOST_TRIPLET:-mips-sgi-irix6n32}-readelf"
command -v "$READELF" >/dev/null 2>&1 || READELF="$(command -v mips-sgi-irix6n32-readelf || true)"
[ -n "$READELF" ] && [ -x "$READELF" ] || {
	echo "ERROR: no mips-sgi-irix6n32-readelf found (set TOOL=)" >&2
	exit 1
}

[ -n "$BINARY" ] || BINARY="${HERE}/opentyrian2000.bin"
[ -f "$BINARY" ] || { echo "ERROR: no such binary: $BINARY" >&2; exit 1; }

# Symbols the binary must find. rld only dies on *strong* undefined references;
# WEAK ones (__register_frame_info, _ITM_registerTMCloneTable and friends, which
# gcc emits unconditionally) resolve to zero and are checked before use, so
# excluding them here is not a loophole -- it is what rld itself does.
"$READELF" -sW "$BINARY" 2>/dev/null |
	awk '$7 == "UND" && $5 != "WEAK" && $8 != "" { sub(/@.*/, "", $8); print $8 }' |
	sort -u > /tmp/cts-undef.$$
trap 'rm -f /tmp/cts-*.$$' EXIT INT TERM

n_undef=$(wc -l < /tmp/cts-undef.$$)

# --- mode 1: no target libraries given -------------------------------------
# The `#pragma optional` audit, which needs nothing but the sysroot's headers.
#
# SGI annotates every function that may be absent from an older runtime with
# `#pragma optional <name>`. MIPSpro turns that into a weak reference the caller
# can test; GCC does not implement the pragma at all, so it emits an ordinary
# strong reference and the process dies at the first call. Intersecting that set
# with what the binary actually needs is therefore a direct, host-only list of
# everything at risk -- and it is not a heuristic: it is SGI's own statement
# about its own libc.
#
# Calibrated against reality: on the O2 that produced Bug #11, this test named
# strlcpy, strlcat, round and roundf, and all four turned out to be genuinely
# missing. It equally cleared trunc, truncf, strtoll, strtoull and the whole
# single-precision math family, none of which are marked optional.
if [ $# -eq 0 ]; then
	INCDIR="${SYSROOT:-}/include"
	[ -d "$INCDIR" ] || INCDIR="${TOOL:-}/sysroot/usr/include"
	[ -d "$INCDIR" ] || {
		echo "ERROR: cannot find the sysroot headers (set SYSROOT= or TOOL=)." >&2
		echo "       Pass target library directories instead for the full check." >&2
		exit 1
	}

	grep -rhE "^[[:space:]]*#[[:space:]]*pragma[[:space:]]+optional[[:space:]]" "$INCDIR" 2>/dev/null |
		awk '{print $NF}' | tr -d '()' | sort -u > /tmp/cts-optional.$$
	comm -12 /tmp/cts-undef.$$ /tmp/cts-optional.$$ > /tmp/cts-risky.$$
	n_risky=$(wc -l < /tmp/cts-risky.$$)
	n_opt=$(wc -l < /tmp/cts-optional.$$)

	if [ "$QUIET" -ne 1 ]; then
		echo "binary:   $BINARY"
		echo "mode:     '#pragma optional' audit against $INCDIR"
		echo "          ($n_opt optional symbols declared, $n_undef needed by the binary)"
	fi

	if [ "$n_risky" -gt 0 ]; then
		echo
		echo "AT RISK ON AN OLDER IRIX 6.5 ($n_risky):"
		sed 's/^/  /' /tmp/cts-risky.$$
		echo
		echo "SGI's own headers mark these as possibly absent at run time. GCC"
		echo "ignores '#pragma optional', so each is a strong reference that ends"
		echo "the process at its first call:"
		echo "  rld: Fatal Error: attempted access to unresolvable symbol"
		echo
		echo "Fix per source: SDL -> ac_cv_func_<name>=no in build-sdl2.sh;"
		echo "game code -> a shim in compat/, as compat/sgi_libc.c does for round."
		echo "Find the source with:"
		echo "  nm build/obj/*.o | grep -B99 '<name>'   # and the same for libSDL2.a"
		exit 1
	fi

	[ "$QUIET" -eq 1 ] || {
		echo
		echo "OK: nothing the binary needs is marked '#pragma optional'."
		echo "    This covers only what SGI documents as optional. For the whole"
		echo "    truth, pass directories holding the target machine's libraries."
	}
	exit 0
fi

# --- mode 2: compare against the target's actual libraries ------------------
needed="$("$READELF" -dW "$BINARY" 2>/dev/null | sed -n 's/.*Shared library: \[\(.*\)\].*/\1/p')"

: > /tmp/cts-provided.$$
missing_libs=""
found_libs=""
for lib in $needed; do
	path=""
	for d in "$@"; do
		# Try the exact SONAME, then the same name without its version suffix:
		# an install may carry libXext.so where the binary asks for libXext.so.1
		# or the other way round, and either is the same library.
		for cand in "$d/$lib" "$d/${lib%.*}" "$d/$lib.1"; do
			[ -f "$cand" ] && { path="$cand"; break 2; }
		done
	done
	if [ -z "$path" ]; then
		missing_libs="$missing_libs $lib"
		continue
	fi
	found_libs="$found_libs $lib"
	"$READELF" -sW "$path" 2>/dev/null |
		awk '$7 != "UND" && $4 != "FILE" && $8 != "" { sub(/@.*/, "", $8); print $8 }' \
		>> /tmp/cts-provided.$$
done
sort -u /tmp/cts-provided.$$ -o /tmp/cts-provided.$$

comm -23 /tmp/cts-undef.$$ /tmp/cts-provided.$$ > /tmp/cts-missing.$$

n_prov=$(wc -l < /tmp/cts-provided.$$)
n_missing=$(wc -l < /tmp/cts-missing.$$)

if [ "$QUIET" -ne 1 ]; then
	echo "binary:    $BINARY"
	echo "libraries: $(echo $found_libs | wc -w) of $(echo $needed | wc -w) found, providing $n_prov symbols"
	echo "needs:     $n_undef strong undefined symbols"
fi

rc=0

if [ -n "$missing_libs" ]; then
	echo
	echo "WARNING: these DT_NEEDED libraries were not among the directories given:"
	for l in $missing_libs; do echo "  $l"; done
	echo "         Anything they define is being reported as missing below. Copy"
	echo "         them off the target and re-run before believing the result."
	rc=1
fi

if [ "$n_missing" -gt 0 ]; then
	echo
	echo "UNRESOLVABLE ON THE TARGET ($n_missing):"
	sed 's/^/  /' /tmp/cts-missing.$$
	echo
	echo "Each of these aborts the program with"
	echo "  rld: Fatal Error: attempted access to unresolvable symbol in $(basename "$BINARY"): <name>"
	echo "at the first call, however deep into the game that happens to be."
	echo
	echo "For anything SDL provides a fallback for, the fix is a"
	echo "ac_cv_func_<name>=no line in build-sdl2.sh's configure environment --"
	echo "see the strlcpy/strlcat entry there. For game code, add a compat/ shim."
	rc=1
elif [ "$QUIET" -ne 1 ] && [ -z "$missing_libs" ]; then
	echo
	echo "OK: every symbol the binary needs is provided by the target's libraries."
fi

exit $rc
