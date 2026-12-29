Karl Stenerud's Musashi, github.com/kstenerud/Musashi at `313ebf1bd9f`, MIT (`readme.txt`), as MiSTer_ArcadeSoundServer has it: `m68kconf.h` set to a plain 68000, `m68kops.c` and `.h`
made by that commit's `m68kmake`.

Changed: `m68k_execute` does not copy the registers before every instruction. The copy is for bus errors, which the
Hornet sound board does not have. The FPU and the PMMU of the 68030 and 68040 are taken out, and SoftFloat with them:
the board has a 68000, and their terms do not go with the GPL (SoftFloat 2b) or are not stated (`m68kmmu.h`).
