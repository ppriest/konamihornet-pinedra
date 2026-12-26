#!/bin/sh
# In WSL: build/arm/sound_split (or build/x86 with "x86"), from the sources of MiSTer_ArcadeSoundServer (ARCSND) with its own flags.
# NOSAVE=1 LTO=-flto is the fast build; without them, arcsnd as it is. OUT: the name of the result
S="${ARCSND:-/mnt/e/MiSTer_ArcadeSoundServer}/src"; cd "$(dirname "$0")/.." || exit 1
if [ "$1" = x86 ]; then A=x86; X=l; C=; F="-O2 -w"; else A=arm; X=x; C=arm-linux-gnueabihf-; F="-O3 -w -marm -mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard"; fi
O=build/$A/sound; mkdir -p $O; M=$S/common/cpus/musashi; G="$F"; F="$F $LTO"
# Musashi saves all registers before every instruction, for bus errors, which this board does not have
cp $M/m68kcpu.c $O/m68kcpu.c; [ -z "$NOSAVE" ] || perl -0pi -e 's/for \(i = 15; i >= 0; i--\)\{\s*REG_DA_SAVE\[i\] = REG_DA\[i\];\s*\}//' $O/m68kcpu.c
for f in $O/m68kcpu $M/m68kops $M/m68kdasm $M/softfloat/softfloat src/sound/fast68k src/sound/pcm; do ${C}gcc $F -I$M -Isrc/sound -c $f.c -o $O/$(basename $f).o & done; wait
# the board and the bench without LTO, which would pass by the linker's wrapping
I="-std=c++17 -Isrc/sound -I$S/hornet -I$S/common"
for f in bench/sound_split $S/hornet/board $S/hornet/rf5c400; do ${C}g++ $G $I -c $f.cpp -o $O/$(basename $f).o & done; for f in logerror m68k_bus; do ${C}g++ $F $I -c $S/common/$f.cpp -o $O/$f.o & done; wait
${C}g++ $F -static -Wl,--wrap=m68k_execute,--wrap=_ZN7rf5c4009update_toE$X -o build/$A/${OUT:-sound_split} $O/*.o -lm
[ $A = arm ] || gcc -O1 -w -I$M -o build/x86/sound_cycles tools/sound_cycles.c $O/m68kcpu.o $O/m68kops.o $O/m68kdasm.o $O/softfloat.o -lm
