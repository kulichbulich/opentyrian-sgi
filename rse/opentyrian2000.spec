# SGUG-RSE package of opentyrian-sgi, the IRIX port of OpenTyrian2000.
#
# SDL2 and SDL_net are linked statically on purpose. The game needs the SDL2
# fork of this port (hardware zoom on the O2, 8-bit desktops, video mode
# switching, see SDL-CHANGES.md); SGUG's SDL2 packages do not have those
# changes. Nothing is installed over them.

%global sdl2_commit 1be5825941c11759c80df25eab53406d7fea0fcc
%global sdl2_short  1be5825
%global port_name   opentyrian-sgi
%global port_date   2026-12-24
%global gamedir     %{_datadir}/%{name}

# the binary is stripped, no -debuginfo package
%global debug_package %{nil}

# IRIX's Digital Media library is not in the virtual provides of initial-sgug
%global __requires_exclude ^libdmedia\\.so

Name:           opentyrian2000
Version:        1.0
Release:        1%{?dist}
Summary:        Arcade-style vertical shooter, a port of the DOS game Tyrian 2000

# game: GPLv2+; SDL2 and SDL_net: zlib; the Tyrian 2000 data files are freeware
License:        GPLv2+ and zlib and Freeware
URL:            https://github.com/kulichbulich/opentyrian-sgi
Source0:        %{url}/archive/%{version}/%{port_name}-%{version}.tar.gz
Source1:        https://github.com/kulichbulich/sdl2-irix/archive/%{sdl2_commit}/sdl2-irix-%{sdl2_commit}.tar.gz
Source2:        opentyrian2000.sh
Source3:        README.SGUG

BuildRequires:  gcc
BuildRequires:  make
# IRIX inst products needed for the build: x_dev, dmedia_dev, gl_dev, irix_dev

Provides:       bundled(SDL2) = 2.0.14
Provides:       bundled(SDL2_net)

%description
OpenTyrian2000 is an open-source recreation of the DOS game Tyrian 2000, an
arcade-style vertical scrolling shooter. The story is set in 20,031 where you
play as Trent Hawkins, a skilled fighter-pilot employed to fight MicroSol and
save the galaxy. It has a story mode, one- and two-player arcade modes and
networked multiplayer.

This is the IRIX port. It runs on 8-bit and 24-bit desktops, uses the graphics
hardware of an O2 to enlarge the picture and works without audio hardware.
The freeware Tyrian 2000 game data are included.

%prep
%setup -q -n %{port_name}-%{version} -a 1
mv sdl2-irix-%{sdl2_commit} sdl2

# The SGUG compiler searches /usr/sgug/include and /usr/sgug/lib32 first. The
# game must be built and linked with IRIX's own X11, not with SGUG's libX11,
# also when libX11-devel is installed.
mkdir irix-include
ln -s /usr/include/X11 irix-include/X11

%build
top=$PWD
stage=$top/stage
inc="-I$top/irix-include"
libs="-L/usr/lib32 -Wl,-rpath,/usr/lib32"

# --- SDL2, static, only what the game uses. The cache variables are those of
# build-sdl2.sh: SDL's own versions replace functions that IRIX lacks or
# declares differently.
cd sdl2
env \
  ac_cv_c_bigendian=yes \
  ac_cv_func_strlcpy=no ac_cv_func_strlcat=no ac_cv_func_vsscanf=no \
  ac_cv_func_copysignf=no ac_cv_func_scalbn=no ac_cv_func_scalbnf=no \
  ac_cv_func_wcslen=no ac_cv_func_wcsstr=no ac_cv_func_wcscmp=no \
  ac_cv_func_wcsncmp=no ac_cv_func__ltoa=no ac_cv_func__ultoa=no \
  ac_cv_func_iconv=no \
  CONFIG_SHELL=%{___build_shell} \
  CFLAGS="%{optflags} $inc" CXXFLAGS="%{optflags} $inc" LDFLAGS="$libs" \
