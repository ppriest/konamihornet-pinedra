// SPDX-License-Identifier: GPL-3.0-or-later
#include "replay.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint8_t *load(const char *dir, const char *name, size_t size) {
    char p[512]; snprintf(p, sizeof p, "%s/%s", dir, name);
    FILE *f = fopen(p, "rb"); if (!f) { perror(p); exit(1); }
    uint8_t *b = malloc(size); if (fread(b, 1, size, f) != size) { fprintf(stderr, "%s: short\n", p); exit(1); }
    fclose(f); return b;
}

static uint32_t io_read(ppc_t *s, uint32_t a, uint32_t mask) {
    replay_t *r = s->host;
    if (r->live) return (a == 0x7d000000 ? 0xffffff70 : a == 0x7d000004 ? 0xff000000 : 0) & mask;
    access_t *e = &r->io[r->io_at];
    if (r->io_at >= r->nio) { r->ended = true; return 0; }
    if (e->rw != 'R' || e->addr != a || e->mask != mask) {
        if (!r->fail) fprintf(stderr, "device read %08X/%08X, MAME's access %u is %c %08X/%08X\n", a, mask, r->io_at,
                              e->rw, e->addr, e->mask);
        r->fail = true; return 0;
    }
    r->io_at++; return e->data;
}
static void io_write(ppc_t *s, uint32_t a, uint32_t v, uint32_t mask) {
    replay_t *r = s->host;
    if (a == 0x7d010004 && (mask & 0xff) && (v & 0x40)) ppc_set_ext(s, 0, 0);
    if (r->live) return;
    access_t *e = &r->io[r->io_at];
    if (r->io_at >= r->nio) { r->ended = true; return; }
    if (e->rw != 'W' || e->addr != a || e->mask != mask || ((e->data ^ v) & mask)) {
        if (!r->fail) fprintf(stderr, "device write %08X/%08X = %08X differs from MAME's access %u\n", a, mask, v, r->io_at);
        r->fail = true; return;
    }
    r->io_at++;
}
static uint64_t timebase(ppc_t *s) {
    replay_t *r = s->host;
    uint32_t v = r->tb_at < r->ntb ? r->tb[r->tb_at++] : 0;
    return (uint64_t)v << 32 | v;
}
bool is_tb_read(uint32_t i) {
    uint32_t n = (i >> 6 & 0x3e0) | (i >> 16 & 31);
    return i >> 26 == 31 && (i >> 1 & 0x3ff) == 339 && (n == 0x3cc || n == 0x3cd || n == 0x3dc || n == 0x3dd);
}

void replay_open(replay_t *r, const char *win, const char *roms, uint8_t *ram) {
    memset(r, 0, sizeof *r);
    r->prg = load(roms, "prgrom.bin", 0x200000);
    r->data = load(roms, "datarom.bin", 0x800000);
    ppc_t *s = &r->start;
    ppc_reset(s);
    char p[512]; snprintf(p, sizeof p, "%s/state.txt", win);
    FILE *f = fopen(p, "r");
    r->live = !f;
    if (f) {
        char k[32]; uint32_t v;
        while (fscanf(f, " %31[^=]=%x", k, &v) == 2) {
            if (k[0] == 'R' && k[1] >= '0' && k[1] <= '9') s->r[atoi(k + 1)] = v;
            else if (!strcmp(k, "PC")) s->pc = v;       else if (!strcmp(k, "MSR")) s->msr = v;
            else if (!strcmp(k, "CR")) ppc_set_cr(s, v); else if (!strcmp(k, "XER")) ppc_set_xer(s, v);
            else if (!strcmp(k, "LR")) s->lr = v;       else if (!strcmp(k, "CTR")) s->ctr = v;
            else if (!strcmp(k, "SRR0")) s->srr0 = v;   else if (!strcmp(k, "SRR1")) s->srr1 = v;
            else if (!strncmp(k, "SPRG", 4)) s->sprg[k[4] & 3] = v;
            else if (!strcmp(k, "EXIER")) s->exier = v; else if (!strcmp(k, "EVPR")) s->evpr = v;
        }
        fclose(f);
        s->tcr = 0x04000000;            // what the game writes; MAME does not export it
        r->ram0 = load(win, "workram.bin", PPC_RAM_SIZE);
        snprintf(p, sizeof p, "%s/io.txt", win);
        f = fopen(p, "r"); if (!f) { perror(p); exit(1); }
        char rw, nl; access_t e; uint32_t cap = 0;
        // the capture is stopped by killing MAME: a last line without its newline is cut short
        while (fscanf(f, " %c %x %x %x%c", &rw, &e.addr, &e.mask, &e.data, &nl) == 5) {
            if (r->nio == cap) r->io = realloc(r->io, (cap = cap ? cap * 2 : 4096) * sizeof *r->io);
            e.rw = (uint32_t)rw; r->io[r->nio++] = e;
        }
        fclose(f);
    }
    s->ram = ram ? ram : calloc(1, PPC_RAM_SIZE); s->prg = r->prg; s->prg_mask = 0x1fffff; s->data = r->data;
    s->io_read = io_read; s->io_write = io_write; s->timebase = timebase; s->host = r;
    replay_rewind(r);
}

void replay_rewind(replay_t *r) {
    r->cpu = r->start; r->io_at = r->irq_at = r->tb_at = 0; r->fail = r->ended = false;
    static const uint8_t zero[4096];
    for (uint32_t a = 0; a < PPC_RAM_SIZE; a += 4096) {     // only what changed: a write drops the page's translations
        const uint8_t *from = r->ram0 ? r->ram0 + a : zero;
        if (memcmp(r->cpu.ram + a, from, 4096)) memcpy(r->cpu.ram + a, from, 4096);
    }
}

bool replay_raise(replay_t *r, uint32_t vec) {
    if (vec == 0x500) { ppc_set_ext(&r->cpu, 0, 0); ppc_set_ext(&r->cpu, 0, 1); } else r->cpu.tsr |= 0x08000000;
    if (!ppc_irq_pending(&r->cpu)) return false;
    ppc_take_irq(&r->cpu);
    return true;
}

// events.bin: instruction count, interrupts, timebase reads
void replay_save_events(const replay_t *r, const char *win) {
    char p[512]; snprintf(p, sizeof p, "%s/events.bin", win);
    FILE *f = fopen(p, "wb"); if (!f) { perror(p); exit(1); }
    uint32_t h[3] = { (uint32_t)r->cpu.budget, r->nirq, r->ntb };
    fwrite(h, 4, 3, f); fwrite(r->irq, sizeof *r->irq, r->nirq, f); fwrite(r->tb, 4, r->ntb, f); fclose(f);
}
bool replay_load_events(replay_t *r, const char *win, uint32_t *insns) {
    char p[512]; snprintf(p, sizeof p, "%s/events.bin", win);
    FILE *f = fopen(p, "rb"); uint32_t h[3];
    if (!f || fread(h, 4, 3, f) != 3) return false;
    *insns = h[0]; r->nirq = h[1]; r->ntb = h[2];
    r->irq = malloc((h[1] + 1) * sizeof *r->irq); r->tb = malloc((h[2] + 1) * 4);
    bool ok = fread(r->irq, sizeof *r->irq, h[1], f) == h[1] && fread(r->tb, 4, h[2], f) == h[2];
    fclose(f); return ok;
}
