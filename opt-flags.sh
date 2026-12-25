#!/bin/sh
# opt-flags.sh <compiler> -- print the optimisation flags of a release build.
#
# The one place for all three stages: cross-env.sh asks it for SDL2 and SDL_net,
# the Makefile for the game. OPT_FLAGS overrides it, in the environment of the two
# scripts and on make's command line.
#
# The fast set needs link-time optimisation and was measured with GCC 16.2 of
# SGI_Toolchain only (README.md, "Performance"), so anything older or without LTO
# gets the plain -O2 that release 1.0 was built with. -funroll-loops is what
# helps; -O3 without it is no faster than -O2. MIPS III on purpose: MIPS IV was no
# faster on an O2 and does not run on an R4x00 Indy.
major=$("$1" -dumpversion 2>/dev/null | cut -d. -f1)
case $("$1" -print-prog-name=lto1 2>/dev/null) in
/*) lto=1 ;;
*)  lto=0 ;;    # GCC without it just repeats the name
esac

if [ "${major:-0}" -ge 16 ] && [ $lto = 1 ]; then
    echo "-march=mips3 -mtune=r5000 -fno-schedule-insns -mno-shared -flto -ffp-contract=off -mno-branch-likely -O3 -funroll-loops"
else
    echo "-O2"
fi
