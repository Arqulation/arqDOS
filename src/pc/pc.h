/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQ_DOS_PC_H
#define ARQ_DOS_PC_H

// The PC: its memory, its clock and what is on its buses. Everything runs from one clock, the PC's own
// 14.318 MHz crystal, and nothing is taken from the host's, so the same inputs always give the same frames.

#include "cga.h"
#include "disk.h"
#include "dos.h"
#include "ega.h"
#include "herc.h"
#include "fat.h"
#include "floppy.h"
#include "i8237.h"
#include "i8253.h"
#include "i8255.h"
#include "i8259.h"
#include "sound.h"
#include "gus.h"
#include "mpu.h"
#include "speaker.h"
#include "voodoo.h"
#include "x86.h"

#include <cdutil.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
	// The CGA's 262 lines of 912 clocks, 59.92 a second
	PC_FRAME_CLOCKS = 912 * 262,
	PC_WIDTH = 640, PC_HEIGHT = 200,   // the CGA's picture
	PC_WIDTH_MOST = 720, PC_HEIGHT_MOST = 480,   // the VGA's; the EGA has 350 lines at most
	PC_PICTURE_WIDTH = 1280, PC_PICTURE_HEIGHT = 1024,   // and with the modes of more
	PC_VRAM_SIZE = 2 << 20, PC_SVGA_RAM = 8 << 20,       // their memory, which a PC with that much RAM has
	PC_GUS_SIZE = 1 << 20,           // the Gravis Ultrasound's, which such a PC has too
	PC_SOUND_RATE = 48000,
	PC_PAGE = 12,                    // what is kept of the memory's changes: pages of 4 KB
	PC_PLACES = 7,                   // the states kept track of, for running ahead
	PC_FRACTIONS = 1936,
	PC_CPU_CLOCK = 3, PC_TIMER_CLOCK = 12,   // the crystal's clocks to one of the 8088's and of the 8253's
	PC_LOW_RAM = 640 << 10,          // the RAM below the adapters
	PC_ROM = 0xf0000, PC_ROM_SIZE = 0x10000,
	// In the memory array's hole between 640 KB and 1 MB: the video card's memory, and the picture it's drawing, two dots a byte
	PC_CGA = 0xb8000, PC_CGA_SIZE = 0x4000, PC_DRAWN = 0xc0000,
	PC_HERC = 0xb0000,               // the Hercules's 64 KB
	PC_TANDY = 0x80000, PC_TANDY_LOW_RAM = 624 << 10,   // the 128 KB of the RAM that the Tandy 1000's picture is in, and what it leaves programs
	// Or the EGA's or VGA's 256 KB; its picture, a byte a dot, and latches are behind the disk's changes
	PC_EGA = 0xa0000, PC_EGA_SIZE = 0x40000, PC_EGA_DRAWN_SIZE = 93 << 12,
	PC_COLORS_AT = PC_WIDTH_MOST * PC_HEIGHT_MOST,   // behind that picture, the VGA's colours at its start and their changes since
	PC_CHANGES_AT = PC_COLORS_AT + 256 * 4, PC_CHANGES_MOST = 4096,
	PC_EGA_SWITCHES = 9,
	PC_EMS_FRAME = 0xd0000, PC_UPPER = 0xe0000, PC_UPPER_SIZE = 0x10000,   // with an 80286 or more
	PC_CARD_ROM = 0xc0000, PC_CARD_ROM_SIZE = 0x4000,
	PC_RAM_LEAST = 1 << 20, PC_RAM_MOST = 64 << 20,
};
// The list of a game's programs: never, when the one that was started has ended, or before any is
enum PcMenu { PC_MENU_NEVER, PC_MENU_AFTER, PC_MENU_FIRST };
enum PcCard { PC_CARD_CGA, PC_CARD_EGA, PC_CARD_VGA, PC_CARD_TANDY, PC_CARD_HERC, PC_CARDS };
enum PcPhosphor { PC_GREEN, PC_AMBER, PC_WHITE, PC_PHOSPHORS };   // the monochrome display's
enum PcProcessor {
	PC_8088, PC_80286, PC_80386, PC_80486, PC_80486DX2, PC_80486DX4,   // at 4.77 MHz, at 8 with a wait state, and at 33, 33, 66 and 100 with none
	PC_PENTIUM_90, PC_PENTIUM_133, PC_PENTIUM_166, PC_PENTIUM_200, PC_PENTIUM_MMX_166, PC_PENTIUM_MMX_233,
	PC_PROCESSORS,
};
#define PC_LINEAR 0xe0000000u        // where that memory shows whole
// The crystal is 315/22 MHz exactly
#define PC_CLOCK_RATE (315000000.0 / 22)

