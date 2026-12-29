# Gradius IV on the MiSTer: PPC on the ARM, SHARC and Voodoo in the FPGA

Status: phases 0 to 2 done, phase 3 running on the board. **G1, G2 and G3 passed**, G3 on the condition that CPU 0 is the
game's alone, which `bench/port_on_board.sh` arranges by thread. Phase 1's gate is met for the graphics board; the sound chip's writes differ
from MAME's in the order between voices (below). Phase 3 boots and plays in both picture modes; its comparison with the
20261212 release, pads and a listen to the sound are open.

Tags: **[M]** measured for this plan (`tools/iface_run.py`, `tools/iface_report.py`,
`tools/ppc_census.py`; MAME 0.289; attract frames 700-4299, stage 1 play frames 1501-6499),
**[H]** from the KonamiHornet core's docs or its fit report (`cbc7989`, seed 5),
**[B]** measured on the DE10-nano by a sibling project, **[E]** estimate, not tested.

## Decision

1. **Emulate the PPC with a small dynarec. Do not decompile first.** The load is low, the program is
   a static integer-only image, and a dynarec keeps all six sets working.
2. **Hand over the scene through DDR3, with Pinedra's control block, command ring, fences and input ring.**
   `docs/INTERFACE.md` is the specification.
3. **Expect about 4,300 ALMs and 144 M10K back, not the whole FPGA.** The block RAM matters most.
4. **Stop at gate G2 if the ARM cannot hold the load**, before any FPGA work.
5. **Both of the game's picture modes, as an option**: 24 kHz (512x384, 58.41 Hz) and 15 kHz (512x192,
   60.09 Hz), chosen by the Monitor Type DIP, which the game reads at power-on. 24 kHz at full rate is the
   target.
   No 31 kHz output: higher resolutions come from MiSTer's HDMI scaler.

## What the SDK can and cannot give

The FPGA holds one bitstream. Pinedra's `libGL` needs Pinedra's GPU core, so it cannot run beside the
SHARC and Voodoo. This project therefore uses the SDK's toolchain, launcher and packaging, with our
own core, as Pinedra Collection's SPEC VR2 titles do (`pinedra-collection/ports/CORES.md`).
Our core has the same control block and input ring, so Pinedra Collection's daemon can serve it. The sound
board runs in the same program and plays through `/dev/MrAudio`.

## The CPU/FPGA interface

### What crosses today

Per frame, median / p95 / max **[M]**:

| Traffic | Attract | Play |
|---|---|---|
| PPC writes to shared RAM, bytes | 564 / 15,102 / 18,700 | 9,116 / 17,426 / 192,074 |
| Bank flips with a SHARC interrupt | 1 / 1 / 1 | 1 / 1 / 7 |
| K037122 SRAM writes, bytes | 240 / 6,592 / 61,552 | 0 / 128 / 49,152 |
| PPC reads of shared RAM, K037122 | 0 | 0 |
| PPC polls of the SHARC status byte | 4,197 / 10,796 / 18,973 | 1,278 / 8,075 / 49,681 |

- In play each hand-over is one block from offset 0, every word written once. The SHARC reads it
  99.9% in sequence and reads nothing left over from earlier frames (1,800 frames).
- The PPC builds the block during the frame before, then flips once, 0.45 ms after the frame starts.
- The SHARC answers with two status bytes. Flip to last answer: 3.3 ms median, 12.2 ms p95.
- **Boot differs.** From frame 152 to 700 the PPC reads shared RAM back 11,532 times (the SHARC upload
  check) and the SHARC reads 5,334 words the current hand-over did not write.

### Choice

| Interface | Verdict |
|---|---|
| Forward every PPC access as it happens | No. The polls alone would cost up to 8.6 ms a frame at 174 ns an uncached read **[B]** |
| Light-weight HPS-to-FPGA bridge | No. MiSTer's `sys/` does not instantiate it, and `sys/` stays untouched |
| **Pinedra's command ring in DDR3** | **Yes** |
| Cut at the Voodoo's commands, SHARC on the ARM too | Fallback only, see "If it is still too slow" |

### The hand-over

![One frame between the ARM and the FPGA](frame.svg)

- The PPC's writes go to a copy in the ARM's own cached memory. At the flip, the written range goes to a data
  buffer in DDR3, then the commands into the ring, then the ring's tail.
- The ring keeps the PPC's write order, so the bank flip is one more command and tilemap writes stay in place.
- **Shared RAM stays in block RAM at first**, filled by the ring's copies. Moving it to DDR3 behind a prefetch FIFO frees
  its 128 M10K, and is a later step inside the core that the ARM does not see.
- The core writes its status to DDR3, so the ARM never waits for a read reply from the FPGA's logic.
- NVRAM, the clock and the sound mailbox move to the ARM. They no longer cross.
- Pads reach the ARM through the core's input ring, DIPs as OSD options.

### Cost

| | Bytes | ARM copy, write-combined 658 MB/s **[B]** | FPGA copy, one word a 64 MHz clock **[E]** |
|---|---|---|---|
| p95 play frame | 17,426 | 0.03 ms | 0.07 ms |
| Worst frame (an upload burst) | 192,074 | 0.29 ms | 0.75 ms |

On the board, 192 KB of scene and 61 KB of tilemap (259,072 bytes), written and then copied, take 1.37 ms p50 from the
first store to the fence seen **[M]**; these rates give 1.41 ms. Beside the dynarec and sound it is 1.50 ms.

The strongly ordered mapping reaches 93 MB/s **[B]**, 0.19 and 2.1 ms. Data may also go out before the flip, while the
SHARC works on the other bank; then its copy costs the frame nothing.

