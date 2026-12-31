/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQ_DOS_PC98_H
#define ARQ_DOS_PC98_H

// NEC's PC-9801, from the VX on: another machine than the PC, with the same processors. From NEC's technical data book for the
// series (hardware, 1993; BIOS, 1992) and the port and memory notes of 1994 to 1997. Its ROMs are the player's own.
//
// Everything runs from the display's clock, a dot of the 640 by 400 picture: 848 to a line and 440 lines a frame, 56.4 a second. Nothing
// is taken from the host's clock.

#include "ata.h"
#include "atapi.h"
#include "ay8910.h"
#include "i8237.h"
#include "i8253.h"
#include "i8255.h"
#include "i8259.h"
#include "level.h"
#include "opna.h"
#include "upd7220.h"
#include "upd765.h"
#include "x86.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
	PC98_WIDTH = 640, PC98_HEIGHT = 400, PC98_TALLEST = 480,
	PC98_FRAME_CLOCKS = 848 * 440,
	PC98_CLOCK_RATE = 21052600,
	PC98_LOW_RAM = 640 << 10,
	PC98_TEXT = 0xa0000, PC98_TEXT_SIZE = 0x4000, PC98_CG_WINDOW = 0xa4000,
	PC98_SWITCHES = 0x3fe2,          // the memory switches, at the text memory's end
	PC98_PLANE = 0x8000,
	PC98_DEEP = 0x80000,
	PC98_BIOS = 0xe8000, PC98_BIOS_SIZE = 0x18000, PC98_ITF = 0xf8000, PC98_ITF_SIZE = 0x8000,
	PC98_DISK = 0xd8000, PC98_DISK_SIZE = 0x8000, PC98_DISK_WORK = 0xda000, PC98_DISK_WORK_SIZE = 0x2000,   // (the disk's ROM, and RAM for it in its place)
	PC98_DRIVES = 2,
	PC98_FIFO = 32768,
	PC98_FONT_SIZE = 0x46800, PC98_OWN_FONT = 2 * 128 * 32,   // the characters a program can make: rows 76h and 77h, whole ones
	PC98_RAM_LEAST = 1 << 20, PC98_RAM_MOST = 15 << 20,
};
enum Pc98Processor { PC98_80386, PC98_80486, PC98_80486DX2, PC98_PROCESSORS };   // at 20, 33 and 66 MHz

// The player's ROMs: the BIOS at E8000h, the self-test at F8000h that a reset starts in, the characters, and the later machines' BIOS for
// their hard disk at D8000h, when there is one, and the YM2608's own of its drums, without which those are silent
struct Pc98Roms { uint8_t bios[PC98_BIOS_SIZE], itf[PC98_ITF_SIZE], font[PC98_FONT_SIZE], disk[PC98_DISK_SIZE], drums[OPNA_DRUMS]; bool hasDisk, hasDrums; };