// The XT's keyboard and the shift register its codes arrive in
struct PcKeyboard {
	uint64_t due;                    // when the code being sent has arrived, 0 none
	uint64_t repeat;                 // when the key held down longest ago comes again, 0 none
	uint64_t heldAt;                 // when the system pulled the keyboard's clock low
	uint8_t codes[16];               // to be sent, the first first
	uint8_t count;
	uint8_t latch, full;             // what has arrived, and whether it's still to be cleared
	uint8_t held;                    // the clock is pulled low
	uint8_t key;                     // the one that repeats, 0 none
	uint8_t down[11];                // a bit for each key held
};

// The Game Control Adapter with one joystick, or neither
struct PcJoystick {
	uint64_t fired;                  // when a program last asked for the positions
	uint8_t there, asked;
	uint8_t x, y;                    // 0 to 255, left and up first
	uint8_t buttons;                 // a bit for each of the two, held
	uint8_t reserved[3];
};

// What the 80286's board has of a PC AT's: address line 20's gate, and a reset of the processor alone, which is how it leaves
// protected mode
struct PcGate {
	uint8_t a20;                     // the line is let through; low, a megabyte's odd multiples are the even ones
	uint8_t command;                 // the keyboard controller's, still to have its byte: D0h to be read, D1h to be written
	uint8_t index;                   // of the clock chip's memory
	uint8_t shutdown;                // its byte 0Fh: what the BIOS does after a reset
	uint8_t reset;                   // the processor was, and the BIOS hasn't seen it yet
	uint8_t clockA, clockB;          // the clock chip's registers, as they differ from the BIOS's 26h and 02h
	uint8_t clockC;                  // what has happened since it was read, and bit 0: somebody reads it
};

// The PC AT's second interrupt controller, as far as there is something on it: the clock chip on IRQ 8. What is zero is as the BIOS has it
struct PcSlave {
	uint8_t open, serving;           // not masked; in service
	uint8_t base;                    // the first vector, exclusive-or 70h
	uint8_t how;                     // enum PcSlaveHow
};
enum PcSlaveHow { PC_SLAVE_STEP = 3, PC_SLAVE_FOURTH = 4, PC_SLAVE_ISR = 8, PC_SLAVE_TAKEN = 16 };   // (the initialization word it waits for, and if there's a fourth)

// The XMS driver's
enum { PC_XMS_BLOCKS = 63, PC_UPPER_BLOCKS = 8, PC_HIGH_AREA = 1088 };   // (that in KB: past the 64 KB above the first megabyte)
enum PcBlockUse { PC_BLOCK_FREE, PC_BLOCK_XMS, PC_BLOCK_EMS };
struct PcXmsBlock {
	uint32_t base, size;             // in KB
	uint8_t used, locks;
	uint8_t reserved[2];
};
struct PcXms {
	struct PcXmsBlock blocks[PC_XMS_BLOCKS];
	uint16_t local;                  // how often the line was asked for
	uint8_t global, high;            // it was for all the time; the first 64 KB are lent
	uint8_t asked;                   // a program knows of the driver
	uint8_t noEms;                   // 1 without expanded memory, 2 without the extended memory's driver either
	uint8_t reserved[2];
	// Expanded memory: what the four pages at PC_EMS_FRAME show, in 16 KB of the RAM, 0 nothing; and for each block a name and such a set
	uint16_t frame[4];
	uint16_t saved[PC_XMS_BLOCKS][4];
	uint8_t names[PC_XMS_BLOCKS][8], isSaved[PC_XMS_BLOCKS];
	struct { uint16_t segment, size; } upper[PC_UPPER_BLOCKS];   // of the 64 KB at PC_UPPER, in paragraphs, by address; size 0 none
};

