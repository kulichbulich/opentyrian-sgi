#!/bin/sh
# The runs behind doc/BENCHMARK.md, in interleaved rounds. Takes about 25
# minutes. Leave the machine alone until log/done appears, logins included.
#
#   nohup sh matrix.sh <binary> [other binary] > /dev/null 2>&1 < /dev/null &
#
# The other binary is only for comparing two builds, and adds about ten minutes.
#
# SDL's dummy audio driver keeps the cost of the music synthesis in the figures
# on a machine without audio hardware.
cd `dirname $0` || exit 1
game=$1; other=$2; sound=SDL_AUDIODRIVER=dummy
DISPLAY=${DISPLAY:-:0}; export DISPLAY
mkdir -p log; rm -f log/done

{
	date; uname -aR; /sbin/hinv
	/usr/bin/X11/xdpyinfo | egrep 'vendor release|dimensions|depth of root'
	grep '^:0' /var/X11/xdm/Xservers
	cksum $game $other; uptime
} > log/config.txt 2>&1

# Not "r": that is an alias in this shell.
go() { tag=$1; shift; sh run.sh $round.$tag $*; }

for round in 1 2 3; do
	for z in 1 2 3 4; do
		go hard.win$z $game $z window 5 60 $sound
		[ $round = 3 ] && continue
		go soft.win$z $game $z window 5 90 $sound SGI_NO_GL_ZOOM=1
		[ -n "$other" ] && go other.win$z $other $z window 5 220 $sound
	done
	for z in 2 3 4; do
		go hard.full$z $game $z full 5 60 $sound
	done
	for z in 2 4; do
		go normal.win$z $game $z window 4 60 $sound
		go silent.win$z $game $z window 5 60 -- -s
	done
	[ $round = 3 ] && continue
	for z in 1 2 3; do
		go mode.full$z $game $z full 5 60 $sound -- --modeswitch
	done
done
date > log/done
