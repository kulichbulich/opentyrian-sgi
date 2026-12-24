#!/bin/bash
# Compile the package's sources on the PC, to find compile errors in half a
# minute instead of two hours on the SGI.
#
#   check-on-pc.sh <tool prefix> <IRIX sysroot>/usr [work directory]
#
# Use a GCC 9.2 cross compiler, the version SGUG-RSE has. The tool prefix is
# everything before "gcc", such as /opt/irix-gcc92/bin/mips-sgi-irix6.5-
#
# The options repeat those of %build in the spec; change both together.
set -e
[ $# -ge 2 ] || { sed -n '2,11s/^# \{0,1\}//p' "$0"; exit 2; }
P=$1; SYS=$2; W=${3:-$(mktemp -d)}
here=$(cd "$(dirname "$0")" && pwd)
version=$(sed -n 's/^Version: *//p' "$here/opentyrian2000.spec")
FL="-mabi=n32 -mips3 -O3 -g"; J=$(nproc)
mkdir -p "$W"; cd "$W"; echo "in $W"
tar xf "$here/opentyrian-sgi-$version.tar.gz"; cd "opentyrian-sgi-$version"
T=$PWD/stage; mkdir -p sdl2 "$T"
tar xf "$here"/sdl2-irix-*.tar.gz -C sdl2 --strip-components=1

cd sdl2
env ac_cv_c_bigendian=yes \
	ac_cv_func_strlcpy=no ac_cv_func_strlcat=no ac_cv_func_vsscanf=no \
	ac_cv_func_copysignf=no ac_cv_func_scalbn=no ac_cv_func_scalbnf=no \
	ac_cv_func_wcslen=no ac_cv_func_wcsstr=no ac_cv_func_wcscmp=no \
	ac_cv_func_wcsncmp=no ac_cv_func__ltoa=no ac_cv_func__ultoa=no \
	ac_cv_func_iconv=no \
	CC=${P}gcc CXX=${P}g++ AR=${P}ar RANLIB=${P}ranlib LD=${P}ld NM=${P}nm \
	CFLAGS="$FL" CXXFLAGS="$FL" LDFLAGS="-mabi=n32 -L$SYS/lib32" \
	./configure --host=mips-sgi-irix6.5 --build=x86_64-pc-linux-gnu --prefix="$T" \
	--disable-dependency-tracking --disable-shared --enable-static \
	--enable-video-x11 --x-includes="$SYS/include" --x-libraries="$SYS/lib32" \
	--disable-video-opengl --disable-video-opengles --disable-video-vulkan \
	--disable-pulseaudio --disable-alsa --disable-jack --disable-esd \
	--disable-arts --disable-nas --disable-sndio --disable-pipewire \
	--disable-libsamplerate \
	--disable-dbus --disable-ime --disable-ibus --disable-fcitx > ../sdl-configure.log 2>&1
make -j$J > ../sdl-make.log 2>&1
make install > ../sdl-install.log 2>&1
cd ..

for f in SDLnet SDLnetUDP SDLnetTCP SDLnetselect; do
	${P}gcc $FL -DNDEBUG -Istage/include/SDL2 -Iexternal/sdl2_net \
		-c -o stage/$f.o external/sdl2_net/$f.c
done
${P}ar cr stage/lib/libSDL2_net.a stage/SDLnet*.o
${P}ranlib stage/lib/libSDL2_net.a
cp external/sdl2_net/SDL_net.h stage/include/SDL2/

make -j$J CC=${P}gcc OBJDUMP=true SYSROOT="$SYS" SDL2_STAGE="$T" OPT_FLAGS="-O3 -g -mips3" \
	SUBMODULE_CHECK=off PORT_VERSION=$version SDL_REVISION=check COMMIT_DATE=check \
	CONFIG_IN_CWD=0 TYRIAN_DIR=/usr/sgug/share/opentyrian2000 > game-make.log 2>&1
grep -c "warning:" sdl-make.log game-make.log || true
ls -l opentyrian2000.bin
${P}objdump -p opentyrian2000.bin | grep NEEDED