// The mouse and its driver. Positions are the driver's: 640 across in every mode
struct PcMousePresses { uint16_t count, x, y; };
struct PcMouse {
	int16_t sentX, sentY;            // what the mouse has to tell, in mickeys
	int16_t x, y;
	int16_t low[2], high[2];         // where it may be
	int16_t rest[2];                 // eighths of the way to the next place, by the ratios
	int16_t mickeys[2];              // moved since they were read
	uint16_t ratio[2];               // mickeys to 8 of the positions
	uint16_t speed[3];
	uint16_t mask, handler[2];       // the program's own routine, and what for
	uint16_t hidden;                 // how often it still has to be shown
	int16_t bar[4];                  // where it isn't
	int16_t hotX, hotY;
	int16_t drawnX, drawnY;          // of the picture's dots, or text's positions
	uint16_t textMasks[2], masks[32];
	struct PcMousePresses presses[2][2];   // for each button, let go and pressed
	uint8_t sent, buttons;
	uint8_t page, barred, drawn;
	uint8_t reserved[3];
	uint8_t kept[256];               // what is under it
};

// What a save state has besides the memory: flat, with nothing in it that points outside
struct PcState {
	uint64_t clock;                  // since power-on; between frames up to an instruction past the last one's end
	uint64_t frameEnd;               // the clock the running frame ends at
	uint64_t timed;                  // how many of its own clocks the timer has been run
	uint64_t busFree;                // when the DMA controller gives the bus back
	struct PcKeyboard keyboard;
	struct X86 cpu;
	struct I8253 pit;
	struct I8237 dma;
	struct I8259 pic;
	struct I8255 ppi;
	struct PcCga cga;
	struct PcEga ega;
	struct PcHerc herc;
	struct PcDos dos;
	struct PcSpeaker speaker;
	struct PcSound sound;
	struct PcGus gus;
	struct PcMpu mpu;
	struct PcVoodoo voodoo;
	struct Gm gm;                    // the synthesizer on its cable
	struct Mt32 mt32;                // or the MT-32
	struct I8237 dma2;               // the PC AT's second one, for channels 4 to 7: with the 80286 and 80386
	struct PcJoystick joystick;
	uint8_t pages[16];               // the DMA channels' address bits from 16 on, as their ports are
	uint8_t nmiOn;
	uint8_t card;                    // enum PcCard
	uint8_t processor;               // enum PcProcessor
	uint8_t reserved;
	uint32_t fraction;               // a faster processor's time past the clock, in PC_FRACTIONS of one
	struct PcSlave slave;
	uint64_t delay;                  // when the wait a program asked the BIOS for is over
	struct PcGate gate;
	struct PcXms xms;
	struct PcMouse mouse;
	struct PcCd cd;
	struct PcFloppies floppies;
};

// A sector of the CD as it was read
struct PcCdKept { int32_t sector; uint8_t disc; uint8_t data[2352 + 96]; };

// A sound card's share of a frame's samples, and how much of it is in there

