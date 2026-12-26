// SPDX-License-Identifier: GPL-3.0-or-later
//   gradius4 <folder of the ROM images> [options]          with the core loaded
// -t <s>: end after so many seconds. -l <file>: a line a frame, ns: running, waiting for the SHARC, for the vblank; vblanks missed;
// scenes and swaps so far. -i <file>: a recording's inputs (tools/machine_replay.py) before the pads'
// -g <cgroup>: the game's thread goes there, a threaded cpuset partition that has CPU 0 alone (bench/port_on_board.sh)
// Ends with 0 for Quit or a signal, 75 when another core was loaded.
#define _GNU_SOURCE
#include "input.h"
#include "port.h"
#include "../host/link.h"
#include "../host/cg.h"
#include "../ppc/dynarec.h"
#include "../sound/sound.h"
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

enum { GAME_CPU = 0, SOUND_CPU = 1, GAME_PRIORITY = 10, SOUND_PRIORITY = 5, QUEUE_US = 12000 };
static volatile sig_atomic_t stop; static void on_signal(int s) { (void)s; stop = 1; }
static char dir[400];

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
static int up(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return x < y ? -1 : x > y; }
static void show(const char *what, const port_times *t, int n, int k)
{
    double *v = malloc((size_t)n * sizeof *v); for (int i = 0; i < n; i++) v[i] = (double)(k == 0 ? t[i].cpu : k == 1 ? t[i].waited : t[i].vblank) / 1e6;
    qsort(v, (size_t)n, sizeof *v, up); printf("%-24s p50 %6.2f  p95 %6.2f  p99 %6.2f  max %6.2f ms\n", what, v[n / 2], v[(int)(n * 0.95)], v[(int)(n * 0.99)], v[n - 1]); free(v);
}

static void inputs(const char *p)
{
    static uint32_t in[20000]; FILE *f = fopen(p, "rb"); if (!f) { perror(p); exit(1); }
    port_input_frames = (int)fread(in, 4, sizeof in / 4, f); port_inputs = in; fclose(f);
}

int main(int c, char **v)
{
    if (c < 2) return 2;
    snprintf(dir, sizeof dir, "%s", v[1]); int secs = 0, code = 0; const char *log = 0, *group = 0;
    for (int i = 2; i + 1 < c; i += 2) { if (!strcmp(v[i], "-t")) secs = atoi(v[i + 1]); else if (!strcmp(v[i], "-l")) log = v[i + 1]; else if (!strcmp(v[i], "-g")) group = v[i + 1]; else if (!strcmp(v[i], "-i")) inputs(v[i + 1]); }
    setvbuf(stdout, 0, _IOLBF, 0); signal(SIGTERM, on_signal); signal(SIGINT, on_signal); signal(SIGHUP, on_signal);
    static port_roms r; r = (port_roms){ image("prgrom.bin", 0x200000), image("datarom.bin", 0x800000), image("cgrom.bin", 0x1000000), image("audiocpu.bin", 0x80000), image("rfsnd.bin", 0x800000), 0, 0x800000 };
    load_nvram(); place(SOUND_CPU); pthread_create(&saver, 0, save_thread, 0);
    if (!link_open(0x40000)) return 1;
    if (!port_load(&r)) return 1;
    printf("CG ROM loaded\n");
    if (!sound_start(0, SOUND_CPU, SOUND_PRIORITY, QUEUE_US)) return 1;
    if (group) join(group);
    place(GAME_CPU); struct sched_param sp = { .sched_priority = GAME_PRIORITY }; if (sched_setscheduler(0, SCHED_FIFO, &sp)) perror("priority");
    mlockall(MCL_CURRENT);
    port_reset(saved, dyn_run);
    int room = secs ? secs * 62 : 60 * 62 * 10, n = 0, resets = 0, good = -1; uint32_t missed = 0; port_times *t = calloc((size_t)room, sizeof *t);
    while (!stop && !(secs && n >= secs * 58)) {
        port_times *x = &t[n % room];
        if (!port_frame(x) || link_lost()) {
            if (!link_session() || n == good) { code = 75; break; }     // not our core any more, or one that shows nothing
            port_reset(port_machine.nvram, dyn_run); resets++; good = n; continue;
        }
        missed += x->missed; n++;
        if (input_quit()) break;
        if (n % 60 == 0) check_nvram();
    }
    sound_stats s; sound_get(&s); sound_stop(); check_nvram(); while (atomic_load(&save)) usleep(10000);
    int k = n < room ? n : room; printf("%d frames, %u vblanks missed, %d resets\n", n, missed, resets); if (!k) return code;
    show("running", t, k, 0); show("waiting for the SHARC", t, k, 1); show("waiting for the vblank", t, k, 2);
    printf("sound: %u steps, %u dry, %u late, %u lost, least queued %d us; sender: %u copies of %u words, %u writes, %u reads, %u waits\n", s.steps, s.dry, s.late, s.lost, s.queue_min, cg_stats.copies, cg_stats.words, cg_stats.writes, cg_stats.reads, cg_stats.waits);
    printf("core: status %016llx, unknown command %s\n", (unsigned long long)link_status(), *link_ctrl(0x1c) & 2 ? "YES" : "no");
    if (log) { FILE *o = fopen(log, "w"); if (o) { for (int i = 0; i < k; i++) fprintf(o, "%lld %lld %lld %u %u %u\n", (long long)t[i].cpu, (long long)t[i].waited, (long long)t[i].vblank, t[i].missed, t[i].flips, t[i].swaps); fclose(o); } }
    link_close(); return code;
}
