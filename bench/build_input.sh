#!/bin/sh
# In WSL: every game's osd.txt through the tool, then build/x86/test_input with Teraburst's places
cd "$(dirname "$0")/.." || exit 1
mkdir -p build/x86
gcc -O1 -g -fsanitize=address,undefined -std=gnu11 -Wall -Wextra -o build/x86/test_input bench/test_input.c src/port/input.c || exit 1
MEM=$(mktemp); head -c 20480 /dev/zero > $MEM
for g in gradius4 nbapbp thrilldgeu terabrst; do
    PND_OSD_MEM=$MEM PND_OSD_FORCE=1 python3 standalone/pinedra_osd.py put standalone/osd/$g.txt --rest standalone/osd/rest.txt > $MEM.out &&
    python3 standalone/pinedra_osd.py text standalone/osd/$g.txt --rest standalone/osd/rest_framework.txt > /dev/null || exit 1
    echo "$g: $(grep MAP $MEM.out)"; export "$(grep MAP $MEM.out)"
done
rm $MEM $MEM.out
build/x86/test_input
