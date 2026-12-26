#!/bin/sh
# On the MiSTer, with the core loaded: sh link_on_board.sh <link.tgz's folder> [seconds]
# Vblank to commands executed: alone, then beside the game's CPU work and sound, then with memory and SD card traffic too.
D=$1; S=${2:-60}; T=/tmp/g4link; rm -rf $T; mkdir -p $T/b $T/p && cd $T || exit 1
tar -xzf "$D/link.tgz" && tar -xzf "$D/bench.tgz" -C b && tar -xzf "$D/play.tgz" -C p && chmod +x link_test b/time_dyn p/sound_play || exit 1
mine() { for p in $(cat pids 2>/dev/null); do kill $p 2>/dev/null; done; rm -f pids; }
trap mine EXIT INT TERM
usb() { grep dwc2_hsotg /proc/interrupts | head -1 | awk '{print $2, $3}'; }
run() { echo "== $1"; echo "USB interrupts by CPU: $(usb)"; ./link_test time "$2" "$3" "$4"; echo "USB interrupts by CPU: $(usb)"; top -bn1 | sed -n '2p;5,10p'; }
echo "core $(cat /tmp/CORENAME), $(cat /sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq) kHz"
./link_test data 10 && ./link_test rate || exit 1
run alone "$S" alone.txt 0
(cd b && exec ./time_dyn 0 0 roms $((S * 4)) play-busy) >dyn.log 2>&1 & echo $! >>pids
(cd p && exec ./sound_play play audiocpu.bin rfsnd.bin sndlog.txt 1 93) >snd.log 2>&1 & echo $! >>pids
sleep 3; run "beside the game's CPU work and sound" "$S" game.txt 0
mine; sleep 1
(cd b && exec ./time_dyn 0 0 roms $((S * 4)) play-busy) >dyn.log 2>&1 & echo $! >>pids
(cd p && exec ./sound_play play audiocpu.bin rfsnd.bin sndlog.txt 1 93) >snd2.log 2>&1 & echo $! >>pids
(while :; do dd if="$D/play.tgz" of=/dev/null bs=1M 2>/dev/null; echo 3 >/proc/sys/vm/drop_caches; done) & echo $! >>pids
sleep 3; run "and memory and SD card traffic" "$S" heavy.txt 2
mine; tail -n 2 snd.log snd2.log
tar -czf "$D/times.tgz" alone.txt game.txt heavy.txt; cd /; rm -rf $T
