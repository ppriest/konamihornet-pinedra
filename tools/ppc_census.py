#!/usr/bin/env python3
"""Static census of the program image in work RAM (0x200000-0x2dffff) and the sampled hot functions."""
import bisect, struct, re, math, zipfile
from collections import Counter
W="work/iface-attract/wram_3000.bin"; B,E=0x200000,0x2e0000
d=open(W,"rb").read(); w=struct.unpack(f">{(E-B)//4}I",d[B:E])
op=lambda x:x>>26; xo=lambda x:(x>>1)&0x3ff
C=Counter(); tgt=set()
for i,x in enumerate(w):
    a=B+4*i
    if op(x)==18 and x&3==1:
        t=x&0x3fffffc; t-=(t&0x2000000)<<1; t+=a
        if B<=t<E: tgt.add(t)
        C["bl"]+=1
    if x==0x4e800020: C["blr"]+=1
    if x==0x4e800420: C["bctr"]+=1
    if x==0x4e800421: C["bctrl"]+=1
    if x&~1==0x4e800020 and x&1: C["blrl"]+=1
    if op(x) in (46,47): C["lmw/stmw"]+=1
    if op(x) in range(48,56) or op(x) in (59,63): C["fpu opcode"]+=1
    if op(x)==17 and x&2: C["sc"]+=1
    if op(x)==31:
        n={982:"icbi",454:"iccci",323:"mfdcr",451:"mtdcr",20:"lwarx",597:"lswi",725:"stswi",533:"lswx",661:"stswx",470:"dcbi",86:"dcbf",54:"dcbst",1014:"dcbz",146:"mtmsr",534:"lwbrx",662:"stwbrx",491:"divw",459:"divwu"}.get(xo(x))
        if n: C[n]+=1
    if op(x)==19 and xo(x) in (50,51): C["rfi/rfci"]+=1
print("words",len(w),"nonzero",sum(1 for x in w if x),dict(C),"distinct bl targets",len(tgt))
starts=sorted(tgt); hot=Counter(); tot=0
for r in("attract","play"):
    for l in open(f"work/iface-{r}/pcs.txt"):
        p,n=l.split(); p=int(p,16)&0x3fffff; n=int(n); tot+=n; hot[starts[bisect.bisect_right(starts,p)-1]]+=n
print("functions sampled",len(hot)); c=0
for i,(f,n) in enumerate(hot.most_common(25)):
    c+=n; print(f"{f+0x80000000:08x} {100*n/tot:5.1f}% cum {100*c/tot:5.1f}%")
print("strings",[s.decode() for s in re.findall(rb"[ -~]{8,}",d[B:0x400000]) if re.search(rb"(?i)gcc|gnu|diab|copyright|\(c\)|compil|metaware|high c|konami|version|kernel|\$Id",s)][:40])
rom=zipfile.ZipFile("F:/Emulation/roms/MAME ROMs/gradius4.zip").read("837c01.27p")
for o in range(0,len(rom),0x20000):
    b=rom[o:o+0x20000]; k=Counter(b); print(hex(o),f"{-sum(v/len(b)*math.log2(v/len(b)) for v in k.values()):.2f}",end=" ")
sw=b"".join(rom[i:i+2][::-1] for i in range(0,len(rom),2))
for a in (0x202000,0x230000,0x2a0000): print("\nROM hit",hex(a),hex(rom.find(d[a:a+16])),hex(sw.find(d[a:a+16])),end="")
