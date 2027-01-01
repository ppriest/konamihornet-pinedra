#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The SHARC's program for the start animation, assembled: python src/splash/feeder.py [listing] writes feeder.h beside it.

It takes the ARM's lists (draw.c) from the shared RAM and gives them to the Voodoo, which only the SHARC reaches. The ARM flips the
bank and writes a new number into COMM [7:0]; the program reads the list and answers with the number. A list, in the halves the SHARC reads:

  n, step, address (high, low), then n words (high, low)      written to address, address + step, ... n below 0x8000
  0x8000 + n, then n triangles                                a corner is x, y (12.4), red << 8 | green, blue << 8 | alpha
  0                                                           the end

The colours' slopes are worked out here, as a game's program does. 256 instructions are all that the boot takes.
"""
import re, sys
from pathlib import Path

COND = {'EQ': 0, 'LT': 1, 'LE': 2, 'NE': 16, 'GE': 17, 'GT': 18, '': 31}
def ureg(n): return {'R': 0, 'F': 0, 'I': 0x10, 'M': 0x20, 'L': 0x30}[n[0]] + int(n[1:])
def d(n): assert n[0] in 'RF', n; return int(n[1:])
ALU = {'R+': 0x01, 'R-': 0x02, 'COMP': 0x0a, 'PASS': 0x21, 'F+': 0x81, 'F-': 0x82, 'FLOAT': 0xca, 'RECIPS': 0xc4}
def compute(s):
    s = s.strip()
    if not s: return 0
    m = re.fullmatch(r'COMP\((\w+), (\w+)\)', s)
    if m: return ALU['COMP'] << 12 | d(m[1]) << 4 | d(m[2])
    m = re.fullmatch(r'(\w+) = (PASS|FLOAT|RECIPS) (\w+)', s)
    if m: return ALU[m[2]] << 12 | d(m[1]) << 8 | d(m[3]) << 4
    m = re.fullmatch(r'(\w+) = (\w+) ([-+*]) (\w+)', s); assert m, s
    r = d(m[1]) << 8 | d(m[2]) << 4 | d(m[4])
    if m[3] == '*': assert m[2][0] == 'F'; return 1 << 20 | 0x30 << 12 | r
    return ALU[m[2][0] + m[3]] << 12 | r
def one(s, pc, labels):
    m = re.fullmatch(r'(?:IF (\w+), )?JUMP (\w+)', s)
    if m: return 0x06 << 40 | COND[m[1] or ''] << 33 | labels[m[2]]
    m = re.fullmatch(r'DO (\w+) TIMES (\w+)', s)
    if m: return 0x0d << 40 | ureg(m[2]) << 32 | (labels[m[1]] - 1 - pc)
    m = re.fullmatch(r'(\w+) = DM\((0x\w+)\)', s)
    if m: return 0x10 << 40 | ureg(m[1]) << 32 | int(m[2], 0)
    m = re.fullmatch(r'DM\((0x\w+)\) = (\w+)', s)
    if m: return 0x11 << 40 | ureg(m[2]) << 32 | int(m[1], 0)
    m = re.fullmatch(r'(\w+) = (0x\w+|\d+)', s)
    if m: return 0x0f << 40 | ureg(m[1]) << 32 | int(m[2], 0)
    m = re.fullmatch(r'(\w+) = (FEXT|SEXT|(\w+) OR LSHIFT) (\w+) BY (\d+)(?::(\d+))?', s)
    if m:
        op, data = (0x08, int(m[5])) if m[3] else (0x10 if m[2] == 'FEXT' else 0x12, int(m[5]) | int(m[6]) << 6)
        assert not m[3] or m[3] == m[1], s
        return 0x02 << 40 | 31 << 33 | (data >> 8) << 27 | op << 16 | (data & 255) << 8 | d(m[1]) << 4 | d(m[4])
    m = re.fullmatch(r'(\w+) = (\w+)', s)
    if m: return 7 << 45 >> 1 & 0 | 0x7 << 44 | ureg(m[2]) << 36 | 31 << 31 | ureg(m[1]) << 23
    # a computation and, at the same time, a load or a store of what the register was before; then the step is added to the index
    m = re.fullmatch(r'(?:(.+?), )?(?:(\w+) = DM\(I(\d), M(\d)\)|DM\(I(\d), M(\d)\) = (\w+))', s)
    if m:
        i, k, u, w = (m[3], m[4], m[2], 0) if m[2] else (m[5], m[6], m[7], 1)
        return 2 << 45 | 1 << 44 | int(i) << 41 | int(k) << 38 | 31 << 33 | w << 31 | ureg(u) << 23 | compute(m[1] or '')
    return 0x01 << 40 | 31 << 33 | compute(s)

def channel(a, b, c, at):
    return f'''
    R1 = FEXT {a} BY {at}:8
    R8 = FEXT {b} BY {at}:8
    R9 = FEXT {c} BY {at}:8
    R8 = R8 - R1
    R9 = R9 - R1
    F1 = FLOAT R1
    F8 = FLOAT R8
    F9 = FLOAT R9
    F10 = F8 * F5, DM(I4, M1) = R1
    F15 = F9 * F14
    F10 = F10 - F15
    F10 = F9 * F13, DM(I4, M1) = R10
    F15 = F8 * F4
    F10 = F10 - F15
    DM(I4, M1) = R10'''
PROGRAM = f'''
    L0 = 0                      ; not executed: the core starts at 0x20005
    M1 = 1
    L0 = 0
    L1 = 0
    L4 = 0
    L5 = 0
    R0 = 0
    I3 = R0                     ; the last number
    R0 = 0xff
    DM(0x03400000) = R0         ; ready
wait:
    R0 = DM(0x03400000)
    R0 = FEXT R0 BY 0:8
    R1 = I3
    COMP(R0, R1)
    IF EQ, JUMP wait
    I3 = R0
    I0 = 0x00400000
next:
    R0 = DM(I0, M1)
    R0 = PASS R0
    IF EQ, JUMP end
    R1 = FEXT R0 BY 15:1
    R1 = PASS R1
    IF NE, JUMP triangles
    R2 = DM(I0, M1)
    M3 = R2
    R3 = DM(I0, M1)
    R4 = DM(I0, M1)
    R4 = R4 OR LSHIFT R3 BY 16
    I1 = R4
    DO words TIMES R0
    R3 = DM(I0, M1)
    R4 = DM(I0, M1)
    R4 = R4 OR LSHIFT R3 BY 16
    DM(I1, M3) = R4
words:
    JUMP next
end:
    R0 = I3
    DM(0x03400000) = R0
    JUMP wait
triangles:
    R0 = FEXT R0 BY 0:15
    DO drawn TIMES R0
    I5 = 0x02480002             ; the vertices, whole numbers
    R0 = DM(I0, M1)
    DM(I5, M1) = R0
    R1 = DM(I0, M1)
    DM(I5, M1) = R1
    R2 = DM(I0, M1)
    R3 = DM(I0, M1)
    R4 = DM(I0, M1)
    DM(I5, M1) = R4
    R5 = DM(I0, M1)
    DM(I5, M1) = R5
    R6 = DM(I0, M1)
    R7 = DM(I0, M1)
    R8 = DM(I0, M1)
    DM(I5, M1) = R8
    R9 = DM(I0, M1)
    DM(I5, M1) = R9
    R11 = DM(I0, M1)
    R12 = DM(I0, M1)
    R0 = SEXT R0 BY 0:16
    R1 = SEXT R1 BY 0:16
    R4 = SEXT R4 BY 0:16
    R5 = SEXT R5 BY 0:16
    R8 = SEXT R8 BY 0:16
    R9 = SEXT R9 BY 0:16
    R13 = R4 - R0               ; b - a and c - a
    R14 = R5 - R1
    R4 = R8 - R0
    R5 = R9 - R1
    F13 = FLOAT R13
    F14 = FLOAT R14
    F4 = FLOAT R4
    F5 = FLOAT R5
    F0 = F13 * F5
    F1 = F4 * F14
    F0 = F0 - F1                ; twice the area, in 256ths
    R10 = 0x40000000            ; 2.0
    F8 = RECIPS F0
    F9 = F8 * F0
    F9 = F10 - F9
    F8 = F8 * F9
    F9 = F8 * F0
    F9 = F10 - F9
    F8 = F8 * F9
    R9 = 0x41800000             ; 16.0
    F8 = F8 * F9
    F13 = F13 * F8
    F14 = F14 * F8
    F4 = F4 * F8
    F5 = F5 * F8
    I4 = 0x02480028             ; start, dX, dY of red, green, blue; behind them depth, then alpha
{channel('R2', 'R6', 'R11', 8)}
{channel('R2', 'R6', 'R11', 0)}
{channel('R3', 'R7', 'R12', 8)}
    I4 = 0x02480034
{channel('R3', 'R7', 'R12', 0)}
    DM(0x02480040) = R0         ; draw. The sign is the area's
drawn:
    JUMP next
'''
def assemble():
    lines, labels, pc = [], {}, 0x20004
    for l in PROGRAM.split('\n'):
        l = l.split(';')[0].strip()
        if l.endswith(':'): labels[l[:-1]] = pc
        elif l: lines.append((pc, l)); pc += 1
    return [(pc, l, one(l, pc, labels)) for pc, l in lines]
if __name__ == '__main__':
    code = assemble(); assert len(code) + 4 <= 256
    if len(sys.argv) > 1:
        for pc, l, w in code: print(f'{pc:06X}: {w:012X} {l}')
    words = [0] * 4 + [w for _, _, w in code]
    text = '// SPDX-License-Identifier: GPL-3.0-or-later\n// Made by feeder.py: do not edit. The SHARC\'s program, from 0x20000 on\n#include <stdint.h>\nstatic const uint64_t FEEDER[%d] = {\n' % len(words)
    for i in range(0, len(words), 8): text += '    ' + ' '.join(f'0x{w:012x},' for w in words[i:i + 8]) + '\n'
    Path(__file__).with_name('feeder.h').write_text(text + '};\n', newline='\n')
    print(len(words), 'instructions of 256')
