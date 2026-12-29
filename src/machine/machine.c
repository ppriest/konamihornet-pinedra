// SPDX-License-Identifier: GPL-3.0-or-later
// After MAME's src/mame/konami/hornet.cpp and konppc.cpp (Ville Linde), src/devices/machine/timekpr.cpp (smf, Aaron Giles)
// and the 4xx parts of src/devices/cpu/powerpc/ppccom.cpp (Aaron Giles).
#include "machine.h"
#include <string.h>

enum { TCR_PIE = 0x04000000, TCR_ARE = 0x00400000, TSR_PIS = 0x08000000 };
enum { CONTROL_W = 0x80, CONTROL_R = 0x40, DAY_CEB = 0x20, SECONDS_ST = 0x80 };

// ------------------------------------------------------------------------------------ clock and NVRAM
static bool bcd_inc(uint8_t *p, uint8_t mask, uint8_t min, uint8_t max)
{
    uint8_t v = *p & mask, keep = *p & (uint8_t)~mask;
    bool carry = v >= max;
    v = carry ? min : (v & 15) == 9 ? (uint8_t)(v + 7) : (uint8_t)(v + 1);
    *p = keep | v; return carry;
}
static void clock_to_ram(machine_t *m) { memcpy(m->nvram + 0x1ff8, m->clock, 8); }
static void clock_tick(machine_t *m)
{
    uint8_t *c = m->clock;
    if ((c[1] & SECONDS_ST) || (c[0] & CONTROL_W)) return;
    if (bcd_inc(c + 1, 0x7f, 0, 0x59) && bcd_inc(c + 2, 0x7f, 0, 0x59) && bcd_inc(c + 3, 0x3f, 0, 0x23)) {
        static const uint8_t days[13] = { 0x31, 0x31, 0x28, 0x31, 0x30, 0x31, 0x30, 0x31, 0x31, 0x30, 0x31, 0x30, 0x31 };
        int month = (c[6] >> 4 & 1) * 10 + (c[6] & 15), year = (c[7] >> 4) * 10 + (c[7] & 15);
        bcd_inc(c + 4, 0x07, 1, 7);
        if (bcd_inc(c + 5, 0x3f, 1, month == 2 && !(year & 3) ? 0x29 : days[month <= 12 ? month : 0]) && bcd_inc(c + 6, 0x1f, 1, 0x12)) bcd_inc(c + 7, 0xff, 0, 0x99);
    }
    if (!(c[0] & CONTROL_R)) clock_to_ram(m);
}
static void nvram_write(machine_t *m, uint32_t a, uint8_t v)
{
    if (a == 0x1ff8) {
        if ((m->clock[0] & CONTROL_W) && !(v & CONTROL_W)) memcpy(m->clock, m->nvram + 0x1ff8, 8);
        if ((m->clock[0] & CONTROL_R) && !(v & CONTROL_W)) clock_to_ram(m);
        m->clock[0] = v;
    } else if (a == 0x1ffc) m->clock[4] = (m->clock[4] & (uint8_t)~DAY_CEB) | (v & DAY_CEB);
    m->nvram[a] = v;
}
void machine_set_clock(machine_t *m, const uint8_t bcd[7]) { memcpy(m->clock + 1, bcd, 7); if (!(m->clock[0] & CONTROL_R)) clock_to_ram(m); }