%{___build_shell} ./configure \
  --host=%{_host} --build=%{_build} \
  --prefix=$stage \
  --disable-dependency-tracking \
  --disable-shared --enable-static \
  --enable-video-x11 \
  --x-includes=$top/irix-include --x-libraries=/usr/lib32 \
  --disable-video-opengl --disable-video-opengles --disable-video-vulkan \
  --disable-pulseaudio --disable-alsa --disable-jack --disable-esd \
  --disable-arts --disable-nas --disable-sndio --disable-pipewire \
  --disable-libsamplerate \
  --disable-dbus --disable-ime --disable-ibus --disable-fcitx
make %{?_smp_mflags}
make install
cd ..

# without these the game starts, but falls back to slow or silent paths
for d in SDL_VIDEO_DRIVER_X11_SGIVC SDL_AUDIO_DRIVER_DMEDIA; do
  grep "define $d 1" $stage/include/SDL2/SDL_config.h
done
grep 'X11_DYNAMIC "libX11.so.1"' $stage/include/SDL2/SDL_config.h

# --- SDL_net, static, vendored in the port
cp -p external/sdl2_net/SDL_net.h $stage/include/SDL2/
for f in SDLnet SDLnetUDP SDLnetTCP SDLnetselect; do
  gcc %{optflags} -DNDEBUG -I$stage/include/SDL2 -Iexternal/sdl2_net \
    -c -o $stage/$f.o external/sdl2_net/$f.c
done
ar cr $stage/lib/libSDL2_net.a $stage/SDLnet*.o
ranlib $stage/lib/libSDL2_net.a

# --- the game
# SYSROOT=/usr adds -I/usr/include (ignored by gcc) and -L/usr/lib32
make %{?_smp_mflags} \
  CC="gcc $inc" OBJDUMP=true \
  ABIFLAGS="-mabi=n32 -Wl,-rpath,/usr/lib32" OPT_FLAGS="%{optflags}" \
  SYSROOT=/usr SDL2_STAGE=$stage SUBMODULE_CHECK=off \
  PORT_VERSION=%{version}-%{release} SDL_REVISION=%{sdl2_short} \
  COMMIT_DATE=%{port_date} \
  CONFIG_IN_CWD=0 TYRIAN_DIR=%{gamedir}

%install
install -d %{buildroot}%{_bindir} %{buildroot}%{_libexecdir}/%{name} \
  %{buildroot}%{gamedir}/config %{buildroot}%{_mandir}/man6 \
  %{buildroot}%{_datadir}/applications
install -m 755 opentyrian2000.bin %{buildroot}%{_libexecdir}/%{name}/
sed -e 's|@LIBEXECDIR@|%{_libexecdir}/%{name}|g' -e 's|@GAMEDIR@|%{gamedir}|g' \
  %{SOURCE2} > %{name}.sh
install -m 755 %{name}.sh %{buildroot}%{_bindir}/%{name}
install -m 644 data/tyrian2000/* %{buildroot}%{gamedir}/
install -m 644 config/*.cfg %{buildroot}%{gamedir}/config/
install -m 644 opentyrian2000-master/linux/man/%{name}.6 %{buildroot}%{_mandir}/man6/
install -m 644 opentyrian2000-master/linux/%{name}.desktop \
  %{buildroot}%{_datadir}/applications/
for s in 22 24 32 48 128; do
  d=%{buildroot}%{_datadir}/icons/hicolor/${s}x${s}/apps
  install -d $d
  install -m 644 opentyrian2000-master/linux/icons/tyrian2000-$s.png $d/%{name}.png
done
sed -e 's|@GAMEDIR@|%{gamedir}|g' %{SOURCE3} > README.SGUG
cp -p sdl2/COPYING.txt COPYING.SDL2

%files
%license opentyrian2000-master/COPYING COPYING.SDL2
%doc README.SGUG opentyrian2000-master/README opentyrian2000-master/NEWS
%{_bindir}/%{name}
%{_libexecdir}/%{name}/
%{gamedir}/
%{_mandir}/man6/%{name}.6*
%{_datadir}/applications/%{name}.desktop
%{_datadir}/icons/hicolor/*/apps/%{name}.png

%changelog
* Thu Dec 24 2026 Milan Malich - 1.0-1
- First SGUG-RSE package of opentyrian-sgi 1.0
