#!/bin/sh
# build-sdl3.sh -- Stage 1: cross-compile SDL3 for the SGI N32 target.
#
# Produces a static libSDL3.a + headers under $SDL_STAGE, which Stage 2 (the game
# Makefile) links against. The sources are branch `SDL3-irix` of kulichbulich/SDL;
# its docs/README-irix.md says what was ported and how.
#
# Backends in this build:
#   video : x11      (8-bit palette windows and SGIvc display modes included)
#   audio : dmedia   (IRIX Audio Library)
#   thread: pthread
#   render: software (OpenGL and SDL_GPU are off, the game does not use them)
#
# The compiler flags are opt-flags.sh's, the same as for the game, so that LTO
# sees both. CMAKE_C_FLAGS on the command line replaces the defaults of SDL's
# toolchain file, and the build type stays empty for the same reason.
set -e

HERE="$(cd "$(dirname "$0")" && pwd)"
. "${HERE}/cross-env.sh"

SDL_SRC="${PROJECT_ROOT}/external/SDL"
WORK_DIR="${BUILD_ROOT}/sdl3"

if [ ! -f "${SDL_SRC}/CMakeLists.txt" ] ||
   [ ! -e "${SDL_SRC}/external/mips-pseudo-simd/.git" ]; then
    echo "ERROR: SDL sources not found at ${SDL_SRC}" >&2
    echo "       The submodules are not checked out. Run:" >&2
    echo "           git submodule update --init --recursive external/SDL" >&2
    exit 1
fi

echo "==> Cleaning previous staging/work dirs"
rm -rf "${SDL_STAGE}" "${WORK_DIR}"
mkdir -p "${SDL_STAGE}" "${WORK_DIR}"

echo "==> Configuring SDL3"
# LIBC_HAS_*=0: these are in the sysroot but not in every IRIX 6.5 (SGI marks them
# `#pragma optional`), and rld ends the game at the first call of one that is
# missing. SDL has its own versions. tools/check-target-symbols.sh finds more of
# them; PORTING.md Bug #11 has the story.
cmake -S "${SDL_SRC}" -B "${WORK_DIR}" \
    -DCMAKE_TOOLCHAIN_FILE="${SDL_SRC}/build-scripts/cmake-toolchain-irix.cmake" \
    -DIRIX_GCC_PREFIX="${TOOL}" \
    -DCMAKE_BUILD_TYPE= \
    -DCMAKE_C_FLAGS="${OPT_FLAGS}" \
    -DCMAKE_INSTALL_PREFIX="${SDL_STAGE}" \
    -DCMAKE_INSTALL_LIBDIR=lib \
    -DSDL_SHARED=OFF -DSDL_STATIC=ON \
    -DSDL_TEST_LIBRARY=OFF -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF \
    -DSDL_OPENGL=OFF -DSDL_GPU=OFF \
    -DSDL_CAMERA=OFF -DSDL_HAPTIC=OFF -DSDL_HIDAPI=OFF -DSDL_SENSOR=OFF \
    -DSDL_DIALOG=OFF -DSDL_TRAY=OFF \
    -DLIBC_HAS_STRLCPY=0 -DLIBC_HAS_STRLCAT=0 \
    -DLIBC_HAS_COPYSIGNF=0 -DLIBC_HAS_SCALBN=0 -DLIBC_HAS_SCALBNF=0 \
    -DLIBC_HAS_ROUND=0 -DLIBC_HAS_ROUNDF=0 -DLIBC_HAS_LROUND=0 -DLIBC_HAS_LROUNDF=0 \
    ${SDL_CMAKE_ARGS}

echo "==> Building SDL3"
cmake --build "${WORK_DIR}" -j"${JOBS}"

echo "==> Installing SDL3 into staging prefix"
cmake --install "${WORK_DIR}" >/dev/null

echo
echo "==> Done."
echo "    Static lib:   ${SDL_STAGE}/lib/libSDL3.a"
echo "    Headers:      ${SDL_STAGE}/include/SDL3/"
