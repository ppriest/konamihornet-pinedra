// SPDX-License-Identifier: GPL-3.0-or-later
#define _GNU_SOURCE
#include "link.h"
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/kd.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

static uint8_t *mem, *wc;                   // the core's memory strongly ordered, and write-combined
static volatile uint32_t *l2;               // the L2 controller's registers
static uint32_t size, tail, head, epoch, fence;
static void (*model)(void);

static int64_t now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000000LL + t.tv_nsec; }
static void pause_us(int us) { if (model) model(); else usleep((useconds_t)us); }

volatile uint32_t *link_ctrl(uint32_t offset) { return (volatile uint32_t *)(void *)(mem + (LINK_CTRL - LINK_BASE) + offset); }
void *link_store(uint32_t addr) { return wc + (addr - LINK_BASE); }

void link_flush(void)
{
#ifdef __arm__
    // the L2 controller answers a buffered store before it is in memory; a store to Cache Sync empties its buffer
    __asm__ volatile("dsb st" ::: "memory");
    if (l2) l2[0x730 / 4] = 0;
#endif
    __sync_synchronize();
}

// /dev/mem has only strongly ordered mappings of this memory, seven times slower to write. The framebuffer device maps
// write-combined, as far as its mode reaches: for the mmap the mode is one line that ends where our memory does. The
// console is in graphics mode meanwhile, or it would draw that line. (Pinedra's driver does the same.)
static const char MODE[] = "/sys/module/MiSTer_fb/parameters/mode";
static bool get(char *b, size_t n) { FILE *f = fopen(MODE, "r"); if (!f) return false; size_t k = fread(b, 1, n - 1, f); fclose(f); b[k] = 0; return k; }
static bool put(const char *b) { FILE *f = fopen(MODE, "w"); if (!f) return false; bool ok = fputs(b, f) >= 0; return !fclose(f) && ok; }
static uint8_t *map_wc(void)
{
    struct fb_fix_screeninfo x; uint8_t *m = MAP_FAILED; char was[96], ours[96], is[96]; int kd = KD_GRAPHICS;
    int fb = open("/dev/fb0", O_RDWR | O_CLOEXEC), tty = open("/dev/tty0", O_RDWR | O_CLOEXEC);
    if (fb >= 0 && tty >= 0 && !ioctl(fb, FBIOGET_FSCREENINFO, &x) && x.smem_start < LINK_BASE && !(x.smem_start & 4095)
        && !ioctl(tty, KDGETMODE, &kd) && get(was, sizeof was) && (kd == KD_GRAPHICS || !ioctl(tty, KDSETMODE, KD_GRAPHICS))) {
        uint32_t need = LINK_BASE - (uint32_t)x.smem_start + LINK_SIZE;
        snprintf(ours, sizeof ours, "8888 1 640 1 %u", need);
        if (put(ours) && !ioctl(fb, FBIOGET_FSCREENINFO, &x) && x.smem_len >= need)
            m = mmap(0, LINK_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED, fb, (off_t)(need - LINK_SIZE));
        if (get(is, sizeof is) && !strncmp(is, ours, strlen(ours))) put(was);   // unless Main has set one meanwhile
        if (kd != KD_GRAPHICS) ioctl(tty, KDSETMODE, kd);
    }
    if (fb >= 0) close(fb);
    if (tty >= 0) close(tty);
    return m == MAP_FAILED ? NULL : m;
}

static bool dead;                           // one wait has run out: no other is begun
bool link_session(void)
{
    volatile uint32_t *c = link_ctrl(0); int64_t t = now();
    tail = head = fence = 0; c[0x1000 / 4] = 0; c[0x20 / 4] = LINK_RING; c[0x24 / 4] = size;
    epoch = (c[0x30 / 4] >> 20) % 0xfff + 1;
    link_flush(); c[0x30 / 4] = epoch << 20;
    while (c[0x3c / 4] != epoch) {
        if (now() - t > 1000000000) { fprintf(stderr, "link: the core did not take epoch %u\n", epoch); return false; }
        pause_us(20);
    }
    dead = false; return true;
}

