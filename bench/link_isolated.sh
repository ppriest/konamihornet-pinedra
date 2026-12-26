#!/bin/sh
# On the MiSTer: sh link_isolated.sh <link.tgz's folder> <core.rbf> [seconds]
# Vblank to commands executed right after the core's load, with every other program allowed on CPU 0 and then with none.
D=$1; R=$2; S=${3:-40}; T=/tmp/g4link; G=/tmp/g4cg; rm -rf $T; mkdir -p $T/b $T/p $G && cd $T || exit 1
tar -xzf "$D/link.tgz" && tar -xzf "$D/bench.tgz" -C b && tar -xzf "$D/play.tgz" -C p && chmod +x link_test b/time_dyn p/sound_play || exit 1
: >pids
mine() { for p in $(cat pids); do kill $p 2>/dev/null; done; : >pids; sleep 1; }
back() { rm -f $T/scan; mine; if [ -d $G/game ]; then for p in $(cat $G/game/cgroup.procs); do echo $p >$G/cgroup.procs; done; rmdir $G/game; echo -cpuset >$G/cgroup.subtree_control; umount $G; fi 2>&1; }
trap back EXIT INT TERM
load() { echo "load_core $R" >/dev/MiSTer_cmd; sleep 12; }
seen() { sleep $((S / 2)); echo "halfway:"; top -bn1 | sed -n '2p;5,9p'; }
in_game() { sh -c 'echo $$ >'$G'/game/cgroup.procs; exec "$@"' sh "$@"; }
scan() { while [ -e $T/scan ]; do find /media/fat/_Arcade -name '*.mra' 2>/dev/null | head -1500 | xargs -d '\n' cat >/dev/null 2>&1; echo 3 >/proc/sys/vm/drop_caches; done; }
scans() { touch $T/scan; scan & scan & sleep 2; }
load; echo "== after the load, as the system is"; seen & ./link_test time "$S" "$T/load.txt" 0; wait
scans; echo "== card readers, as the system is"; ./link_test time "$S" "$T/scan.txt" 0; rm $T/scan; wait
mount -t cgroup2 none $G && echo +cpuset >$G/cgroup.subtree_control && mkdir $G/game && echo 0 >$G/game/cpuset.cpus && echo 0 >$G/game/cpuset.cpus.exclusive && echo isolated >$G/game/cpuset.cpus.partition || { echo "no partition"; exit 1; }
echo "CPU 0's group: $(cat $G/game/cpuset.cpus.partition), its CPUs $(cat $G/game/cpuset.cpus.effective), the others' $(cat $G/cpuset.cpus.effective)"
load; echo "== after the load, CPU 0 the game's"; seen & in_game ./link_test time "$S" "$T/load-own.txt" 0; wait
scans; echo "== card readers, CPU 0 the game's"; in_game ./link_test time "$S" "$T/scan-own.txt" 0; rm $T/scan; wait
(cd b; in_game ./time_dyn 0 0 roms $((S * 4)) play-busy) >dyn.log 2>&1 & echo $! >>pids
(cd p; exec ./sound_play play audiocpu.bin rfsnd.bin sndlog.txt 1 93) >snd.log 2>&1 & echo $! >>pids
in_game ./link_test hog 0 & echo $! >>pids
./link_test hog 1 & echo $! >>pids
(while :; do dd if="$D/play.tgz" of=/dev/null bs=1M 2>/dev/null; echo 3 >/proc/sys/vm/drop_caches; done) & echo $! >>pids
sleep 3; echo "== everything at once, CPU 0 the game's"; seen & in_game ./link_test time "$((S * 3 / 2))" "$T/heavy-own.txt" 0
ps | grep 'time_dyn\|sound_play\|link_test hog' | grep -v grep | awk '{print $1}' >>pids
tail -n 1 snd.log; mine
tar -czf "$D/times2.tgz" load.txt scan.txt load-own.txt scan-own.txt heavy-own.txt; back; trap - EXIT; cd /; rm -rf $T $G
grep -c g4cg /proc/mounts; ps | grep 'time_dyn\|sound_play\|link_test' | grep -v grep
