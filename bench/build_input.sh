#!/bin/sh
# In WSL: every game's osd.txt through the tool, then build/x86/test_input with Teraburst's places
cd "$(dirname "$0")/.." || exit 1
mkdir -p build/x86
gcc -O1 -g -fsanitize=address,undefined -std=gnu11 -Wall -Wextra -o build/x86/test_input bench/test_input.c src/port/input.c || exit 1
MEM=$(mktemp); head -c 20480 /dev/zero > $MEM
for g in gradius4 nbapbp thrilldgeu terabrst; do
    PND_OSD_MEM=$MEM PND_OSD_FORCE=1 python3 standalone/pinedra_osd.py put standalone/osd/$g.txt --rest standalone/osd/rest.txt > $MEM.out || exit 1
    cat standalone/osd/$g.border.txt standalone/osd/rest_framework.txt 2> /dev/null > $MEM.rest
    python3 standalone/pinedra_osd.py text standalone/osd/$g.txt --rest $MEM.rest > $MEM.txt || exit 1
    echo "$g: border lines $(grep -c 'O\[77\]' $MEM.txt)"
    echo "$g: $(grep MAP $MEM.out)"; export "$(grep MAP $MEM.out)"
done
rm $MEM $MEM.out $MEM.rest $MEM.txt
build/x86/test_input
