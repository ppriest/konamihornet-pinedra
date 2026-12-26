#!/bin/sh
# On the MiSTer: sh machine_on_board.sh <machine.tgz's folder> [time]     no core is needed and none is touched
# The PPC side of the recorded run: the writes checked, then the time a frame takes, on the game's CPU and beside Main.
D=$1; T=/tmp/g4machine; rm -rf $T; mkdir -p $T && cd $T && tar -xzf "$D/machine.tgz" && chmod +x play_machine || exit 1
echo "core $(cat /tmp/CORENAME), $(cat /sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq) kHz"
[ "$2" = time ] || { echo "== check"; ./play_machine check rec roms sound; }
echo "== CPU 0, FIFO 10"; ./play_machine time rec roms sound 0 10 0 cpu0.txt
echo "== CPU 1, beside Main"; ./play_machine time rec roms sound 1 0 0 cpu1.txt
tar -czf "$D/machine-times.tgz" cpu0.txt cpu1.txt; cd /; rm -rf $T
