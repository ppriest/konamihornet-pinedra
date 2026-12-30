// SPDX-License-Identifier: GPL-3.0-or-later
//   gradius4 <game> <folder of its ROM images> [options]          with the core loaded. The game by MAME's name: gradius4, nbapbp, thrilldgeu or terabrst
// -t <s>: end after so many seconds. -l <file>: a line a frame, ns: running, waiting for the SHARC, for the vblank; vblanks missed;
// scenes and swaps so far. -i <file>: a recording's inputs (tools/machine_replay.py) before the pads'
// -p <frame:address:value,...>: work RAM bytes set before every frame from that one on. Hex but for the frame
// -g <cgroup>: the game's thread goes there, a threaded cpuset partition that has CPU 0 alone (bench/port_on_board.sh)
// PND_HUD=1 in the environment: starts with the overlay on, as with Pinedra's driver. F9 switches it
// PND_SPLASH=0: without the start animation, 1: with it every time. Otherwise it plays once after a core load, unless Pinedra Collection's setting is off
// PND_TV_GAME=0: the TV is not asked for its game mode. Without it Pinedra Collection's setting counts
// Ends with 0 for Quit or a signal, 75 when another core was loaded.
#define _GNU_SOURCE
#include "input.h"
#include "overlay.h"
#include "port.h"
#include "../host/link.h"
#include "../host/cg.h"
#include "../host/tv.h"
#include "../ppc/dynarec.h"
#include "../sound/sound.h"
#include "../splash/play.h"
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

enum { GAME_CPU = 0, SOUND_CPU = 1, GAME_PRIORITY = 10, SOUND_PRIORITY = 5, OVERLAY_PRIORITY = 6, QUEUE_US = 12000 };
static volatile sig_atomic_t stop; static void on_signal(int s) { (void)s; stop = 1; }
static char dir[400];

static const struct { const char *name; uint32_t program, samples; bool security; } GAMES[] = {
    { "gradius4", 0x200000, 0x800000, false }, { "nbapbp", 0x200000, 0x1000000, true }, { "thrilldgeu", 0x200000, 0x800000, false }, { "terabrst", 0x400000, 0x800000, false } }, *game;
static const uint8_t *image(const char *name, size_t want)
{
    char p[512]; snprintf(p, sizeof p, "%s/%s", dir, name); int f = open(p, O_RDONLY | O_CLOEXEC); struct stat st;
    if (f < 0 || fstat(f, &st)) { perror(p); exit(1); }
    if ((size_t)st.st_size != want) { fprintf(stderr, "%s: %ld bytes, not %zu\n", p, (long)st.st_size, want); exit(1); }
    uint8_t *b = mmap(0, want, PROT_READ, MAP_PRIVATE | MAP_POPULATE, f, 0); close(f); if (b == MAP_FAILED) { perror(p); exit(1); }
    return b;
}

// ---- NVRAM: written by a thread of its own, as the card can take long ----
static uint8_t saved[MACHINE_NVRAM], going[MACHINE_NVRAM]; static atomic_int save; static pthread_t saver;
static void write_nvram(void)
{
    char p[512], q[520]; snprintf(p, sizeof p, "%s/nvram.sav", dir); snprintf(q, sizeof q, "%s.new", p);
    int f = open(q, O_WRONLY | O_CREAT | O_TRUNC, 0644); if (f < 0) { perror(q); return; }
    bool ok = write(f, going, sizeof going) == sizeof going && !fsync(f); close(f); if (!ok || rename(q, p)) perror(p);
}
static void *save_thread(void *x) { (void)x; for (;;) { usleep(200000); if (atomic_load(&save) == 1) { write_nvram(); atomic_store(&save, 0); } } return 0; }
static void check_nvram(void)
{
    if (atomic_load(&save) || !memcmp(saved, port_machine.nvram, sizeof saved)) return;
    memcpy(saved, port_machine.nvram, sizeof saved); memcpy(going, saved, sizeof going); atomic_store(&save, 1);
}
static void load_nvram(void)
{
    char p[512]; snprintf(p, sizeof p, "%s/nvram.sav", dir); FILE *f = fopen(p, "rb");
    if (!f || fread(saved, 1, sizeof saved, f) != sizeof saved) memcpy(saved, image("nvram.bin", sizeof saved), sizeof saved);
    if (f) fclose(f);
}

