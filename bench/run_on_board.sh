#!/bin/sh
# On the MiSTer: sh /media/fat/games/gradius4-bench/run.sh   (under a minute; leaves the running core alone)
# Times the dynarec beside whatever is running, scheduled as the Pinedra games are, into result.txt here.
D=$(cd "$(dirname "$0")" && pwd); T=/tmp/gradius4-bench
W="${*:-play-busy attract-busy stage-copy play late-busy late-busy2 late-15k play-15k}"
rm -rf $T; mkdir -p $T && tar -xzf "$D/bench.tgz" -C $T && cd $T && chmod +x time_dyn || exit 1
state() { echo "$1: core $(cat /tmp/CORENAME 2>/dev/null), load $(cat /proc/loadavg)"; top -bn1 2>/dev/null | sed -n '2p;5,9p'; ps | grep '[.]/arcsnd$' || echo 'no sound server'; }
{
  C=$(cat /tmp/CORENAME 2>/dev/null)
  echo "clock $(cat /sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq 2>/dev/null)"; state before
  echo "== CPU 0, FIFO 10 (the game thread's place)"; ./time_dyn 0 10 roms 2 $W
  echo "== CPU 1, nice -10 (beside Main)";            ./time_dyn 1 0 roms 2 $W
  state after
  [ "$C" = "$(cat /tmp/CORENAME 2>/dev/null)" ] && echo "same core throughout" || echo "THE CORE CHANGED DURING THE RUN: not valid"
} 2>&1 | tee "$D/result.txt"
rm -rf $T
