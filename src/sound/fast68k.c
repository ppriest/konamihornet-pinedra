// Made by tools/sound_cost.py from fast68k.c.in: change that file.
// SPDX-License-Identifier: GPL-3.0-or-later
// The Hornet sound program (Gradius IV, 837a08) in C, function by function. Each starts at a trap in the program's
// code (fast_place), works on the program's own RAM, and takes the cycles the program would have taken: the voices
// are updated once a round of the main loop, so the program's pace is part of the sound. A function leaves
// anything rare, and any call an interrupt might cut in two, to the program.
#include "fast68k.h"
#include "m68kcpu.h"
#include "m68kops.h"

uint16_t *fast_ram; unsigned fast_done[FAST_N], fast_left[FAST_N];
static const uint16_t *rom;

// The RAM's 68000 words are uint16_t here: a pair of bytes is the other way round, a long is two words
#define PAIR(a, b) uint8_t b, a
typedef struct { uint16_t hi, lo; } lng;
static inline uint32_t L(lng l) { return (uint32_t)l.hi << 16 | l.lo; }
static inline void SL(lng *l, uint32_t v) { l->hi = v >> 16; l->lo = v; }
static inline void *AT(uint32_t a) { return (uint8_t *)fast_ram + (a & 0xffff); }
static inline uint8_t *B(uint32_t a) { return (uint8_t *)fast_ram + ((a & 0xffff) ^ 1); }
static inline int in_ram(lng p) { return p.hi == 0x10 && !(p.lo & 1); }

enum { PITCH, CUTOFF, LEVEL, LFO_PITCH, LFO_CUTOFF, LFO_LEVEL, PAN };
typedef struct {                                // a part of a music channel, from the channel's +0x52, 0x80 bytes
    PAIR(x0, level); PAIR(new0, new1); PAIR(new2, x5);
    int16_t source[3];                          // modulation controllers
    int16_t mod[2][7], mod2[6];                 // what each adds, by the enum
    uint16_t lfo, lfo_rate; lng lfo_tick; uint16_t x3c[2];
    PAIR(x40, fixed); PAIR(x42, x43); PAIR(att, x45); PAIR(x46, pan); PAIR(x48, x49); PAIR(x4a, bend_to); PAIR(cutoff, x4d); uint16_t x4e[2];
    uint8_t depth[20];                          // 0x52: 7, 7 and 6 bytes for mod and mod2
} part;
typedef struct {                                // 0x10AA48, 32 of 32 bytes
    uint16_t x0[4]; PAIR(x8, chan); lng part; PAIR(xe, xf); PAIR(note, vel); int16_t pitch; PAIR(att, pan);
    int16_t bend, delay, pitch_now; uint16_t x1c[2];
} voice;
typedef struct {                                // 0x10AE5C, 5 of 0x202 bytes
    PAIR(id, group); PAIR(x2, x3); PAIR(x4, fade); PAIR(fade_n, fade_every); PAIR(fading, level); PAIR(level_n, level_every); PAIR(levelling, xd);
    int16_t tracks; lng x10, x14; uint16_t active; uint16_t track[];
} sequence;
typedef struct { lng last, wait, data; uint16_t xc[3]; } track;
#define VOICES ((voice *)AT(0x10aa48))
#define TICK ((lng *)AT(0x100000))
#define SEQ(n) ((sequence *)AT(0x10ae5c + (n) * 0x202))

#define T(n) USE_CYCLES(n)
#define CHIP16(a, d) m68k_write_memory_16(a, d)
#define CHIP8(a, d) m68k_write_memory_8(a, d)
// MULS: two cycles for each change of bit in the source
static inline int muls_t(int s) { unsigned x = s; return x ? 2 * (__builtin_popcount(x ^ x << 1) - (s > 0)) : 0; }
// DIVS.W by a positive constant: on overflow the dividend stays
static inline int16_t divs(int d, int m) { int q = d / m; return q == (int16_t)q ? q : d; }

static const struct where { unsigned at; void (*f)(void); } functions[FAST_N];
static uint16_t code[FAST_N];                   // the opcode under each trap
static int known;                               // the program is that one
static void leave(int f) { fast_left[f]++; REG_IR = code[f]; m68ki_instruction_jump_table[REG_IR](); }
static void done(int f, unsigned rts) { fast_done[f]++; REG_PC = rts; T(-(int)CYC_INSTRUCTION[REG_IR]); }

