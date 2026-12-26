// SPDX-License-Identifier: GPL-3.0-or-later
// Where the sound board's time goes:  sound_split <audiocpu.bin> <rfsnd.bin> <sndlog.txt> <from s> <to s> [cpu] [-pc]
// FAST=1 in the environment: ROM and RAM read directly; FAST=2: and src/sound/fast68k.c.
// FAST=3: and src/sound/pcm.c for the RF5C400. CHECK=1: the output line has a hash of
// every write to a chip with its 68000 cycle, and one of the RAM after each step, without the stack. STEP=n: n ms at a time.
// Replays the PPC's sound commands (tools/sound_log.py) through arcsnd's unmodified Hornet board, a millisecond at a time as the server does.
// The linker wraps m68k_execute and rf5c400::update_to (bench/build_sound.sh). -pc: where the 68000 is, sampled every 64 cycles.
#include "board.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <sched.h>
#include <sys/resource.h>
#include <time.h>
#include <vector>
// int64_t is long long on the ARM and long on a 64-bit PC
#ifdef __arm__
#define REAL_UPDATE __real__ZN7rf5c4009update_toEx
#define WRAP_UPDATE __wrap__ZN7rf5c4009update_toEx
#else
#define REAL_UPDATE __real__ZN7rf5c4009update_toEl
#define WRAP_UPDATE __wrap__ZN7rf5c4009update_toEl
#endif
extern "C" {
#include "cpus/musashi/m68k.h"
int __real_m68k_execute(int);
void REAL_UPDATE(rf5c400 *, long long);
}
#include "pcm.h"
static pcm chip; static bool own_mixer; static s64 chip_done; static std::vector<s32> chip_out;
static void update(rf5c400 *p, long long n) {
    if (!own_mixer) { REAL_UPDATE(p, n); return; }
    if (n <= chip_done) return;
    size_t at = chip_out.size(); chip_out.resize(at + 2 * (n - chip_done) + 2 * PCM_PAD); pcm_run(&chip, chip_out.data() + at, int(n - chip_done)); chip_out.resize(chip_out.size() - 2 * PCM_PAD); chip_done = n;
}
static int64_t now() { timespec t; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t); return t.tv_sec * 1000000000LL + t.tv_nsec; }
static int64_t in_cpu, in_mix; static bool counting, pcs; static std::map<unsigned, unsigned> hist; static unsigned level[8];
extern "C" int __wrap_m68k_execute(int n) {
    if (!counting) return __real_m68k_execute(n);
    if (pcs) { int used = 0; while (used < n) { used += __real_m68k_execute(std::min(64, n - used)); hist[m68k_get_reg(nullptr, M68K_REG_PC)]++; level[m68k_get_reg(nullptr, M68K_REG_SR) >> 8 & 7]++; } return used; }
    int64_t m = in_mix, t = now(); int r = __real_m68k_execute(n); in_cpu += now() - t - (in_mix - m); return r;
}
extern "C" void WRAP_UPDATE(rf5c400 *p, long long n) {
    if (!counting) return update(p, n);
    int64_t t = now(); update(p, n); in_mix += now() - t;
}
#include "fast68k.h"
// between Musashi and the board
struct side : m68k_bus {
    hornet_board &b; m68k_bus &to; std::vector<u16> rom, ram; bool check, trap; unsigned long long h = 0, hr = 0; unsigned writes = 0;
    side(hornet_board &bd, const std::vector<u8> &prog, int fast, bool chk) : b(bd), to(bd), rom(0x80000), ram(0x8000), check(chk), trap(fast > 1) {
        memcpy(rom.data(), prog.data(), 0x80000); g_m68k_bus = this;
        if (fast) { rd[0] = {(u8 *)rom.data(), 0xfffff}; rd[1] = wr[1] = {(u8 *)ram.data(), 0xffff}; fast_init(ram.data(), rom.data()); }
    }
    void note(u32 a, u32 d) { h = (h ^ (u64(b.time() + m68k_cycles_run()) << 24 ^ u64(a) << 8 ^ d)) * 0x9E3779B97F4A7C15ull; h ^= h >> 31; writes++; }
    u32 read8(u32 a) override { u32 d = to.read8(a); return own_mixer && a >> 12 == 0x200 ? pcm_read(&chip, (a & 0xfff) >> 1) >> (a & 1 ? 0 : 8) & 0xff : d; }
    u32 read16(u32 a) override { u32 d = to.read16(a); return own_mixer && a >> 12 == 0x200 ? pcm_read(&chip, (a & 0xfff) >> 1) : d; }
    void write8(u32 a, u32 d) override { if (check && a >= 0x200000) note(a, d); if (own_mixer && a >> 12 == 0x200) pcm_write(&chip, (a & 0xfff) >> 1, u16(a & 1 ? d : d << 8)); to.write8(a, d); }
    void write16(u32 a, u32 d) override {
        if (check && a >= 0x200000) note(a, d);
        if (trap && a == 0x500000) fast_place(rom.data(), !(d & 1));     // after the program has summed its ROM
        if (own_mixer && a >> 12 == 0x200) pcm_write(&chip, (a & 0xfff) >> 1, u16(d));
        to.write16(a, d);
    }
    void sum() { for (u32 a = 0; a < 0xf000; a += 4) hr = (hr ^ m68k_read_memory_32(0x100000 + a)) * 0x9E3779B97F4A7C15ull, hr ^= hr >> 31; }
};
static std::vector<u8> load(const char *p) { std::vector<u8> b; FILE *f = fopen(p, "rb"); if (!f) { perror(p); exit(2); } fseek(f, 0, SEEK_END); b.resize(ftell(f)); rewind(f); if (fread(b.data(), 1, b.size(), f) != b.size()) exit(2); fclose(f); return b; }
struct event { s64 t; int reg; u8 v; };