static void place(int cpu) { cpu_set_t s; CPU_ZERO(&s); CPU_SET(cpu, &s); if (sched_setaffinity(0, sizeof s, &s)) perror("affinity"); }
static void join(const char *group)
{
    char p[512]; snprintf(p, sizeof p, "%s/cgroup.threads", group); FILE *f = fopen(p, "w");
    if (!f || fprintf(f, "%ld", syscall(SYS_gettid)) < 0 || fclose(f)) perror(p);
}
// The TV's game mode is asked for beside the game: that takes some frames' time. Main may still be at the video in the first second
static pthread_t tv; static int64_t started;
static int64_t now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000000LL + t.tv_nsec; }
static void *tv_thread(void *x)
{
    while (!stop && now() - started < 1500000000) usleep(50000);
    if (!stop && tv_game_wanted() && tv_game()) printf("the TV is asked for its game mode\n");
    return x;
}
static void tv_start(void)
{
    pthread_attr_t a; pthread_attr_init(&a); pthread_attr_setstacksize(&a, 0x10000);       // mlockall takes all of a stack
    if (pthread_create(&tv, &a, tv_thread, 0)) tv = 0;
    pthread_attr_destroy(&a);
}
// Without our core main has set the video up again, and the packet is the next program's
static void tv_end(bool ours) { stop = 1; if (tv) pthread_join(tv, 0); if (ours) tv_restore(); }
static int up(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return x < y ? -1 : x > y; }
static void show(const char *what, const port_times *t, int n, int k)
{
    double *v = malloc((size_t)n * sizeof *v); for (int i = 0; i < n; i++) v[i] = (double)(k == 0 ? t[i].cpu : k == 1 ? t[i].waited : t[i].vblank) / 1e6;
    qsort(v, (size_t)n, sizeof *v, up); printf("%-24s p50 %6.2f  p95 %6.2f  p99 %6.2f  max %6.2f ms\n", what, v[n / 2], v[(int)(n * 0.95)], v[(int)(n * 0.99)], v[n - 1]); free(v);
}

static struct { int from; uint32_t at, v; } poke[4]; static int pokes;
static void set_pokes(const char *p) { for (; pokes < 4 && sscanf(p, "%d:%x:%x", &poke[pokes].from, &poke[pokes].at, &poke[pokes].v) == 3; pokes++) if (!(p = strchr(p, ','))) { pokes++; break; } else p++; }
static void inputs(const char *p)
{
    static uint32_t in[200000]; FILE *f = fopen(p, "rb"); if (!f) { perror(p); exit(1); }
    port_input_frames = (int)fread(in, 4, sizeof in / 4, f); port_inputs = in; fclose(f);
}
// with -i: ANALOG1 to 4 of the same frames, 16 bits each
static void wheel(const char *p)
{
    static uint32_t a[200000][2]; FILE *f = fopen(p, "rb"); if (!f || !fread(a, 8, sizeof a / 8, f)) { perror(p); exit(1); }
    port_analog = (const void *)a; fclose(f);
}