struct Pc98Keyboard {
	uint64_t due;                    // when the code being sent has arrived, 0 none
	uint8_t codes[16];               // to be sent, the first first
	uint8_t count;
	uint8_t latch, full;
	uint8_t command, set;            // the 8251's: its last command, and whether its next byte is one and not the mode
	uint8_t parameter;               // the keyboard's own command that has a byte to come
	uint8_t down[16];                // a bit for each key held
	uint8_t reserved[2];
};
// NEC's uPD4990A: 48 bits of time as BCD, shifted out and in
struct Pc98Calendar {
	uint64_t shift;
	uint64_t base;                   // seconds since 1980 when the clock was at 0
	uint8_t extended;                // the serial command's four bits
	uint8_t port;                    // what was written last
	uint8_t mode;
	uint8_t reserved[5];
};
struct Pc98Video {
	struct Upd7220 text, graphics;
	uint64_t ran[2];                 // the clock each has been run to
	uint8_t modes, modes2;           // port 68h's and 6Ah's flip-flops, a bit each
	uint8_t shown, drawn;            // the page that is displayed, and the one the processor sees
	uint8_t index;                   // the 16 colours' port
	uint8_t digital[4];              // the 8 colours', two to a byte
	uint8_t analog[16][3];           // green, red, blue
	uint8_t charge, tile, tiles[4];  // the GRCG's mode, which of its registers is next, and those
	uint8_t codeLow, codeHigh, codeLine;   // the character whose dots are asked for
	uint8_t lines[6];                // the text's line counter: ports 70h to 7Ah
	uint8_t armed, waiting;          // the vertical sync is to interrupt, and does
	uint8_t clocks;                  // port 6Ah's 82h to 85h: both of these two bits for the graphics controller's clock of 5 MHz
	uint8_t deep, deepIndex;         // the later machines' 256 colours are on, whose palette has the same ports
	uint8_t deepColors[256][3];
	uint8_t deepBanks[2];            // which 32 KB of its memory are at A8000h and B0000h
	uint8_t deepFlat, deepPlanes;    // all of it is at F00000h; and the way in of eight planes
	uint8_t deepWhole;               // it is one page, and not two
	uint8_t asked;                   // port 9A0h's
	uint8_t swift;                   // port 9A8h: 31.47 kHz and not 24.83, for 480 lines
	uint8_t parts[2];                // how far past `ran` each is, in PARTS of a clock
	uint8_t reserved[1];
	uint32_t frames;
};

// The 80486's cache, 8 KB in 128 sets of four lines, as far as port 43Dh tells of it: followed only while a program looks there
struct Pc98Cache {
	uint32_t tags[128][4];           // the line's address and 1, the one used last first
	uint8_t watched;                 // so many reads more
	uint8_t missed;
	uint8_t reserved[6];
};

// What a save state has besides the memory: flat, with nothing in it that points outside
struct Pc98Egc {
	uint64_t dots[4];                // in the shifter, the last in bit 0
	uint16_t regs[8];
	uint16_t pattern[4], out[4];     // each plane's
	uint16_t valid;                  // which of out's dots are to be written
	uint16_t left;                   // the dots to come of the length
	uint8_t count, skip, to;         // the dots there are, those of the source to leave out, and the next one's place in the destination's word
	uint8_t reserved;
};

struct Pc98Sound {
	uint64_t fmNext, psgNext, busy;  // the YM2608's clocks
	uint64_t dacDue;
	uint64_t cdDue;                  // when the CD's next sample is
	struct Opna fm;
	struct Ay8910 psg;
	struct PcLevel out;
	uint32_t dacPart;
	uint32_t cdPart;
	int16_t fmLevel[2], dac[2], cd[2];
	uint16_t first, held;            // the DAC's memory: where the next byte is, and how many there are
	uint16_t threshold;              // it asks for more when that many 128s are left
	uint8_t psgLevel[3];
	uint8_t buzzer;
	uint8_t mask;                    // port A460h: bit 0 what the YM2203 doesn't have can be reached, 1 none of the YM2608 can
	uint8_t fifoControl, dacControl; // ports A468h and A46Ah
	uint8_t asking, unused;
	uint8_t volumes[8];              // 0 the loudest, 15 none
	uint8_t reserved[5];
	uint8_t fifo[PC98_FIFO];
};

struct Pc98Floppy {
	uint64_t time, timer;            // nanoseconds: so far, and when the 100 ms timer ends, or 0
	struct Upd765 chip;
	uint8_t mode, control;           // ports BEh, and 94h or CCh
	uint8_t timed;                   // the timer's interrupt
	uint8_t byProcessor;             // no DMA
	uint8_t specify;                 // the bytes to come of that command
	uint8_t dense, asked;            // port 4BEh: the drives set for 1.44 MB, a bit each, and which it was asked about last
	uint8_t reserved;
};

struct Pc98Mouse {
	uint64_t due;                    // when it interrupts next
	struct I8255 ppi;
	int8_t count[2], held[2];        // across and down: so far, and when they were last held to be read
	uint8_t buttons;                 // bit 0 the left one, bit 1 the right
	uint8_t rate;                    // port BFDBh: 120 times a second, or half that, or half again
	uint8_t asking, reserved[5];
};

