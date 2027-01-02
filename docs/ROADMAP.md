# arqDOS roadmap

What is to be done, in order. A milestone is finished when its checks pass on x86-64 and 64-bit ARM.

## Scope

Decided 2026-12-26: what DOS games were played on, up to a very good PC of 1997, accurate, repeatable, and at full speed on small ARM and
x86 devices. Games over the whole DOS catalogue decide what matters, not every PC that was sold.

| | |
|---|---|
| CPUs | 8086, 8088, 80286, 80386, 80486 (to the DX4 at 100 MHz), Pentium, Pentium MMX to 233 MHz |
| Graphics | MDA and Hercules, CGA, Tandy and PCjr, EGA, VGA, S3 Trio64 with VESA modes, Voodoo Graphics |
| Sound | speaker, Tandy and PCjr, AdLib and OPL3, Sound Blasters to the 16, Gravis Ultrasound, MPU-401 with General MIDI and the MT-32 |
| System | to 64 MB, expanded and extended memory, floppies, IDE disks, CD-ROM with its audio, keyboard, mouse, joystick |
| Other machines | PC-98, FM Towns and Marty |

Left out: the Pentium II and later, later graphics accelerators, Windows 9x and newer as something to run, and every
mainboard and card there was.

**The order from here:** the rest of milestone 2 (VESA, EMS and upper memory, all done; DPMI only if a program turns up that needs ours); the recompiler (6), because a DX2 at 66 MHz and a DX4 at 100 at
full speed on small devices come before any Pentium; disks and CDs (4); the older cards and the rest of the sound (1, 3); then 7 and 8.

## Where it stands

The skeleton: the machine's clock and memory, whole and quick save states, the libretro core, the app's
description and a test of the machine. The 8086 and 8088 (`cpu/x86` in Arqulators, on its branch `x86`)
match the measured chips in registers, flags, memory and in every clock of the bus and the queue: all 1,386,714 tests
of the 8086 v2 core, supplemental and undefined sets, and all 1,356,116 of the 8088 v3 core set. In the minimal
interrupt sets, everything matches when INTR, NMI and TF are set before the instruction. When a line rises in the middle of one,
102 of 11,845 tests end differently on the 8086 and 208 on the 8088; `HLT` with a trap or an interrupt, 13 and 16 of 24; the 8088's
`LOCK WAIT`, 3 of 64. The full interrupt sets haven't been run.

The 8088 runs on an XT's system board (`src/pc/board.c`): interrupts, timer, memory refresh through the DMA controller, ports and
keyboard, with the chips in Arqulators' `io/intel`. A test program of our own runs on it. The CGA (`src/pc/cga.c`)
draws its text and graphics modes a character at a time, with a font of our own (`tools/font.py`).

The BIOS and DOS services (`bios.c`, `video.c`, `dos.c`, `shell.c`) are C, called from short routines in our ROM. The player's
files are drive C (`disk.c`); what a program changes lies over them, behind the PC's memory, so it's in the save states, and is the
frontend's save file. A batch file, .COM or .EXE starts from a zip, and there's a prompt when it ends. Services take no emulated time
beyond their routines, so files load at once. The speaker's sound is
added up exactly from the timer's output. A joystick can be plugged in, by IBM's timings. A two-button
mouse has a driver of our own (INT 33h), its pointer drawn in every mode the cards have; it has no serial port
to be found at yet, and its double speed is only kept, not used. Not there
yet: sectors (INT 13h, 25h).

The VGA is the default. It is the EGA's code with the registers, the 256 colours and the timing IBM's reference gives it, and a 16-line
font of our own. Colours changed while a picture is drawn count from there on. It sends 70 pictures a second in most modes: frames stay
at 59.92 a second and have the newest whole one, so one in seven isn't shown, unless the Frame Rate option has frames follow the card. Not there: blinking graphics, the light pen, the skews,
memory waits, INT 10h function 1Ch, and mode 7.

The EGA (`src/pc/ega.c`) has 256 KB and an Enhanced Color Display, with BIOS services and a 14-line font of our own, made from the
8-line one. Of 24 small games from 1981 to 1987, 23 look the same on both cards, and later ones have 16 colours.
Its memory has no waits yet, and a monochrome display, blinking graphics and the light pen are missing.

The 80286 (`cpu/x86/x86p.inc` in Arqulators) can be chosen in the 8088's place, as on the cards sold for the XT: 8 MHz with one wait
state. It runs an instruction at a time by Intel's clocks. Of the 1,478,000 tests of a measured one
all but two give the same registers, flags and memory, undefined flags included; in those two the recording leaves out or misreads
memory. Its clocks are within 0.1 of the recordings' on average, less their start.

Its protected mode is in the CPU, by the manual's lists of checks, with a test of our own (`tests/prottest.c`) as no measured one
covers it. LOADALL and the 80287 aren't there. With the 80286 the PC has 4 MB, if it was chosen
before the game was opened: the memory is in the save states, whose size can't change while a game is open. Address line 20 opens by
the keyboard controller's port, port 92h, or our XMS driver, and a reset of the CPU alone goes on where the program said, as on a PC
AT; the rest is still an XT, its model byte too. INT 15h has functions 87h and 88h, not 89h. The driver takes the memory when a program
first asks for it, and from then on 88h says there is none, as with a real one. `tests/highprog.S` tries all of this.

A task switch to a state segment that is too short faults in the old task, where the manual says both.

## The design

- **One clock.** The PC's 14.318 MHz crystal, counted from power-on. Every chip is run up to the CPU's
  access. A faster CPU gets its own ratio to that clock, never the host's time.
- **Repeatable.** The DOS date and time start from a fixed date and follow the emulated clock. A choice to
  start from the real date can come later, off by default, and never in netplay.
