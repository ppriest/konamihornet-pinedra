#!/bin/sh
# In WSL: build/arm/* for the board (static) and for qemu-arm
cd "$(dirname "$0")/.." && mkdir -p build/arm
F="-O3 -g -marm -mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard -static -Wall -Wextra"
P="src/ppc/interp.c src/ppc/dynarec.c bench/replay.c"
for t in ${*:-check_dyn}; do arm-linux-gnueabihf-gcc $F -o build/arm/$t bench/$t.c $P || exit 1; done
