// SPDX-License-Identifier: GPL-3.0-or-later
// The start animation (src/splash) on a model of the core, whose SHARC checks each list and answers it:
//   test_splash times [step]            the CPU's part of a picture and the lists' sizes, over the whole animation
//   test_splash play                    plays it in real time
//   test_splash host <host.txt> <t>...  the writes that show the pictures at these times, one a vblank, for the core's board_tb (+fresh +host= +hostfast)
#include "../src/splash/play.c"
#include "core_model.h"

static int64_t now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000000LL + t.tv_nsec; }
static int64_t began;
static void idle(void) { model_step(); *link_ctrl(0x2008) = (uint32_t)((now() - began) / 17120200) & 0xffff; }

// ---- the SHARC with feeder.py's program ----
static struct { uint32_t reg[0x400], comm; int boots, lists, swaps, triangles, bad; uint8_t font[256][256]; } board;
static uint16_t half(int bank, uint32_t i) { return (uint16_t)(model.shared[bank][i / 2] >> (i & 1 ? 0 : 16)); }
static void wrong(const char *what, uint32_t at) { if (board.bad++ < 8) printf("list %d, half %u: %s\n", board.lists, at, what); }
static void list(int bank)
{
    uint32_t i = 0, n; board.lists++;
    while (i < LIST_HALVES && (n = half(bank, i))) {
        if (n & 0x8000) {
            n &= 0x7fff; i++; board.triangles += (int)n;
            for (; n && i + 12 <= LIST_HALVES; n--, i += 12) {
                int x[3], y[3]; for (int k = 0; k < 3; k++) { x[k] = (int16_t)half(bank, i + 4 * (uint32_t)k); y[k] = (int16_t)half(bank, i + 4 * (uint32_t)k + 1); }
                if ((x[1] - x[0]) * (y[2] - y[0]) == (x[2] - x[0]) * (y[1] - y[0])) wrong("a triangle without an area", i);
            }
            if (n) wrong("triangles past the end", i);
            continue;
        }
        uint32_t step = half(bank, i + 1), a = (uint32_t)half(bank, i + 2) << 16 | half(bank, i + 3); i += 4;
        if (i + 2 * n > LIST_HALVES) { wrong("words past the end", i); return; }
        for (; n; n--, i += 2, a += step) {
            uint32_t v = (uint32_t)half(bank, i) << 16 | half(bank, i + 1);
            if (a >> 20 == 0x026) { uint32_t o = a & 0x7fff; if (step != 2) wrong("a texture's step", i); memcpy(&board.font[o >> 7][(o & 0x7f) * 2], &v, 4); }
            else if ((a & ~0x3ffu) == 0x02400000 || (a & ~0x7u) == (0x02480037 & ~0x7u) || (a & ~0x7u) == 0x02480038) { board.reg[a & 0x3ff] = v; board.swaps += (a & 0xff) == 0x4a; }
            else wrong("an address that is not the Voodoo's", i);
        }
    }
    if (i >= LIST_HALVES) wrong("no end", i);
}
static void comm(unsigned lanes, uint32_t v)
{
    if (lanes != 15) { wrong("a part of COMM", 0); return; }
    int sharc = !(v >> 24 & 1); uint32_t old = board.comm; board.comm = v;
    if (v & RUNS && !(old & RUNS)) {
        board.boots++; for (uint32_t i = 0; i < sizeof FEEDER / sizeof *FEEDER * 6; i++) if ((half(sharc, i) & 255) != (FEEDER[i / 6] >> 8 * (i % 6) & 255)) { wrong("not the feeder", i); break; }
        model.status = READY;
    }
    if (v & RUNS && (v & 255) != (old & 255)) { list(sharc); model.status = v & 255; }
}
static bool font_arrived(void)
{
    const uint8_t *p = board.font[0]; uint32_t o = 0;
    for (size_t i = 0; i + 1 < sizeof hud_font_rle; i += 2) for (int n = hud_font_rle[i]; n && o < sizeof board.font; n--) if (p[o++] != hud_font_rle[i + 1]) return false;
    return o == sizeof board.font;
}
static bool left_clean(void)                                    // as after a power-on, but for the triangles' parameters
{
    static const uint16_t SET[] = { 0x41, 0x42, 0x43, 0x44, 0x46, 0x47, 0x4c, 0x52, 0x84, 0x85, 0x86, 0x87, 0x2c0, 0x2c1, 0x2c3 }; bool c = !model.status;
    for (unsigned i = 0; i < sizeof SET / sizeof *SET; i++) c = c && !board.reg[SET[i]];
    for (int i = 0; i < 0x8000; i++) c = c && !model.tile[i];
    return c;
}

