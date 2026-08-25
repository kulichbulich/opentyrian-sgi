#!/bin/bash
# Sample the guest's executed-instruction traceback out of a running iris.
#
# iris keeps a ring buffer of the last TRACEBACK_SIZE (1M) executed
# instructions; `dt file <path> <n>` dumps it. One dump is only ~6 ms of guest
# time at ~165 MIPS, i.e. a fraction of a frame, so take several spread out over
# a while and pool them -- otherwise the profile shows whichever phase of the
# frame happened to be running.
#
# `dt` needs the executor lock, so the CPU has to be stopped for each dump:
# THE GUEST FREEZES for a few seconds per sample. Do not run this while anyone
# is using the machine.
#
# WORSE, AND THE REASON THIS WARNING IS LONG: stopping the CPU does not stop the
# wallclock the emulated HAL2 audio codec is anchored to. On resume the audio
# device believes those seconds' worth of samples are owed, so SDL's audio thread
# is re-entered back-to-back to catch up. OpenTyrian's OPL2 synthesis cannot
# produce seconds of audio in a hurry, DMEDIA_WaitDevice() therefore never gets
# to sleep, and the main thread starves -- the picture freezes while the music
# keeps coming. That state is self-sustaining; the game has to be restarted.
#
# So: expect to restart the profiled program afterwards. Watch for it with
#   printf 'perf snapshot\n' | nc 127.0.0.1 8888 | grep underruns
# taken twice -- a climbing HAL2 underrun count means the catch-up spiral. When
# the audio path is not what is being measured, profile with the game's -s flag
# and the problem disappears. For audio-inclusive profiling without any freezing,
# rebuild iris with --features developer and use `trace start <path>` instead.
#
# usage: iris-sample.sh [samples] [seconds between samples] [outdir]
set -u

SAMPLES="${1:-10}"
INTERVAL="${2:-3}"
OUTDIR="${3:-/tmp/iris-prof}"
MON_HOST="${MON_HOST:-127.0.0.1}"
MON_PORT="${MON_PORT:-8888}"
# Entries per dump. The buffer holds 1M, but dumping all of it writes ~50 MB of
# text and keeps the CPU stopped for seconds -- long enough to desynchronise the
# guest's wallclock-derived timers, which wrecks both the audio codec's backlog
# and SDL_GetTicks()-based frame pacing. 64k instructions is still a large
# sample; take more of them instead of bigger ones.
ENTRIES="${ENTRIES:-65536}"
DUMP_WAIT="${DUMP_WAIT:-1.5}"

command -v nc >/dev/null || { echo "ERROR: nc not found"; exit 1; }

# OpenBSD nc does not exit when its stdin closes -- it waits for the peer, and
# the iris monitor never hangs up. Without -N every command block ran until its
# `timeout` fired, making each sample cost 30s instead of 3s. Older netcats use
# -q 0 for the same thing; probe once.
if nc -h 2>&1 | grep -q "OpenBSD netcat"; then NC_EOF="-N"; else NC_EOF="-q0"; fi
mon() { timeout 30 nc $NC_EOF "$MON_HOST" "$MON_PORT" >/dev/null 2>&1; }

# Never leave the CPU stopped, however this script exits -- being killed between
# `stop` and `dt` otherwise freezes the guest with no hint as to why.
resume_on_exit() { { echo "start"; sleep 0.3; } | mon; }
trap resume_on_exit EXIT INT TERM

if ! printf 'perf snapshot\n' | timeout 5 nc "$MON_HOST" "$MON_PORT" 2>/dev/null | grep -q "CPU running"; then
	echo "ERROR: no iris monitor answering on $MON_HOST:$MON_PORT"
	echo "       Is the emulator running? The monitor is separate from the GDB stub."
	exit 1
fi

mkdir -p "$OUTDIR"
rm -f "$OUTDIR"/dump-*.txt

for i in $(seq 1 "$SAMPLES"); do
	f=$(printf '%s/dump-%02d.txt' "$OUTDIR" "$i")

	# One connection, commands paced so the monitor finishes each before the
	# next arrives. Keep DUMP_WAIT as small as the write allows: every tenth of a
	# second here is guest time that its wallclock-anchored timers lose.
	{
		echo "stop";              sleep 0.6
		echo "dt file $f $ENTRIES"; sleep "$DUMP_WAIT"
		echo "start";             sleep 0.6
	} | mon

	if [ -s "$f" ]; then
		printf '  sample %2d/%s: %s\n' "$i" "$SAMPLES" "$(du -h "$f" | cut -f1)"
	else
		printf '  sample %2d/%s: EMPTY -- dump failed\n' "$i" "$SAMPLES"
	fi

	[ "$i" -lt "$SAMPLES" ] && sleep "$INTERVAL"
done

# Leave the guest running whatever happens above.
{ echo "start"; sleep 0.5; } | mon

# Health check: is the guest still drawing, and is audio starving? A stalled
# REX3 GO counter with the CPU running means the profiled program is wedged (see
# the audio catch-up warning at the top) and has to be restarted -- it cannot be
# quit from its own menu any more.
snap() {
	{ printf 'perf snapshot\n'; sleep 1.5; } | timeout 20 nc $NC_EOF "$MON_HOST" "$MON_PORT" 2>/dev/null
}
field() { printf '%s\n' "$1" | sed -n "s/.*$2 \([0-9]*\).*/\1/p" | head -1; }

a=$(snap); sleep 6; b=$(snap)
run=$(printf '%s\n' "$b" | sed -n 's/.*CPU running: \([a-z]*\).*/\1/p' | head -1)
go=$(( $(field "$b" "REX3 GO:") - $(field "$a" "REX3 GO:") ))
ur=$(( $(field "$b" "underruns:") - $(field "$a" "underruns:") ))

echo
echo "Samples in $OUTDIR"
echo "  CPU running:            ${run:-?}"
echo "  REX3 draw ops in 6 s:   $go"
echo "  HAL2 underruns in 6 s:  $ur"
# Both extremes mean trouble. Healthy readings seen on this setup: tens of
# thousands of draw ops per 6 s for an idle desktop, a few million while a level
# is actually being drawn. Zero means nothing is reaching the screen; tens of
# millions means something is redrawing in a tight loop, which looks just as
# frozen from the outside.
if [ "${run:-}" = "true" ]; then
	if [ "$go" -eq 0 ] 2>/dev/null; then
		echo
		echo "  WARNING: CPU running but nothing drawn -- the profiled program is"
		echo "           wedged (audio catch-up spiral). Restart it in the guest."
	elif [ "$go" -gt 20000000 ] 2>/dev/null; then
		echo
		echo "  WARNING: $go draw ops in 6 s is far above anything healthy -- the"
		echo "           program is spinning, most likely because these pauses"
		echo "           desynchronised its SDL_GetTicks() pacing. Restart it."
	fi
fi