// 0x6A2C: one of the five sequences, in turn. Only the case of nothing due and no fade
static void sequencer(void)
{
    lng *turn = AT(0x10ae56); unsigned n = L(*turn), now = L(*TICK) << 12 & 0x7fffffff; sequence *q = SEQ(n);
    int i, tracks = 0, cost = 728; track *t = (track *)q->track;
    if (n > 4 || q->fading || q->levelling) { leave(FAST_SEQUENCER); return; }
    if (n == 4) cost += 36 - 10;
    if (q->active) {
        tracks = q->tracks > 0 ? q->tracks : 0; cost += 102;
        for (i = 0; i < tracks; i++, t++) {
            if (!L(t->data)) { cost += 222; continue; }
            if ((int)L(t->wait) <= (int)(now - L(t->last) & 0x7fffffff)) { leave(FAST_SEQUENCER); return; }
            cost += 356;
        }
    }
    if (GET_CYCLES() <= cost) { leave(FAST_SEQUENCER); return; }
    if (tracks) SL(AT(0x10b86a), 0x10ae5c + n * 0x202 + 0x1a + (tracks - 1) * 18);
    SL(AT(0x10b866), 0x10ae5c + n * 0x202); SL(turn, n == 4 ? 0 : n + 1);
    T(cost); done(FAST_SEQUENCER, 0x6edc);
}

// The scans below step over what the loop at the trap would pass by, and give the first match, the last
// turn or the end of the slice to the program. Their variables are on its stack
#define LOCAL32(o) (*(lng *)AT(REG_A[6] - (o)))
#define LOCAL8(o) (*B(REG_A[6] - (o)))
static void step_done(int f, int n) { if (n) fast_done[f]++; leave(f); }

// 0x6A78: a sequence's tracks up to one with something due
static void tracks(void)
{
    unsigned q = L(*(lng *)AT(0x10b866)), i = L(LOCAL32(8)), at = q + 0x1a + L(LOCAL32(4)), now = L(LOCAL32(12)); int n = 0, end;
    if (q >> 16 != 0x10 || (at & 1)) { leave(FAST_TRACKS); return; }
    end = ((sequence *)AT(q))->tracks;
    for (; (int)i < end; i++, at += 18, n++) {
        const track *t = AT(at); int cost = 222;
        if (L(t->data)) { if ((int)L(t->wait) <= (int)(now - L(t->last) & 0x7fffffff)) break; cost = 356; }
        if (GET_CYCLES() <= cost) break;
        T(cost);
    }
    if (n) { SL(&LOCAL32(8), i); SL(&LOCAL32(4), at - q - 0x1a); SL(AT(0x10b86a), at - 18); }
    step_done(FAST_TRACKS, n);
}
// 0x365E: the parts that play a MIDI channel
static void parts(void)
{
    unsigned at = L(LOCAL32(0x1c)); int n = 0;
    while (at >> 16 == 0x10 && LOCAL8(0x30) < 15 && *B(at + 0x3e) != LOCAL8(0x28) && GET_CYCLES() > 160) {
        LOCAL32(0x24) = LOCAL32(0x1c); REG_A[1] = at; REG_D[0] = REG_D[0] & ~0xff | *B(at + 0x3e);
        at += 0x80; REG_A[2] = at; SL(&LOCAL32(0x1c), at); LOCAL8(0x30)++; n++; T(160);
    }
    step_done(FAST_PARTS, n);
}
// 0x3722, 0x3C22 and 0x4084: the voices that play a note
static void note_scan(int f, unsigned *a1, const int *cost)
{
    const uint8_t *q = AT(L(*(lng *)AT(0x104a38))); unsigned chan = L(*(const lng *)(q + 0x210c)); int n = 0;
    while (*a1 >> 16 == 0x10 && L(LOCAL32(0x34)) < 31 && GET_CYCLES() > cost[3]) {
        const voice *v = AT(*a1); int c;
        if (v->chan != chan) c = cost[0]; else if (v->xe != LOCAL8(0x28)) c = cost[1]; else if (v->note != q[0x200d ^ 1]) c = cost[2];
        else if (f == FAST_NOTE_OFF && v->xf != 1) c = cost[3]; else break;
        *a1 += 32; SL(&LOCAL32(0x34), L(LOCAL32(0x34)) + 1); T(c); n++;
    }
    step_done(f, n);
}
static void note_on(void)
{
    static const int cost[] = {140, 172, 226, 244};
    note_scan(FAST_NOTE_ON, &REG_A[1], cost);
}
static void note_on2(void)
{
    static const int cost[] = {140, 172, 226, 244};
    note_scan(FAST_NOTE_ON2, &REG_A[1], cost);
}
static void note_off(void)
{
    static const int cost[] = {140, 172, 228, 256};
    note_scan(FAST_NOTE_OFF, &REG_A[2], cost);
}