struct Pc98State {
	uint64_t clock, frameEnd;
	uint64_t timed;                  // the timer's own clocks so far
	struct X86 cpu;
	struct I8253 pit;
	struct I8237 dma;
	struct I8259 pics[2];
	struct I8255 system, printer;
	struct Pc98Keyboard keyboard;
	struct Pc98Calendar calendar;
	struct Pc98Video video;
	struct Pc98Cache cache;
	struct Pc98Floppy floppy;
	struct Pc98Egc egc;
	struct Pc98Sound sound;
	struct Pc98Mouse mouse;
	struct Ata hard;
	struct Atapi cd;
	uint32_t fraction;
	uint8_t banks[4], bankModes[4];  // the DMA channels' address bits from 16 on
	uint8_t windows[2];              // the memory that 80000h and A0000h show, by its bits from 16 on
	uint8_t itf;                     // the self-test's ROM is there
	uint8_t shadow;                  // port 53Dh
	uint8_t nmiOn, a20, control;     // (the last is port 439h)
	uint8_t processor;               // enum Pc98Processor
	uint8_t back;                    // the second twelve of the switches are at the ports
	uint8_t speed;                   // port 534h: bit 0 a slower processor
	uint8_t expanded;                // 64 KB of RAM are at B0000h, in the place of two planes
	uint8_t bank;                    // port 63Ch: which ROM is at D8000h, 1 the disk's
	uint8_t ide;                     // port 432h: which of two hard disks
	uint8_t turned;                  // its bit 0 has changed since the processor last started
	uint8_t reserved[2];
};

// What a line of the picture was drawn from: while all of it stays, so does the line
struct Pc98Line {
	struct Pc98LineHow {
		uint32_t colors[16];         // the planes' as they are shown
		uint32_t deepColors;         // or which of the 256 colours' palettes it was
		uint32_t place, page;        // of the dots
		uint8_t deep, modes2;
		uint16_t text, cursor;       // from here on it is the text's: the first cell, and the one with the cursor
		uint8_t modes, scan, under, from, to, phase;   // (phase: of what blinks, if anything does)
	} how;
	bool known, blinks, own;         // (own: has a character made by the program, whose dots may change)
	bool bare;                       // the text has nothing in it
	uint8_t cells[2][160];           // the characters and their attributes
	uint8_t dots[PC98_WIDTH];        // or 80 bytes of each plane
};

struct Pc98 {
	struct Pc98State m;
	uint8_t* ram;                    // from address 0 on; what is between 640 KB and 1 MB is the ROM's copy
	uint32_t ramSize;
	uint8_t planes[2][4][PC98_PLANE];
	uint8_t deep[PC98_DEEP];         // the 256 colours' own, a byte to a dot
	uint8_t text[PC98_TEXT_SIZE];    // (what has a battery is from its last bytes on to the switches: pc98Battery)
	uint8_t ownFont[2][PC98_OWN_FONT];   // the characters programs make, and in the same place, by bit 2 of port 8E1Eh, what the self-test keeps
	uint8_t switches[2][12];         // ports 841Eh to 8F1Eh: the later machines' switches, which have a battery as the memory switches do
	// The host's side, in no state
	const struct Pc98Roms* roms;
	struct Upd765Drives drives;
	bool denseDisk[PC98_DRIVES];     // the disk there is one of 1.44 MB
	struct AtaDisk* hard;            // the hard disk, which is the caller's, or NULL; from a power-on to the next it stays
	struct AtapiDrive* cd;           // and so is the CD-ROM drive: zeroed, with a disc or without
	uint8_t pads[2];                 // the joysticks, a bit each for up, down, left, right and the two buttons
	struct PcHeard heard;            // the last frame's sound
	uint8_t processor;               // the one it has from the next power-on
	bool fast;                       // from then on too: switch 2-8 is on, for a graphics controller at 5 MHz, which older programs don't expect
	bool interpreted;                // never to be compiled, for comparing
	uint8_t* code;                   // a byte for each 4 KB of the memory: whether there is compiled code from it. NULL without any
	uint64_t quiet;                  // when the display has its next line's end: nothing written to its memory before then can be seen. 0 when it isn't known
	uint32_t deepShown[256];         // the 256 colours as the picture has them, for as long as
	bool deepKnown;                  // this is so
	uint32_t deepPalettes;           // how many there have been
	struct Pc98Line drawn[PC98_TALLEST];
	void (*trace)(bool write, uint16_t port, uint8_t data);   // for finding out what a program wants of the board
	uint32_t picture[PC98_WIDTH * PC98_TALLEST];
	unsigned height;                 // its lines: 400, or 480 when a program has asked for more than those
};

