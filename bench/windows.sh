#!/bin/sh
# In WSL: every captured window through check_dyn under qemu-arm, in short and in whole-window chunks, in parallel
cd "$(dirname "$0")/.."
for w in work/win-*; do for c in 997 100000000; do qemu-arm build/arm/check_dyn $w work/roms $c > $w/dyn-$c.log 2>&1 & done; done; wait
cat work/win-*/dyn-*.log