// 0x1F50: the chip's pitch word (3-bit octave, 13-bit step) for a pitch of 1,200 steps an octave
static uint16_t chip_pitch(uint16_t p)
{
    unsigned oct = p / 1200, step = rom[(0x906a >> 1) + p % 1200];
    T(368);
    if (oct < 8) { T(218 + 2 * (8 - oct)); return step >> (8 - oct); }
    T(252); return step | (oct - 8) << 13;
}

static inline int clamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
// a controller times its depths, for each thing it moves
static int modulate(int16_t *to, int source, const uint8_t *depth, int first, int centred, const uint16_t *by, int n)
{
    int i, t = 0;
    for (i = 0; i < n; i++) {
        int d = depth[(first + i) ^ 1] - (centred >> i & 1 ? 64 : 0), m = source * d;
        to[i] = divs(i == PITCH && by[0] == 325 ? (int)((unsigned)m << 8) : m, by[i]); t += muls_t(d);
    }
    return t;
}

// 0x27AC: a voice's pitch, level, pan and filter from its part, its channel and the LFO
static void update_voice(unsigned n)
{
    static const uint16_t by0[] = {325, 41, 63, 26, 166, 126, 63}, by1[] = {81, 2687, 4063, 1733, 10724, 8127, 4063};
    voice *v = &VOICES[n]; part *p = AT(L(v->part)); const uint8_t *ch = AT(0x104a3c + v->chan * 0x1000);
    uint16_t *shadow = AT(0x100410 + n * 32); unsigned chip = 0x200800 + n * 64; int16_t lfo = p->lfo, m; int pitch, x;
    SL(AT(0x100814), chip); SL(AT(0x100810), 0x100410 + n * 32);
    T(432); if (lfo < 0) { lfo = ~lfo; T(12); } else T(10);
    T(12); if (p->new0) { p->new0 = 0; T(1792 + modulate(p->mod[0], p->source[0], p->depth, 0, 0x47, by0, 7)); } else T(10);
    T(12); if (p->new1) { p->new1 = 0; T(1768 + modulate(p->mod[1], p->source[1], p->depth, 7, 0x47, by1, 7)); } else T(10);
    T(12); if (p->new2) { p->new2 = 0; T(1556 + modulate(p->mod2, p->source[2], p->depth, 14, 0x07, by0, 6)); } else T(10);

    T(172); pitch = v->pitch + p->mod[0][PITCH] + p->mod[1][PITCH] + p->mod2[PITCH] + *(const int16_t *)(ch + 0x42);
    m = p->mod[0][LFO_PITCH] + v->bend + p->mod[1][LFO_PITCH] + p->mod2[LFO_PITCH];
    if (m) { T(114 + muls_t(m)); pitch += (int16_t)(lfo - 0x4000) * m >> 14; } else T(10);
    T(16);
    if (v->pitch_now != (int16_t)pitch) {
        v->pitch_now = pitch; T(56); x = chip_pitch(pitch); REG_D[7] = x; T(28); CHIP16(chip + 4, x); T(12);
    } else T(10);

    T(32);
    if (v->vel) {
        x = (0x1fc - v->vel - v->att - p->att - p->level - p->mod[0][LEVEL] - p->mod[1][LEVEL] - p->mod2[LEVEL]);
        x = (int16_t)((int16_t)x >> 1) + (0x7f - ch[0x44 ^ 1]) * 2;
        m = p->mod[1][LFO_LEVEL] + p->mod[0][LFO_LEVEL] + p->mod2[LFO_LEVEL]; T(320);
        if (m) { T(110 + muls_t(m)); x += lfo * m >> 16; } else T(10);
        x = (int16_t)x; T(4); if (x < 0) T(42); else { T(18); if (x > 255) T(70); else T(58); }
        shadow[3] = (shadow[3] & 0xff00) | clamp(x, 0, 255); T(92); CHIP16(chip + 16, shadow[3]); T(22);
    } else { shadow[3] |= 0xff; T(94); CHIP16(chip + 16, shadow[3]); T(12); }

    T(32);
    if (!p->pan) T(10);
    else if (T(44), !v->pan) T(10);
    else {
        T(144);
        if (*B(0x10ae50)) { shadow[1] = rom[0x9a4a >> 1]; T(68); CHIP16(chip + 12, shadow[1]); T(22); }     // mono
        else {
            x = (int16_t)((int8_t)ch[0x46 ^ 1] - 128 + v->pan + p->pan + p->mod[0][PAN] + p->mod[1][PAN]); T(14);
            if (x < 0) T(42); else { T(18); if (x > 127) T(66); else T(58); }
            shadow[1] = rom[(0x99ca >> 1) + clamp(x, 0, 127)]; T(96); CHIP16(chip + 12, shadow[1]); T(12);
        }
    }

    T(100); x = (64 - p->cutoff) * 2 - p->mod[0][CUTOFF] - p->mod[1][CUTOFF] - p->mod2[CUTOFF];
    if (!p->fixed) { x += 127 - v->vel; T(40); } else T(10);
    m = p->mod[1][LFO_CUTOFF] + p->mod[0][LFO_CUTOFF] + p->mod2[LFO_CUTOFF]; T(60);
    if (m) { T(106 + muls_t(m)); x += lfo * m >> 16; } else T(10);
    x = (int16_t)x; T(8); if (x < 1) T(38); else { T(18); if (x > 0x34f) T(70); else T(58); }
    shadow[10] = (shadow[10] & 0xfc00) | clamp(x, 1, 0x34f); T(92); CHIP16(chip + 32, shadow[10]); T(132);
}

