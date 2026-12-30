// SPDX-License-Identifier: GPL-3.0-or-later
// The port (src/port) in real time on a model of the core, which has the SHARC's answers and the inputs of a recorded run:
//   test_port <recording folder> <roms> <sound roms> [frames]
// The writes have to be MAME's. The inputs go through the input ring, as pads, and the vblanks come 58.41 times a second.
#define _GNU_SOURCE
#include "../src/host/link.h"
#include "../src/port/input.h"
#include "../src/port/port.h"
#include "../src/sound/sound.h"
#include "core_model.h"
#include "recorded.h"
#ifdef __arm__
#include "../src/ppc/dynarec.h"
#endif
#include <time.h>

static int64_t now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000000LL + t.tv_nsec; }
static int64_t start; static uint32_t inputs;
static void idle(void) { model_step(); if (start) *link_ctrl(0x2008) = (uint32_t)((now() - start) / 17120200) & 0xffff; }
static void event(unsigned type, uint32_t v)
{
    volatile uint32_t *e = link_ctrl(0x2800 + 8 * (inputs & 255)); e[0] = v; e[1] = (inputs & 0xffff) << 16 | type << 12; *link_ctrl(0x2000) = ++inputs;
}
static void press(uint32_t in)
{
    static uint32_t was[2]; uint32_t a = ~in >> 24, b = ~in >> 16 & 0xff, s = ~in >> 8 & 0xff, now2[2];
    #define PLAYER(p, coin, service) (((p) >> 3 & 1) | ((p) >> 4 & 1) << 1 | ((p) >> 5 & 1) << 2 | ((p) >> 6 & 1) << 3 | ((p) >> 2 & 1) << 4 | ((p) >> 1 & 1) << 5 | ((p) & 1) << 6 | (uint32_t)(service) << 9 | (uint32_t)(coin) << 10 | ((p) >> 7 & 1) << 11)
    now2[0] = PLAYER(a, s >> 7 & 1, s >> 5 & 1); now2[1] = PLAYER(b, s >> 6 & 1, s >> 3 & 1);
    for (int k = 0; k < 2; k++) if (now2[k] != was[k]) event(k ? 5 : 3, was[k] = now2[k]);
}
static void drain(void) { uint32_t f = link_fence(); link_send(); link_wait(f, 1000); }
static void answers(bool poll)
{
    for (; rec_event < rec_nevents && rec_events[rec_event].key <= rec_count[0] && (int64_t)rec_events[rec_event].t16 * 16 <= machine_now(&port_machine); rec_event++) {
        uint32_t a = rec_events[rec_event].word, v = rec_events[rec_event].data;
        if (a >> 31) { if (!poll) return; model.status = v; model_step(); continue; }     // a late poll sees the last one, as on the board
        drain(); uint32_t *w = &model.shared[a >> 16 & 1][(a & 0x7fff) >> 1]; *w = a & 1 ? (*w & 0xffff0000) | (v & 0xffff) : (*w & 0xffff) | v << 16;
    }
}
static uint32_t (*io_read)(ppc_t *, uint32_t, uint32_t);
static uint32_t on_read(ppc_t *s, uint32_t a, uint32_t mask) { if (a >> 24 == 0x78) answers(a == 0x780c0000); return io_read(s, a, mask); }
static void on_write(ppc_t *s, uint32_t a, uint32_t v, uint32_t mask)
{
    static FILE *log; if (!log && getenv("WRITES")) log = fopen(getenv("WRITES"), "wb");        // as play_machine's
    if (log && rec_stream(a, mask) == 0) { uint32_t w[4] = { a, mask, v & mask, (uint32_t)(machine_now(&port_machine) >> 4) }; fwrite(w, 4, 4, log); }
    rec_write(a, v, mask, true); rec_io_write(s, a, v, mask);
}
#ifndef __arm__
static void dyn_run(ppc_t *s, int32_t k)
{
    static uint32_t last, before; s->budget = k;
    while (s->budget > 0) {
        if (ppc_irq_pending(s)) ppc_take_irq(s);
        if (s->pc == s->idle_pc) s->idle(s);
        uint32_t pc = s->pc, i = ppc_fetch(s, pc); int n = ppc_clocks(i, pc == last + 4 ? before : 0); last = pc; before = i; s->budget -= n; ppc_exec(s, i); if (!n && s->pc == pc) s->budget--;
    }
}
#endif

