# cross-env.sh — shared cross-compilation environment for the SGI (IRIX 6.5, N32 ABI) target.
# Source this from the other build scripts:  . ./cross-env.sh
#
# Toolchain and sysroot are the same ones used by Develop/test (the proven X11 example).

# --- Roots -------------------------------------------------------------------
# Nothing below is hardcoded to one machine: the tree can be cloned anywhere.
#
# PROJECT_ROOT is this project's top directory. This file is *sourced*, so "$0"
# is the calling script, not cross-env.sh, and `dirname "$0"` cannot be used to
# find it -- there is no portable POSIX equivalent of ${BASH_SOURCE[0]}. The
# scripts that source this file already compute their own directory as $HERE
# before doing so, which is the same thing; sourcing it by hand from the project
# root works too, via $PWD.
: "${PROJECT_ROOT:=${HERE:-$PWD}}"

# SGI_ROOT locates things OUTSIDE this repository -- the cross toolchain and the
# emulator -- and defaults to two levels up, this project's usual home being
# <SGI_ROOT>/Game/opentyrian-sgi. Override either variable from the environment
# if the layout differs:
#
#   TOOL=/opt/cross/irix-gcc65n32 ./build-sdl3.sh
#   SGI_ROOT=/srv/sgi ./build-sdl3.sh
: "${SGI_ROOT:=$(cd "${PROJECT_ROOT}/../.." 2>/dev/null && pwd)}"
: "${TOOL:=${SGI_ROOT}/SGI_GCC/irix-gcc/irix-gcc65n32-cross}"

export PROJECT_ROOT SGI_ROOT TOOL
export SYSROOT="${TOOL}/sysroot"          # -> ${SYSROOT}/usr/{include,lib32}
export USRROOT="${SYSROOT}/usr"

# Fail here rather than a hundred confusing compiler errors later.
if [ ! -x "${TOOL}/bin/mips-sgi-irix6n32-gcc" ]; then
    echo "[cross-env] ERROR: cross toolchain not found." >&2
    echo "[cross-env]   expected: ${TOOL}/bin/mips-sgi-irix6n32-gcc" >&2
    echo "[cross-env]   set TOOL=... or SGI_ROOT=... to point at it." >&2
    return 1 2>/dev/null || exit 1
fi

# --- Cross toolchain (mips-sgi-irix6n32-*) -----------------------------------
export CROSS="${TOOL}/bin/mips-sgi-irix6n32-"
export CC="${CROSS}gcc"
export CXX="${CROSS}g++"
export AR="${CROSS}ar"
export RANLIB="${CROSS}ranlib"
export LD="${CROSS}ld"
export STRIP="${CROSS}strip"
export AS="${CROSS}as"
export NM="${CROSS}nm"

# --- N32 ABI, big-endian MIPS, IRIX sysroot ----------------------------------
# IRIX N32 libraries live in lib32.  MIPS on IRIX is BIG-ENDIAN.
export ABIFLAGS="-mabi=n32"
export CPPFLAGS="-I${USRROOT}/include -I${USRROOT}/include/X11"
# Shared with the Makefile; set OPT_FLAGS in the environment to override.
: "${OPT_FLAGS:=$("${PROJECT_ROOT}/opt-flags.sh" "${CC}")}"
case "${OPT_FLAGS}" in
*-flto*)
    # An archive of LTO objects needs its index written by the compiler's wrappers.
    export AR="${CROSS}gcc-ar" RANLIB="${CROSS}gcc-ranlib" NM="${CROSS}gcc-nm" ;;
esac
export CFLAGS="${ABIFLAGS} ${OPT_FLAGS} -I${USRROOT}/include"
export CXXFLAGS="${CFLAGS}"
export LDFLAGS="${ABIFLAGS} -L${USRROOT}/lib32 -Wl,-rpath-link,${USRROOT}/lib32"

# --- autoconf host triplet (matches the tool prefix) -------------------------
export HOST_TRIPLET="mips-sgi-irix6n32"

# Parallel jobs of the SDL builds.
: "${JOBS:=8}"

# --- Project layout -----------------------------------------------------------
# lib/    -> final build artifacts consumed by the game build (staged SDL3 + SDL3_net)
# build/  -> all intermediate/auxiliary build trees (disposable working copies,
#            vendored sources, object files) -- never a final deliverable
# data/   -> game data files staged on the host, ready to deploy to the VM
export SDL_STAGE="${PROJECT_ROOT}/lib"
export BUILD_ROOT="${PROJECT_ROOT}/build"
export DATA_DIR="${PROJECT_ROOT}/data"

echo "[cross-env] CC=${CC}"
echo "[cross-env] OPT_FLAGS=${OPT_FLAGS}"
echo "[cross-env] SYSROOT=${USRROOT}"
echo "[cross-env] SDL_STAGE (lib/)=${SDL_STAGE}"
echo "[cross-env] BUILD_ROOT (build/)=${BUILD_ROOT}"