static int voice_most(const part *p)
{
    int most = 3754 + 200;
    if (p->new0) most += 1792 + 7 * 34; if (p->new1) most += 1768 + 7 * 34; if (p->new2) most += 1556 + 6 * 34;
    return most;
}
static inline int voice_ok(unsigned n) { return n < 32 && VOICES[n].chan < 6 && in_ram(VOICES[n].part); }
static void voice_call(void)
{
    unsigned n = m68k_read_memory_32(REG_A[7] + 4);
    if (!voice_ok(n) || GET_CYCLES() <= voice_most(AT(L(VOICES[n].part)))) { leave(FAST_VOICE); return; }
    update_voice(n); T(-16); done(FAST_VOICE, 0x2ce0);
}

// 0x5E6A: the two command queues, then a voice (0x2CE2). Only with both queues empty
static void queues(void)
{
    lng *turn = AT(0x10aa3c); unsigned n = L(*turn), i;
    for (i = 0; i < 2; i++) { lng *q = AT(0x100818 + i * 0x2110 + 0x2000); if (L(q[0]) != L(q[1])) break; }
    if (i < 2 || !voice_ok(n) || GET_CYCLES() <= 1738 + voice_most(AT(L(VOICES[n].part)))) { leave(FAST_QUEUES); return; }
    SL(AT(0x104a38), 0x100818 + 0x2110); T(554);
    T(92); update_voice(n); T(26); if (n < 31) { SL(turn, n + 1); T(38); } else { SL(turn, 0); T(30); } T(56);
    T(112); done(FAST_QUEUES, 0x5fa0);
}

// 0x0E18: the PPC's commands. Only with none waiting
static void commands(void)
{
    if (L(*(lng *)AT(0x100408)) != L(*(lng *)AT(0x100404)) || GET_CYCLES() <= 216) { leave(FAST_COMMANDS); return; }
    T(216); done(FAST_COMMANDS, 0xfea);
}