struct Pc {
	struct PcState m;
	uint8_t* ram;                    // and behind it PC_DISK_SIZE bytes of the disk's changes, PC_EGA_DRAWN_SIZE of the EGA's and pcVramSize's
	uint32_t ramSize;
	uint8_t rom[PC_ROM_SIZE];        // in no state
	uint8_t cardRom[PC_CARD_ROM_SIZE];
	// The host's side, in no state
	char title[128];                 // the game's, as its file is called
	struct PcContent content;        // the player's files, and what they're called on drive C
	struct PcGiven* given;
	uint32_t* programs;              // the numbers in given of all that can be started, the likeliest first
	unsigned programCount, programsOf;   // (and how many were given when they were looked for)
	uint8_t menu;                    // enum PcMenu, from the next power-on
	bool menuFlat;                   // the list all in one, the likeliest first, and not under its folders
	unsigned givenCount, givenRoom, givenOwn;   // (the CD's come after the player's own)
	struct PcFat fat[2];             // what is known of the disks in A and B
	struct Disc* const* discs;       // the game's CDs
	uint8_t discCount, discNow, cdFiles;   // the one in the drive, from 1, and whose files are in given
	struct Toc toc;
	struct PcCdKept cdKept[4];
	char top[13];                    // the one folder all of the player's files are in, which is drive C; "" none
	char program[PC_PATH];           // what starts, "" nothing
	bool programAsked;              // it is somebody's choice, not the likeliest
	uint8_t* touched;                // for each page a bit for each place: written since that state was made or loaded
	uint8_t* code;                   // for each page of the RAM whether there is code compiled from it, or NULL
	bool interpreted;                // the 80386 and 80486 without their recompiler, which does the same faster
	struct { const void* at; uint32_t mark; } places[PC_PLACES];
	uint32_t marks;
	uint8_t card;                    // the one it has from the next power-on
	uint8_t processor;               // the same
	uint8_t noEms;                   // and this: 1 without expanded memory, 2 without any memory driver
	uint8_t soundCard, soundIrq;     // and these: enum PcSoundCard, 5 or 7
	bool gus;                        // and a Gravis Ultrasound, on the other one of those two
	uint8_t midi;                    // and an MPU-401: enum PcMidi
	uint32_t voodooSize;             // the Voodoo's memory, 0 without one
	uint32_t* voodooPicture;         // and what it last showed
	const struct GmFont* font;       // the synthesizer's sounds, or NULL
	const struct Mt32Roms* mt32;     // the MT-32's ROMs, or NULL
	void (*midiSend)(uint8_t data);  // or where the cable's bytes go
	uint64_t quiet;                  // until when the EGA or VGA draws nothing but a line that is from the bytes here, 0 if not known
	uint32_t quietFrom, quietSize;
	uint8_t simple;                  // how a byte written to the VGA's memory goes there: 0 not known, else enum in ega.c
	uint32_t simplePlanes;
	bool composite;                  // the CGA's picture is from its composite output
	uint8_t phosphor;                // enum PcPhosphor
	unsigned width, height;          // the picture's, its lines one behind the other
	uint32_t picture[PC_PICTURE_WIDTH * PC_PICTURE_HEIGHT];
	// What the EGA's or the VGA's picture was made of, for the lines that stay: its dots, their colours and how it lies on the screen, which is
	// 0 for not known. So it is made by all others that write to the picture
	uint8_t shown[PC_WIDTH_MOST * PC_HEIGHT_MOST];
	uint32_t shownColors[256];
	uint64_t shownAs;
	uint32_t shownLies[8];           // and the SVGA's, whose rows stay when nothing was written to their pages
	uint32_t before[PC_PICTURE_WIDTH * PC_PICTURE_HEIGHT];   // the picture there was when the last state was made, at this clock, 0 for none
	uint64_t beforeAt;
	unsigned beforeWidth, beforeHeight;
	int16_t sound[PC_SAMPLES_MOST * 2];
	unsigned soundCount;             // the last frame's
	bool ownRate;                    // frames come as often as the card's pictures do, up to 120 a second, and not always 59.92 times
	uint32_t frameClocks;            // how long they are now
	struct PcHeard cardHeard, gusHeard, midiHeard;
};

// The memory allocated, all of it from the first address on with the adapters' part included: a whole number of pages between the least and the most; false without room for it
bool pcCreate(struct Pc* pc, uint32_t ramSize);
void pcDestroy(struct Pc* pc);
// (The disk's changes stay)
void pcPower(struct Pc* pc);
void pcRunFrame(struct Pc* pc);
bool pcMenuShown(const struct Pc* pc);   // the list of programs, or the line before it, waits for a key
bool pcSettingUp(const struct Pc* pc);   // the program that runs is one that sets a game up, by its name
// A key goes down or up, between frames, by the code the XT's keyboard gives it (1 to 53h), or one of the later keyboards' keys
enum { PC_KEY_F11 = 0x54, PC_KEY_F12, PC_KEY_PAUSE };
void pcKey(struct Pc* pc, uint8_t code, bool down);

