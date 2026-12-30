# The interface between the ARM and the core

Everything goes through DDR3. The control block, the command ring, the fences and the input ring are
Pinedra's, as `doc/CORE.md` sections 5 and 6 of [Pinedra GPU SPEC VR2](https://github.com/pinedra-collection/pinedra-gpu-spec-vr2)
describe them (shared parts of level 20). This file says which of them this core has, and what it adds.

Status: the game runs over it on the board, stages 1 to 4 (`docs/PLAN.md`), with the core of commit `1493862` (Hornet core, branch
`pinedra`, `docs/HOST_PORT.md`) and `src/host/link.c`, `cg.c` on the ARM. All six targets are in use. Keys come through the input ring; pads have not been
tried. Times of the link alone: `docs/PLAN.md`, "The round trip on the board". Reviewed by Pinedra's author, before the parts on the picture.

![One frame between the ARM and the FPGA](frame.svg)

## Memory map

| Range | Written by | Use |
|---|---|---|
| 0x3100_0000, 64 KB | both | Control block |
| 0x3180_0000, 1 MB | ARM | Command ring |
| 0x3200_0000, 4 x 1 MB | ARM | Data the commands copy from, a buffer a frame. Worst frame measured: 192 KB scene, 61 KB tilemap |
| 0x3240_0000, 1 MB | core | Read-back (`READ`) |
| 0x3250_0000, 2 x 32 KB | ARM | The overlay's two copies, for a core with the panel |
| 0x3400_0000, 16 MB | ARM | CG ROM image, needed only while it is loaded into SDRAM |
| 0x3F40_0000 to the end | core, ARM | Voodoo frame, depth and textures. The ARM draws its overlay into the frame buffer shown ("The picture") |

Hornet's ROM image at 0x3000_0000 and its sound block at 0x3F20_0000 go away. The image covered the control block.

A 32-bit data word holds the PPC's value: bit 31 is the first byte in PPC order. Two words share a 64-bit beat, the
lower address in the low half.

## Control block

Shared words, with Pinedra's meaning:

| Offset | Written by | Here |
|---|---|---|
| 0x10 | core | Tag "PHNT" (`0x544E4850`) in the low word, this core's level (1) in the high word |
| 0x18 | core | Commands executed, bit 33: unknown command seen |
| 0x20 | ARM | Ring address and size in words |
| 0x30 | ARM | Ring tail [19:0] and epoch [31:20], one 32-bit store. The high word is the daemon's hello |
| 0x38 | core | Ring head, and the epoch taken |
| 0x48 | ARM (daemon) | Picture position. Needed before a release, not for G3 |
| 0x58 | core | Core version |
| 0x60, 0x68 | ARM (daemon) | OSD lines hidden, OSD options held |
| 0xC0 | core | Low word: interface level 17 in [15:0], this core's level in [31:16]. High word: the tag again |
| 0x1000 | core | Fence word |
| 0x1008 | ARM | Owner claim |
| 0x2000, 0x2800 | core; ARM at its start | Input ring: count, then 256 events |
| 0x2008 | core | Vblank count [15:0], bit 16 = 0, bit 17 = 0; high word (0x200c): address of the frame buffer shown. Written at each vblank, and again with the same count when a line first comes from the other buffer |
| 0x2010 | core | OSD options, `status[63:0]` |
| 0x2018 | core | OSD pulsed lines. Bit 63 is "Quit to Pinedra Collection", bit 62 "Service Mode" (cores from `e6ab2bd` on) |

Interface level 17 is what the daemon asks for before it arms Quit. The core writes 0 to 0x60 and 0x68 when
it is loaded, not after a reset: the daemon writes them once a load.
It ignores 0x00, 0x28, 0x50, 0x70, 0x78 and 0x30 bit 32: no bin heap, no host-binned frames, no variable refresh.

The vblank counted at 0x2008 is the game's own (58.41 or 60.09 Hz), never HDMI's: it is the PPC's IRQ0.