// 0x2686: every fourth tick, the LFOs or the bends of half the voices
static void tick_voices(unsigned tick)
{
    static const int first[4] = {172, 202, 216, 246};
    voice *v = &VOICES[tick & 1 ? 16 : 0]; int i; T(first[tick & 3]);
    for (i = 0; i < 16; i++, v++) {
        part *p = AT(L(v->part));
        if (tick & 2) {
            T(20);
            if (v->delay) { v->delay--; T(34); }
            else { T(70); if ((int16_t)(p->bend_to - 64) > v->bend) { v->bend++; T(24); } else T(10); }
            T(16);
        } else { T(38); if (L(p->lfo_tick) != tick) { SL(&p->lfo_tick, tick); p->lfo += p->lfo_rate + 0x8ea; T(60); } else T(10); T(16); }
        T(i < 15 ? 10 : 8);
    }
    T((tick & 3) == 3 ? 112 : 122);
}
// 0x61CA: the sequences' fades
static void tick_fades(void)
{
    int i; T(104);
    for (i = 0; i < 5; i++) {
        sequence *q = SEQ(i); T(38);
        if (q->fading == 1) {
            T(42); if (--q->fade_n) T(10);
            else { q->fade_n = q->fade_every; T(52); if (q->fade >= 127) T(10); else { q->fade++; T(34); } }
        } else if (T(22), q->fading == 2) {
            T(42); if (--q->fade_n) T(10);
            else { q->fade_n = q->fade_every; T(48); if (!q->fade) T(10); else { q->fade--; T(24); } }
        } else T(18);
        T(34);
        if (q->levelling != 1) T(18);
        else {
            T(42); if (--q->level_n) T(10);
            else {
                uint8_t to = *B(0x10b86e + q->group); q->level_n = q->level_every; T(94);
                if (to > q->level) { q->level++; T(34); } else { T(14); if (to == q->level) T(10); else { q->level--; T(24); } }
            }
        }
        T(24); T(i < 4 ? 10 : 12);
    }
    T(104);
}
// 0x0FEC: the timer interrupt
static void tick(void)
{
    unsigned t = L(*TICK), i; const voice *v = &VOICES[t & 1 ? 16 : 0];
    for (i = 0; i < 16 && in_ram(v[i].part); i++);
    if (i < 16 || GET_CYCLES() <= 1106 + 16 * 192 + 5 * 636 + 100) { leave(FAST_TICK); return; }
    T(136); CHIP8(0x300001, (t & 15) | *B(0x10040c) | *B(0x10040d));
    T(46); tick_voices(t); T(38); tick_fades(); T(38);
    T(70); if (t & 0x1ff) T(66); else { T(20); CHIP8(0x480001, 0xff); T(72); }     // the watchdog
    SL(TICK, t + 1); T(40); CHIP16(0x600000, 0); T(68); done(FAST_TICK, 0x103e);
}

static const struct where functions[FAST_N] = {
    [FAST_SEQUENCER] = {0x6a2c, sequencer}, [FAST_QUEUES] = {0x5e6a, queues}, [FAST_COMMANDS] = {0xe18, commands}, [FAST_TICK] = {0xfec, tick},
    [FAST_VOICE] = {0x27ac, voice_call}, [FAST_TRACKS] = {0x6a78, tracks}, [FAST_PARTS] = {0x365e, parts}, [FAST_NOTE_ON] = {0x3722, note_on}, [FAST_NOTE_ON2] = {0x3c22, note_on2}, [FAST_NOTE_OFF] = {0x4084, note_off},
};
void fast_init(uint16_t *ram, const uint16_t *program)
{
    int i; uint32_t sum = 0; fast_ram = ram; rom = program;
    for (i = 0; i < 0x40000; i++) sum = (sum ^ program[i]) * 0x01000193u;
    known = sum == 0xbd64db3fu;
    for (i = 0; i < FAST_N; i++) { m68ki_instruction_jump_table[FAST_TRAP + i] = functions[i].f; code[i] = program[functions[i].at >> 1]; }
}
void fast_place(uint16_t *program, int on)
{
    int i; if (!known) return;
    for (i = 0; i < FAST_N; i++) program[functions[i].at >> 1] = on ? FAST_TRAP + i : code[i];
}