int main(int c, char **v) {
    if (c < 6) return 2;
    pcs = !strcmp(v[c - 1], "-pc");
    auto prog = load(v[1]), smp = load(v[2]); double from = atof(v[4]), to = atof(v[5]);
    if (c > 6 && !(pcs && c == 7)) { cpu_set_t s; CPU_ZERO(&s); CPU_SET(atoi(v[6]), &s); sched_setaffinity(0, sizeof s, &s); setpriority(PRIO_PROCESS, 0, -10); }
    std::vector<event> ev; FILE *f = fopen(v[3], "r"); if (!f) return 2;
    char l[256]; unsigned a, d, m; double us;
    while (fgets(l, sizeof l, f)) if (sscanf(l, "PPC W %x %x %x %lf", &a, &d, &m, &us) == 4) {
        int k = 0; while (k < 4 && m != 0xffu << (24 - 8 * k)) k++;
        if (k == 4) continue;
        unsigned b = (a & 0x1ffff) + k, base = a & 0xffff0000; u8 x = d >> (24 - 8 * k);
        if (base == 0x7d010000 && (b & 0xffff) == 4) ev.push_back({s64(us * 16), 8, x}); else if (base == 0x7d030000) ev.push_back({s64(us * 16), int(b & 7), x});
    }
    fclose(f);
    hornet_board bd(prog.data(), smp.data(), u32(smp.size())); size_t e = 0;
    const int fast = getenv("FAST") ? atoi(getenv("FAST")) : 0; const bool check = getenv("CHECK"); std::unique_ptr<side> sd; if (fast > 2) { own_mixer = true; if (!pcm_init(&chip, (const u16 *)smp.data(), u32(smp.size() / 2))) return 3; }
    if (fast || check) sd.reset(new side(bd, prog, fast, check)); std::vector<double> ms; long long sum = 0; int64_t t0 = 0;
    const s64 step = 16000 * (getenv("STEP") ? atoi(getenv("STEP")) : 1);
    for (s64 t = step; t < s64(to * 16e6); t += step) {
        if (!counting && t >= s64(from * 16e6)) { counting = true; t0 = now(); }
        int64_t u = now();
        while (e < ev.size() && ev[e].t < t) { bd.run_until(std::max(ev[e].t, bd.time())); if (ev[e].reg == 8) bd.sndres_w(ev[e].v & 0x80); else bd.host_w(ev[e].reg, ev[e].v); e++; }
        bd.run_until(std::max(t, bd.time()));
        if (check) sd->sum();
        if (counting) { ms.push_back((now() - u) * 1e-6); if (own_mixer) for (int x : chip_out) sum = sum * 31 + x; else for (size_t i = 0; i < bd.pcm().m_out.size(); i++) if ((i & 2) == 0) sum = sum * 31 + bd.pcm().m_out[i]; }
        bd.pcm().discard(); chip_out.clear();
    }
    double span = (to - from) * 1e9, all = 0; for (double x : ms) all += x * 1e6;
    if (pcs) {
        std::vector<std::pair<unsigned, unsigned>> h; unsigned n = 0; for (auto &x : hist) { h.push_back({x.second, x.first}); n += x.second; }
        std::sort(h.rbegin(), h.rend()); for (size_t i = 0; i < h.size() && i < 24; i++) printf("%06x %5.1f%%\n", h[i].second, 100.0 * h[i].first / n);
        for (int i = 0; i < 8; i++) if (level[i]) printf("interrupt mask %d: %.1f%%\n", i, 100.0 * level[i] / n);
        // where the main program (mask 0) is, by 64-byte block, and the code of the hottest
        std::map<unsigned, unsigned> bl; for (auto &x : hist) bl[x.first >> 6] += x.second;
        std::vector<std::pair<unsigned, unsigned>> b2; for (auto &x : bl) b2.push_back({x.second, x.first << 6}); std::sort(b2.rbegin(), b2.rend());
        for (size_t i = 0; i < b2.size() && i < 14; i++) printf("block %06x %5.1f%%\n", b2[i].second, 100.0 * b2[i].first / n);
        if (getenv("DASM")) for (unsigned a = strtoul(getenv("DASM"), nullptr, 16), z = a + 0x200; a < z;) { char t[128]; unsigned k = m68k_disassemble(t, a, M68K_CPU_TYPE_68000); printf("%06x %s\n", a, t); a += k; }
    } else {
        std::sort(ms.begin(), ms.end());
        printf("%.0f-%.0f s of play: %.1f%% of a CPU: 68000 %.1f%%, mixing %.1f%%, rest %.1f%% | a step p50 %.2f p99 %.2f max %.2f ms\n", from, to,
            100 * all / span, 100 * in_cpu / span, 100 * in_mix / span, 100 * (all - in_cpu - in_mix) / span, ms[ms.size() / 2], ms[size_t(ms.size() * .99)], ms.back());
    }
    printf("output %016llx, %zu commands", sum, e); (void)t0;
    if (check) printf(", %u chip writes %016llx, RAM %016llx", sd->writes, sd->h, sd->hr);
    if (fast > 1) for (int i = 0; i < FAST_N; i++) printf("%s %u/%u", i ? "," : "\nin C / left to the program: sequencer, queues, commands, tick, voice, tracks, parts, note on (2), note off:", fast_done[i], fast_left[i]);
    if (own_mixer) printf(", envelope runs %u, done again %u", chip.runs, chip.redone);
    puts("");
}
