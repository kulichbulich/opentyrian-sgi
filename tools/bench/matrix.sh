#!/bin/sh
# The runs behind doc/BENCHMARK.md, in interleaved rounds. Takes about half an
# hour. Leave the machine alone until log/done appears, logins included.
#
#   nohup sh matrix.sh <new binary> <old binary> > /dev/null 2>&1 < /dev/null &
#
# SDL's dummy audio driver keeps the cost of the music synthesis in the figures
# on a machine without audio hardware.
cd `dirname $0` || exit 1
new=$1; old=$2; sound=SDL_AUDIODRIVER=dummy
DISPLAY=${DISPLAY:-:0}; export DISPLAY
mkdir -p log; rm -f log/done

{
	date; uname -aR; /sbin/hinv
	/usr/bin/X11/xdpyinfo | egrep 'vendor release|dimensions|depth of root'
	grep '^:0' /var/X11/xdm/Xservers
	cksum $new $old; uptime
} > log/config.txt 2>&1

# Not "r": that is an alias in this shell.
go() { tag=$1; shift; sh run.sh $round.$tag $*; }

for round in 1 2 3; do
	for z in 1 2 3 4; do
		go new.win$z $new $z window 5 60 $sound
		[ $round = 3 ] && continue
		go soft.win$z $new $z window 5 90 $sound SGI_NO_GL_ZOOM=1
		go old.win$z $old $z window 5 220 $sound
	done
	for z in 2 3 4; do
		go new.full$z $new $z full 5 60 $sound
	done
	for z in 2 4; do
		go normal.win$z $new $z window 4 60 $sound
		go silent.win$z $new $z window 5 60 -- -s
	done
	[ $round = 3 ] && continue
	for z in 1 2 3; do
		go mode.full$z $new $z full 5 60 $sound -- --modeswitch
	done
done
date > log/done
