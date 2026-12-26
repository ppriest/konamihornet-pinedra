#!/bin/sh
# In WSL: sh bench/fuzz.sh [cases] [seeds...]   parallel runs under qemu-arm
cd "$(dirname "$0")/.."; n=${1:-100000}; [ $# -gt 0 ] && shift
for s in ${*:-1 2 3 4 5 6 7 8}; do qemu-arm build/arm/check_dyn fuzz $n $s > build/fuzz-$s.log 2>&1 & done; wait
for s in ${*:-1 2 3 4 5 6 7 8}; do echo "seed $s"; cat build/fuzz-$s.log; done