// ------------------------------------------------------------------------------------- one byte devices
static uint8_t read8(machine_t *m, uint32_t a)
{
    if (a < 0x7d010000) {
        switch (a & 0xffff) {
        case 0: case 1: case 2: return m->in[a & 3];
        case 3: return 0xf0 | (m->has_security && x76_out(&m->security) ? 8 : 0) | (m->boards & BOARD_ADC ? adc_out(&m->adc) : 0);       // no JVS boards (bit 7)
        case 4: return m->dsw;
        }
        return 0;
    }
    if (a >= 0x7d020000 && a < 0x7d022000) return m->nvram[a & 0x1fff];
    if (a >= 0x7d030000 && a < 0x7d030010) return m->sound_read(m, a & 7);
    if (a >= 0x7d040000 && a < 0x7d060000 && m->boards & BOARD_LAN) return lan_read(&m->lan, a - 0x7d040000);
    return 0;
}
static void write8(machine_t *m, uint32_t a, uint8_t v)
{
    if (a >= 0x7d020000 && a < 0x7d022000) { nvram_write(m, a & 0x1fff, v); return; }
    if (a >= 0x7d030000 && a < 0x7d030010) { m->sound_write(m, a & 7, v); return; }
    if (a >= 0x7d040000 && a < 0x7d060000) { if (m->boards & BOARD_LAN) lan_write(&m->lan, a - 0x7d040000, v); return; }
    if (a == 0x7d010003 && m->has_security) x76_cs(&m->security, v >> 6 & 1);
    else if (a == 0x7d010004) {
        if (m->has_security) x76_lines(&m->security, v >> 2 & 1, v >> 1 & 1, v & 1);      // on the same lines
        else if (m->boards & BOARD_ADC) adc_lines(&m->adc, m->analog, v >> 3 & 1, v >> 2 & 1, v >> 1 & 1, v & 1);
        if (m->boards & BOARD_LAN) lan_reset(&m->lan, v >> 6 & 1);
        m->sound_write(m, 8, v);
    }
    else if (a == 0x7d010007) {
        if (v & 0x40) ppc_set_ext(&m->cpu, 0, 0);
        m->cg_board = v >> 4 & 3;
    }
}

// The serial port, to the JVS boards: none are there with the JAMMA harness, but the game asks for them, by DMA.
enum { S_STATUS, S_DIVH = 4, S_DIVL, S_CONTROL, S_RX, S_TX, S_BUFFER, SPUR = 0x08000000, SPUT = 0x04000000, SERIAL_HZ = 7372800 };
static void end_slice_at(machine_t *m, int64_t t);
static int64_t serial_char(const machine_t *m)              // clocks a character takes
{
    const uint8_t *p = m->serial;
    int64_t bits = 8 + (p[S_CONTROL] >> 3 & 1) + (p[S_CONTROL] & 1), n = 16 * bits * (((p[S_DIVH] << 8 | p[S_DIVL]) & 0xfff) + 1);
    return m->cpu.iocr & 2 ? n * MACHINE_HZ / SERIAL_HZ : n;
}
static void serial_start(machine_t *m)
{
    m->serial_at = (m->serial[S_RX] | m->serial[S_TX]) & 0x80 ? machine_now(m) + serial_char(m) : INT64_MAX;
    end_slice_at(m, m->serial_at);
}
static void serial_irqs(machine_t *m)
{
    const uint8_t *p = m->serial;
    ppc_set_internal(&m->cpu, SPUR, ((p[S_RX] & 0x60) == 0x20 && (p[0] & 0x80)) || ((p[S_RX] & 0x10) && (p[0] & 0x78)));
    ppc_set_internal(&m->cpu, SPUT, ((p[S_TX] & 0x60) == 0x20 && (p[0] & 4)) || ((p[S_TX] & 0x10) && (p[0] & 2)));
}
static void serial_tick(machine_t *m)
{
    uint8_t *p = m->serial; int ch = p[S_TX] >> 5 & 3;
    if (p[S_TX] & 0x80) {
        if (!(p[0] & 4)) p[0] = (p[0] | 4) & (uint8_t)~2; else p[0] |= 2;
        if (ch >= 2 && ppc_dma_transmit(&m->cpu, ch, &m->serial_out)) p[0] &= (uint8_t)~4;
    }
    serial_irqs(m);
}
static uint8_t serial_read(machine_t *m, uint32_t r) { return r == S_BUFFER ? 0 : r < 9 ? m->serial[r] : 0xff; }
static void serial_write(machine_t *m, uint32_t r, uint8_t v)
{
    uint8_t *p = m->serial, was = r < 9 ? p[r] : 0, on = (p[S_RX] | p[S_TX]) & 0x80;
    if (r == S_BUFFER) { m->serial_out = v; p[0] &= (uint8_t)~4; return; }
    if (r > S_BUFFER) return;
    if (r == S_STATUS) p[0] &= (uint8_t)~(v & 0xf8); else p[r] = v;
    if (((r == S_RX || r == S_TX) && on != ((p[S_RX] | p[S_TX]) & 0x80)) || ((r == S_DIVH || r == S_DIVL) && v != was) || (r == S_CONTROL && ((v ^ was) & 9))) serial_start(m);
    if (r == S_STATUS || r == S_RX || r == S_TX) serial_irqs(m);
}