**Latency:** the real risk is Linux waking the ARM late after vblank, because each lost millisecond
comes off the SHARC's 17. Two steps:

1. Same order as the board: vblank, PPC flips, SHARC starts.
2. Then post early: the block is finished well before vblank in normal frames, so a further command could
   hold the ring until vblank. That removes the wake-up from the path. It must keep MAME's swap
   sequence. Not specified yet.

### The round trip on the board

G3: core `61e9aa7` (seed 3, timing met), no game in it. The game thread (CPU 0, FIFO 10) sleeps until 0.3 ms before the
vblank, polls for it, and sends a bank flip, 16 writes and a fence. Times are from the vblank until the ARM sees the
fence, so they include more than the gate's "tail seen" (`src/host/link.c`, `bench/link_test.c`, `tools/link_times.py`).

| Beside it | CPU 0 | Frames | p50 | p99.9 | Worst | Over 1 ms |
|---|---|---|---|---|---|---|
| The system's services, in a busy spell | shared | 3,505 | 36 us | **11.3 ms** | 14.1 ms | 838 |
| The same, quiet | shared | 2,337 | 20 us | 0.07 ms | 0.08 ms | 0 |
| The same, quiet | own | 2,337 | 20 us | 0.12 ms | 0.16 ms | 0 |
| Two loops reading `.mra` files from the card | shared | 1,753 | 20 us | **7.7 ms** | 7.8 ms | 212 |
| The same | own | 1,753 | 20 us | 0.24 ms | 0.53 ms | 0 |
| Dynarec on CPU 0, sound on CPU 1 | shared | 3,505 | 20 us | 0.13 ms | 0.24 ms | 0 |
| The same, two memory copy loops, card reads | shared | 3,505 | 35 us | **2.2 ms** | 2.7 ms | 19 |
| The same | own | 3,505 | 35 us | 0.52 ms | 0.74 ms | 0 |

- The link is not the cause of the late frames: tail stored to fence seen is 9-12 us p50, 0.4 ms at worst.
- The kernel is built `PREEMPT_NONE`: a program in a long system call on CPU 0 keeps the game thread waiting whatever
  its priority. Remote and playlog were the busiest services in the first run; that spell did not come back, the card
  readers stand in for it.
- **CPU 0 has to be the game's own**: a cgroup v2 cpuset partition, `isolated`, with CPU 0 in it
  (`bench/link_isolated.sh`). It undoes itself when it is removed. Pinedra's daemon stops Remote and gives the rest
  `SCHED_IDLE`; a system call under way would still hold CPU 0 (not tested).
- In the port the partition is by thread (a threaded cgroup), as the sound thread runs on CPU 1 in the same process.
- Data: 37.8 million random words into both banks with 34,023 flips and 18 sessions, all read back as written.

## Running the PPC

### Load

- Busy, of 32 MHz: attract 6% median, 41% p95; play 14% median, 35% p95 **[M]**. MAME models no cache
  or bus waits, so its cycles are close to instructions.
- The PPC looked 100% busy in two runs of 18 play frames. In the first, 1515-1531 are a spin on the SHARC's
  status byte (about 49,500 reads a frame) and only 1532 is load: it copies 192 KB from the data ROM **[M]**.
  The second run (5776-5792) was not traced. Outside them the maximum was 72% **[M]**.
- The PPC's DMA is in use: a software memory fill clears 17.9 KB of work RAM, about once a frame in the
  busy windows. Without it the interpreter leaves MAME's trace at instruction 698,513 of the window at
  attract frame 3941 **[M]**. If the stage 4 robots walk on air, check this fill first: removing it does that
  in MAME (Hornet core, `0d75c79`).
- The program is a 0x200000-0x2DFFFF image in RAM, about 3,400 functions (`blr` count). No page of it
  changed across six dumps in attract and play **[M]**. The ROM copy is compressed (inferred: entropy
  about 7.5 bits a byte, and no match for the image).
- Hot code is integer game code building SHARC commands: 215 functions sampled, 8 make 71% **[M]**.

### Options

| | Speed on the A9 | Effort | Main risk |
|---|---|---|---|
| Interpreter | Enough for typical frames at best, not loads **[E]** | Small | Speed |
| MAME's DRC as it is | - | - | **No 32-bit ARM back end.** MAME has x64, ARM64 and a C interpreter; the ARM64 one is 5,777 lines |
| **Own dynarec, MAME's PPC front end and semantics** | 22-36% of a core at 100% PPC load, 8-15% at p95 **[E]** | Medium | Correctness, covered by trace comparison |
| Ahead-of-time translation to C | Similar **[E]** | Medium | The output contains the game's code, so players must build it, per set |
| Decompile everything | Best | Very large: about 3,400 functions, compiler not identified | Behaviour errors, one set only |

The estimate assumes 3-5 ARM instructions per PPC instruction, at the 0.55-0.83 instructions a clock that
Dolphin Blue's translated SH-4 code reaches on this board **[B]**. G2 replaces it with a measurement.

**Decompiling does not help the fit.** The FPGA gets the same resources back whichever way the ARM runs
the PPC. What decompiling buys is speed, which the load suggests is not needed, and changes to the game.

What keeps the dynarec small: integer only, no address translation, code that never changes after boot.
Blocks link directly and need no invalidation outside boot.

Hot functions can be replaced by native C one at a time, by address, each checked against the
dynarec. That is the decompile path, taken only where a profile asks for it. The idle loop
(0x802024D4) is the first: it is passed over, and becomes a sleep in the port.

