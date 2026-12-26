// SPDX-License-Identifier: BSD-3-Clause
// MAME's src/mame/konami/hornet.cpp and src/devices/sound/k056800.cpp, copyright-holders:Ville Linde
#include "board.h"
#include "fast68k.h"
#include "pcm.h"
#include "m68k.h"
#include <string.h>

enum { UPDATE = BOARD_HZ / 50 };                // MAME brings its sound streams up to date 50 times a second
static uint16_t rom[0x80000], ram[0x8000];      // a megabyte each in the 68000's map, the ROM's upper half empty
static pcm chip;
static uint8_t to_sound[4], to_host[2];
static int asked, ask_on, res, running, timer_on, irq1, irq2, in_cpu;
static int64_t now, slice, timer_base, timer_n, timer_at, update_at, done;
static int32_t out[2 * (BOARD_FRAMES + PCM_PAD)]; static int frames;

static int64_t sample_at(int64_t t) { return t * 441 / 160000; }
static int64_t tick_of(int64_t n) { return (n * 160000 + 440) / 441; }
int64_t board_time(void) { return in_cpu ? slice + m68k_cycles_run() : now; }
static void lines(void) { m68k_set_irq(irq2 ? 2 : irq1 ? 1 : 0); }
static void start_timer(int64_t t) { timer_base = t; timer_n = 1; timer_at = t + tick_of(128); }
static void mix(int64_t t)
{
    int n = (int)(sample_at(t) - done); if (n <= 0) return;
    if (n > BOARD_FRAMES - frames) n = BOARD_FRAMES - frames;
    pcm_run(&chip, out + 2 * frames, n); frames += n; done = sample_at(t);
}

int board_init(const uint8_t *prog, const uint8_t *samples, uint32_t bytes)
{
    memset(rom, 0, sizeof rom); memset(ram, 0, sizeof ram); memcpy(rom, prog, 0x80000);
    memset(to_sound, 0, 4); memset(to_host, 0, 2); memset(out, 0, sizeof out);
    asked = ask_on = res = timer_on = irq1 = irq2 = in_cpu = frames = 0; now = done = 0; running = 1; update_at = UPDATE;
    if (!pcm_init(&chip, (const uint16_t *)samples, bytes / 2)) return 0;
    m68k_init(); m68k_set_cpu_type(M68K_CPU_TYPE_68000); fast_init(ram, rom); start_timer(0); m68k_pulse_reset(); lines();
    return 1;
}
void board_sndres(int run)
{
    if (run && !running) { fast_place(rom, 0); m68k_pulse_reset(); start_timer(now); }
    running = run; if (run != res) { irq1 = 0; lines(); } res = run;
}
void board_host_write(int reg, uint8_t v)
{
    if (reg < 4) to_sound[reg] = v; else if (reg == 7 && ask_on) { asked = irq2 = 1; lines(); }
}
uint8_t board_host_read(int reg) { return reg < 2 ? to_host[reg] : 0; }
void board_run(int64_t t)
{
    while (now < t) {
        int64_t next = timer_at < update_at ? timer_at : update_at; if (t < next) next = t;
        if (running && now < next) { slice = now; in_cpu = 1; int used = m68k_execute((int)(next - now)); in_cpu = 0; now += used; }
        else now = next;
        // every 128th sample
        while (now >= timer_at) { if (timer_on) { irq1 = 1; lines(); } timer_at = timer_base + tick_of(128 * ++timer_n); }
        while (now >= update_at) { mix(update_at); update_at += UPDATE; }
    }
}
const int32_t *board_take(int *n, int all)
{
    static int32_t give[2 * BOARD_FRAMES];
    if (all) mix(now);
    memcpy(give, out, frames * 8); memset(out, 0, frames * 8); *n = frames; frames = 0; return give;
}

// ---- the 68000's memory map ----
static unsigned device_read(unsigned a)
{
    unsigned r = (a & 0xfff) >> 1;
    if (a >> 12 == 0x200) { if (r == 9) mix(board_time()); return pcm_read(&chip, r); }
    return a >= 0x300000 && a < 0x300020 && (r & 7) < 4 ? to_sound[r & 7] : 0;
}
static void device_write(unsigned a, unsigned d)
{
    if (a >> 12 == 0x200) pcm_write(&chip, (a & 0xfff) >> 1, d);
    else if (a >= 0x300000 && a < 0x300020) {
        int r = a >> 1 & 7;
        if (r < 2) to_host[r] = d;
        else if (r == 4) { ask_on = d & 1; if (!ask_on) asked = irq2 = 0; else if (asked) irq2 = 1; lines(); }
    }
    else if (a == 0x500000) { timer_on = !(d & 1); fast_place(rom, timer_on); }     // the program has summed its ROM by now
    else if (a == 0x600000) { irq1 = 0; lines(); }
}
unsigned m68k_read_memory_16(unsigned a)
{
    a &= 0xfffffe; return a < 0x100000 ? rom[a >> 1] : a < 0x200000 ? ram[(a & 0xffff) >> 1] : device_read(a);
}
unsigned m68k_read_memory_8(unsigned a)
{
    unsigned w = m68k_read_memory_16(a); return a & 1 ? w & 0xff : w >> 8;
}
unsigned m68k_read_memory_32(unsigned a) { unsigned h = m68k_read_memory_16(a); return h << 16 | m68k_read_memory_16(a + 2); }
void m68k_write_memory_16(unsigned a, unsigned d)
{
    a &= 0xfffffe; if (a >> 20 == 1) ram[(a & 0xffff) >> 1] = d; else if (a >= 0x200000) device_write(a, d & 0xffff);
}
void m68k_write_memory_8(unsigned a, unsigned d)
{
    a &= 0xffffff; d &= 0xff;
    if (a >> 20 == 1) ((uint8_t *)ram)[(a & 0xffff) ^ 1] = d;
    else if (a >> 20 == 3) { if (a & 1) device_write(a & ~1u, d); }     // the K056800 is on the low byte only
    else if (a >= 0x200000) device_write(a & ~1u, a & 1 ? d : d << 8);
}
void m68k_write_memory_32(unsigned a, unsigned d) { m68k_write_memory_16(a, d >> 16); m68k_write_memory_16(a + 2, d & 0xffff); }
