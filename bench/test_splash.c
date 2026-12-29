// SPDX-License-Identifier: GPL-3.0-or-later
// The start animation (src/splash) on a model of the core:
//   test_splash times [step]            the CPU's part of a frame, over the whole animation
//   test_splash play <ppm prefix>       plays it in real time: the picture that the K037122's memories and registers give has to be the one drawn.
//                                       Writes each half second's picture
//   test_splash host <t> <host.txt>     the writes that show the picture at t, for the core's board_tb (+host=), and the picture (<host.txt>.ppm)
#include "../src/splash/play.c"
#include "core_model.h"

static int64_t now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000000LL + t.tv_nsec; }
static uint16_t shown(int x, int y)                             // the palette word, 0 where transparent: hornet_video.sv's way
{
    int32_t sx = (int16_t)(model.reg[REG_SCROLL / 4] >> 16) + (2 * x + LEFT) * (int)(model.reg[REG_INCX / 4] >> 24), sy = (int16_t)(model.reg[REG_SCROLL / 4] - 0x2000) + (y + TOP) * 16; sx >>= 4; sy >>= 4;
    if (sx < 0 || sy < 0 || sx > 1023 || sy > 511) return 0;
    uint32_t t = model.tile[MAP + sy / 8 * MAP_WIDTH + sx / 8], w = model.chars[(t & 0x3fff) * TILE_WORDS + sy % 8 * 4 + sx % 8 / 2], pen = sx & 1 ? w & 0xff : w >> 16 & 0xff;
    return pen ? (uint16_t)model.tile[pen] : 0;
}
static void ppm(const char *name)
{
    FILE *f = fopen(name, "wb"); fprintf(f, "P6 %d %d 255\n", GL_WIDTH, GL_HEIGHT);
    for (int y = 0; y < GL_HEIGHT; y++) for (int x = 0; x < GL_WIDTH; x++) { unsigned v = shown(x, y), r = v >> 6 & 31, g = v & 63, b = v >> 11; uint8_t c[3] = { (uint8_t)(r << 3 | r >> 2), (uint8_t)(g << 2 | g >> 4), (uint8_t)(b << 3 | b >> 2) }; fwrite(c, 3, 1, f); }
    fclose(f);
}
static int differ(void)                                         // by more than a step of the palette and its dither
{
    int n = 0;
    for (int y = 0; y < GL_HEIGHT; y++) for (int x = 0; x < GL_WIDTH; x++) {
        int v = shown(x, y), r = (v >> 6 & 31) * 255 / 31, b = (v >> 11) * 255 / 31; gl_pixel p = gl_pixels[y][x];
        n += abs(r - (p.r >> 6)) > 14 || abs(b - (p.b >> 6)) > 55;
    }
    return n;
}
static int64_t began;
static void idle(void) { model_step(); *link_ctrl(0x2008) = (uint32_t)((now() - began) / 17120200) & 0xffff; }

int main(int c, char **v)
{
    began = now(); if (!link_attach(model_open(), 0x40000, idle)) return 3;
    if (c > 1 && !strcmp(v[1], "times")) {
        static uint32_t chars[COLUMNS * ROWS * TILE_WORDS], map[COLUMNS * ROWS], w[256]; palette(w); splash_init(SCREEN, GL_HEIGHT);
        float step = c > 2 ? (float)atof(v[2]) : 0.05f; int64_t draw = 0, make = 0, worst = 0; uint32_t most = 0; int n = 0;
        for (float t = 0; t < DURATION; t += step, n++) {
            int64_t a = now(); splash_frame(t); int64_t b = now(); uint32_t u = tiles(chars, map, 1); int64_t e = now();
            draw += b - a; make += e - b; if (e - a > worst) worst = e - a; if (u > most) most = u;
        }
        printf("%d frames: %.2f ms to draw, %.2f as tiles, %.2f at most; %u tiles at most\n", n, draw / 1e6 / n, make / 1e6 / n, worst / 1e6, most); return 0;
    }
    if (c < 3) return 2;
    input_open(); splash_init(SCREEN, GL_HEIGHT); if (!start()) return 3;
    if (!strcmp(v[1], "host") && c > 3) {
        splash_frame((float)atof(v[2])); if (!show_picture(1)) return 3;
        FILE *f = fopen(v[3], "w"); static const int REGS[] = { REG_CLUT, REG_INCY, REG_INCX, REG_SCROLL };
        for (unsigned i = 0; i < 4; i++) fprintf(f, "0 0 W 2 %04x f %08x\n", REGS[i] / 4, model.reg[REGS[i] / 4]);
        for (uint32_t i = 0; i < 0x4000; i++) if (i < 256 || i >= MAP) fprintf(f, "0 0 W 3 %04x f %08x\n", i, model.tile[i]);
        for (uint32_t b = 0; b < 4; b++) { fprintf(f, "0 0 W 2 %04x f %08x\n", REG_BANK / 4, MAP128 | b); for (uint32_t i = 0; i < 0x10000; i++) if (b >= 2 || i < TILE_WORDS) fprintf(f, "0 0 W 4 %05x f %08x\n", i, model.chars[b * 0x10000 + i]); }
        fclose(f); char p[300]; snprintf(p, sizeof p, "%s.ppm", v[3]); ppm(p); return 0;
    }
    int bad = 0, n = 0;
    for (float t = 0; t < DURATION; t += 0.1f, n++) {
        splash_frame(t); if (!show_picture(n & 1)) return 3; int d = differ(); bad += d; if (d) printf("%.1f s: %d pixels differ\n", (double)t, d);
        if (n % 5 == 0) { char p[300]; snprintf(p, sizeof p, "%s%03d.ppm", v[2], n); ppm(p); }
    }
    volatile sig_atomic_t stop = 0; setenv("PND_SPLASH", "0", 1); bool off = splash_play(&stop) == -1 && model.reg[REG_SCROLL / 4];
    setenv("PND_SPLASH", "1", 1); int all = splash_play(&stop); bool clean = true; for (int i = 0; i < 0x8000; i++) clean = clean && !model.tile[i];
    int64_t a = now(); stop = 1; bool stops = splash_play(&stop) == 0; stop = 0;
    printf("%s: %d frames, %d pixels differ; PND_SPLASH=0 %s; played whole %d, left clean %s; a signal ends it %s in %.0f ms\n", bad || !off || all != -1 || !clean || !stops ? "FAIL" : "ok", n, bad, off ? "nothing" : "PLAYS", all, clean ? "yes" : "NO", stops ? "yes" : "NO", (now() - a) / 1e6);
    return bad || !off || all != -1 || !clean || !stops;
}