### Built so far

`src/ppc/interp.c` is the reference, `src/ppc/dynarec.c` the recompiler. Rare instructions go through the
interpreter one at a time; ROM and device accesses go through shared routines that keep the cached registers.
The state is exact at every block boundary.

| Check | Result |
|---|---|
| Interpreter against MAME, every register before every instruction (`bench/check_interp.c`) | 14.19 M instructions in 8 windows match: boot, attract, play, loading |
| Dynarec against the interpreter on the same windows (`bench/windows.sh`, qemu-arm) | Registers, device accesses and final RAM identical, in chunks of 997 and whole |
| Dynarec against the interpreter on random code (`bench/fuzz.sh`, qemu-arm) | 800,000 blocks match |

CR and XER differences that MAME's recompiler leaves for under 64 instructions are allowed, as in the core's own
comparison. A block that overwrites itself without `isync` is not supported.

### Speed on the board

`bench/run_on_board.sh`, dynarec, ARM at 800 MHz, beside Gradius IV on the Hornet core and its sound server. CPU 0 at
`SCHED_FIFO` 10, as Dolphin Blue's game thread. A frame is 533,333 instructions, 16.7 ms of a 32 MHz PPC; "work"
leaves out the frame wait and its polling. Devices are stubs: no bus time.

| Window | PPC work | Whole frame, median | M instructions/s in it | Work in a frame, p95 |
|---|---|---|---|---|
| Stage 1, busy | 28% | 8.5 ms | 63 | 4.3 ms |
| Stage 4, lava, busiest | 62% | 5.5 ms | 97 | 4.7 ms |
| Stage 4, lava, second peak | 55% | 6.0 ms | 88 | **4.8 ms** |
| Stage 4, lava, 15 kHz | 62% | 5.1 ms | 105 | 4.6 ms |
| Stage 1, 15 kHz | 19% | 6.6 ms | 81 | 3.0 ms |
| Attract, busy | 43% | 7.7 ms | 70 | 5.4 ms |
| Stage copy | up to 100% | 13.0 ms | 41 | 14.5 ms |

- **G2 is met**, the first figure narrowly: 4.8 ms against 5, 41 M/s against 32 at worst.
- The lava windows were picked from an invincible run of 60,000 frames in each picture mode, stages 1 to 5
  (`tools/survey.py`). In play the PPC is 27% busy at the median, 41% at p95, 48% at p99 **[M]**; 15 kHz is a point
  higher. Later stages were not reached.
- With a pad plugged in, the USB interrupt runs about 8,000 times a second on CPU 0 and takes about 9% of it (measured by
  Pinedra's author; not checked here whether G2's figures include it). The start script moves it to CPU 1
  (`/proc/irq/N/smp_affinity`) and puts it back at the end.
- On CPU 1 at nice -10, beside Main_MiSTer and the sound, the work p95 is up to 7.9 ms in play. The PPC belongs on CPU 0.
- Single frames of 55-59 ms on CPU 0 only, about 50 ms over the rest. The board has Linux's default limit on
  real-time threads, 950 ms in each second, which would do this to a loop that never sleeps. The port sleeps every frame.
- The first pass over a window, with everything to translate, has a worst frame of 17-33 ms. New code in play will
  cost a late frame unless it is translated ahead, for instance from a saved list of block addresses.

## The whole PPC side

`src/machine/machine.c` is the board round the CPU: memory map, clock and NVRAM, serial port, interval timer, interrupts.
`src/host/cg.c` turns its graphics writes into the ring's copies and writes. One run of MAME, 5,500 frames from power-on
through the stage 1 start and 4,000 frames of play, is the reference (`tools/machine_log.py`).

| Check | Result |
|---|---|
| Interpreter, clock put right at every write, MAME's answers (`bench/check_machine.c`) | All 22,162,338 device writes in MAME's order, and 403,247 system register reads |
| The same through the ring into a model of the core (`RING=1`) | Shared RAM the same at all 27,520 `COMM` writes; tilemap RAM and registers every frame, character RAM every 100 |
| Dynarec with the sound board, only the SHARC's answers and the inputs replayed, nothing put right (`bench/play_machine.c`), qemu-arm and **on the board** | 22,098,438 graphics, 2,508 sound, 4,865 scroll and 4,910 NVRAM and serial writes, each in MAME's order |

- The order is compared at each receiver in the last check: an interrupt's writes come between others of the program's.
  The sums end at the last multiple of 4,096 writes (graphics) or 16 (the others). The watchdog has 45 writes fewer of 37,048.
- The dynarec counts MAME's clocks for each instruction (a divide 33, a multiply 4). With one clock an instruction
  the game came out of the stage 1 load a frame late, and its writes left MAME's.
- The game's wait loop (0x802024E8) is passed over up to the next interrupt when it comes round with the same registers
  and no device access: 78% of the clocks. The port sleeps there.
- The game sends JVS packets by DMA although the harness is JAMMA, and waits for the DMA's interrupt.
- Stage 4's robots are not covered: the recording ends in stage 1.

**The sound chip.** `board.c` makes the same writes at the same 68000 cycles with `fast68k.c` and with Musashi alone (617,389
writes). Against MAME (`tools/chip_compare.py`) all of its 3,569 notes are there, 1 ms apart at the median, 7-8 ms at p99, 20 ms
at worst, but about half are on another voice: MAME's 68000 takes a little longer for a round of the program's loop, so another
voice is free. The writes are therefore not MAME's one for one.