Words of this core. 0x3000 to 0x4CFF are not free: from Pinedra's interface level 22 a program's own OSD lines are there.

| Offset | Written by | Content |
|---|---|---|
| 0x8000 | core | [31:0] SHARC status as the PPC reads it at 0x780C0000 (`comm_sharc[0]` with `dsp_state`); [47:32] SHARC writes counted; [63:48] `COMM` writes executed. Both counts are 0 at a session's start |
| 0x8008 | core | [15:0] Voodoo buffer swaps counted |
| 0x8010 | ARM; core at a load or reset | The panel: bit 0 on, the rest its address (8-aligned). 0x8014: bit 0 = the core has it (from `e6ab2bd` on), bit 1 = Monitor Type 0 is 15 kHz (from `93f917e` on), bit 2 = it takes a program's OSD lines, bit 3 = it is on Pinedra's framework (from `e1d17ab` on), bit 4 = it counts late lines (`435db74`), bit 5 = it draws the border (`99fa6c8`). An older core leaves what a newer one wrote there |
| 0x8018 | ARM; core at a load or reset | Bit 1: an interlaced picture on HDMI is 0 Bob, 1 Weave. Bit 0 is not used. From `0a6490d` on. Bit 15 with 12:8, on Pinedra's framework only: the visible area on a CRT, 100 % less so many, from Pinedra Collection's `PND_SAFE`. The ARM writes it again when it reads another value |

0x8000 is one 64-bit write, on every change. After the ARM sends a `COMM` write, a status with an older `COMM` count
is from before it: the emulated PPC's read waits for the count. The board's PPC never sees that gap, because its
write arrives at once. The ARM reads high word, low word, high word, and repeats if the high words differ.

## The picture

The game's swap command is always 0: swap at once. The core does it when its turn comes in the Voodoo's queue, and each line of the
picture is read from the buffer in front at that moment.

- At a vblank 0x2008 is written with the new count and the buffer the last line came from. At a swap it is written again, the same count
  with the new buffer. A swap just before that first write is already in it, and there is no second one. **Who waits for a vblank compares the count [15:0] alone**; who waits for a picture compares the address.
- The swap is 0.1 ms or less after the vblank as a rule (p50), 0.72 ms at p99, and can be later than the start of the picture, 1.32 ms after the
  vblank: then the old picture is above that line and the new one below **[M]** (times), simulated (the look).
- A frame without a new scene has no swap and no second write.
- From `1e5ffdd` on, the 3D picture is black from a load or a reset to the game's first swap, whatever address 0x200c has. The tile layer shows.
  An overlay drawn before that swap is not seen. In simulation; not confirmed on the board.
- Cores before `87441f1` took the buffer once a frame and wrote 0x2008 only at the vblank.

A buffer that has been swapped in is finished: the Voodoo does not touch it until the swap after, which has it cleared. In that time the ARM may
write to it. The overlay (`src/port/overlay.c`) does, from a thread on CPU 1: it waits for a new address, reads what is under its panel, and writes
the panel back. 512 x 384 pixels, RGB565, 1,024 bytes a row, the top row first. The panel starts at row 8, 1.6 ms after the vblank.

**The panel.** 132 x 70 pixels, RGB565, 264 bytes a row, at left 372, top 8, in place of both layers. The core takes the word once a frame, before
the first line. The overlay writes one of two copies after each vblank and then the word, so it never touches the game's picture, and a reset, which
turns the panel off, is made good a frame later. Without the panel it draws into the frame buffer as above, under the tiles. Seen on the board in Thrill Drive (`ed88e1d`); interlaced at 15 kHz it is twice as tall.

## Commands

Header: [31:24] opcode, [23:16] A, [15:0] B, as in Pinedra's ring. Pinedra's opcodes end at 0x09; this core's start
at 0x80. Commands run in order, one after the other.

**A command never wraps.** One that would cross the ring's end is preceded by `NOP`s to the end, and starts at word 0.