- **Memory changes are tracked by 4 KB page.** A state for running ahead copies only the pages written since
  the last one in the same place, as arqPALM does. Everything that writes to the RAM marks its page: the CPU,
  DMA, and later the recompiler.
- **The user's files are only read.** What a game writes is kept beside the saves.
- **One CPU core for the family,** `cpu/x86` in Arqulators on its own branch, with its generation (8086, 286,
  386, 486, Pentium) as a switch. The Pentium MMX is the newest there will be. Arqulators' V30 stays as it is: it steps NEC's V30MZ prefetch clock by clock with NEC's
  timings, and has no 8086 bus unit, segment caches or 32-bit registers, so most of it would have to change
  under the machines that use it. It is still useful to compare 16-bit arithmetic results with.
- **BIOS and DOS services of our own** (decided 2026-12-25): written from public documentation, no dumped code. A real
  DOS can be booted from the user's own disk image instead.
- **Fonts drawn by us,** as the ROMs' can't be copied.

## 1. The first PC

1. The 8086 and 8088 with their prefetch queue and bus timing, then the 286 in real mode. (Done.) Checked against the
   published single-instruction tests, flags and undefined opcodes included.
2. The 8259, 8253, 8237, 8255 and the keyboard, each with a test from its data sheet. (Done, but for the
   DMA channels that cards use.)
3. MDA and CGA from Arqulators' 6845, then EGA. (The CGA is done, with its composite output, but for snow, memory
   waits and border; the EGA too, but for what is said above. The Hercules, with the MDA's text, is `src/pc/herc.c`.) Text, graphics, and the CGA's composite colours.
4. The BIOS and DOS services, a program loader for .COM and .EXE, and files straight from a zip. (Done; 54 small zips of the
   1980s tried: nearly all show their titles, menus or play; the others want an EGA, a floppy image or another program of theirs.)
5. The keyboard, the on-screen keyboard and pad buttons as keys, from Arqulators' `keys` and `osk`. (Done.)

Check: small games start from a zip, answer keys, and give the same frames on both architectures.

## 2. The 386 and 486

The 80386's real mode is written (`cpu/x86/x86e.inc` in Arqulators), with the 32-bit registers, operands and addresses. Of
1,758,700 tests recorded from a 386EX, 18 differ in what is defined: 6 read ports the 386EX has devices of its own at, 4 write over
instructions the chip had fetched already, and 8 are PUSHAD past the end of the stack, which writes on after the fault. 1,623 more
differ in flags the manual leaves undefined. Its clocks are the manual's.

Its protected mode, pages, virtual-8086 mode and debug registers follow the manual's lists of checks, with a test of our own
(`tests/prottest386.c`), as no measured one covers them. test386.asm, a test ROM for emulators, passes all its stages too; of the 44,926
results it prints four differ, signed divisions whose quotient is too large, where the recordings show the chip doing as ours does. A 387 and LOADALL aren't there, nor the misaligned operands' extra clocks.
It can be chosen in the 8088's place like the 80286, at 33 MHz, with 16 MB and no wait states but on the bus. (With 8 MB a game whose extender
swaps to drive C ran out of memory, as the changes to that had 2 MB; now 4.) Four games of 1993 to 1995
with a DOS extender start on it, one with virtual memory, and go on to their pictures.