bool pc98Create(struct Pc98* pc, uint32_t ramSize, const struct Pc98Roms* roms);
void pc98Destroy(struct Pc98* pc);
void pc98Power(struct Pc98* pc);
void pc98RunFrame(struct Pc98* pc);
// A key goes down or up, between frames, by the code the machine's own keyboard gives it
void pc98Key(struct Pc98* pc, uint8_t code, bool down);
// The mouse has moved so far right and down, and its buttons are held (bit 0 the left one, bit 1 the right)
void pc98Mouse(struct Pc98* pc, int x, int y, uint8_t buttons);

// A disk out of any image that the machine can have, or NULL
struct ArqDisk* pc98Disk(const uint8_t* image, size_t size);
// Puts a disk in a drive (0 or 1), which stays the caller's, or takes it out (NULL)
void pc98Give(struct Pc98* pc, unsigned drive, struct ArqDisk* disk);

// Puts a CD in the drive, which stays the caller's, or takes it out (NULL)
void pc98GiveCd(struct Pc98* pc, struct Disc* disc);

// What a battery keeps: the memory switches, the characters' memory and the later machines' switches
enum { PC98_BATTERY = PC98_TEXT_SIZE - PC98_SWITCHES + 2 * PC98_OWN_FONT + 24 };
static inline uint8_t* pc98Battery(struct Pc98* pc) { return pc->text + PC98_SWITCHES; }
// Whether the self-test has set the switches there, as it does when it's first switched on
static inline bool pc98IsSet(const struct Pc98* pc) { return __builtin_popcount(pc->switches[0][1]) & 1; }

// Save states, between frames. The disks aren't in them
size_t pc98StateSize(const struct Pc98* pc);
void pc98SaveState(const struct Pc98* pc, uint8_t* out);
// False, and nothing changed, for a state that isn't this machine's
bool pc98LoadState(struct Pc98* pc, const uint8_t* in, size_t size);

// The PC-98's own kinds of images as a .d88, which is the caller's to free; NULL for any other
uint8_t* pc98Image(const uint8_t* data, size_t size, size_t* made);

// The board's side
void pc98BoardPower(struct Pc98* pc);
void pc98BoardRun(struct Pc98* pc, uint64_t until);
void pc98BoardWrote(struct Pc98* pc, uint32_t at, uint32_t n);   // the memory was written to, and not by the processor
void pc98BoardForget(struct Pc98* pc);                           // or all of it
void pc98BoardEnd(struct Pc98* pc);
void pc98BoardLoaded(struct Pc98* pc);   // brings all that a state said into range
void pc98FloppyCreate(struct Pc98* pc);
void pc98FloppyLoaded(struct Pc98* pc);
void pc98SoundLoaded(struct Pc98* pc);
void pc98MousePower(struct Pc98* pc);
void pc98MouseRun(struct Pc98* pc, uint64_t now);
uint64_t pc98MouseNext(const struct Pc98* pc);
bool pc98MouseIn(struct Pc98* pc, uint16_t port, uint8_t* data);
bool pc98MouseOut(struct Pc98* pc, uint16_t port, uint8_t data);
void pc98MouseLoaded(struct Pc98* pc);
void pc98VideoLoaded(struct Pc98* pc);
void pc98EgcLoaded(struct Pc98* pc);
const struct X86* pc98Now(void);     // the processor while the board runs, for a trace

