#!/bin/sh
# build-sdl2_net.sh — Stage 1b: cross-compile SDL2_net for the SGI N32 target.
#
# There is no standalone SDL2_net source tree in the repo, but the bundled net
# sources in opentyrian2000-master-esp/components/SDL3_net implement the CLASSIC
# SDL_net 2.x API (UDPpacket, SDLNet_UDP_Send/Recv, SDLNet_AllocPacket,
# SDLNet_Write16/Read16) — exactly the API opentyrian2000-master/src/network.c
# uses. The .c files use only portable SDL calls (SDL_malloc/free/memset/memcpy/
# GetError/SetError) that exist in both SDL2 and SDL3, plus plain BSD sockets.
#
# So we VENDOR a local copy, retarget its header from <SDL3/SDL.h> to SDL2, and
# cross-compile a small static libSDL2_net.a installed alongside the staged SDL2.
#
# Run AFTER build-sdl2.sh (needs the staged SDL2 headers).
set -e

HERE="$(cd "$(dirname "$0")" && pwd)"
. "${HERE}/cross-env.sh"

NET_SRC="${SGI_ROOT}/Game/opentyrian2000-master-esp/components/SDL3_net"
VENDOR="${BUILD_ROOT}/sdl2_net"

if [ ! -f "${SDL2_STAGE}/include/SDL2/SDL.h" ]; then
  echo "ERROR: staged SDL2 not found. Run ./build-sdl2.sh first."; exit 1
fi

echo "==> Vendoring SDL_net sources into ${VENDOR}"
rm -rf "${VENDOR}"
mkdir -p "${VENDOR}"
cp "${NET_SRC}/SDLnet.c" \
   "${NET_SRC}/SDLnetUDP.c" \
   "${NET_SRC}/SDLnetTCP.c" \
   "${NET_SRC}/SDLnetselect.c" \
   "${NET_SRC}/SDLnetsys.h" \
   "${NET_SRC}/SDL_net.h" \
   "${VENDOR}/"

echo "==> Retargeting header from SDL3 to SDL2"
# <SDL3/SDL.h>  ->  "SDL.h"  (resolved via -I<stage>/include/SDL2)
sed -i 's|#include <SDL3/SDL.h>|#include "SDL.h"|' "${VENDOR}/SDL_net.h"

echo "==> Cross-compiling libSDL2_net.a"
cd "${VENDOR}"
INC="-I${SDL2_STAGE}/include/SDL2 -I. -I${USRROOT}/include"
NETCFLAGS="${ABIFLAGS} -O2 -DNDEBUG ${INC}"
for f in SDLnet SDLnetUDP SDLnetTCP SDLnetselect; do
  echo "    CC  ${f}.c"
  "${CC}" ${NETCFLAGS} -c -o "${f}.o" "${f}.c"
done
"${AR}" crv libSDL2_net.a SDLnet.o SDLnetUDP.o SDLnetTCP.o SDLnetselect.o
"${RANLIB}" libSDL2_net.a

echo "==> Installing into the SDL2 staging prefix"
cp libSDL2_net.a "${SDL2_STAGE}/lib/"
cp SDL_net.h     "${SDL2_STAGE}/include/SDL2/"

echo
echo "==> Done."
echo "    Static lib: ${SDL2_STAGE}/lib/libSDL2_net.a"
echo "    Header:     ${SDL2_STAGE}/include/SDL2/SDL_net.h"
echo "    IRIX socket deps at link time: -lsocket -lnsl (added by the game Makefile)"
