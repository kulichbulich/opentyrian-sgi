#!/bin/sh
# Speed of the installed package against another binary of the game, such as the
# one from the release archive. About six minutes, nobody else on the machine.
#
#   nohup sh compare.sh <other binary> > /dev/null 2>&1 < /dev/null &
#
# Runs on the SGI, in the directory of tools/bench/ (see doc/BENCHMARK.md) with
# this script and data/ added. The end is log/done; the results are the
# "# RESULT" lines in log/. ROUNDS=1 SCALERS=2 makes a one-minute trial.
cd `dirname $0` || exit 1
other=$1; sound=SDL_AUDIODRIVER=dummy
[ -f "$other" ] || { echo "usage: compare.sh <other binary>"; exit 2; }
DISPLAY=${DISPLAY:-:0}; export DISPLAY

# The packaged game reads its settings from $XDG_CONFIG_HOME/opentyrian2000,
# not from the current directory: lead it to the ones run.sh writes.
mkdir -p log xdg; rm -f log/done
[ -h xdg/opentyrian2000 ] || ln -s ../run xdg/opentyrian2000
cp /usr/sgug/libexec/opentyrian2000/opentyrian2000.bin pkg.bin || exit 1
{ date; cksum $other pkg.bin; uptime; } > log/config.txt

for round in ${ROUNDS:-1 2 3}; do for z in ${SCALERS:-2 4}; do
	sh run.sh $round.other.$z $other $z window 5 60 $sound
	sh run.sh $round.package.$z pkg.bin $z window 5 60 $sound XDG_CONFIG_HOME=`pwd`/xdg
done; done
date > log/done