int main(int c, char **v)
{
    for (unsigned i = 0; c > 1 && i < sizeof GAMES / sizeof *GAMES; i++) if (!strcmp(v[1], GAMES[i].name)) game = &GAMES[i];
    if (!game || c < 3) {
        if (c > 1 && !game) fprintf(stderr, "%s: not a game this runs\n", v[1]);
        fprintf(stderr, "usage: %s <game> <folder of its ROM images> [options]\ngames:", v[0]);
        for (unsigned i = 0; i < sizeof GAMES / sizeof *GAMES; i++) fprintf(stderr, " %s", GAMES[i].name);
        fprintf(stderr, "\n"); return 2;
    }
    started = now(); snprintf(dir, sizeof dir, "%s", v[2]); int secs = 0, code = 0; const char *log = 0, *group = 0;
    for (int i = 3; i + 1 < c; i += 2) { if (!strcmp(v[i], "-t")) secs = atoi(v[i + 1]); else if (!strcmp(v[i], "-l")) log = v[i + 1]; else if (!strcmp(v[i], "-g")) group = v[i + 1]; else if (!strcmp(v[i], "-i")) inputs(v[i + 1]); else if (!strcmp(v[i], "-a")) wheel(v[i + 1]); else if (!strcmp(v[i], "-p")) set_pokes(v[i + 1]); }
    setvbuf(stdout, 0, _IOLBF, 0); signal(SIGTERM, on_signal); signal(SIGINT, on_signal); signal(SIGHUP, on_signal);
    static port_roms r; r = (port_roms){ image("prgrom.bin", game->program), image("datarom.bin", 0x800000), image("cgrom.bin", 0x1000000), image("audiocpu.bin", 0x80000), image("rfsnd.bin", game->samples), game->security ? image("security.bin", X76_IMAGE) : 0, game->samples };
    load_nvram(); place(SOUND_CPU); pthread_create(&saver, 0, save_thread, 0);
    if (!link_open(0x40000)) return 1;
    if (group) join(group);     // CPU 0 is the group's alone; out again after it, for the threads made below inherit the group
    place(GAME_CPU); int end = splash_play(&stop); if (end >= 0) { link_close(); return end; }
    if (group) { char out[512]; snprintf(out, sizeof out, "%s/..", group); join(out); }
    place(SOUND_CPU); tv_start();
    if (!port_load(&r)) { tv_end(true); return 1; }
    printf("CG ROM loaded\n");
    if (!sound_start(0, SOUND_CPU, SOUND_PRIORITY, QUEUE_US)) { tv_end(true); return 1; }
    const char *hud = getenv("PND_HUD"); bool overlay = hud && atoi(hud) & 1; overlay_start(SOUND_CPU, OVERLAY_PRIORITY);
    if (group) join(group);
    place(GAME_CPU); struct sched_param sp = { .sched_priority = GAME_PRIORITY }; if (sched_setscheduler(0, SCHED_FIFO, &sp)) perror("priority");
    mlockall(MCL_CURRENT);
    port_reset(saved, dyn_run);
    int room = secs ? secs * 62 : 60 * 62 * 10, n = 0, resets = 0, good = -1; uint32_t missed = 0; port_times *t = calloc((size_t)room, sizeof *t);
    while (!stop && !(secs && n >= secs * 58)) {
        port_times *x = &t[n % room];
        for (int i = 0; i < pokes; i++) {
            uint8_t *b = &port_machine.cpu.ram[poke[i].at % PPC_RAM_SIZE]; if (n >= poke[i].from && *b != (uint8_t)poke[i].v) *b = (uint8_t)poke[i].v;    // a write to a page with code costs its translation
        }
        if (!port_frame(x) || link_lost()) {
            if (!link_session() || n == good) { code = 75; break; }     // not our core any more, or one that shows nothing
            port_reset(port_machine.nvram, dyn_run); resets++; good = n; continue;
        }
        missed += x->missed; n++; overlay_frame(x, overlay != input_overlay());
        if (input_quit()) break;
        if (n % 60 == 0) check_nvram();
    }
    tv_end(code != 75); overlay_stop(); sound_stats s; sound_get(&s); sound_stop(); check_nvram(); while (atomic_load(&save)) usleep(10000);
    int k = n < room ? n : room; printf("%d frames, %u vblanks missed, %d resets\n", n, missed, resets); if (!k) return code;
    show("running", t, k, 0); show("waiting for the SHARC", t, k, 1); show("waiting for the vblank", t, k, 2);
    printf("sound: %u steps, %u dry, %u late, %u lost, least queued %d us; sender: %u copies of %u words, %u writes, %u reads, %u waits\n", s.steps, s.dry, s.late, s.lost, s.queue_min, cg_stats.copies, cg_stats.words, cg_stats.writes, cg_stats.reads, cg_stats.waits);
    printf("core: status %016llx, unknown command %s\n", (unsigned long long)link_status(), *link_ctrl(0x1c) & 2 ? "YES" : "no");
    if (log) { FILE *o = fopen(log, "w"); if (o) { for (int i = 0; i < k; i++) fprintf(o, "%lld %lld %lld %u %u %u\n", (long long)t[i].cpu, (long long)t[i].waited, (long long)t[i].vblank, t[i].missed, t[i].flips, t[i].swaps); fclose(o); } }
    link_close(); return code;
}