| Opcode | Name | Words | Content |
|---|---|---|---|
| 0x00 | `NOP` | 1 | |
| 0x05 | `FENCE` | 3 | Address, value. Written when everything before it has been copied. It does not wait for the picture |
| 0x80 | `COPY` | 4 | A = target; byte offset in the target; DDR3 address (8-aligned); words |
| 0x81 | `WRITE` | 3 | A[7:4] = target, A[3:0] = byte enables (bit 3 is bits 31:24); byte offset; value |
| 0x82 | `READ` | 4 | A = target 0; byte offset; DDR3 address (8-aligned); words. A `FENCE` after it says the data is there |

The targets are `hw_sel` of `hornet_board`'s host port, and the byte offset over 4 is its `hw_addr`:

| Target | What |
|---|---|
| 0 | Shared RAM (PPC 0x78000000), the bank that is the PPC's at that point of the ring |
| 1 | `COMM` (PPC 0x780C0000), `WRITE` only: bank flip, SHARC interrupts and reset |
| 2 | K037122 registers, `WRITE` only |
| 3 | K037122 SRAM |
| 4 | K037122 character RAM, the bank in register 0x30 |
| 5 | CG ROM in SDRAM, `COPY` only, before the SHARC is released. Not a target of the host port |

- **The ring's order is the PPC's write order.** Scene writes, then the `COMM` write that flips the bank, then the next
  scene into the other bank. Nothing else is needed to keep the two banks apart, and data may be sent
  before the flip, while the SHARC still works on the other bank.
- Between two `COMM` writes the ARM gathers shared RAM writes, and sends each word once, with its last value, before the second. Tilemap and
  character RAM are gathered the same way between register or `COMM` writes. What is left goes at the frame's end.
