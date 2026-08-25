#!/bin/sh
# build-sdl2.sh — Stage 1: cross-compile the IRIX SDL2 port for the SGI N32 target.
#
# Produces a static libSDL2.a + headers under $SDL2_STAGE, which Stage 2
# (the game Makefile) links against.
#
# Backends enabled for this target:
#   video : x11      (libX11 / libXext present in the sysroot)
#   audio : dmedia   (IRIX Audio Library, src/audio/dmedia/SDL_irixaudio.c)
#   thread: pthread  (src/thread/irix is empty; libpthread present)
#   OpenGL: DISABLED (GLEW is not in the sysroot and the game uses the
#                     software renderer, so GL is unnecessary)
#
# IMPORTANT — must build IN-TREE (srcdir == builddir), not out-of-tree:
#   SDL2's public headers (include/SDL_assert.h, SDL_stdinc.h, ...) do
#   `#include "SDL_config.h"` with quotes. GCC's quote-include search checks
#   the directory of the INCLUDING file first, i.e. the source tree's own
#   include/ dir — which already has a *stale* SDL_config.h committed in the
#   repo (leftover from a previous native, non-IRIX configure run). That
#   stale copy wins over any freshly generated header placed in a separate
#   out-of-tree build directory (confirmed via `gcc -H`), silently reintroducing
#   things like HAVE_SYSCTLBYNAME=1 (macOS/BSD-only) that break the IRIX build.
#   The only fix is to let `configure` regenerate include/SDL_config.h in the
#   SAME directory the public headers live in. To keep the vendored
#   external/sdl2-irix submodule pristine, we do this in a disposable working copy
#   instead of the original.
#
# NOTE: cross-configuring autotools cannot run target test binaries, so a few
#       ac_cv_* results are pre-seeded below. If configure still guesses wrong
#       for some check, add the corresponding ac_cv_* override here and re-run.
set -e

HERE="$(cd "$(dirname "$0")" && pwd)"
. "${HERE}/cross-env.sh"

SDL2_SRC="${PROJECT_ROOT}/external/sdl2-irix"
WORK_DIR="${BUILD_ROOT}/sdl2"
WORK_SRC="${WORK_DIR}/src"

if [ ! -f "${SDL2_SRC}/configure" ]; then
    echo "ERROR: SDL2 sources not found at ${SDL2_SRC}" >&2
    echo "       The submodule is not checked out. Run:" >&2
    echo "           git submodule update --init external/sdl2-irix" >&2
    exit 1
fi

echo "==> Cleaning previous staging/work dirs"
rm -rf "${SDL2_STAGE}" "${WORK_DIR}"
mkdir -p "${SDL2_STAGE}" "${WORK_DIR}"

echo "==> Copying sdl2-irix into a disposable working tree (keeps the submodule pristine)"
mkdir -p "${WORK_SRC}"
tar -C "${SDL2_SRC}" \
    --exclude=./test \
    --exclude=./visualtest \
    --exclude=./wayland-protocols \
    --exclude=./android-project \
    -cf - . | tar -C "${WORK_SRC}" -xf -

# NOTE: this script used to `sed -i` two IRIX-specific fixes into the working
# copy at this point -- the signal()/sa_handler prototype cast in SDL_quit.c and
# the missing HAVE_UNSETENV guard in SDL_getenv.c. Both now live in the
# submodule as commits C1 and C2.
#
# That move was not cosmetic. sed exits 0 when its pattern matches nothing, so
# `set -e` above never noticed a failed patch; the getenv one was anchored with
# ^ and $ and depended on exactly twelve spaces of indentation. Any upstream
# reformatting would have silently dropped the fix, and the build would have
# gone on to fail somewhere that named neither the file nor the reason. In the
# submodule the same drift shows up as a rebase conflict instead.

cd "${WORK_SRC}"

