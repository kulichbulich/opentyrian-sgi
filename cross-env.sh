# cross-env.sh — shared cross-compilation environment for the SGI (IRIX 6.5, N32 ABI) target.
# Source this from the other build scripts:  . ./cross-env.sh
#
# Toolchain and sysroot are the same ones used by Develop/test (the proven X11 example).

# --- Roots -------------------------------------------------------------------
export SGI_ROOT="/media/kulich/data/Emulation/SGI"
export PROJECT_ROOT="${SGI_ROOT}/Game/opentyrian-sgi"
export TOOL="${SGI_ROOT}/SGI_GCC/irix-gcc/irix-gcc65n32-cross"
export SYSROOT="${TOOL}/sysroot"          # -> ${SYSROOT}/usr/{include,lib32}
export USRROOT="${SYSROOT}/usr"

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
export CFLAGS="${ABIFLAGS} -O2 -I${USRROOT}/include"
export CXXFLAGS="${CFLAGS}"
export LDFLAGS="${ABIFLAGS} -L${USRROOT}/lib32 -Wl,-rpath-link,${USRROOT}/lib32"

# --- autoconf host triplet (matches the tool prefix) -------------------------
export HOST_TRIPLET="mips-sgi-irix6n32"

# --- Project layout -----------------------------------------------------------
# lib/    -> final build artifacts consumed by the game build (staged SDL2 + SDL2_net)
# build/  -> all intermediate/auxiliary build trees (disposable working copies,
#            vendored sources, object files) -- never a final deliverable
# data/   -> game data files staged on the host, ready to deploy to the VM
export SDL2_STAGE="${PROJECT_ROOT}/lib"
export BUILD_ROOT="${PROJECT_ROOT}/build"
export DATA_DIR="${PROJECT_ROOT}/data"

echo "[cross-env] CC=${CC}"
echo "[cross-env] SYSROOT=${USRROOT}"
echo "[cross-env] SDL2_STAGE (lib/)=${SDL2_STAGE}"
echo "[cross-env] BUILD_ROOT (build/)=${BUILD_ROOT}"