// ------------------------------------------------------------------------------------------ memory map
static uint32_t io_read(ppc_t *s, uint32_t a, uint32_t mask)
{
    machine_t *m = s->host; uint32_t v = 0; m->accesses++;
    if (a >> 24 == 0x78) {
        if (m->cg_board) return 0;                      // there is only board 0
        if (a == 0x780c0000) { uint32_t v = m->cg_comm(m); m->answered |= v != 0; return v & mask; }
        return a < 0x78010000 ? m->cg_shared(m, a & 0xffff) & mask : 0;
    }
    if (a >> 24 == 0x74) {                              // the character RAM is never read
        a &= 0xffffff; if (a >= 0x80000) return m->boards & BOARD_GUNS && a < 0x80004 ? guns_answer(&m->guns, m->analog) & mask : 0;
        return (a == 0x14 ? 0x3fa : a < 0x100 ? m->cg_reg[a >> 2] : a >= 0x20000 && a < 0x40000 ? m->cg_tile[(a - 0x20000) >> 2] : 0) & mask;
    }
    bool serial = a >= 0x40000000 && a < 0x40000010;
    if (!serial && a >> 24 != 0x7d) return 0;
    for (uint32_t k = 0; k < 4; k++)
        if (mask << 8 * k >> 24) v |= (uint32_t)(serial ? serial_read(m, (a & 15) + k) : read8(m, a + k)) << (24 - 8 * k);
    return v;
}
static void io_write(ppc_t *s, uint32_t a, uint32_t v, uint32_t mask)
{
    machine_t *m = s->host; m->accesses++;
    unsigned e = (mask >> 31) << 3 | (mask >> 23 & 1) << 2 | (mask >> 15 & 1) << 1 | (mask & 1);
    v &= mask;
    if (a >> 24 == 0x78) {
        if (m->cg_board) return;
        if (a < 0x78010000) m->cg_write(m, CG_SHRAM, e, a & 0xffff, v);
        else if (a == 0x780c0000) m->cg_write(m, CG_COMM, e, 0, v);
        return;
    }
    if (a >> 24 == 0x74) {
        a &= 0xffffff;
        if (a < 0x100) { m->cg_reg[a >> 2] = (m->cg_reg[a >> 2] & ~mask) | v; m->cg_write(m, CG_REG, e, a, v); }
        else if (a >= 0x20000 && a < 0x40000) { uint32_t *w = &m->cg_tile[(a - 0x20000) >> 2]; *w = (*w & ~mask) | v; m->cg_write(m, CG_TILE, e, a - 0x20000, v); }
        else if (a >= 0x40000 && a < 0x80000) m->cg_write(m, CG_CHAR, e, a - 0x40000, v);
        else if (a == 0x80000 && e & 12) guns_command(&m->guns, (uint16_t)(v >> 16));
        return;
    }
    bool serial = a >= 0x40000000 && a < 0x40000010;
    if (!serial && a >> 24 != 0x7d) return;
    for (uint32_t k = 0; k < 4; k++) if (e >> (3 - k) & 1) {
        uint8_t b = (uint8_t)(v >> (24 - 8 * k));
        if (serial) serial_write(m, (a & 15) + k, b); else write8(m, a + k, b);
    }
}

// ------------------------------------------------------------------------------------------------ time
static uint64_t timebase(ppc_t *s) { return (uint64_t)machine_now(s->host); }