bool link_lost(void) { return dead || *link_ctrl(0x3c) != epoch; }

static bool begin(uint32_t ring_words)
{
    volatile uint32_t *c = link_ctrl(0); size = ring_words;
    if (c[0x10 / 4] != 0x544e4850 || c[0xc4 / 4] != 0x544e4850 || c[0x14 / 4] != 1) {
        fprintf(stderr, "link: not our core (tag %08x %08x, level %u)\n", c[0x10 / 4], c[0xc4 / 4], c[0x14 / 4]); return false;
    }
    c[0x1008 / 4] = ((uint32_t)getpid() << 12 ^ (uint32_t)now()) | 1;
    return link_session();
}

bool link_attach(uint8_t *window, uint32_t ring_words, void (*idle)(void)) { mem = wc = window; model = idle; return begin(ring_words); }

bool link_open(uint32_t ring_words)
{
    int fd = open("/dev/mem", O_RDWR | O_SYNC | O_CLOEXEC); if (fd < 0) { perror("/dev/mem"); return false; }
    void *m = mmap(0, LINK_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, LINK_BASE);
    void *r = mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, fd, (off_t)0xfffef000);
    close(fd); if (m == MAP_FAILED || r == MAP_FAILED) { perror("link: mmap"); return false; }
    mem = m; l2 = r;
    if (l2[0] >> 24 != 0x41) { fprintf(stderr, "link: no L2 controller (%08x)\n", l2[0]); return false; }
    if (!(wc = map_wc())) { fprintf(stderr, "link: no write-combined mapping\n"); return false; }
    return begin(ring_words);
}

void link_close(void)
{
    if (model) return;
    munmap(wc, LINK_SIZE); munmap(mem, LINK_SIZE); munmap((void *)l2, 4096);
}

// a command is never split by the ring's end, and the tail never reaches the head
static void command(const uint32_t *w, uint32_t n)
{
    uint32_t room = size - tail, skip = n > room ? room : 0;
    while (((head - tail - 1) & (size - 1)) < n + skip) {
        if (link_lost()) return;
        link_send(); head = *link_ctrl(0x38) & (size - 1);
        if (((head - tail - 1) & (size - 1)) < n + skip) pause_us(20);
    }
    uint32_t *r = link_store(LINK_RING);
    if (skip) { memset(r + tail, 0, skip * 4); tail = 0; }
    memcpy(r + tail, w, n * 4); tail = (tail + n) & (size - 1);
}
void link_copy(int target, uint32_t offset, uint32_t addr, uint32_t words) { command((uint32_t[]){0x80000000u | (uint32_t)target << 16, offset, addr, words}, 4); }
void link_write(int target, unsigned enables, uint32_t offset, uint32_t value) { command((uint32_t[]){0x81000000u | (uint32_t)target << 20 | enables << 16, offset, value}, 3); }
void link_read(uint32_t offset, uint32_t addr, uint32_t words) { command((uint32_t[]){0x82000000u, offset, addr, words}, 4); }
uint32_t link_fence(void) { fence++; command((uint32_t[]){0x05000000u, LINK_CTRL + 0x1000, fence}, 3); return fence; }

void link_send(void) { link_flush(); *link_ctrl(0x30) = epoch << 20 | tail; }

bool link_done(uint32_t f)
{
    bool ok = (int32_t)(*link_ctrl(0x1000) - f) >= 0;
    __sync_synchronize(); return ok;        // what the core wrote before the fence is read after it
}
bool link_wait(uint32_t f, int ms)
{
    for (int64_t t = now(); !link_done(f); pause_us(20)) { if (now() - t > ms * 1000000LL) dead = true; if (link_lost()) return false; }
    return true;
}
bool link_waiting(int64_t *t, int ms)
{
    if (model) model();
    if (!*t) *t = now();
    if (now() - *t > ms * 1000000LL) dead = true;
    return !link_lost();
}
uint64_t link_status(void)
{
    volatile uint32_t *c = link_ctrl(0x8000); uint32_t a, b, l;
    do { a = c[1]; l = c[0]; b = c[1]; } while (a != b);
    return (uint64_t)a << 32 | l;
}
