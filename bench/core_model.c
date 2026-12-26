// SPDX-License-Identifier: GPL-3.0-or-later
#define _GNU_SOURCE
#include "core_model.h"
#include "../src/host/link.h"
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>

core_model model;
static uint8_t *window; static uint32_t epoch, head, seed = 7;
static uint32_t *at(uint32_t a) { return (uint32_t *)(void *)(window + (a & 0xfffffff)); }
static uint32_t rnd(void) { return seed = seed * 1664525 + 1013904223; }

uint8_t *model_open(void)
{
    window = mmap(0, LINK_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (window == MAP_FAILED) { perror("mmap"); exit(1); }
    uint32_t *w = at(LINK_CTRL); w[0x10 / 4] = w[0xc4 / 4] = 0x544e4850; w[0x14 / 4] = 1; return window;
}
static uint32_t *word(uint32_t target, uint32_t i)
{
    switch (target) {
    case LINK_SHRAM: return &model.shared[model.bank][i % 0x4000];
    case LINK_REG: return &model.reg[i % 64];
    case LINK_TILE: return &model.tile[i % 0x8000];
    case LINK_CHAR: return &model.chars[(model.reg[0x30 / 4] & 7) * 0x10000 + i % 0x10000];
    case LINK_CGROM: return &model.cgrom[i % 0x400000];
    }
    printf("model: target %u\n", target); exit(1);
}
void model_step(void)
{
    uint32_t *c = at(LINK_CTRL), tail = c[0x30 / 4], n = c[0x24 / 4], end = tail & 0xfffff;
    if (tail >> 20 != epoch) { epoch = tail >> 20; head = model.comms = 0; model.bank = 0; c[0x8004 / 4] = 0; c[0x38 / 4] = 0; c[0x3c / 4] = epoch; return; }
    for (int k = (int)(rnd() >> 24) % 40; k && head != end; k--) {
        uint32_t *w = at(c[0x20 / 4]) + head, op = w[0] >> 24, a = w[0] >> 16 & 0xff, len = op == 0 ? 1 : op == 5 || op == 0x81 ? 3 : op == 0x80 || op == 0x82 ? 4 : 0;
        if (!len || head + len > n) { printf("model: bad command %08x at %u of %u\n", w[0], head, n); exit(1); }
        if (((end - head) & (n - 1)) < len) { printf("model: half a command at %u\n", head); exit(1); }
        if (op == 0) model.nops++;
        if (op == 5) *at(w[1]) = w[2];
        if (op == 0x80) for (uint32_t i = 0; i < w[3]; i++, model.copied++) *word(a, w[1] / 4 + i) = at(w[2])[i];
        if (op == 0x82) for (uint32_t i = 0; i < w[3]; i++) at(w[2])[i] = *word(LINK_SHRAM, w[1] / 4 + i);
        if (op == 0x81 && a >> 4 == LINK_COMM) { if (model.comm) model.comm(a & 15, w[2]); if (a & 8) model.bank = w[2] >> 24 & 1; c[0x8004 / 4] = (uint32_t)++model.comms << 16; }
        else if (op == 0x81) { uint32_t *p = word(a >> 4, w[1] / 4); model.written++; for (int b = 0; b < 4; b++) if (a >> b & 1) *p = (*p & ~(0xffu << 8 * b)) | (w[2] & 0xffu << 8 * b); }
        head += len; if (head == n) { head = 0; model.wraps++; }
    }
    c[0x38 / 4] = head; c[0x8000 / 4] = model.status;
}
