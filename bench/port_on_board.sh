#!/bin/sh
# On the MiSTer: sh port_on_board.sh <folder with gradius4 and the ROM images> <core.rbf, or - for the one loaded> [seconds] [more options]
# The port on its core. CPU 0 belongs to the game's thread alone; Linux, Main and the sound thread have CPU 1.
D=$1; R=$2; S=${3:-60}; shift 3; G=/tmp/g4cg
back() { if [ -d $G/game ]; then rmdir $G/game; echo -cpuset >$G/cgroup.subtree_control; umount $G; rmdir $G; fi; }
trap back EXIT INT TERM
[ "$R" = - ] || { echo "load_core $R" >/dev/MiSTer_cmd; sleep 10; }
mkdir -p $G && mount -t cgroup2 none $G && echo +cpuset >$G/cgroup.subtree_control && mkdir $G/game && echo threaded >$G/game/cgroup.type
echo 0 >$G/game/cpuset.cpus; echo 0 >$G/game/cpuset.cpus.exclusive; echo isolated >$G/game/cpuset.cpus.partition
echo "core $(cat /tmp/CORENAME); the game's group: $(cat $G/game/cgroup.type), $(cat $G/game/cpuset.cpus.partition), CPUs $(cat $G/game/cpuset.cpus.effective); the others' $(cat $G/cpuset.cpus.effective)"
"$D/gradius4" "$D" -g $G/game -t "$S" -l "$D/frames.txt" "$@"; echo "ended with $?"
