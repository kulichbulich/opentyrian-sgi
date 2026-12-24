#!/bin/sh
# One measured run of the game's first demo. Runs on the SGI, on its own display.
#
#   run.sh <tag> <binary> <scaler 1-4> <window|full> <speed> <timeout> [VAR=value...] [-- game options]
#
# The directory of this script has to hold otkey, otmon, the binaries and data/.
# <speed> is the Game Speed setting: 4 is Normal, 5 is Pentium Hyper.
# The result is the "# RESULT" line in log/<tag>.log. See doc/BENCHMARK.md.
cd `dirname $0` || exit 1
bench=`pwd`; DISPLAY=${DISPLAY:-:0}; export DISPLAY
tag=$1; bin=$2; scale=$3; screen=$4; speed=$5; timeout=$6; shift; shift; shift; shift; shift; shift
vars=OTBENCH=1
while [ $# -gt 0 ]; do
	[ "$1" = -- ] && { shift; break; }
	vars="$vars $1"; shift
done
first=${FIRST:-100}; last=${LAST:-700}

mkdir -p log; rm -rf run; mkdir run
log=$bench/log/$tag.log
full=-1; [ $screen = full ] && full=0
{
	echo "section 'video'"
	echo "	item 'fullscreen' '$full'"
	echo "	item 'scaler' '${scale}x'"
	echo "	item 'scaling_mode' 'Center'"
} > run/opentyrian.cfg
# The game's defaults, with the speed asked for in the second byte.
printf "\001\00$speed\000\000\003\003\001\001\000\000\001\004\005\005\277\000\277\000\001\002\110\120\113\115\071\034\035\070" > run/tyrian.cfg
if [ `wc -c < run/tyrian.cfg` -ne 28 ]; then echo "tyrian.cfg came out wrong"; exit 1; fi

{ echo "# $tag: $bin ${scale}x $screen speed=$speed $vars $*"; echo "# `date`, `uptime`"; } > $log
xpid=`ps -e -o pid,comm | awk '$2 ~ /^Xsgi/ { print $1; exit }'`
cd run
env $vars $bench/$bin --data=$bench/data --fps --no-xmas $* >> $log 2>&1 &
pid=$!
$bench/otmon $log $first $last $timeout $pid $xpid > result & mon=$!

# Past the logos, then the menu's last but one item: Demo.
n=0
while [ $n -lt 20 ]; do
	sleep 1; n=`expr $n + 1`
	grep geometry $log > /dev/null && break
done
sleep 1
$bench/otkey OpenTyrian2000 space 700 space 2500 Up Up Return

wait $mon
cat result >> $log
kill -TERM $pid 2> /dev/null; sleep 2; kill -9 $pid 2> /dev/null
tail -1 $log