int main(int c, char **v)
{
    if (c < 4 || !rec_open(v[1])) return 2;
    int last = c > 4 ? atoi(v[4]) : (int)rec_nframes; if (last >= (int)rec_nframes) last = (int)rec_nframes - 1;
    static uint8_t cg[0x1000000]; for (uint32_t i = 0; i < sizeof cg; i++) cg[i] = (uint8_t)(i * 7 ^ i >> 9);
    static port_roms r; size_t ns; r.samples = rec_load(v[3], "rfsnd.bin", &ns); r.sample_bytes = (uint32_t)ns;
    r.security = rec_security(v[2]); r.prg = rec_load(v[2], "prgrom.bin", 0); r.data = rec_load(v[2], "datarom.bin", 0); r.cg = cg; r.sound_prg = rec_load(v[3], "audiocpu.bin", 0);
    if (!link_attach(model_open(), 0x40000, idle) || !port_load(&r)) return 3;
    for (uint32_t i = 0; i < sizeof cg; i += 4) if (model.cgrom[i / 4] != ((uint32_t)cg[i] << 24 | (uint32_t)cg[i + 1] << 16 | (uint32_t)cg[i + 2] << 8 | cg[i + 3])) { printf("FAIL: CG ROM word %X\n", i / 4); return 1; }
    if (!sound_start(0, -1, 0, 12000)) return 3;
    static uint32_t in[100000]; if (rec_analog) { for (int i = 0; i < last; i++) in[i] = rec_frames[i].in; rec_early = true; port_inputs = in; port_analog = rec_analog; port_input_frames = last; }
    port_reset(rec_load(v[1], "m48t58.bin", 0), dyn_run); machine_t *m = &port_machine; machine_set_clock(m, rec_clock);
    *link_ctrl(0x2010) = ((rec_frames[last].in ^ m->dips) & 0x7f) << 25;   // the DIPs, as the OSD has them
    io_read = m->cpu.io_read; m->cpu.io_read = on_read; rec_io_write = m->cpu.io_write; m->cpu.io_write = on_write;
    machine_run(m, rec_frames[0].t + 14080, dyn_run); start = now();
    port_times t; int64_t cpu = 0, waited = 0, worst = 0; uint32_t missed = 0;
    for (rec_frame = 0; rec_frame < last && !rec_bad; rec_frame++) {
        press(rec_frames[rec_frame].in); port_frame_clocks = (int)(rec_frames[rec_frame + 1].t + 14080 - m->time);
        if (!port_frame(&t)) { printf("FAIL: no vblank\n"); return 1; }
        cpu += t.cpu; waited += t.waited; missed += t.missed; if (t.cpu > worst) worst = t.cpu;
    }
    // the OSD's reset in the middle: the frame ends at once, and a new session starts the game again
    int64_t a = now(); *link_ctrl(0x3c) = 0xffffffff; bool ends = !port_frame(&t) || link_lost(); a = now() - a; m->cpu.io_read = io_read;
    bool again = link_session(); port_reset(m->nvram, dyn_run); int more = 0; while (again && more < 100 && port_frame(&t) && !link_lost()) more++;
    printf("%s: a reset ends the frame in %.1f ms; %d frames of 100 after it\n", ends && a < 50000000 && more == 100 ? "ok" : (rec_bad = true, "FAIL"), a / 1e6, more);
    // Invincibility, on the code it changes: on, off, and other code left alone
    setenv("PND_OSD_MAP", "monitor:25:1:2,invincible:28:1:2", 1); input_open(); uint8_t *code = m->cpu.ram + 0x217088; bool right = true;
    static const uint8_t WORDS[2][4] = { { 0x40, 0x82, 0, 0x14 }, { 0x60, 0, 0, 0 } };
    for (int k = 0; k < 2; k++) for (int want = 1; want >= 0; want--) {
        if (want) memcpy(code, WORDS[k], 4);
        *link_ctrl(0x2010) = (uint32_t)want << 28; right &= port_frame(&t) && code[0] == WORDS[k][0] && code[3] == (k ? 0 : want ? 0x18 : 0x14);
    }
    printf("%s: Invincibility\n", right ? "ok" : (rec_bad = true, "FAIL")); unsetenv("PND_OSD_MAP");
    sound_stats s; sound_get(&s); sound_stop(); rec_report();
    printf("%s: %d frames, %u answers of %u taken; %.2f ms a frame, %.1f at most, %.2f waiting for the SHARC or sound; %u vblanks missed; sound %u steps, %u late, %u lost\n", rec_bad ? "FAIL" : "MATCH", rec_frame, rec_event, rec_nevents,
           cpu / 1e6 / rec_frame, worst / 1e6, waited / 1e6 / rec_frame, missed, s.steps, s.late, s.lost);
    return rec_bad;
}
