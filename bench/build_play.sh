#!/bin/sh
# In WSL: build/arm/sound_play, or build/x86/sound_play with "x86": the port's sound and nothing of the server's
cd "$(dirname "$0")/.." || exit 1
if [ "$1" = x86 ]; then A=x86; C=gcc; F="-O2"; else A=arm; C=arm-linux-gnueabihf-gcc; F="-O3 -marm -mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard -static"; fi
O=build/$A/play; mkdir -p $O; F="$F -flto -Isrc/sound -Isrc/m68k"
for f in src/m68k/m68kcpu src/m68k/m68kops src/m68k/softfloat/softfloat src/sound/fast68k; do $C $F -w -c $f.c -o $O/$(basename $f).o & done
for f in src/sound/board src/sound/pcm src/sound/resample src/sound/sound bench/sound_play; do $C $F -Wall -Wextra -c $f.c -o $O/$(basename $f).o & done; wait
$C $F -flto=auto -o build/$A/sound_play $O/*.o -lm -lpthread