echo "==> Configuring SDL2 for ${HOST_TRIPLET} (in-tree)"
# Pre-seeded cross results:
#   ac_cv_c_bigendian=yes     -> MIPS/IRIX is big-endian
#
#   ac_cv_func_{copysignf,scalbn,scalbnf,wcslen,wcsstr,wcscmp,wcsncmp,
#               _ltoa,_ultoa,iconv}=no
#     AC_CHECK_FUNCS is a LINK-only probe (no header included), so it reports
#     "yes" for symbols that exist in the IRIX sysroot's libc/libm even though
#     their prototypes are NOT visible under this build's default feature-test
#     macros -- every one of these produced "implicit declaration of function"
#     errors when actually compiled. All of them are guarded in SDL2's sources
#     by "#if defined(HAVE_X) ... #else <portable SDL fallback> ...", so
#     forcing these results to "no" makes SDL use its own bundled
#     implementations instead -- correct and standard for this situation, no
#     source patch needed.
#
#   ac_cv_func_{strlcpy,strlcat}=no
#     Same mechanism, DIFFERENT reason, and the more dangerous one: these two
#     compile and link perfectly well. They are in this sysroot's libc, so
#     configure is not wrong about the machine it was given -- it is wrong about
#     the machine the binary will run on. strlcpy/strlcat are late IRIX 6.5
#     additions, and the sysroot here is newer than at least one real target: a
#     binary built with HAVE_STRLCPY runs fine under the emulator and dies on an
#     older O2 with
#         rld: Fatal Error: attempted access to unresolvable symbol
#              in ./opentyrian2000.bin: strlcpy
#     IRIX's rld resolves lazily and its linker does not error on undefined
#     symbols in a dynamic executable, so nothing at build time can catch this.
#     The rule that follows: pin anything that is not in the oldest IRIX 6.5 we
#     intend to support, whatever the sysroot happens to offer. SDL's own
#     fallbacks (SDL_string.c:616, :682) are complete and byte-for-byte
#     equivalent. See tools/check-target-symbols.sh for finding the rest.
#
#   ac_cv_func_vsscanf=no
#     Same class as strlcpy, found by the test that class finally admits to: SGI
#     marks functions that may be missing from an older runtime with
#     `#pragma optional` in its headers, MIPSpro turns that into a weak
#     reference, and GCC -- which ignores the pragma -- emits a strong one that
#     rld kills the process over. Intersecting the binary's undefined symbols
#     with every `#pragma optional` name in the sysroot named strlcpy, strlcat,
#     round and roundf, all four of which were real, plus vsscanf, which has not
#     been hit yet only because nothing has called it. trunc, truncf, strtoll,
#     strtoull and the whole *f math family are NOT marked optional and are left
#     alone -- they are base API, and swapping SDL's hand-rolled parsers in for
#     them would be a behaviour change bought with nothing.
#     Re-run the intersection after any SDL change: tools/check-target-symbols.sh
env \
  ac_cv_c_bigendian=yes \
  ac_cv_func_strlcpy=no \
  ac_cv_func_strlcat=no \
  ac_cv_func_vsscanf=no \
  ac_cv_func_copysignf=no \
  ac_cv_func_scalbn=no \
  ac_cv_func_scalbnf=no \
  ac_cv_func_wcslen=no \
  ac_cv_func_wcsstr=no \
  ac_cv_func_wcscmp=no \
  ac_cv_func_wcsncmp=no \
  ac_cv_func__ltoa=no \
  ac_cv_func__ultoa=no \
  ac_cv_func_iconv=no \
  ./configure \
    --host="${HOST_TRIPLET}" \
    --build="$(sh "${WORK_SRC}/build-scripts/config.guess" 2>/dev/null || echo x86_64-pc-linux-gnu)" \
    --prefix="${SDL2_STAGE}" \
    --disable-shared \
    --enable-static \
    --enable-video-x11 \
    --x-includes="${USRROOT}/include" \
    --x-libraries="${USRROOT}/lib32" \
    --disable-video-opengl \
    --disable-video-opengles \
    --disable-video-vulkan \
    --disable-pulseaudio \
    --disable-alsa \
    --disable-jack \
    --disable-esd \
    --disable-arts \
    --disable-sndio \
    --disable-pipewire

echo "==> Building SDL2"
make -j"$(nproc)"

echo "==> Installing SDL2 into staging prefix"
make install

echo
echo "==> Done. Verify the backends that were actually enabled:"
echo "    grep -E 'SDL_AUDIO_DRIVER_DMEDIA|SDL_VIDEO_DRIVER_X11' ${SDL2_STAGE}/include/SDL2/SDL_config.h"
echo
echo "    Static lib:   ${SDL2_STAGE}/lib/libSDL2.a"
echo "    Headers:      ${SDL2_STAGE}/include/SDL2/"
echo "    sdl2-config:  ${SDL2_STAGE}/bin/sdl2-config"
