// SPDX-License-Identifier: GPL-3.0-or-later
// The 68000's cycles over the sound program, for sound_cost.py:  sound_cycles <audiocpu.bin>
// Prints each instruction's address and the cycles before it, by Musashi's tables, a conditional branch as not taken.
#include <stdio.h>
#include "m68kcpu.h"
#include "m68kops.h"
static unsigned char r[0x80000];
unsigned m68k_read_memory_8(unsigned a){return r[a&0x7ffff];} unsigned m68k_read_memory_16(unsigned a){a&=0x7ffff;return r[a]<<8|r[a+1];} unsigned m68k_read_memory_32(unsigned a){return m68k_read_memory_16(a)<<16|m68k_read_memory_16(a+2);}
void m68k_write_memory_8(unsigned a,unsigned d){} void m68k_write_memory_16(unsigned a,unsigned d){} void m68k_write_memory_32(unsigned a,unsigned d){}
unsigned m68k_read_disassembler_16(unsigned a){return m68k_read_memory_16(a);} unsigned m68k_read_disassembler_32(unsigned a){return m68k_read_memory_32(a);}
int main(int c,char**v){FILE*f=fopen(v[1],"rb");fread(r,1,sizeof r,f);for(int i=0;i<0x80000;i+=2){unsigned char x=r[i];r[i]=r[i+1];r[i+1]=x;}
 m68k_init(); m68k_set_cpu_type(M68K_CPU_TYPE_68000); m68k_pulse_reset(); long cum=0; char t[128];
 for(unsigned a=0x80;a<0x9000;){unsigned op=m68k_read_memory_16(a),n=CYC_INSTRUCTION[op],k=m68k_disassemble(t,a,M68K_CPU_TYPE_68000);
  if((op&0xf000)==0x6000&&(op>>8)>0x61)n+=(op&0xff)?CYC_BCC_NOTAKE_B:CYC_BCC_NOTAKE_W;
  if((op&0xf000)==0xe000&&(op&0xc0)!=0xc0&&!(op&0x20))n+=((((op>>9)-1)&7)+1)<<CYC_SHIFT;
  if((op&0xfb80)==0x4880&&(op&0x38))n+=__builtin_popcount(m68k_read_memory_16(a+2))<<((op&0x40)?CYC_MOVEM_L:CYC_MOVEM_W);
  printf("%05x %ld\n",a,cum);cum+=n;a+=k;}}