// ---- for board_tb ----
static FILE *f; static unsigned at_vblank;
static void put_write(int target, uint32_t a, uint32_t v) { fprintf(f, "%u 0 W %d %04x f %08x\n", at_vblank, target, a, v); }
static void put_wait(uint32_t v) { fprintf(f, "%u 0 S %08x\n", at_vblank, 0x800000 | v); }
static void put_list(void) { gl_out.h[gl_out.n++] = 0; for (uint32_t i = 0; i < gl_out.n; i += 2) put_write(LINK_SHRAM, i / 2, (uint32_t)gl_out.h[i] << 16 | gl_out.h[i + 1]); gl_out.n = 0; put_wait(number); }
static void put_number(uint32_t n) { bank ^= OTHER; number = n; put_write(LINK_COMM, 0, STATE | RUNS | bank | n); }

int main(int c, char **v)
{
    began = now(); model.comm = comm; if (!link_attach(model_open(), 0x40000, idle)) return 3;
    if (c < 2) return 2;
    if (!strcmp(v[1], "times")) {
        float step = c > 2 ? (float)atof(v[2]) : 0.05f; int64_t make = 0, worst = 0; uint32_t most = 0; int n = 0; splash_init(GL_WIDTH, GL_HEIGHT);
        for (float t = 0; t < DURATION; t += step, n++) { gl_out.n = 0; int64_t a = now(); picture(t); a = now() - a; make += a; if (a > worst) worst = a; if (gl_out.n > most) most = gl_out.n; }
        printf("%d pictures: %.2f ms to make a list, %.2f at most; %u halves of %d at most%s\n", n, make / 1e6 / n, worst / 1e6, most, LIST_HALVES, gl_out.full ? ": TOO MANY" : ""); return gl_out.full;
    }
    if (!strcmp(v[1], "host") && c > 3) {
        if (!(f = fopen(v[2], "w"))) return 2;
        splash_init(GL_WIDTH, GL_HEIGHT); put_write(LINK_REG, REG_BANK / 4, MAP128); bank = OTHER; number = READY;
        for (uint32_t i = 0; i < 256; i++) { uint64_t w = i < sizeof FEEDER / sizeof *FEEDER ? FEEDER[i] : 0; for (uint32_t k = 0; k < 3; k++) put_write(LINK_SHRAM, 3 * i + k, (uint32_t)(w >> 16 * k & 255) << 16 | (uint32_t)(w >> (16 * k + 8) & 255)); }
        put_write(LINK_COMM, 0, STATE | bank); put_write(LINK_COMM, 0, STATE | bank | RUNS);
        gl_setup(); bool more = true; for (unsigned k = 0; more; k++) { more = gl_font(k); put_list(); put_number(k + 1); }
        for (int i = 3; i <= c; i++) { picture(i < c ? (float)atof(v[i]) : 0); put_list(); at_vblank = (unsigned)i + 1; put_number(number % 254 + 1); }
        gl_leave(); put_list(); at_vblank++; put_number(0); put_wait(0); return fclose(f);
    }
    if (strcmp(v[1], "play")) return 2;
    volatile sig_atomic_t stop = 0; setenv("PND_SPLASH", "0", 1); bool off = splash_play(&stop) == -1 && !board.boots;
    setenv("PND_SPLASH", "1", 1); int all = splash_play(&stop), lists = board.lists; bool clean = left_clean(), font = font_arrived();
    int64_t a = now(); stop = 1; bool stops = splash_play(&stop) == 0; clean = clean && left_clean();
    bool ok = off && all == -1 && clean && font && stops && !board.bad && board.boots == 2 && board.swaps > 300;
    printf("%s: %d lists, %d triangles, %d wrong; the font %s; PND_SPLASH=0 %s; played whole %d, left clean %s; a signal ends it %s in %.0f ms\n", ok ? "ok" : "FAIL", lists, board.triangles, board.bad, font ? "arrived" : "DIFFERS", off ? "nothing" : "PLAYS", all, clean ? "yes" : "NO", stops ? "yes" : "NO", (now() - a) / 1e6);
    return !ok;
}
