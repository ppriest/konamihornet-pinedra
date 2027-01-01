// SPDX-License-Identifier: GPL-3.0-or-later
#define _GNU_SOURCE
#include "play.h"
#include "../host/link.h"
#include "../port/input.h"
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#define SPLASH_STANDALONE
// the versions in the corner. A core that does not say its clock has 64 MHz. The driver of this core is the port itself
#define SPLASH_CORE_KIND "hornet"
#define SPLASH_CORE_MHZ (*link_ctrl(0x5c) >> 16 ? *link_ctrl(0x5c) >> 16 : 64)
#ifdef PORT_VERSION
#define SPLASH_DRIVER PORT_VERSION
#endif
#include "splash.c"
#include "feeder.h"

int pnd_gl_core_version(char *buf, int n) { uint32_t lo = *link_ctrl(0x58), hi = *link_ctrl(0x5c); return snprintf(buf, (size_t)n, "%u.%u.%u", hi & 0xffff, lo >> 16, lo & 0xffff); }

// ---- to the core ----
// The Voodoo draws the pictures. Only the SHARC reaches it, so the SHARC gets a program of ours (feeder.py), which takes a list a picture.
// The list goes into the bank the SHARC does not have, and the banks change just after a vblank: the swap is the list's first command, and at once.
enum { MAP = 0x2000, BANK = 2048, TILE_WORDS = 32, REG_BANK = 0x30, MAP128 = 0x10000,
       READY = 0xff, RUNS = 0x10000000, OTHER = 0x01000000, STATE = 0x00030000 };       // COMM: the SHARC runs; the bank; what the games have there
static uint32_t number, bank;
static bool done(void) { uint32_t f = link_fence(); link_send(); return link_wait(f, 500); }
static bool clear(void)                                         // the tile layer, which is over the Voodoo's: empty
{
    memset(link_store(LINK_DATA), 0, BANK * TILE_WORDS * 4); link_copy(LINK_TILE, 0, LINK_DATA, 2 * MAP);
    link_write(LINK_REG, 15, REG_BANK, MAP128); link_copy(LINK_CHAR, 0, LINK_DATA, TILE_WORDS); return done();
}
static bool answered(void) { int64_t t = 0; while ((uint8_t)link_status() != (uint8_t)number) if (!link_waiting(&t, 500)) return false; return !link_lost(); }
static bool boot(void)
{
    uint32_t *w = link_store(LINK_DATA), n = sizeof FEEDER / sizeof *FEEDER;        // a byte in each half, an instruction's lowest first
    for (uint32_t i = 0; i < 256; i++) { uint64_t v = i < n ? FEEDER[i] : 0; for (int k = 0; k < 3; k++) *w++ = (uint32_t)(v >> 16 * k & 255) << 16 | (uint32_t)(v >> (16 * k + 8) & 255); }
    link_copy(LINK_SHRAM, 0, LINK_DATA, 768); bank = OTHER; number = READY;
    link_write(LINK_COMM, 15, 0, STATE | bank); link_write(LINK_COMM, 15, 0, STATE | bank | RUNS); return done() && answered();
}
static bool load_list(void)                                     // into our bank
{
    uint32_t n = gl_out.n + 1, *w = link_store(LINK_DATA); gl_out.h[gl_out.n] = 0;
    for (uint32_t i = 0; i < (n + 1) / 2; i++) w[i] = (uint32_t)gl_out.h[2 * i] << 16 | gl_out.h[2 * i + 1];
    link_copy(LINK_SHRAM, 0, LINK_DATA, (n + 1) / 2); gl_out.n = 0; return done();
}
static bool hand_over(uint32_t n) { bank ^= OTHER; number = n; link_write(LINK_COMM, 15, 0, STATE | bank | RUNS | number); return done(); }
static bool start(void)
{
    if (!clear() || !boot()) return false;
    gl_out.n = 0; gl_setup(); bool more = true;
    for (unsigned k = 0; more; k++) { more = gl_font(k); if (!load_list() || !answered() || !hand_over(number % 254 + 1)) return false; }
    return true;
}
static void picture(float t) { static const uint32_t AT_ONCE = 0; gl_words(0x0240004a, 1, &AT_ONCE, 1); splash_frame(t); }     // the last picture is shown as this one is begun
static bool vblank(uint16_t since) { int64_t t = 0; while (link_vblanks() == since) { if (!link_waiting(&t, 500)) return false; usleep(200); } return !link_lost(); }

// ---- when ----
static bool wanted(void)
{
    const char *e = getenv("PND_SPLASH"); if (e && (*e == '0' || *e == '1')) return *e == '1';
    char line[96], now[48], seen[48] = ""; bool off = false; FILE *f = fopen("/media/fat/pinedra/settings/all.cfg", "r");
    if (f) { while (fgets(line, sizeof line, f)) if (!strncmp(line, "splash=", 7)) off = !atoi(line + 7); fclose(f); }
    struct stat st; if (off || stat("/tmp/CORENAME", &st)) return false;        // written at every core load
    snprintf(now, sizeof now, "%lld.%09ld", (long long)st.st_mtim.tv_sec, (long)st.st_mtim.tv_nsec);
    if ((f = fopen("/tmp/pinedra_splash", "r"))) { if (!fgets(seen, sizeof seen, f)) *seen = 0; fclose(f); }        // the driver's mark too
    if (!strcmp(now, seen)) return false;
    if ((f = fopen("/tmp/pinedra_splash", "w"))) { fputs(now, f); fclose(f); }
    return true;
}
static bool pressed(void)                                       // since input_open, which emptied the ring
{
    if (*link_ctrl(0x2000) == 0xffffffff) return false;
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t type = *link_ctrl(0x2804 + 8 * i) >> 12 & 15, v = type ? *link_ctrl(0x2800 + 8 * i) : 0;
        if ((type == 1 && v & 0x200) || (type == 2 && v & 7) || (type >= 3 && type & 1 && v & 0xff0)) return true;
    }
    return false;
}
static float seconds(void) { static struct timespec a; struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); if (!a.tv_sec) a = t; return (float)(t.tv_sec - a.tv_sec) + (float)(t.tv_nsec - a.tv_nsec) / 1e9f; }

int splash_play(const volatile sig_atomic_t *stop)
{
    (void)splash_turn;                          // no turned screens here
    if (!wanted()) return -1;
    input_open(); splash_init(GL_WIDTH, GL_HEIGHT); float began = seconds(), t = 0, skipped = -1; unsigned frames = 0; bool ok = start(), quit = false;
    while (ok && t < DURATION && !(skipped >= 0 && t - skipped >= 0.35f)) {
        picture(t); ok = load_list() && answered() && vblank(link_vblanks()) && hand_over(number % 254 + 1); frames++; if (!ok || (quit = *stop || input_quit())) break;
        t = seconds() - began; if (skipped < 0 && pressed()) skipped = t;
        if (skipped >= 0) skip_dim = sat(1 - (t - skipped) / 0.35f);
    }
    if (ok) { gl_out.n = 0; gl_leave(); ok = load_list() && answered() && hand_over(0) && answered(); }      // 0: what the SHARC's word has before a game
    free(vb); vb = 0; printf("start animation: %u frames in %.1f s%s\n", frames, (double)(seconds() - began), skipped >= 0 ? ", skipped" : "");
    if (quit) return 0;
    return link_session() ? -1 : 75;
}
