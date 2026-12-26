#!/bin/sh
# In WSL: build/x86/check_machine and play_machine, build/arm/play_machine (static, for the board and for qemu-arm)
cd "$(dirname "$0")/.." || exit 1
build() {
    O=build/$1/machine; C=$2; F="$3 -g -std=gnu11 -Isrc/sound -Isrc/m68k -Isrc/host"; shift 3; mkdir -p $O; rm -f $O/failed
    for f in src/m68k/m68kcpu src/m68k/m68kops src/m68k/softfloat/softfloat src/sound/fast68k; do [ $O/$(basename $f).o -nt $f.c ] || $C $F -w -c $f.c -o $O/$(basename $f).o || touch $O/failed & done
    for f in src/sound/board src/sound/pcm src/machine/machine src/ppc/interp src/host/link src/host/cg bench/core_model "$@"; do $C $F -Wall -Wextra -c $f.c -o $O/$(basename $f).o || touch $O/failed & done; wait
    [ ! -e $O/failed ]
}
all() { D=build/$1/machine; for o in m68kcpu m68kops softfloat fast68k board pcm machine interp link cg core_model; do echo $D/$o.o; done; }
rm -f build/x86/check_machine build/x86/play_machine build/arm/play_machine
(build x86 gcc -O2 bench/check_machine bench/play_machine && gcc -Wl,--wrap=pcm_write,--wrap=fast_place -o build/x86/check_machine build/x86/machine/check_machine.o $(all x86) -lm -lpthread &&
    gcc -Wl,--wrap=pcm_write -o build/x86/play_machine build/x86/machine/play_machine.o $(all x86) -lm -lpthread) &
A="-marm -mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard"
build arm arm-linux-gnueabihf-gcc "-O3 $A" src/ppc/dynarec bench/play_machine && arm-linux-gnueabihf-gcc -static $A -Wl,--wrap=pcm_write -o build/arm/play_machine build/arm/machine/play_machine.o build/arm/machine/dynarec.o $(all arm) -lm -lpthread
wait