// The floppy disks' (floppy.c)
void pc98FloppyPower(struct Pc98* pc);
void pc98FloppyRun(struct Pc98* pc, uint64_t to);
uint64_t pc98FloppyNext(const struct Pc98* pc);
bool pc98FloppyInterrupt(const struct Pc98* pc, bool oneMb);
bool pc98FloppyIn(struct Pc98* pc, uint16_t port, uint8_t* data);
bool pc98FloppyOut(struct Pc98* pc, uint16_t port, uint8_t data);

// The hard disk's (ide.c), with ports of 8 or 16 bits
void pc98IdePower(struct Pc98* pc);
void pc98IdeRun(struct Pc98* pc, uint64_t to);
uint64_t pc98IdeNext(const struct Pc98* pc);
bool pc98IdeInterrupt(const struct Pc98* pc);
bool pc98IdeIn(struct Pc98* pc, uint16_t port, unsigned n, uint64_t now, uint16_t* data);
bool pc98IdeOut(struct Pc98* pc, uint16_t port, uint64_t now, uint16_t data);
void pc98IdeLoaded(struct Pc98* pc);

// The sound's (sound.c)
void pc98SoundPower(struct Pc98* pc);
void pc98SoundRun(struct Pc98* pc, uint64_t to);
uint64_t pc98SoundNext(const struct Pc98* pc);
bool pc98SoundInterrupt(const struct Pc98* pc);
void pc98SoundBuzzer(struct Pc98* pc, bool high);
bool pc98SoundIn(struct Pc98* pc, uint16_t port, uint64_t now, uint8_t* data);
bool pc98SoundOut(struct Pc98* pc, uint16_t port, uint64_t now, uint8_t data);

// The display's (video.c)
void pc98VideoPower(struct Pc98* pc);
void pc98VideoRun(struct Pc98* pc, uint64_t to);
unsigned pc98Lines(const struct Pc98Video* v);   // how many are drawn
uint64_t pc98VideoNext(const struct Pc98* pc);
bool pc98VideoIn(struct Pc98* pc, uint16_t port, uint8_t* data);
bool pc98VideoOut(struct Pc98* pc, uint16_t port, uint8_t data);
// The memory from A0000h to C0000h and E0000h to E8000h
uint8_t pc98VideoRead(struct Pc98* pc, uint32_t address);
void pc98VideoWrite(struct Pc98* pc, uint32_t address, uint8_t data);
// With 256 colours, where their memory is: UINT32_MAX elsewhere. The registers are where the fourth plane was
static inline uint32_t pc98DeepAt(const struct Pc98* pc, uint32_t at) {
	struct Pc98Video const* const v = &pc->m.video;
	if (at - 0xa8000 < 0x10000) {
		return (uint32_t) v->deepBanks[(at - 0xa8000) >> 15] << 15 | (at & 0x7fff);
	}
	return v->deepFlat && (at >> 20 == 0xf || at >> 20 == 0xfff) && !(at & 0x80000) ? at & 0x7ffff : UINT32_MAX;
}
uint8_t pc98DeepRead(struct Pc98* pc, uint32_t at);
void pc98DeepWrite(struct Pc98* pc, uint32_t at, uint8_t data);
static inline bool pc98IsVideo(uint32_t at) { return at - PC98_TEXT < 0x20000 || at - 0xe0000 < PC98_PLANE; }

// The EGC's (egc.c), with a width of 8 or 16 dots
void pc98EgcPower(struct Pc98* pc);
void pc98EgcOut(struct Pc98* pc, uint16_t port, uint8_t data);
uint16_t pc98EgcRead(struct Pc98* pc, uint32_t address, unsigned width);
void pc98EgcWrite(struct Pc98* pc, uint32_t address, uint16_t data, unsigned width);
static inline bool pc98EgcOn(const struct Pc98* pc) { return pc->m.video.charge & 0x80 && pc->m.video.modes2 & 4; }

#ifdef __cplusplus
}
#endif

#endif