**Time a frame takes**, on the board, menu core, 1 ms of sleep after each frame (`bench/machine_on_board.sh`). The SHARC's
answers cost nothing here, and the ring goes to ordinary memory:

| Play, 4,000 frames | p50 | p95 | p99 | Worst | Over 17.1 ms |
|---|---|---|---|---|---|
| PPC and sender, CPU 0, FIFO 10 | 3.0 ms | 6.0 ms | 6.6 ms | 37 ms | 3 |
| Of it the sender's flips | 0.05 ms | 0.09 ms | 0.12 ms | 0.6 ms | |
| Sound board, same thread | 1.7 ms | 3.2 ms | 3.9 ms | 4.9 ms | 0 |
| PPC and sender, CPU 1 beside Main | 4.8 ms | 9.9 ms | 11.6 ms | 67 ms | 4 |

- G2's 5 ms was for the CPU alone with devices as stubs. With the machine, the sender's bookkeeping and the sound board
  in the same caches, p95 is 6.0 ms.
- The three late frames are the stage copy (1532 and 1533, up to 79,000 writes) and frame 1629, the first with a full scene. In
  MAME the PPC is at 100% in 1532 too. At boot 81 frames are late, the last at 680; the attract
  sequence after them stays under 8 ms.

### The port

`src/port`: the machine, the link, the sound thread, pads, DIPs and NVRAM in one program, `gradius4`. A frame of the machine
runs at each of the core's vblanks. A poll of the SHARC or the sound board that finds nothing new waits until the real time has
come up with the game's. Without that the boot's SHARC test timed out on the board: it polls every 0.1 ms and counts.
The OSD's reset starts a new session with the NVRAM as it is.

`bench/test_port.c` runs it in real time on a model of the core, with the SHARC's recorded answers and the recorded inputs as
pad events. On the PC, x86 and ARM (qemu) **[M]**:

| Recording | Frames | PPC writes against MAME |
|---|---|---|
| 24 kHz, boot to stage 1 | 5,499 | the same |
| 15 kHz, boot to stage 1 | 3,400 | the same |

**On the board** (`bench/port_on_board.sh`), Hornet core `830cb34` seed 3, the recordings' inputs in place of the pads **[M]**:

| | 24 kHz | 15 kHz |
|---|---|---|
| Frames | 5,510 | 3,910 |
| Vblanks missed, all but one before frame 210 | 26 | 26 |
| Play to frame 5,000 (15 kHz: 3,750): frames without a new scene | 1 (3181) | 0 |

- 24 kHz from frame 1,500: the PPC and sender run 2.3 ms p50, 4.4 ms p95, 5.1 ms p99, 23.8 ms at worst (the stage load), with
  the sound thread on CPU 1. The game waits for the SHARC 0.95 ms p50 and 6.1 ms p95.
- Frame 3181 ran 18.2 ms without a poll; the frames beside it 4 ms. The cause is not known.
- At 5026, just after Start is pressed again, the game waits 15 frames for the SHARC. MAME's run has no such wait. Not looked into.
- Coin, Start, the power meter's choice, moves and shots work through the input ring from a keyboard. Pads are not tried.
- Another core loaded in the middle: the port ends with 75 and CPU 0 is given back. The OSD's reset is tried on the model only.
- The partition works by thread: the game's thread in a threaded cgroup with CPU 0 `isolated`, every other thread on CPU 1.
- The sound thread ran dry once in most runs, at the start or in the load; never late, nothing lost. Nobody has listened yet.
- The pictures were looked at, not compared with MAME's: attract, title, power meter, stage 1, 15 kHz stage 1.

### Stages 1 to 4 at 24 kHz

One game through stages 1 to 4, scripted and invincible, on the board with core `830cb34` seed 3 and in MAME (`tools/stages.py`,
`tools/stage_speed.py`) **[M]**. MAME hands over a scene in all but 64 of its 45,440 frames.

| | Vblanks with a new scene | ARM side p50 / p95 | Waiting for the SHARC p50 / p95 |
|---|---|---|---|
| Stage 1 | 96.1% | 4.9 / 6.0 ms | 7.5 / 11.1 ms |
| Stage 2 | 93.6% | 5.5 / 6.8 ms | 5.2 / 11.3 ms |
| Stage 3 | 99.1% | 3.9 / 6.7 ms | 3.5 / 8.0 ms |
| Stage 4 | 99.0% | 5.3 / 6.7 ms | 8.4 / 11.8 ms |

The same run on core `1493862` seed 3 (SHARC at 51.2 MHz, faster Voodoo, the front buffer taken at each line) **[M]**:

| | Vblanks with a new scene | ARM side p50 / p95 | Waiting for the SHARC p50 / p95 |
|---|---|---|---|
| Stage 1 | 99.4% | 4.9 / 5.9 ms | 5.8 / 8.6 ms |
| Stage 2 | 99.7% | 5.5 / 6.9 ms | 3.3 / 8.6 ms |
| Stage 3 | 99.9% | 4.1 / 6.6 ms | 2.6 / 5.8 ms |
| Stage 4 | 100.0% | 5.3 / 7.0 ms | 6.2 / 9.1 ms |

96 vblanks in play have no new scene, where `830cb34` has 1,290. No vblank missed in play. The slowest 500: 91% in stage 1 (9,000).

On `830cb34`:

- One vblank was missed in play, in stage 1. The slowest 500 vblanks (MAME's frames): 50% at stage 2's flower boss (20,500), 72% on
  the way to it (19,000), 77% in stage 1 among the suns (4,000), 91% late in the lava (40,500).
- 1,290 vblanks have no new scene. In the frame before one the ARM side is 5.9 ms and the wait 11.4 ms (p50), together just over
  the 17.12 ms there are. The wait is the larger part: SHARC and Voodoo, not told apart here.
- An earlier run wrote the invincibility byte every frame. It is in a page of the program, which the recompiler then interprets
  for good; `-p` writes only a byte that differs.
- **The boss of stage 2 is not limited by the ARM.** The same stretch before and after that change, frames 9,000 to 11,000 of a
  game started in stage 2: ARM side 11 to 13 ms p50, then 6.1 to 6.7 ms, wait for the SHARC 4 ms, then 9.5 to 9.8 ms, and the
  same share of new scenes to a point or two in 4 of the 5 parts.
- Of the ARM's 6 ms there (`bench/profile.c`, `tools/profile_report.py`) translated PPC code is about 2 ms, instructions done by
  `ppc_exec` 1.2 ms, the rest graphics writes, polls and the kernel.
- `tools/machine_log.py 10400 stage2` records that part in MAME: the replay's writes are MAME's in all 10,400 frames, x86 and ARM.
- `-p 1200:4936:4` starts a new game in stage 4; the lava begins about 3,400 frames later.

**The lava's haze glitches on the board**, by eye. The game's swap command is always 0: swap at once, 0.45 ms after MAME's frame starts
**[M]**. The core does it when its turn comes, after the scene before, and takes the picture's address once a frame, 1.3 ms after the
vblank. After a later swap the next scene is drawn into the buffer on the screen.

`bench/swap_times.c` times the clear that follows the swap. A reading over 2.5 ms is a swap too late for certain, as the clear takes
at most 1.2 ms to where it is timed (from the RTL). Core `830cb34`, a game started in stage 4 **[M]**:

| Vblanks | Median | Over 2.5 ms | Worst |
|---|---|---|---|
| Before the lava, 2,178 | 1.6 ms | 0.4% | 2.8 ms |
| Lava, 4,169 | 1.5 ms | 3.4% | 12.3 ms |
| Worst stretch of the lava, 176 | 2.3 ms | 47% | 8.2 ms |

The late ones come in bursts. The run of all four stages, timed from vblank 37,344 to 42,892, has 2.9% over 2.5 ms, and 25 to 54% per
hundred vblanks from 41,244 to 41,643. No picture of a late frame has been taken.

The core's fix is `87441f1`: each line takes the front buffer anew, so a late swap is a tear and no longer a half-drawn picture. That
core also writes 0x2008 again at the swap, which `swap_times` now times directly. `1493862`, the same 5,549 vblanks: one swap in each,
median within the first poll (0.1 ms), p99 0.72 ms, 3 after the picture's start at 1.32 ms (1.6, 5.2, 8.8 ms), none from 41,244 to
41,643 **[M]**. A screenshot of the lava has its haze whole; the moving picture is still to be judged by eye.

### The overlay

F9 shows Pinedra's kind of performance panel (`src/port/overlay.c`; how it reaches the picture: `docs/INTERFACE.md`, "The picture"). FPS is new pictures a second,
CPU the ARM's work a frame, WAIT its wait for the SHARC; red marks are vblanks without a new picture. `PND_HUD=1` starts with it on. In the lava with the
panel on, new scenes and the ARM's times are those of the run without it, and its thread takes about 5% of CPU 1 **[M]**.

## Sound

The Hornet sound board is part of this program: `src/sound/board.c` (memory map, K056800, timer, after MAME),
Musashi in `src/m68k`, `pcm.c` for the RF5C400. `sound.c` runs it on a thread on CPU 1, `SCHED_FIFO` so that
Main_MiSTer cannot hold it up, and writes to `/dev/MrAudio`. No server to install, and nothing of the sound crosses
to the FPGA. The sound server must not run at the same time: both would write to the same device.

- The PPC's sound writes go over in memory with their time (`sound_write`), and `sound_time` says how far the PPC is.
  It does a frame's work at once, so the thread puts its time on the sound's clock, just late enough that no write
  comes too late. After a slow frame the extra delay goes away again at 1 ms each half second.
- The thread renders 4 ms at a time, paced by the clock and put right by the device's own queue level every 16 steps.
- 44.1 to 48 kHz is a filter of 32 points (server: linear): flat to 16 kHz, -3.6 dB at 20 kHz, errors about -81 dB.
- MAME renders this game's sound in blocks of 20 ms, so register writes land on that grid. The thread uses 4 ms. Its
  output therefore differs from MAME's; at MAME's blocks `board.c` gives the bench's samples over 94 s
  (`bench/sound_play.c check`).

Played on the board from the recording, menu core, a frame's writes in one burst and every 97th frame 12 ms late **[M]**:

| Queue | Stretch | CPU | Least queued after the start | Gaps, late or lost writes |
|---|---|---|---|---|
| 24 ms | 28-48 s | 13.9-14.3% | 23.9 ms | none |
| 12 ms | 60-90 s | 15.9-16.1% | 11.9 ms | none |
| 12 ms, two busy loops on CPU 1 | 60-74 s | 16.1-16.4% | 11.9 ms | none |

The board without the thread takes under 9% over 0-60 s. A write to the device costs 74 us (1.9% of the CPU), a reading
of the queue 86 us (0.1%). The rest of the difference is not measured apart. Not yet tried beside a running game.

How the sound board got here. Share of CPU 1, on the board beside the game **[M]** (`bench/sound_split.cpp`):

| Sound board | 28-40 s of play | 60-90 s |
|---|---|---|
| As in the server: 68000 46%, mixing 9-12%, rest 2% | 56.7% | 60.4% |
| ROM and RAM read directly, no register copy before every instruction | 28.5% | 32.1% |
| And the busiest functions in C (`src/sound/fast68k.c`) | 16.2% | 20.1% |
| And run 4 ms at a time instead of 1 | **13.5%** | **17.4%** |

With the NEON mixer (`src/sound/pcm.c`), 4 ms at a time. The two rows are one build, in which the board's code is
compiled without link-time optimisation so that the parts can be timed; it is 2-3 points slower than the one above:

| | 28-40 s | 68000 | Mixing | 60-90 s | 68000 | Mixing |
|---|---|---|---|---|---|---|
| Old mixer | 15.7% | 5.7% | 9.3% | 20.4% | 6.9% | 12.8% |
| NEON mixer | **9.7%** | 5.8% | 3.2% | **11.8%** | 6.9% | 4.1% |

- The mixer does left and right only, in runs of up to 128 samples without a loop point or a change of envelope phase,
  eight samples at a time. A gain from the pan table has a 31-bit multiplier that truncates as the double does for
  every possible sample (checked at start). Envelopes are fixed point; a run with a product too near a whole number is
  done again in doubles, 1.5% of the runs in the recording.
- It gives the samples of MAME's code: the whole recording, and 7.3 million frames of random registers with the voices'
  positions (`bench/fuzz_pcm.cpp`).
- The output is the same: over 94 s, every write to a chip at the same 68000 cycle, the RAM without the stack after
  each step, and all samples (`CHECK=1`).
- The 68000 may not sleep between timer ticks. Each round of its main loop updates one of the 32 voices, about four
  rounds a tick, so fewer rounds would make vibrato and fades coarser. The C functions therefore take the cycles the
  program would have taken.
- In C: the main loop's idle work, a voice's update, the timer interrupt, and the scans of tracks, parts and voices.
  About 45 of the program's 171 functions run in play. The rest stay on Musashi, as does a call that an interrupt
  would cut in two. Emulated instructions fall from 1.2 to 0.25-0.31 million a second.
- `fast68k.c` follows Konami's program closely. That matters if the repository is to be published.

Left to gain: the 68000's 6-7%, by the rest of its functions in C.

## What the FPGA gets back

Current fit: 39,683 of 41,910 ALMs, 553 of 553 M10K **[H]**. With the PPC side out: 34,312 ALMs and 501 M10K
(branch `pinedra`, `f6c1a64`), and 34,956 and 502 with the ring reader (`6d144d9`), the shared RAM still in block RAM. That
fit misses the framework's HDMI clock by 0.227 ns; other seeds have not been tried. The table was the forecast.

| Leaves | ALMs | M10K |
|---|---|---|
| PPC core | 3,530 | 0 |
| PPC instruction cache | 361 | 6 |
| Shared RAM | 9 | 128 |
| Sound bridge | 213 | 2 |
| Clock and NVRAM | 180 | 8 |
| **Total** | **4,293** | **144** |

The ring reader and input bridge cost 644 ALMs and one M10K back. The shared RAM's 128 M10K return
only when it moves to DDR3. Bus glue, cheats and an SDRAM port
also shrink, not counted. The SHARC stays at 14,657 ALMs and the Voodoo at 7,768; `sys/` takes about 6,600.

It also removes one of the three causes of slowdown the core's README names, the PPC's memory port. The
other two are the SHARC's geometry and the Voodoo's texture fills. Candidates for the freed space,
each to be measured in `board_tb` before it is built:

1. **Texture traffic to SDRAM**, which the PPC no longer uses, leaving DDR3 to frame and depth.
2. **Larger texture cache.** Today 1,024 tiles; the lava frame touches 9,001 **[H]**. Every 1,024-tile
   layout missed about as often, so replay 2,048 and 4,096 offline first.
3. **SHARC clocks per instruction** (about 2.5 at 48 MHz **[H]**): undo area savings that cost clocks.
4. **Fitter headroom**, so both clocks can rise.

## Menu entries without Pinedra Collection

`standalone/`: `hornet_setup.sh` puts an `.mra` for each game into MiSTer's `_Other` and a copy of the core into `_Other/cores`, and `launcher.sh`
starts the game when MiSTer loads the core under its name. `launcher.txt` has the games and the names of their buttons. `osd/` has each game's lines in the OSD.
Checked in MAME's test menus or in play: all but Gradius IV's Power Up and Missile.
Service Mode is a line of the OSD from the core's `e6ab2bd` on (`docs/INTERFACE.md`, 0x2018); it opens Thrill Drive's test menu on the board.

## NBA Play By Play

The second title: MAME's `nbapbp`, one graphics board as Gradius IV. The program is the same, with the
game's name first: `gradius4 nbapbp <folder>`, or `gradius4 gradius4 <folder>`. `GAME=nbapbp python tools/rom_images.py` makes the images in `work/roms-nbapbp`.

**The ARM side runs.** What it has beyond Gradius IV: the X76F041 security chip, 16 MB of samples, the tilemap RAM read back
(720 reads from frame 1983 on), its own idle loop. The C sound functions are Gradius IV's program only and stay off, so the
68000 is all Musashi. No JVS boards: MAME's recording is held to that too (`tools/mame/machine.lua`).

| Check, 3,000 frames with coin, Start and play | Result |
|---|---|
| `play_machine`, x86 and qemu-arm | All 11,111,538 graphics writes, and every NVRAM and security chip write, as MAME's |
| `check_machine`, on MAME's clocks | The same to frame 1552; there a watchdog kick that depends on elapsed time comes one turn of a loop later |
| Sound notes, 1,550 frames | 240 of 240, 2.4 ms apart at most |
| `test_port`, in real time, 2,300 frames | One run the same; others part at frame 2153 with positions off by one. The game reads a changing byte from the sound board every frame, whose phase differs from run to run; not proved to be the cause |

**On the board** (`build_fog1`), 37,322 frames of attract and the user's play: 54 vblanks missed, the PPC 1.7 ms a frame at p50 and 10.2 at p99,
the sound queue empty 39 times, all but one of them in the first seven minutes.

The buttons, each pressed at the same moment of a game in MAME: 1 shoots, 2 passes, 3 blocks.

Not done: players 3 and 4, who need a JVS board.

**What the core lacks** (censuses with `tools/census.py`: 5,000 frames of attract, 5,500 with play):

| Part | NBA | Core | Needed |
|---|---|---|---|
| SHARC data memory | 0x28000-0x287FF and 0x29800-0x2EBFF, about 23K words | 16K words from 0x28000 | 24K words with a remap: 32 more M10K of the 41 free |
| K037122 SRAM | Quarters 1, 2 and 4 (palette in the fourth, control bit 2 set) | Quarters 1 to 3 | The third block at the fourth quarter for this title; no more memory. `hornet_video` has the palette's base already |
| Fog | On, by table: up to 95/256 of the fog colour, in the last 9 of 64 depth steps | None | Table, one blend a pixel; without it far objects are clearer |
| SHARC instructions | None of those left out | | Nothing |
| Texture formats, blending, depth | Within what is built, by the registers' values | | Pictures to compare |

## Thrill Drive and Teraburst

`gradius4 thrilldgeu <folder>`: the Hornet version of Thrill Drive (`thrilldg*`), one graphics board; the NWK-TR version has two.
`gradius4 terabrst <folder>`: Teraburst. Images with `GAME=<set> python tools/rom_images.py`.

| Beside Gradius IV's boards | Thrill Drive | Teraburst |
|---|---|---|
| On the ARM, built | GN676 LAN board (its self-test's answers), ADC12138 converter for wheel, gas and brake | GN680 gun board, 4 MB program |
| Its own 68000 | None | Not emulated: the gun positions are worked out in C, as MAME does; the game sends only commands 1 to 3 |

| Check, 3,000 frames with coins, Start and play | Thrill Drive | Teraburst |
|---|---|---|
| `check_machine`, LOOSE and RING, on MAME's clocks | All 6,889,297 writes the same | All 4,782,102 writes, and the guns' answers, the same |
| `play_machine`, x86 and qemu-arm, on its own clocks | The same to frame 2290; at 2300 one value is off by one | The same to frame 2150; then one frame late after a load, and the replay cannot go on |
| `test_port`, in real time | 2,280 frames the same | 1,700 frames the same in one run of three; the others are a frame late after a load |

Teraburst gets no vblank until the SHARC has answered once: with one before that it starts a scene on a board not loaded yet.
On the board Teraburst stopped for good with core `47f449e` (swap 1,547 of the attract mode): it had no packed SHARC DMA. With `5539a8b` the attract mode ran 6,443
frames and the recorded play 7,865, one run each: 16 vblanks missed, 7 of them after frame 200; the wait for the SHARC p99 8.6 and 5.9 ms.
The Earth and the heroes of Teraburst's attract mode were almost black until core `0728179` (palette write enables).
Thrill Drive runs on the board with core `b5c921b`. Its own rate is a picture every second vblank, 29.2 a second.
With 8 MB of translated code, a race missed 1,478 vblanks in 8,000 frames, 24.6 pictures a second: the store filled up, was thrown away and translated again.
With 30 MB, just under a branch's reach, a scripted race (`-i` buttons, `-a` wheel and pedals) missed 30 vblanks in 4,254 frames, 29.0 pictures a second. The store still filled about every 900 frames, for 85 to 125 ms each time.
In the profile of that race (`bench/profile.c`; the profiler itself slows it, 56 missed) translation took 92 to 136 ms of each such frame, and 7 of the 20 ms of the frames of 17 to 30 ms.
12,702 of the 15,187 blocks began one instruction after another: at the end of a time slice `dyn_run` translated a block at every instruction it stepped over, and did not run it. It no longer does: 5.7 MB instead of 18.4 MB in 2,280 frames of recorded play. The same race then missed none in 4,254 frames, at 29.2 pictures a second, and ended with 20.2 of the 30 MB used. Other courses and longer play have not been measured.
Thrill Drive's 'driving technique' chart is in the core from `build_rev2` on, not yet confirmed on the screen. 15 kHz as the default, NBA's 600 pixels, and interlaced 15 kHz for Thrill Drive, Teraburst, the logo and the start of every game are in `build_f1s3` (core `878cdf2`, `docs/INTERFACE.md`). On the board: Teraburst interlaced at 58.7 pictures a second in attract; with `build_il2`, which differs in the field signal only, Gradius IV 512 x 192 and NBA 600 x 236 at 60, Thrill Drive interlaced at 29.2. Not done: the analog output looked at; the sound programs run on Musashi alone; the older Teraburst (`715a02`) has no wait loop set.

What core `5539a8b` lacked; `b5c921b` has the memory, fog and palette textures (`tools/census.py`, 3,000 frames of attract and 4,500 with play):

| Part | Thrill Drive | Teraburst | Core |
|---|---|---|---|
| SHARC data memory | 30K words, 0x28000-0x2F7FF: 56 more M10K at NBA's rate, 41 are free | 21K words within 0x28000-0x2E7FF | 16K words |
| K037122 SRAM | Quarters 1, 2 and 4, the third only in the boot test | Quarters 1, 2 and 4 | Quarters 1 to 3 |
| Fog table | Up to 100/256 | Up to 255/256 | None |
| Palette textures (P8) | Used | None | None |
| SHARC instructions, blending, alpha and depth tests | Nothing left out | Nothing left out | |
| Triangle clip by the row before the y flip | Needed for the mirror | No difference | By the row after it |

Thrill Drive's rear-view mirror is a second render, already flipped by the game: clip rectangle x 128-384, y 312-376, a fast fill,
215 triangles in the frame looked at. MAME 0.289 shows only the fill: it clips triangles by the row after the y flip (`voodoo_render.cpp`, `rasterizer`),
the fill by the row before it. `vraster` does the same (`row_skip`). MAME with the one comparison changed draws the mirror and leaves the
rest of that picture alone; 20 pictures each of Gradius IV's and Thrill Drive's attract modes and 16 of Teraburst's are the same with and without it.
A full-height clip hides the difference.

## Phases and gates

| Phase | Work | Gate |
|---|---|---|
| 0a | PPC interpreter in C, from MAME's semantics | **G1:** matches MAME on the core's windows (1,000,000 boot, 743,505 attract, 2,000,000 play instructions) |
| 0b | Dynarec, timed on the board beside Main_MiSTer and the sound server | **G2:** p95 play frame under 5 ms, 32 M instructions a second sustained. Fail: native hot functions, then reconsider |
| 0c | Control block and ring on the board in a small test core | **G3:** p99.9 from vblank to ring tail seen under 1 ms, ARM loaded. Passed with CPU 0 the game's own |
| 1 | Whole PPC side on the PC and on the ARM, SHARC replies replayed from MAME; the sound board in the same program | The ring's writes identical to MAME's, boot to stage 1; RF5C400 writes identical to the emulated board's. Passed for the ring; the RF5C400's are the same notes, not the same order |
| 2 | FPGA: control block and ring reader in, PPC and its RAM out | `board_tb` driven by the ring matches today's pictures at 2150, 3900, 7500, 44400 |
| 3 | Joined on the board: pads, DIPs, NVRAM, sound in one process | Boots and plays in both picture modes, no slower than the 20261212 release |
| 4 | Spend the freed space, one measured change at a time | Lava and stage 4 at full rate, 24 kHz |
| 5 | Packaging for Pinedra Collection | Installs and quits like the SPEC VR2 titles |
| 6 | Optional: native or decompiled functions | Only where a profile or a feature needs it |

0c can run beside 0a and 0b. None of the three changes the existing core.

## Risks

| Risk | Likelihood | Impact | Evidence | Answer |
|---|---|---|---|---|
| Freed space does not reach full speed | **Medium-high** | High | SHARC and Voodoo limits remain; only about 10% of the ALMs return | Measure each candidate in `board_tb` during phase 0; the go decision weighs it |
| Late wake-ups eat the SHARC's frame time | Low with CPU 0 its own, else high | High | 0.5 ms p99.9 under load, 2-11 ms when other programs may use CPU 0 **[M]**; SHARC p95 is 12.2 of 17 ms in MAME | The partition, by thread; early posting |
| Sound, Main and the USB interrupt compete for CPU 1 | Medium | Medium | Sound takes 14-16% of it, Main_MiSTer polls all the time **[M]**, the interrupt about 9% | Again beside the game, with the USB interrupt on CPU 1 |
| ARM traffic slows the Voodoo's DDR3 reads | Low-medium | Medium | A lone read went from 161 to 167 ns with a PSP game running **[B]**; the Voodoo waits on latency **[H]** | Not measured in G3, which had no game drawing: measure with a recorded scene; textures to SDRAM |
| Stages after the fifth load the PPC more | Low-medium | Medium | Stages 1-5 are measured; stage 4's lava is the peak | Repeat the survey further into the game |
| Dynarec errors | Low | Medium | 5,500 frames on the board give MAME's writes; other code runs in later stages | Interpreter as reference, block-by-block comparison |
| Timing the game depends on (timer, status polls) | Medium | Medium | One clock an instruction already lost a frame at the stage 1 load | Count MAME's clocks, tie frames to the FPGA's vblank and polls to the real time |
| Memory map clash with Pinedra's control block at 0x31000000 | Certain | Low | Hornet's ROM image covers it | New map in `docs/INTERFACE.md`; only the 16 MB CG ROM must reach the FPGA |
| Stale SHARC status after a flip | Medium | High | The PPC's write now takes until the core's next poll to arrive | The status word counts the flips it has seen; the PPC's read waits for its own |
| DDR3 port hang after a reset mid-burst | Low | High | Happened on this core; needed a reboot **[H]** | Keep the drain-on-reset fix |

An existing bug worth watching: stage 4's walking robots walk on air **[H]**, noted as game logic, not drawing.
Phase 1's recording ends before it: record stage 4 to see whether the PPC side differs from MAME there.

## If it is still too slow

Moving the SHARC to the ARM as well would free another 14,657 ALMs and 156 M10K. Its program is also
static, and the second CPU core is only partly used. It is a much larger speed risk: up to 86% of a
36 MHz floating-point DSP in play **[H]**. Test it on the PC only if phase 4 stalls.

## Not measured

- Stages after the fifth.
- The machine against MAME after stage 1.
- Whether a larger texture cache or SDRAM textures help.