static void end_slice_at(machine_t *m, int64_t t)
{
    int64_t left = t - machine_now(m); if (left < 0) left = 0;
    if (left < m->cpu.budget) { m->slice -= m->cpu.budget - (int32_t)left; m->cpu.budget = (int32_t)left; }
}
void machine_skip(machine_t *m, int64_t to)
{
    int64_t by = to - machine_now(m); if (by > m->cpu.budget) by = m->cpu.budget;
    if (by > 0) { m->cpu.budget -= (int32_t)by; m->waited += (uint64_t)by; }
}
// The program's loop until the next vblank. It looks at RAM that only interrupts change, and at queues whose work goes to
// a device: once round with the same registers and no device in between, and only an interrupt can end it.
// 0: a program not seen before, which runs without.
typedef struct { uint32_t sum, wait; unsigned boards; uint32_t size; uint8_t dips; } program;
static const program *find_program(const uint8_t *prg)
{
    enum { MB = 0x100000 };
    static const program other = { 0, 0, 0, 2 * MB, 0x7b }, known[] = {
        { 0xcea8d7aa, 0x802024e8, 0, 2 * MB, 0x7b },            // Gradius IV, 837c01
        { 0x9d190387, 0x801bc194, 0, 2 * MB, 0x7b },            // NBA Play By Play, 778b01
        { 0xbd04acc1, 0x800022b0, BOARD_LAN | BOARD_ADC, 2 * MB, 0x3f },             // Thrill Drive, 713ab01
        { 0x5d0fa862, 0x8000244c, BOARD_GUNS | BOARD_ADC, 4 * MB, 0x7f },            // Teraburst, 715l02 and 715l03
        { 0xad3a99e8, 0, BOARD_GUNS | BOARD_ADC, 4 * MB, 0x7f },            // the same, 715a02 and 715a03
    };
    uint32_t sum = 0x811c9dc5; const uint32_t *w = (const uint32_t *)(const void *)prg;
    for (int i = 0; i < 0x80000; i++) sum = (sum ^ w[i]) * 0x01000193;
    for (unsigned i = 0; i < sizeof known / sizeof *known; i++) if (known[i].sum == sum) return &known[i];
    return &other;
}
static void idle(ppc_t *s)
{
    machine_t *m = s->host;
    if (m->accesses == m->idle_accesses && !memcmp(s->r, m->idle_r, sizeof s->r)) { machine_skip(m, INT64_MAX); return; }
    m->idle_accesses = m->accesses; memcpy(m->idle_r, s->r, sizeof s->r);
}
static void pit_start(machine_t *m, int64_t now) { m->pit_at = (m->cpu.tcr & TCR_PIE) && m->cpu.pit ? now + m->cpu.pit + 1 : INT64_MAX; }
static void timer_changed(ppc_t *s, bool pit)
{
    machine_t *m = s->host; bool on = s->tcr & TCR_PIE;
    if (!pit && on == (m->pit_at != INT64_MAX)) return;
    pit_start(m, machine_now(m)); end_slice_at(m, m->pit_at);
}
void machine_events(machine_t *m)
{
    while (m->time >= m->second_at) { clock_tick(m); m->second_at += MACHINE_HZ; }
    while (m->time >= m->serial_at) { serial_tick(m); m->serial_at += serial_char(m); }
    while (m->time >= m->pit_at) {
        m->cpu.tsr |= TSR_PIS;
        if (m->cpu.tcr & TCR_ARE) pit_start(m, m->pit_at); else m->pit_at = INT64_MAX;
    }
}
void machine_run(machine_t *m, int64_t until, void (*run)(ppc_t *, int32_t))
{
    while (m->time < until) {
        int64_t t = until; if (m->pit_at < t) t = m->pit_at;
        if (m->second_at < t) t = m->second_at;
        if (m->serial_at < t) t = m->serial_at;
        if (t > m->time) {
            m->slice = m->cpu.budget = t - m->time > 1 << 30 ? 1 << 30 : (int32_t)(t - m->time);
            run(&m->cpu, m->slice);
            m->time = machine_now(m); m->slice = m->cpu.budget = 0;
        }
        machine_events(m);
    }
}
void machine_security(machine_t *m, const uint8_t image[X76_IMAGE]) { x76_init(&m->security, image); m->has_security = true; }
// Teraburst starts a scene at its first vblank, loaded or not; a Voodoo without its video timing gives none
void machine_vblank(machine_t *m) { if (m->answered || !(m->boards & BOARD_GUNS)) ppc_set_ext(&m->cpu, 0, 1); }

void machine_init(machine_t *m, uint8_t *ram, const uint8_t *prg, const uint8_t *data, const uint8_t *nvram)
{
    memset(m, 0, sizeof *m); ppc_reset(&m->cpu); memset(ram, 0, PPC_RAM_SIZE);
    m->cpu.ram = ram; m->cpu.prg = prg; m->cpu.data = data; m->cpu.host = m;
    m->cpu.io_read = io_read; m->cpu.io_write = io_write; m->cpu.timebase = timebase; m->cpu.timer_changed = timer_changed;
    const program *p = find_program(prg); m->cpu.idle_pc = p->wait; m->cpu.idle = idle; m->cpu.prg_mask = p->size - 1; m->boards = p->boards; m->answered = false; lan_init(&m->lan);
    memcpy(m->nvram, nvram, MACHINE_NVRAM);
    memset(m->in, 0xff, 3); m->dsw = m->dips = p->dips; m->serial[0] = 6;
    m->pit_at = m->serial_at = INT64_MAX; m->second_at = MACHINE_HZ;
}
