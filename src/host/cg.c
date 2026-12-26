// SPDX-License-Identifier: GPL-3.0-or-later
#include "cg.h"
#include "link.h"
#include <string.h>

enum { BUFFERS = 4, BUFFER = 0x100000 };
typedef struct { int target; uint32_t *copy; uint8_t *mark; uint32_t lo, hi; } area;    // words lo to hi - 1 have marks
static uint32_t ram[0x4000 + 0x8000 + 0x10000]; static uint8_t marks[sizeof ram / 4];   // which bytes are to go
static area areas[3] = { { LINK_SHRAM, ram, marks, 0, 0 }, { LINK_TILE, ram + 0x4000, marks + 0x4000, 0, 0 }, { LINK_CHAR, ram + 0xc000, marks + 0xc000, 0, 0 } };
static uint32_t used, fences[BUFFERS]; static int buffer; static uint16_t comms;
cg_counts cg_stats;

static void next_buffer(void)
{
    fences[buffer] = link_fence(); link_send(); buffer = (buffer + 1) % BUFFERS; used = 0;
    if (!link_done(fences[buffer])) { cg_stats.waits++; link_wait(fences[buffer], 1000); }
}
static void copy(int target, uint32_t at, const uint32_t *w, uint32_t n)
{
    if (used + n * 4 > BUFFER) next_buffer();
    uint32_t to = LINK_DATA + (uint32_t)buffer * BUFFER + used;
    memcpy(link_store(to), w, n * 4); link_copy(target, at * 4, to, n);
    used = (used + n * 4 + 7) & ~7u; cg_stats.copies++; cg_stats.words += n;
}
static void send(area *a)
{
    for (uint32_t i = a->lo; i < a->hi;) {
        uint64_t none; if (!(i & 7) && (memcpy(&none, a->mark + i, 8), !none)) { i += 8; continue; }
        uint32_t n = 0; while (i + n < a->hi && a->mark[i + n] == 15) n++;
        if (n > 1) copy(a->target, i, a->copy + i, n);
        else if (a->mark[i]) { link_write(a->target, a->mark[i], i * 4, a->copy[i]); cg_stats.writes++; n = 1; }
        i += n ? n : 1;
    }
    if (a->hi > a->lo) memset(a->mark + a->lo, 0, a->hi - a->lo);
    a->lo = ~0u; a->hi = 0;
}
void cg_open(void)
{
    memset(marks, 0, sizeof marks); memset(fences, 0, sizeof fences); buffer = 0; used = 0; comms = 0;
    for (int k = 0; k < 3; k++) { areas[k].lo = ~0u; areas[k].hi = 0; }
}

void cg_write(int target, unsigned enables, uint32_t offset, uint32_t v)
{
    if (target == LINK_COMM || target == LINK_REG) {        // the shared RAM's bank and the character RAM's are in these
        send(&areas[1]); send(&areas[2]);
        if (target == LINK_COMM) { send(&areas[0]); comms++; }
        link_write(target, enables, offset, v); cg_stats.writes++;
        if (target == LINK_COMM) link_send();
        return;
    }
    area *a = &areas[target == LINK_SHRAM ? 0 : target == LINK_TILE ? 1 : 2];
    uint32_t i = offset >> 2, m = (enables & 8 ? 0xff000000u : 0) | (enables & 4 ? 0xff0000u : 0) | (enables & 2 ? 0xff00u : 0) | (enables & 1 ? 0xffu : 0);
    a->copy[i] = (a->copy[i] & ~m) | (v & m); a->mark[i] |= (uint8_t)enables;
    if (i < a->lo) a->lo = i;
    if (i >= a->hi) a->hi = i + 1;
}
uint32_t cg_comm(void)
{
    uint64_t s; int64_t t = 0;
    while ((uint16_t)((s = link_status()) >> 48) != comms && link_waiting(&t, 1000)) ;
    return (uint32_t)s;
}
uint32_t cg_shared(uint32_t offset)
{
    send(&areas[0]); link_read(offset & ~3u, LINK_BACK, 1); cg_stats.reads++;
    uint32_t f = link_fence(); link_send();
    for (int64_t t = 0; !link_done(f) && link_waiting(&t, 1000);) ;
    return *(volatile uint32_t *)link_store(LINK_BACK);
}
void cg_frame(void) { for (int k = 0; k < 3; k++) send(&areas[k]); next_buffer(); }