// What the mouse did since the last frame: how far it went, about 200 mickeys to an inch, and which of its two buttons are down
void pcMouse(struct Pc* pc, int dx, int dy, uint8_t buttons);

// The joystick, between frames; without one there's no adapter either
void pcJoystick(struct Pc* pc, bool there, uint8_t x, uint8_t y, uint8_t buttons);

extern uint8_t const pcFont[256][8], pcFontTall[256][14], pcFontFull[256][16];
extern uint32_t const pcColors[16];

// The board's side (board.c): the CPU run to a clock, power-on, and everything in range after a state is loaded
void pcBoardPower(struct Pc* pc);
void pcBoardRun(struct Pc* pc, uint64_t until);
void pcBoardLoaded(struct Pc* pc);
// What it has compiled is of no use, as all of the memory may be other than it was; a page is; the changes to the memory are
// counted anew; and it is done with this machine
void pcBoardForget(struct Pc* pc);
void pcBoardPage(struct Pc* pc, uint32_t page);
void pcBoardMark(struct Pc* pc);
void pcBoardEnd(struct Pc* pc);

// What the ROM's services (service.h) use of the board, while the CPU is in one
void pcBoardOut(struct Pc* pc, uint16_t port, uint8_t data);

// A sound card asks a DMA channel for a transfer while the board runs: 0 if it isn't let. Channels 5 to 7 take 16 bits
enum { PC_DMA_DONE = 1, PC_DMA_LAST = 2 };
unsigned pcBoardDma(struct Pc* pc, unsigned channel, bool toMemory, uint16_t* data);

