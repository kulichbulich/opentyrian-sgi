#!/bin/sh
# build-sdl3_net.sh -- Stage 1b: cross-compile SDL3_net for the SGI N32 target.
#
# network.c is written for SDL_net 2; compat/sgi_net.c translates its calls.
#
# Run AFTER build-sdl3.sh (needs the staged SDL3).
set -e

HERE="$(cd "$(dirname "$0")" && pwd)"
. "${HERE}/cross-env.sh"

SDL_SRC="${PROJECT_ROOT}/external/SDL"
NET_SRC="${PROJECT_ROOT}/external/SDL_net"
WORK_DIR="${BUILD_ROOT}/sdl3_net"

if [ ! -f "${NET_SRC}/CMakeLists.txt" ]; then
    echo "ERROR: SDL_net sources not found at ${NET_SRC}" >&2
    echo "       Run:  git submodule update --init external/SDL_net" >&2
    exit 1
fi
if [ ! -f "${SDL_STAGE}/lib/cmake/SDL3/SDL3Config.cmake" ]; then
    echo "ERROR: staged SDL3 not found. Run ./build-sdl3.sh first." >&2
    exit 1
fi

echo "==> Configuring SDL3_net"
rm -rf "${WORK_DIR}"
cmake -S "${NET_SRC}" -B "${WORK_DIR}" \
    -DCMAKE_TOOLCHAIN_FILE="${SDL_SRC}/build-scripts/cmake-toolchain-irix.cmake" \
    -DIRIX_GCC_PREFIX="${TOOL}" \
    -DCMAKE_BUILD_TYPE= \
    -DCMAKE_C_FLAGS="${OPT_FLAGS} -DNDEBUG" \
    -DCMAKE_INSTALL_PREFIX="${SDL_STAGE}" \
    -DCMAKE_INSTALL_LIBDIR=lib \
    -DSDL3_DIR="${SDL_STAGE}/lib/cmake/SDL3" \
    -DBUILD_SHARED_LIBS=OFF -DSDLNET_SAMPLES=OFF

echo "==> Building SDL3_net"
cmake --build "${WORK_DIR}" -j"${JOBS}"
cmake --install "${WORK_DIR}" >/dev/null

echo
echo "==> Done."
echo "    Static lib: ${SDL_STAGE}/lib/libSDL3_net.a"
echo "    IRIX socket deps at link time: -lsocket -lnsl (added by the game Makefile)"
