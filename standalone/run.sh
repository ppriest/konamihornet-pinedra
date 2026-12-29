#!/bin/sh
# run.sh <game>: the game on the Hornet core, which is loaded already. CPU 0 is the game's alone; Linux, MiSTer and the sound have CPU 1.
# Ends with 75 when the core went away. The OSD's Quit stays hidden: it is Pinedra Collection's, whose daemon shows it.
cd "$(dirname "$0")" || exit 1
G=/tmp/g4cg
[ -f "roms/$1/prgrom.bin" ] || { echo "no ROM images in $PWD/roms/$1"; exit 1; }
before() {
    for p in $(pidof gradius4 2> /dev/null); do
        case "$(readlink "/proc/$p/exe")" in */gradius4 | *"/gradius4 (deleted)") echo "$p" ;; esac
    done
}
back() { if [ -d $G/game ]; then rmdir $G/game; echo -cpuset >$G/cgroup.subtree_control; umount $G; rmdir $G; fi; }
# a game from before has lost its core and leaves by itself
i=0; while [ -n "$(before)" ] && [ $i -lt 25 ]; do sleep 0.2; i=$((i + 1)); done
[ -z "$(before)" ] || { kill $(before); sleep 1; }
i=0; while [ -d $G/game ] && [ $i -lt 15 ]; do sleep 0.2; i=$((i + 1)); done
back 2> /dev/null
trap back EXIT
trap 'kill "$game" 2> /dev/null' INT TERM
mkdir -p $G && mount -t cgroup2 none $G && echo +cpuset >$G/cgroup.subtree_control && mkdir $G/game && echo threaded >$G/game/cgroup.type
echo 0 >$G/game/cpuset.cpus; echo 0 >$G/game/cpuset.cpus.exclusive; echo isolated >$G/game/cpuset.cpus.partition
./gradius4 "$1" "$PWD/roms/$1" -g $G/game &
game=$!; wait $game; code=$?
while kill -0 $game 2> /dev/null; do wait $game; code=$?; done
exit $code