// Memory by its physical address; where there is none reads are ones, as on an empty bus. Every write to the RAM goes
// through pcTouch, or a state for running ahead would miss it.
void pcBoardWritten(struct Pc* pc, uint32_t address);
static inline void pcTouch(struct Pc* pc, uint32_t address) {
	pc->touched[address >> PC_PAGE] = 0xff;
	if (pc->code && address < pc->ramSize && pc->code[address >> PC_PAGE]) {
		pcBoardWritten(pc, address);
	}
}
static inline uint32_t pcDrawn(const struct Pc* pc) { return pc->ramSize + PC_DISK_SIZE; }
static inline uint32_t pcLatch(const struct Pc* pc) { return pcDrawn(pc) + PC_EGA_DRAWN_SIZE - 16; }
// (The VGA is an EGA too)
static inline bool pcHasEga(const struct Pc* pc) { return pc->m.card == PC_CARD_EGA || pc->m.card == PC_CARD_VGA; }
static inline bool pcHasTandy(const struct Pc* pc) { return pc->m.card == PC_CARD_TANDY; }
static inline bool pcHasHerc(const struct Pc* pc) { return pc->m.card == PC_CARD_HERC; }
static inline bool pcHasVga(const struct Pc* pc) { return pc->m.card == PC_CARD_VGA; }
static inline uint32_t pcVram(const struct Pc* pc) { return pcDrawn(pc) + PC_EGA_DRAWN_SIZE; }
static inline uint32_t pcVramSize(const struct Pc* pc) { return pc->ramSize >= PC_SVGA_RAM ? PC_VRAM_SIZE : 0; }
static inline uint32_t pcGusMemory(const struct Pc* pc) { return pcVram(pc) + pcVramSize(pc); }
static inline uint32_t pcGusSize(const struct Pc* pc) { return pc->ramSize >= PC_SVGA_RAM ? PC_GUS_SIZE : 0; }
static inline uint32_t pcVoodooMemory(const struct Pc* pc) { return pcGusMemory(pc) + pcGusSize(pc); }
static inline bool pcHasSvga(const struct Pc* pc) { return pcHasVga(pc) && pcVramSize(pc); }
static inline uint32_t pcPlanesAt(const struct Pc* pc) { return pcHasSvga(pc) ? pcVram(pc) : PC_EGA; }   // the EGA's or VGA's memory
static inline bool pcHasDrivers(const struct Pc* pc) { return pc->m.processor != PC_8088 && pc->ramSize >= 2 << 20 && pc->m.xms.noEms < 2; }
static inline bool pcHasEms(const struct Pc* pc) { return pcHasDrivers(pc) && !pc->m.xms.noEms; }
// The RAM between the cards' and the BIOS's: whether that address has some, and where that is
static inline bool pcUpperAt(const struct Pc* pc, uint32_t address, uint32_t* at) {
	if (address - PC_EMS_FRAME >= PC_ROM - PC_EMS_FRAME || !pcHasDrivers(pc)) {
		return false;
	}
	uint32_t const page = address < PC_UPPER ? pc->m.xms.frame[(address - PC_EMS_FRAME) >> 14] : address >> 14;
	*at = page << 14 | (address & 0x3fff);
	return page;
}
// Where the other cards' memory for an address is in the array, 0 nowhere
static inline uint32_t pcCardAt(const struct Pc* pc, uint32_t address) {
	if (pcHasHerc(pc)) {
		return address >= PC_HERC && address < PC_HERC + (pc->m.herc.allowed & 2 ? 0x10000u : 0x8000u) ? address : 0;
	}
	if (address < PC_CGA || address >= PC_CGA + 2 * PC_CGA_SIZE) {
		return 0;
	}
	return pcHasTandy(pc) ? PC_TANDY | (pc->m.cga.page >> 3 & 7u) << 14 | (address & 0x7fff) : PC_CGA | (address & (PC_CGA_SIZE - 1));
}
static inline uint8_t pcRead8(const struct Pc* pc, uint32_t address) {
	if (address < PC_LOW_RAM || address >= 1 << 20) {
		return address < pc->ramSize ? pc->ram[address] : 0xff;
	}
	if (address >= PC_ROM) {
		return pc->rom[address - PC_ROM];
	}
	uint32_t at;
	if (pcUpperAt(pc, address, &at)) {
		return pc->ram[at];
	}
	if (pcHasEga(pc)) {
		return address < PC_CARD_ROM ? pcEgaRead(pc, address) :
			address < PC_CARD_ROM + PC_CARD_ROM_SIZE ? pc->cardRom[address - PC_CARD_ROM] : 0xff;
	}
	at = pcCardAt(pc, address);
	return at ? pc->ram[at] : 0xff;
}
static inline bool pcIsVideo(uint32_t address) { return address >= PC_LOW_RAM && address < PC_CARD_ROM; }
static inline void pcWrite8(struct Pc* pc, uint32_t address, uint8_t data) {
	if (pcIsVideo(address)) {
		if (pcHasEga(pc)) {
			pcEgaWrite(pc, address, data);
			return;
		}
		address = pcCardAt(pc, address);
		if (!address) {
			return;
		}
		pc->ram[address] = data;
		pcTouch(pc, address);
		return;
	}
	if ((address < pc->ramSize && (address < PC_LOW_RAM || address >= 1 << 20)) || pcUpperAt(pc, address, &address)) {
		pc->ram[address] = data;
		pcTouch(pc, address);
	}
}

size_t pcStateSize(const struct Pc* pc);
void pcSaveState(struct Pc* pc, uint8_t* out);
// The same, for running ahead: into a place that has one of these before, only the pages written since are copied, and
// only what was written after it is put back when it's loaded. The state is a whole one, but for a number in it that others
// have as 0.
void pcSaveQuick(struct Pc* pc, uint8_t* out);
// False, and nothing changed, for a state that isn't this machine's
bool pcLoadState(struct Pc* pc, const uint8_t* in, size_t size);

#ifdef __cplusplus
}
#endif

#endif
