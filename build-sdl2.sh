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
#   Library/sdl2-irix tree pristine, we do this in a disposable working copy
#   instead of the original.
#
# NOTE: cross-configuring autotools cannot run target test binaries, so a few
#       ac_cv_* results are pre-seeded below. If configure still guesses wrong
#       for some check, add the corresponding ac_cv_* override here and re-run.
set -e

HERE="$(cd "$(dirname "$0")" && pwd)"
. "${HERE}/cross-env.sh"

SDL2_SRC="${SGI_ROOT}/Library/sdl2-irix"
WORK_DIR="${BUILD_ROOT}/sdl2"
WORK_SRC="${WORK_DIR}/src"

echo "==> Cleaning previous staging/work dirs"
rm -rf "${SDL2_STAGE}" "${WORK_DIR}"
mkdir -p "${SDL2_STAGE}" "${WORK_DIR}"

echo "==> Copying sdl2-irix into a disposable working tree (keeps Library/sdl2-irix pristine)"
mkdir -p "${WORK_SRC}"
tar -C "${SDL2_SRC}" \
    --exclude=./test \
    --exclude=./visualtest \
    --exclude=./wayland-protocols \
    --exclude=./android-project \
    -cf - . | tar -C "${WORK_SRC}" -xf -

echo "==> Patching IRIX N32/MIPSPro signal() prototype mismatch (target-specific, working copy only)"
# The sysroot's sys/signal.h declares signal()/sa_handler with a K&R-style
# "void (*)(void)" handler type under IRIX's default (_SGIAPI) mode, instead
# of the POSIX "void (*)(int)". The ABI is identical on MIPS (the int arg is
# passed in a register regardless of the declared prototype), so a local cast
# to the header's expected type is the standard, minimal fix used by portable
# software on IRIX -- no header/config change needed.
sed -i \
  -e 's/signal(sig, SDL_HandleSIG);/signal(sig, (void (*)(void))SDL_HandleSIG);/' \
  -e 's/action\.sa_handler = SDL_HandleSIG;/action.sa_handler = (void (*)(void))SDL_HandleSIG;/' \
  "${WORK_SRC}/src/events/SDL_quit.c"

echo "==> Patching SDL_getenv.c: missing HAVE_UNSETENV guard (fork bug, working copy only)"
# The HAVE_SETENV-less fallback path calls unsetenv() unconditionally, with no
# #if defined(HAVE_UNSETENV) guard -- unlike every other HAVE_* use in this
# file. configure correctly detects unsetenv as unavailable on this target;
# skipping the call is safe because the following putenv("name=value") call
# replaces an existing entry per POSIX semantics anyway.
sed -i \
  -e 's/^            unsetenv(name);$/#if defined(HAVE_UNSETENV)\n            unsetenv(name);\n#endif/' \
  "${WORK_SRC}/src/stdlib/SDL_getenv.c"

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
env \
  ac_cv_c_bigendian=yes \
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