- `READ` is for boot. In 9,000 frames of MAME with play the PPC reads shared RAM back 11,532 times, none after frame 196
  (the core's `docs/HOST_PORT.md`). 5,376 reads at frame 152 return what the PPC wrote: the ARM answers them from its own
  copy. 6,156 in frames 153-196 are of word 1, the SHARC's answer to a command, and need `READ`. One takes about a poll.
- A new epoch resets the board: SHARC held in reset, bank 0, tilemap registers 0. DDR3 bursts under way are
  drained first. CG ROM in SDRAM stays.

## Order of the ARM's stores

1. Data and ring words, through the SDK driver's write-combined mapping (`driver/src/dev.c`, `map_wc`).
2. Flush: `dsb`, then a store to the L2 controller's Cache Sync register (`wc_flush`). A `dsb` alone is not enough.
3. Tail, through the strongly ordered mapping. This is the ready flag.

The flush empties the write buffers of the CPU it runs on, so one thread, pinned to one CPU, does all three. The overlay's thread flushes its own
stores and does not touch the ring.

The sender is our own, with the command lengths of the table above by the whole opcode. The SDK's `dev_submit` cannot send
this ring: it looks lengths up by the opcode's low three bits, takes `COPY` for 1 word and `WRITE` for 2, and may put `NOP`s
inside them at the ring's end. The check for it: every command, with 1 to 12 words left in the ring, as `es2devtest.c` in
Pinedra GPU's pull request 60 does.

A data buffer is free again when its `FENCE` value has been written. The tail never passes the head.

The core polls 0x30 at least every 16 us, also while the SHARC and Voodoo work. Pinedra's cores take 41 us. On the
board a fence is seen 9-12 us after the tail is stored (p50). What the polls cost the Voodoo's DDR3 reads is not measured.

## Inputs

MiSTer's main program takes every pad and hands it to the core. The core writes each event into the input ring in
Pinedra's format, and the ARM keeps the pads' state and builds the game's input bytes from it. The `J` line lists the game's
names in Pinedra's bit order, so that the ring reads the same as on their cores:

`J,Power Up,Shot,Missile,Pause,-,-,Coin,Start;` (A, B, X, Y, L, R, Select, Start)
The names in the button dialog are each game's own, from its `.mra` (`standalone/launcher.txt`). Test and Service stay the keyboard's and the OSD's: the ARM ignores them from a pad, where L and R are Thrill Drive's gears.

Teraburst's sights, as Zombie Raid's in the Seta core: the D-pad moves a sight, the left stick's tilt is a place on the screen, and in Auto the stick
at its end (96 of 127) is a d-pad. The mouse moves the sight by 2 of the gun's units a count (560 x 440 in all); its left button is the trigger, its right the bomb.
Mouse packets are event type 2, player 1's sticks type 4, player 2's type 6 (from `b6e2983` on).

`J`, not `J1`: `J1` makes MiSTer turn the keyboard into a joystick, and no key would reach the ring. The ARM maps the
ring's key events to MAME's default keys, which the core did before, and F9 to the overlay.

The core counts events from 0 after a load (not after the OSD's reset), and writes the count only with an event: until the first one, an
earlier core's is at 0x2000. The ARM therefore clears the entries' high words and sets 0x2000 to 0xFFFFFFFF when it starts, and takes every valid entry
up to the first new count.

Each game has its own OSD lines, in `standalone/osd/<game>.txt` (Pinedra's `osd.txt`), on a core of interface level 22 (from `370e6c5` on). `pinedra_osd.py`
puts them over the core's own menu and gives the program `PND_OSD_MAP`, by which it finds each line's bits by name (`src/port/input.c`). The core itself reads
only the first line, Monitor Type at bit 25. HDMI deinterlace is a line of Thrill Drive and Teraburst, the sticks and the mouse are Teraburst's, Invincibility is Gradius IV's. An older
core keeps its own menu, with the places below.
`rest.txt` has the lines behind the game's. A core with bit 3 in 0x8014 gets `rest_framework.txt`, with Pinedra's Video page at bits 24:1. With bit 5 it draws a 16-pixel white
border for a Sinden light gun at option bit 77, which it reads itself, as HNG64's does: `terabrst.border.txt` has the line, so only Teraburst shows it.

DIP switches come from an `.mra`, which Pinedra Collection does not use to start a title. They become OSD options,
read at 0x2010:

- Bits 32:25 for the game's eight switches, each 0 for the port's default. The game's byte is its default with those bits inverted: 0x7B for
  Gradius IV and NBA Play By Play, 0x3F for Thrill Drive, 0x7F for Teraburst.
  Bits 26 to 29 have no line in the OSD, and the ARM ignores 27, the harness: always JAMMA.
- Monitor Type is one of them, 24 kHz as 0 and 15 kHz as 1, the other way round in a core with bit 1 in 0x8014, so that 15 kHz is the default. The game reads
  it at power-on, so a change needs a reset. In MAME Gradius IV gives 512 x 192 and NBA Play By Play 600 x 236 at 15 kHz. Thrill Drive and Teraburst have
  no such mode: none of the eight switches changes their 512 x 384.
- With 15 kHz chosen, the core (from `ed88e1d` on) sends every 24 kHz picture out interlaced at 15.33 kHz, one field for each of the game's frames:
  Thrill Drive and Teraburst always, and any game from a load or reset until it sets its own mode. The vblank at 0x2008 and the swaps do not
  change, so the ARM does nothing for it. `ed88e1d` itself swaps each pair of lines
  on HDMI (`VGA_F1`); from `878cdf2` on they are right, seen on the board in Thrill Drive and Teraburst. The analog output has not been looked at.
- Bits 25 to 62 are a game's. Bits 24:1 are Pinedra's (7:1 the daemon's analog video options) and bit 63 is Quit.

## On the FPGA side

The input ring is written by `input_bridge.sv` of SPEC VR2 (LGPL-3.0, which this core's GPL-3.0-or-later can take in, with the notices
kept). The ring reader is new, `rtl/mister/arm_host.sv`: most of SPEC VR2's `cmd_proc.sv` is drawing.

`sys/` stays MiSTer's own. Hidden and held OSD lines are standard framework commands (0x2E, 0x29).