The 80486 (`x86f.inc`, `x87.inc`) is there as a DX at 33 MHz, a DX2 at 66 and a DX4 at 100 (with the DX2's clocks for each instruction), with its new instructions, the alignment check, its own clocks as
if the cache always had it, and a graphics card on a local bus. Its floating-point unit counts in integers, so it gives the same bits on 32-bit ARM,
64-bit ARM and x86. A million random cases of each of 106 instructions were compared with a present Intel chip's x87: none differs, but the
transcendental functions by up to one in the last place, as the chips do among themselves. Whole-number instructions don't run on while
it works. The DX2 takes a fast device: about real speed on a Retroid Pocket Classic 6's fast cores until there is a recompiler (6).

The Pentium (`x86t.inc`, `x86m.inc`) is there at 90, 133, 166 and 200 MHz, and with MMX at 166 and 233: its identification and counters, 4 MB
pages, virtual interrupts, debug extensions, CMPXCHG8B and MMX. Its clocks have its two pipes: which instructions go together, addresses and
results that are waited for, and divisions that go on beside other work. 45 sequences, most of them the worked examples of Intel's optimization
manual, take the clocks that it says (`pipestest`). As with the 80486, everything is taken to be in the cache; jumps are taken to be guessed
right, and the time it takes to go between MMX and floating point is left out, because Intel gives no number. MMX's 44 operations were
compared with a present processor's own, 20,000 operands each: none differs (`mmxtest`). The recompiler knows what the pipes are doing where a
block starts, so it has the same clocks. Not there: system management mode, I/O breakpoints, and events to count other than clocks.

1. Protected mode on the 286 and 386: descriptors, privilege, task switches, faults. (Done.)
2. Paging and virtual 8086 mode and the 486's FPU with 80-bit results. (Done.) Perhaps a 387.
3. XMS, EMS and a DPMI host. (Done: XMS 2.0 with 64 KB of upper memory, and EMS 4.0 with its page frame at D000h, both from the same memory;
   without EMS functions 55h and 56h, sets of registers, and VCPI. Expanded memory can be turned off, and the XMS driver too, for the few programs
   that refuse to start with it. Programs start at 20 KB, as with a DOS loaded high. DPMI waits: the programs looked at that need it bring a host of their own.)
4. VGA, by its registers: unchained modes, split screen, panning, palette changes in the frame. (Done; games of 1990 to 1996 reach
   play on it, others stop for a sound card.)
5. VESA modes. (Done, `src/pc/vesa.c`: with 320x240 in 8 to 32 bits too; version 2.0 of its BIOS, with the window, all of the memory at E0000000h, and the code for protected mode.
   17 modes from 320x200 to 1280x1024 in 256, 32K, 64K or 16M colours, in 2 MB of memory that a PC with 8 MB or more has. A test program
   draws in each of them both ways and every dot is compared. A picture is taken whole as its sync begins. Since the S3 (7.1) the
   16-colour modes 102h, 104h and 106h are there too, and the card's state can be kept. Not there: large text modes.)

Check: a protected-mode CPU test program, then games that use DOS extenders.

## 3. Sound and controls

Done: the PC speaker, and in `src/pc/sound.c` the AdLib and the Sound Blaster 2.0, Pro 2 and 16 at port 220h, IRQ 7 or 5, DMA 1 and 5,
from Creative's programming guide, with the YMF262 of `snd/opl4`. The 80286 and 80386 have the PC AT's second DMA controller for the
16-bit channel. A test of our own (`tests/soundtest.c`) checks what is heard by its pitch and loudness; nothing was compared with a
real card. The Pro's output filter is on until a program turns it off, and the 16's goes by the sampling rate. Not there: the input filters and tone controls, recording (it gives silence), MIDI, the Game
Blaster's chips, and the second interrupt controller's lines but for the clock chip's. The ADPCM formats aren't in the guide and no game has shown them right yet.

The Tandy 1000 is a choice of graphics card: the CGA with the PCjr's palette, 16-colour modes and pages (`src/pc/cga.c`), the picture in
the top 16 KB of the RAM, which leaves programs 624 KB, and its SN76496 at port C0h (`src/pc/speaker.c`), where a PC AT has its second
DMA controller; so the Sound Blaster 16's 16-bit channel isn't there with it. The modes, palette and sound are from the PCjr's
Technical Reference, checked against Tandy's own for the 1000 HX and SX. `tests/cardtest.c` checks both cards' pictures dot by dot. Not there: the PCjr itself (its registers are elsewhere,
and its keyboard and cartridges are its own), the later Tandys' 640 dots of 16 colours and their digital sound, and the
vertical sync's interrupt.

The Gravis Ultrasound (`src/pc/gus.c`) is an option of its own, beside the other card: port 240h, DMA 3, IRQ 5 or 7, with 1 MB, for the
80386 and 80486. It is from Gravis's Low Level Toolkit; `tests/gustest.c` checks its voices' pitch and loudness, ramps, DMA, timers and
interrupts. How a voice's place between left and right is spread, and how loud it is beside the other cards, isn't in there and wasn't
compared with a card. Not there: recording, and what only later cards have. Six of fourteen games that mention it play with it; of the
others most have to be told by their setup, one loads its sounds and never starts them, and one leaves its output off.

The MPU-401 (`src/pc/mpu.c`) is an option too: port 330h, IRQ 2, with its simple mode and the one in which it keeps the time of eight
tracks and a conductor. It is from Roland's Technical Reference, which doesn't say how long it takes over a byte: that is a guess.
`tests/mputest.c` checks its answers, the cable's speed, the tracks' timing and save states. What goes down its cable is played by
Arqulators' own General MIDI synthesizer (`snd/gm`) with a SoundFont from the system folder, `arqDOS.sf2`, or is sent to the
frontend's MIDI output. Not there: MIDI IN, the holding back of overlapping notes, gradual changes of tempo, the metronome, and the Sound
Blasters' own MIDI port. Five of six games with a Sound Canvas in their menu play with it (the sixth has a driver that writes to its own
code segment, which a real 80386 doesn't allow either).

**The MT-32 since 2026-12-27.** `snd/mt32` in Arqulators, a port to C of Munt's mt32emu (LGPL 2.1 or later), as the MT-32 or the CM-32L.
Its ROMs come from the system folder and are known by their SHA-1; the screen says which one is missing. With the same bytes it plays
what Munt does, sample for sample, on both; the same on x86, ARM64 and 32-bit ARM. 29 partials take 3 to 6% of one fast ARM core. Eight of
nine games tried with it play, most with sounds of their own that they send it first. About 580 games of the collection offer it.
Not there: its display, and the MIDI it would send back.

## 4. Disks

**CDs and floppies since 2026-12-26.** What is written is kept beside the saves and in the save states; nothing of the player's is changed.

- **Drive D:** the discs in a game's zip (.cue, .ccd, .mds, .iso), or one opened by itself, with the files by MSCDEX and the music
  tracks, compressed ones too.
- **Drives A and B:** images of sectors from 160 KB to 2.88 MB (`src/pc/floppy.c`). Programs read and write them by the BIOS, and DOS
  has the files on them (`src/pc/fat.c`, FAT12), both on the same image. A disk can start the PC in DOS's place: by `BOOT`, or when it
  is all there is. A folder can stand for a disk, by `SUBST` or as the zips' starters mount one.
- **Which program starts.** A game's files don't say, so names, folders, the title and what the batch files start are weighed (`rank` in src/pc/disk.c, tests/picktest.c). A list of
  all the programs comes first, under their folders' names or in one list (Program List View), with the likeliest marked (a small loader that has its name inside rather than itself), or the one chosen last, which is kept with the game's changes; a setup isn't kept. The
  Program List option starts the likeliest at once instead and has the list when it ends, or never (tests/menutest.c). On the PC-98 there is no list yet.
  Known games have controller layouts (libretro/layouts.c, tests/layouttest.c), from the Keyb2Joypad Project's data by tools/layouts.py: about
  half of a large collection's games are known by the names and sizes of their files. A layout's wheel of further keys is the first page of the on-screen keyboard, which L opens.
- **Keyboard:** the XT's 83 keys with the codes they have there, and F11, F12 and Pause of the later ones (tests/keystest.c). The arrows and
  the other keys apart from the number pad send the pad's codes, without the later keyboards' prefix.
- **Without a floppy** the names on drives A and B are the game's own files on C: an early game moved to a hard disk may still ask for them there.
- **Swapping** from the frontend's disk menu, for CDs, or for drive A when a game has several floppies.
- Not there: a copy protection on a disk that an image of sectors can't hold, and programs that drive the floppy controller themselves.

- **Hard disks:** an image of a whole disk with a DOS on it starts the PC with that DOS, by the BIOS (INT 13h, drive 80h), when the
  player picked nothing else and the zip has no starter of its own; or a starter's `imgmount c` and `boot -l c`. MS-DOS 6 runs so with
  HIMEM, EMM386, upper memory and SMARTDRV. Our own DOS doesn't read such an image's files.

Next: a CD for a DOS that isn't ours (its drivers want an ATAPI drive), and the floppy controller (`floppy/`'s uPD765).

What games turned out to want of the BIOS and DOS, each with a check in `tests/calltest.c` or a comment where it is done: interrupts are on
after INT 13h and after INT 16h's look for a key, whatever they were; the root answers as a folder (INT 21h, 4300h); the memory left free
below a program packed by EXEPACK stays taken until that ends, as with LOADFIX; and the VESA BIOS gives a line as long as was asked for.

## 5. A game just starts

**The processor since 2027-01-01** (`libretro/era.c`): by the year in the file's name, the 8088 to 1986, the 80286 to 1988, the 80386 to 1991,
the DX2 at 66 MHz to 1995 and the DX4 at 100 after that; an 80386 at least for a program with a DOS extender, or with a small later loader that has the 80386's long jumps (some 18 of the early games here). Without a year, the 80386, or the DX2
with an extender. The dates of the files in a zip say nothing: of 1,324 zips nearly all had been packed again with one date. Before, it was
the 8088 for every game.

What to run in a zip, the machine and its speed. General rules checked over the library, with a table entry
only where a file is known to be wrong. Pads to keys and mouse.

## 6. Speed

**Runs since 2026-12-26 on AArch64 and x86-64** (Arqulators' cpu/x86/x86j.inc, for the 80386 and 80486). One translator feeds a small
code generator for each kind of host. A block runs only when nothing can happen before it ends, and anything out of the ordinary
(a fault, a device without enough time, an instruction it doesn't have) leaves it before the instruction, which the interpreter then
runs: so the clocks are the same too. Flags are worked out only when something looks at them. Code that rewrites its own operands
reads them as it runs. `tests/jittest.c` runs made-up programs through both and compares registers, flags, memory and clocks.

It has the whole-number instructions that programs use most, page tables, segment loads in real and protected mode, real mode's far
calls, CLI and STI, IN and OUT, INT and IRET in real mode, division, rotations, strings and the 80486's floating point (by the
interpreter's own arithmetic, called from the block). It makes code for x86-64, AArch64 and 32-bit ARM. A DX2 at 66 MHz on ARM handhelds' fast cores, in times
real speed, interpreted and recompiled; memory, picture, sound and clock were the same in all eight games:

| Program's code | Interpreted | Recompiled |
|---|---|---|
| 32-bit, flat | 1.0, 1.2 | 2.8, 3.0 (3.7, 3.7 on another) |
| 32-bit, page tables | 1.2 | 4.0 |
| real mode | 2.7, 2.1, 1.3 | 5.1, 4.2, 8.6 |
| mixed 16 and 32-bit | 1.7 | 4.5 |
| 16-bit protected | 2.0 | 2.5 |

A DX4 at 100 MHz: 0.8 to 1.1 interpreted and 2.9 to 3.7 recompiled in four of them. A 3D game that reckons in floating point, under its
own DPMI host with page tables: 0.4 and 2.1, the same over 2700 frames.

The Pentium, recompiled, on a Retroid Pocket Nova's fast cores (which core differed): three 3D games in whole numbers and one in floating
point. At 90 MHz the four were the same as interpreted for 500 frames, and two of them at 233 for 1300.

| Clock | Whole numbers | Floating point |
|---|---|---|
| 90 MHz | 1.3, 2.7, 2.7 | 1.7 |
| 133 MHz | 0.9, 2.6, 2.9 | 0.9 |
| 200 MHz | 1.0, 2.2, 4.1 | 0.6 |
| 233 MHz with MMX | 0.6, 2.1, 2.4 | 0.9 |

The 32-bit ARM build, on the same kind of core and before the last of those instructions: 0.6 to 1.6 interpreted, 1.7 to 2.4 recompiled.
Samples of where the time goes had little of it in the compiled code: most was in going in and out of it and in drawing the picture.

The RG353M's speed, 2026-12-28, two games of 1993 and 1995 from their start to play, 1.0 being full speed: 1.1 and 1.1 for a 486DX2 at 66 MHz,
0.9 and 0.8 for a DX4 at 100, their loading included. Later that day, with quicker writes to the VGA's memory, and counting processor time in
play only: at 100 MHz 1.29 and 1.50, the slowest second 1.15 and 1.16 (before those writes: 0.90 and 1.47, the slowest second 0.81 and
1.14). On 2026-12-31, with the whole machine in the runner: an SVGA game at 1024x768 as a DX4-100 went from 0.51 to 1.09, its slowest stretch
from 0.21 to 0.84 (one second of loading stays at 0.4), a Voodoo game at 640x480 as a Pentium 90 runs at 1.04 with one second at 0.6, and a 3D
game in the PC-98's 256 colours as a DX2-66 at 1.39. What it was: shifts whose count the program rewrites were left to the interpreter, writes
through the Trio64's own window left compiled code, and a block compiled again was looked up at each jump to it. Later that day the slowest
stretch went on from 0.78 to 0.85 and from 0.93 to 1.00, two comparisons side by side (the device's own speed differs by a tenth from one
hour to the next): the carry of ADC and SBB is compiled, at the start of a loop too, and a block may have 24 rewritten operands. Left: that
second of loading, where a DOS extender goes in and out of protected mode for each piece of a file. Before it was written, the plan was:

Measure the interpreter on the RK3566 first. Then a recompiler laid out like arqGBA's, for AArch64, x86-64 and
32-bit ARM, checked block by block against the interpreter.

### FEX, opt in

Put off 2026-12-28, after what was measured (below): our own recompiler is made faster first, which helps every machine.

Decided 2026-12-25: use FEX (MIT), which translates x86 to ARM64, as an option that is off
by default. Our CPU stays the default and the reference, and the core builds and is complete without FEX.

- **Where it fits:** 32-bit protected-mode programs under a DOS extender on a 64-bit ARM device, which are the
  heaviest games. FEX is made for user-mode programs.
- **What stays with our CPU:** real mode, virtual 8086 mode, ring 0, and anything that faults or touches a
  chip. With our own DPMI host, a game's code can be at ring 3 and enter the host only at known points.
- **To find out first,** from FEX's source and a small test program: 16-bit segments and segment limits, games
  whose own extender runs at ring 0, paging, self-modifying code, x87 precision, stopping after a given number
  of instructions, and reading the whole CPU state out for a save state.
- **Cost:** a large C++ library, so an optional part of the build with its licence file. ARM64 only.
- **If it can't be repeatable to the cycle,** the option says so and it is off in netplay and run-ahead.
- **Measured 2026-12-27,** FEX's core (commit 7a1cbc1) in a program of its own on a fast handheld core, against our recompiler left to run a
  million clocks at a time, the same bytes in both: whole numbers with a rotate in them 0.03 s to our 0.38, a column of a texture 0.022 to
  0.035, calls 0.07 to 0.12, floating point of 80 bits 2.0 to 4.3 and of 64 bits (whose results differ) 0.15. It has none of what a PC
  needs of each access: the memory at a place of its own, the video card, and code that is written over, which ours pays for in those
  times. Nor has it 16-bit code, segments' limits, page tables, or a count of clocks. The heaviest game tried in floating point has page
  tables. In games 10 to 21% of the time is compiled code's, so that is the most FEX could gain on, and the rest is ours to make faster.
- **Order:** after milestone 2, when there is a 386 to compare it with. Our recompiler is still needed for
  32-bit ARM, x86-64 and 16-bit code, so FEX's gain is measured against it before more is built on it.

## 7. The late DOS PC

1. The S3 Trio64 by its registers, behind the VESA modes, and its drawing engine. (Done, `src/pc/s3.c` and `ega.c`, from S3's data book
   DB014-B: a Trio64 on the local bus with 2 MB, which the VGA's planes are now a part of. Its locks, clocks, windows, whole memory,
   cursor, and an engine that draws lines, rectangles, copies, patterns, polygons and what the processor gives, by ports or in memory.
   Our VESA BIOS sets modes by the same registers, so a program that knows an S3 can take over from it. `tests/s3test.c` draws each
   command with random settings in 8, 16 and 32 bits a dot, and compares every byte of the memory with sums done another way. A VESA driver
   that sets the registers itself passes its own conformance test on it. The engine takes no time, and which edges of a polygon are drawn
   is a choice where the data book says nothing. Not there: the video overlay's stream, and memory of more than 2 MB.
   A stress test of the VESA functions passes on our BIOS in all but the 320x200 modes, where it wants a line longer than the card can have.)
2. The Pentium at 60 to 200 MHz and the Pentium MMX at 166 to 233, as far as devices keep up: what a CPU can run and how fast it is
   are two options, never one.
3. The Voodoo Graphics (Voodoo 1), for the DOS games made for it. The Voodoo 2 may come later. (Done 2026-12-27: `vdp/sst1` in Arqulators, from
   3Dfx's SST-1 specification, and `src/pc/voodoo.c`, a PCI bus with its BIOS services; an option, with the 80486 and later. It has 2 MB for the
   picture and 2 MB for textures. Its FIFO, its time over each command and the bus's waits are counted, so a program sees them. Its pixels
   go eight at a time, on a thread of their own if wanted, and the thread changes nothing: `sst1test` and `tests/voodootest.c` compare
   both. Glide finds it by itself. Three games play or show their menus and films on it, and one its opening; compiled and interpreted runs agree. With a Pentium at 90 MHz and the
   thread, two of them run at 0.9 and 1.1 of real speed on a fast handheld's middle cores. How long it takes over a pixel is by the specification,
   not measured on a card. Not there: a second TREX, two cards together, triple buffering, the video filter, and the other cards on the PCI bus.)
4. Up to 64 MB. (Done 2026-12-27, as an option. It is all in the save states, so 16 MB stays the default, and 32 MB with a Pentium. One 3D game
   needs 64.)

## 8. Other machines

The PC-98 (decided 2026-12-25) and the FM Towns and Marty (decided 2026-12-26), started any time after milestone 4: machines of their
own with the same CPUs, disk code and, where they fit, sound chips.

The PC-98 comes after the PC's milestones, beside it and not in its place, so the PC's chips, memory map, video and BIOS services stay
apart from the CPU. Its ROMs are the player's own, found by hash, and it starts from them as the real one does: its games are mostly disks
that start by themselves, with a DOS of their own. Its documents are the PC-9800 series' technical data book (hardware, 1993), the port and
memory notes of 1994 to 1997 that go further, and NEC's data sheets.

Its parts, in this order (begun 2026-12-28):

1. The graphics display controller, of which it has two (done 2026-12-28: `vdp/upd7220` in Arqulators, from NEC's manuals. Its test has their
   worked line, character and rectangle, every circle to a radius of 300 by their own program, and a picture's time. No DMA, no light pen, and
   how long it takes to understand a command isn't known).
2. The board (begun 2026-12-28, `src/pc98`): machines with a 386 or 486, from the shared CPU: two interrupt controllers, the timer, the DMA
   controller with its banks, the keyboard's serial chip, the calendar, the system's ports, both kinds of switches, and the ROMs. As a 486 at
   66 MHz the self-tests of two machines' ROMs find nothing wrong and hand over to their BIOS, which starts a program of ours from a 1 MB
   floppy disk, through the controller, its DMA and its interrupts. Without a disk both wait with an empty screen; whether a real one says
   something there isn't known. Learned from them, and not in the notes or the other way round there: port 43Dh takes 0 for the self-test's
   ROM and 2 for the BIOS, reads that bit back, and its bit 2 is set for what was not in the cache; the characters' memory has a battery, with
   a mark of the self-test's in it, which bit 2 of port 8E1Eh keeps apart from the characters programs make; the BIOS stays in its place when the processor is started again; bit 4 of port 94h isn't needed for the
   DMA; a port's access ends with the timer's clock (taken from what the test wants, at 66 MHz; not measured). The recompiler (done
   2026-12-28) runs what the interpreter does to the clock: eight games as a 386 and six as a 486 agree in every frame, sound and picture
   too. A change of port 534h's speed bit starts the processor again once it halts with interrupts off: from what the ROMs do, not the notes.
   1.44 MB disks work since 2026-12-31, by port 4BEh. Still to come: 640 KB disks tried.
3. The picture (done 2026-12-28 but for the rest named here): text with its kanji ROM and attributes, 640 by 400 in 8 and 16 of 4096
   colours, two pages, the GRCG, and the EGC, tested against the same moves made dot by dot. The notes have the EGC's mask the other way
   round from what programs write; its shifter's inside is ours. Still to come: the EGC for what the graphics controller draws, and pictures
   of 200 lines looked at.
4. Disks: .d88, .fdi, .hdm, .fdd and .nfd images start (done 2026-12-28), can be changed while it runs, and
   are written on, which is kept apart from the image (Arqulators' `libretro/disks`). A blank one is offered to save on, and the second drive
   has the game's second disk or one chosen. The hard disk (done 2026-12-28: `io/ata` in Arqulators, `src/pc98/ide.c`, `libretro/hard.c`) is one
   of the core's own in the save folder, for all games, or an .hdi or .nhd image, which isn't changed. NEC's BIOS takes it, and their DOS
   6.2 partitions it, formats it, installs itself from its eight disks and starts from it. Only 512 bytes to a sector. A save state
   has the disk's place in the history of its writes, a file beside it, and takes the disk back there. The CD-ROM drive (done 2026-12-28: `io/atapi` in Arqulators, by SFF-8020 revision 1.2) is on the second
   connector. NEC's driver takes only a drive of NEC's name, and has its times in BCD both ways, which isn't the specification's. No machine
   starts from it: the games want NEC's DOS and its driver on the hard disk, installed by the player. The core takes a CD for a PC-98's when
   it is in a folder named pc98, or when the machine is chosen. The CD's music goes through the sound card's own volume for it. Real discs
   are read, two games run from theirs and a third installs itself, and a track plays where NEC's driver is told to; a game plays its
   own in its opening. Not here: a CD's own program starting by itself, and CDs with floppies beside them.
5. Sound (done 2026-12-28): the 86 card, with its YM2608 (`snd/opna` and `snd/ay8910`), its samples by interrupt, its joysticks, and the
   buzzer. The older cards' YM2203 is what programs find in it. How loud the parts are to each other isn't measured, and the drums need the
   YM2608's own ROM from the player. The card says 3 for interrupt 5 in its joystick port, where the notes have 2: learned from a program.
6. The core (done 2026-12-28, `libretro/nec.c`): it's the machine for its own disk images and zips and playlists of them, or when chosen. The
   ROMs are looked for in a few folders of the system folder, and a BIOS or self-test that fails NEC's own checksum isn't taken. The first
   time, it shows the self-test, which sets the battery's switches, and then starts again with the disks in. The save file has the battery's
   memory, and save states have all but the images. The PC's key codes become the PC-98's by where the keys are; Print and Copy have none.
   Without the recompiler (it has it since) the 386, which is what it starts with, ran at 0.9 to 0.96 of full speed on an RG353M and the 486 at half that,
   measured from switching on into two games; on a Retroid Pocket 5's fastest core they are at 5 and 2.3 times or more.
   With it, and with less work for waits, status reads and lines, the 386 runs three games at 1.6 to 2.0 on the RG353M (the machine alone,
   without a frontend). The 486 isn't measured there again.
7. The mouse (done 2026-12-28): its counters and its interrupt. That the interrupt's line falls when it is taken is ours; the notes don't say.
8. The PC-9821's 256 colours (done 2026-12-28 but for the rest named here): a byte to a dot in 512 KB, by two windows of 32 KB or all at
   once at 15 MB and at the end of the addresses, two pages or one, and its colours of 8 bits a part. NEC's self-test finds nothing wrong with
   it, and three CD games show their pictures in it, one of them through the core. The display's start is taken as 16 dots to a word, which the
   notes don't say. A 3D game in it as a 486 at 66 MHz, through the core, ran at 0.49 of full speed on an RG353M and at 6 on a Retroid Pocket 5's
   fastest core; since number 9 it runs at 1.09 on the RG353M (27 s of its demo). Port 9A8h's 31.47 kHz is there
   (done 2026-12-28), and with it 480 lines, from a dot clock taken as 25.175 MHz; the core still gives 56.42 pictures a second then, of the
   machine's 59.94. Still to come: the way to it by planes, whose switch is only kept.
9. Speed (2026-12-28): the BIOS's code is compiled out of its ROM; so are loads of real mode's segments with the long limits that NEC's memory
   manager leaves, which all of DOS runs with after it; and the display is caught up with when something looks at it or writes to it, not at
   each line. Compiled and interpreted agree in every frame, sound and picture of four games. The floppy's interrupts are seen when the
   machine stops, 1 ms apart at most, so where they are within that isn't exact. Six PC games come to the same as before the change.
10. Expanded memory (tried 2026-12-28): NEC's own EMM386 runs, with DOS and two CD games in the 386's virtual mode under it, and all of the
   machine is the same there compiled and interpreted. NEC's mouse driver loads. Some CD games want these two and others refuse the first,
   so a DOS disk needs a way to start with each, which number 13 gives it.
11. Floppies written to (fixed 2026-12-28): a write that began in some places left a bit too few in a sector's second half, which then
   didn't read back. It was in the shared disk code, for 1.2 MB disks. A game's floppy sold without DOS now takes it from the hard disk with
   SYS, and starts.
12. CDs with floppies of their own: the ones that start by themselves have the driver of NEC's SCSI drives, which isn't here. So these too
   are started from a hard disk with the ATAPI driver, or need such a drive.
13. Setting DOS up (2026-12-28): a disk of the core's own beside the blank one, whose ARQSETUP copies NEC's CD-ROM driver from its disk, writes
   the two files DOS starts with, and leaves EMSON, EMSOFF and CDOFF to change between them, as NEC's DOS has no menu at the start. Tried on a
   fresh 6.20 only. It is offered with a CD or a hard
   disk image too: the drives are empty then until the player puts a disk in, and a playlist may name a CD and floppies. A game of several
   CDs has the disk control for those.
14. What three installed games needed (2026-12-28): with a colour chosen, the EGC's mask has ones for the dots that stay, as its notes say,
   and without one for those that change, as programs have it; NEC's first CD-ROM drives have what they can do as mode page 0Fh too; and
   later self-tests put switch 2-8 back from a second copy, so the graphics clock is now set in both.
15. What more CD games needed (2026-12-29): the sound board's sample clock (A466h bit 0) runs all the time, not only while something is played,
   or NEC's AVSDRV.SYS takes the board for broken; and once music has ended, a drive's head follows its track for a turn and jumps back, so
   the place READ SUB-CHANNEL gives goes up and down: one game waits for it to go down. Some games need more memory than a CD-ROM driver
   leaves them (CDOFF: 595 KB, EMSON: 567 KB, EMSOFF: 545 KB), or no EMM386 for their own DOS extender (EMSOFF). A game's own start-up disk
   is made with FORMAT /S on a blank disk in the first drive. AVSDRV.SYS isn't loaded by ARQSETUP; a game that wants it needs AVSON (17).
16. The 120 MB disk (2026-12-29): NEC's 6.20 installs on all of it from its floppies, ARQSETUP sets it up, and two games too big for the
   40 MB one install and run. ARQSETUP's CONFIG.SYS now has FILES=40, as one of them asks for. A DOS extender of the DPMI kind refused NEC's
   EMM386 as it is loaded there, and runs with EMSOFF. A game with sound drivers of its own needs their lines, before the others.
17. AVSON on the set-up disk adds NEC's AVSDRV.SYS to the CONFIG.SYS in use, once (EMSON, EMSOFF and CDOFF leave it out again): 533 KB free
   with everything loaded. Eight more CDs were tried (2026-12-29), and none needed a change to the machine: one checks the label of the start-up
   floppy that its installer makes, so a floppy that isn't finished says "start from the first drive"; the installer of another reads the
   keyboard twice for each choice and empties it between, so a key has to be pressed twice there, or held.
18. On a handheld (2026-12-29): the 32-bit ARM core runs on an RK3566 (three floppy games, and a CD game installed on the 120 MB disk, each
   with the same replay), and its pictures are those of the 64-bit one. Games that were silent had "no sound" in their own set-up program;
   the ones that ask for the board want the PC-9801-86.
   That board's balance (2026-12-31) is from published recordings of two of them in a PC-9821Xe10, the probes of the MiSTer_PC9821 project:
   a full PSG square 8.79 dB under a full FM sine, a full sample 15.31 dB over it, the PSG's 15 steps, and the 16 of port A466h, which aren't
   even. The PSG had been 10 dB too loud. Not measured anywhere that was found: the older PC-9801-26K, the buzzer and the CD.
19. The 32-bit ARM core's speed (2026-12-29): a fifth of its time went on 64-bit divisions, which such a processor has no instruction for.
   They are multiplications now with the same results (`common/over.h`). A PC-98 game in 256 colours on an RK3566 with a 486DX2-66, in the
   test tool and times real speed: 0.54 before and 0.71 after, starting up 0.74 and 1.71; the 64-bit one has about 0.9. Two PC games take
   12 and 14% less time. Thumb code is quicker than ARM code here, and tuning for the Cortex-A53 brings nothing.
20. Programs under a DOS extender (2026-12-29): the processor's table of pages was one for code and data, and where both wanted the same
   place in it the compiled code gave up at that instruction every time. Each has its own now, as on the Pentium, and a protected mode jump
   within a segment is compiled: of a million instructions in 500 frames that were left to the interpreter 100,000 remain. The
   same game on the RK3566: 1.07 times real speed with the 64-bit core and 0.79 with the 32-bit one.
21. What the PC-98 draws (2026-12-30): a line is drawn again only when its text, dots, colours or modes have changed, by a copy of what it was
   drawn from, and blank text isn't looked at twice. `PC98_CHECK_LINES` draws those left out all the same and compares them: 1.9 million in
   that game, none wrong. With nothing else on the RK3566: 1.10 times real speed before and 1.15 after with the 64-bit core, 0.83 and 0.86
   with the 32-bit one. (Timings beside other jobs are up to 20% off: old and new belong in one job that has the device to itself.)
22. Writes to the 256 colours (2026-12-30): where they go, and until when they can without the display having come to them, is worked out whenever
   the time moves, for the two windows and the flat one, so that a write is a few comparisons. CMPS and SCAS that are repeated are compiled
   code's: while that game loads the interpreter has 176,000 instructions where it had 1,178,000, though in play there were next to none.
   Alone on the RK3566, in play: 1.14 times real speed before and 1.18 after with the 64-bit core, 0.87 and 0.93 with the 32-bit one.
   (A job's first run is up to 20% slow whatever it is of, so it doesn't count; 21's figure for the 32-bit core before was such a one.)

23. The pages' tables (2026-12-30): compiled code going to another page looked for that page among those of data, though code has had its own since
   20, so most such jumps left it to look the block up. It looks among those of code now, and 256 pages of data are kept instead of 64.
   Alone on the RK3566, in play: 1.20 times real speed before and 1.45 after with the 64-bit core, 0.92 and 1.08 with the 32-bit one.
   Next: writes to RAM beside code, which are a call each, and what the display's and the sound's chips take.

24. Without the recompiler (2026-12-30): it is for x86-64, AArch64 and ARMv7 on Linux and Android, which is all that is built; elsewhere the plain
   interpreter runs. Two PC games on the RK3566, other jobs beside them, with it and without: as a 386 1.58 and 0.56 times real speed, and 1.59 and
   1.11; the second as a 486DX2-66 1.42 and 0.61. Without it the processor is 57 to 69% of the time. Since then its
   blocks can also be operations that C runs, for systems that let no program make code (`-DARQ_DOS_RECOMPILER=OFF`, and by itself where there is no
   generator). On the RK3566 as a 486DX2-66, times real speed in two games:

   | | operations | recompiler | plain interpreter |
   |---|---|---|---|
   | 64-bit | 0.7 and 1.4 | 1.05 and 1.5 | 0.15 and 0.65 |
   | 32-bit | 0.47 and 1.06 | 0.83 and 1.19 | |

   All end in the same state. `jittest-ops` runs made-up programs with them, and each operation and each row that is done as one by itself.

   Later the same day, by the processor's own count of cycles on the RG353M, as other work there makes times differ by a quarter: operations that
   are done as one save little by being fewer, and with 426 kinds of them the Cortex-A55 waited longer for their code (the 16-bit game took 8 to
   12% more cycles than with the 40 best). With those 40, the registers in the frame, and a segment that is of another kind leading straight to the
   next view, the operations take up to 2.5% fewer cycles than before and the recompiler 2 to 3% fewer. The operations take 1.45 times the
   recompiler's cycles in the 32-bit game and 1.25 times in the other. What is left is in making fewer of them: copies of registers first.

25. Writes to the VGA (2026-12-30): as 22 for the PC, for what is but bytes put in a place: with the planes in a chain, and to a single one of them,
   where the game this was found in has mostly words. `vgawritestest` does them all over the memory with the recompiler and without. That
   game as a 486DX2-66, alone on the RK3566 with the 64-bit core: 1.05 to 1.11 times real speed in three runs before, 1.14 and 1.15 in two after.
   Another that writes little there is as it was. Next was drawing the VGA's picture, which is 10% there (27).
26. The last finished picture (2026-12-30) isn't in a state, so where a frame finishes none (the Hercules has 50 a second) run-ahead showed one from
   after it, and the cursor blinked a frame early or late. It is now kept beside the last state made. A state from elsewhere still has the
   picture that is there until the next.
27. Drawing the VGA's picture (2026-12-30): eight dots of text or of 16 colours get their colours by one look-up of NEON's, where each had its own.
   On the RK3566 with the 64-bit core, a whole run of a 16-colour program that does little else takes 21 to 22% fewer cycles, one of the CGA's
   colours about 5%; 256 colours, which had their own way already, are as they were. The 32-bit core runs 14 to 24% fewer instructions in the same.
   Two games gain while they start in text, 8 to 11% fewer instructions over their first two seconds. What was thought to cost, getting ready again
   for every few characters, is hardly there in a profile.
28. Leaving compiled code less (2026-12-30): each time it is left for one instruction and entered again, what it was compiled for is looked at anew,
   and in two games 68 and 90% of 6.9 and 2.3 million such looks in 1500 frames found nothing changed. The looks themselves are little (under 1% of
   the instructions); not leaving is more. SLDT, STR and SMSW, which a DOS extender does all the time, are compiled now, and so is a register shifted by CL
   when CL is 0, as it is for the first of the VGA's planes. On the RK3566 with the 64-bit core the game with the extender takes 3 to 5% fewer cycles
   over 900 frames, and the other 2% over 800. Then loads of SS, which end
   a block, and what comes after them, before which no interrupt may come and which is therefore never entered from elsewhere: by the cycles 4 to 7%
   fewer in the first, 3% by the instructions, and under 1% in the other. Next by number: LTR and LLDT, IRET, far calls and returns, MOV from and to CR0.


## Before a GitHub repository

The nightly and release workflows from arqCLSC, an icon, and the options in the layout of Arqulators'
docs/OPTIONS.md, checked with its `optcheck`.
