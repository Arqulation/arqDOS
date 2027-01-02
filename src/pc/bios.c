/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// The ROM, the start of the machine and the BIOS services but the video ones, as IBM's Technical Reference describes
// their interfaces and data.

#include "service.h"

#include <string.h>

// --- The ROM

enum { FONT_AT = 0xfa6e, FONT_HIGH = 0xd000, POWER_AT = 0xfff0, EMS_AT = 0x1000, PROTECT_AT = 0x1800, PAUSE_AT = 0x1900, MODEL_AT = 0xe6f5 };
_Static_assert(PC_SERVICES + PC_ROUTINES * PC_SERVICE_SIZE <= MODEL_AT, "MODEL_AT");

static void routine(uint8_t* rom, unsigned n, const uint8_t* code, unsigned size) {
	uint8_t* const at = rom + PC_SERVICES + n * PC_SERVICE_SIZE;
	memcpy(at, code, size);
	static uint8_t const again[] = { 0xf4, 0xe6, PC_SERVICE_PORT, 0xcf };   // hlt; out; iret
	memcpy(at + PC_SERVICE_WAIT, again, sizeof(again));
}

void pcServiceRom(uint8_t* rom) {
	static uint8_t const plain[] = { 0xe6, PC_SERVICE_PORT, 0xcf };         // out; iret
	static uint8_t const called[] = { 0xe6, PC_SERVICE_PORT, 0xcb };        // out; retf
	// out; push bp; mov bp,sp; push [bp+6]; popf; pop bp; retf (the answer is in the flags, and they stay on the stack too)
	static uint8_t const absolute[] = { 0xe6, PC_SERVICE_PORT, 0x55, 0x8b, 0xec, 0xff, 0x76, 0x06, 0x9d, 0x5d, 0xcb };
	static uint8_t const far[] = { 0xeb, 0x03, 0x90, 0x90, 0x90, 0xe6, PC_SERVICE_PORT, 0xcb };   // jmp over; three nops; over: out; retf
	static uint8_t const timer[] = {
		// (What hooks INT 1Ch may use AX, DX and DS, and finds the BIOS's data in DS)
		0xfb, 0x1e, 0x50, 0x52, 0xb8, 0x40, 0x00, 0x8e, 0xd8,                // sti; push ds; push ax; push dx; mov ax,40h; mov ds,ax
		0xe6, PC_SERVICE_PORT, 0xcd, 0x1c,                                   // out; int 1ch
		0xb0, 0x20, 0xe6, 0x20, 0x5a, 0x58, 0x1f, 0xcf,                      // mov al,20h; out 20h,al; pop dx; pop ax; pop ds; iret
	};
	enum { PAUSE_FROM = (PAUSE_AT - (PC_SERVICES + PC_KEYBOARD * PC_SERVICE_SIZE + 14)) & 0xffff };
	static uint8_t const keyboard[] = {
		0x50, 0xe4, 0x61, 0x8a, 0xe0, 0xe4, 0x60,                            // push ax; in al,61h; mov ah,al; in al,60h
		0xe6, PC_SERVICE_PORT, 0x79, 0x03, 0xe9, PAUSE_FROM & 0xff, PAUSE_FROM >> 8,   // out; jns on; jmp pause; on:
		0x73, 0x02, 0xcd, 0x1b,                                              // jnc over; int 1bh; over:
		0xb0, 0x20, 0xe6, 0x20, 0x58, 0xcf,                                  // mov al,20h; out 20h,al; pop ax; iret
	};
	static uint8_t const pause[] = {
		0xb0, 0x20, 0xe6, 0x20, 0xfb, 0x1e, 0xb8, 0x40, 0x00, 0x8e, 0xd8,    // mov al,20h; out 20h,al; sti; push ds; mov ax,40h; mov ds,ax
		0xf6, 0x06, 0x18, 0x00, 0x08, 0x75, 0xf9, 0x1f, 0x58, 0xcf,          // again: test byte [18h],8; jnz again; pop ds; pop ax; iret
	};
	static uint8_t const critical[] = { 0xb0, 0x03, 0xcf };                  // mov al,3 (fail); iret
	static uint8_t const nothing[] = { 0xcf };
	static uint8_t const maths[] = { 0x50, 0x30, 0xc0, 0xe6, 0xf0, 0x58, 0xcd, 0x02, 0xcf };   // push ax; xor al,al; out f0h,al; pop ax; int 2; iret
	static uint8_t const noIrq[] = { 0x50, 0xb0, 0x20, 0xe6, 0x20, 0x58, 0xcf };
	memset(rom, 0xff, PC_ROM_SIZE);
	memset(rom, 0, 256);             // (what those games compare of the BIOS, where theirs has nothing either)
	for (unsigned n = 0; n < PC_SERVICE_COUNT; n++) {
		routine(rom, n, plain, sizeof(plain));
	}
	// (Interrupts are on in it, so the clock goes on for a program that waits for it with them off)
	static uint8_t const time[] = { 0xfb, 0xe6, PC_SERVICE_PORT, 0xcf };    // sti; out; iret
	routine(rom, PC_TIME, time, sizeof(time));
	// (A wait looks at the clock some ten thousand times a second, as the PC AT's does at its clock chip)
	static uint8_t const delay[] = { 0xfb, 0x51, 0xb9, 0x80, 0x00, 0xe2, 0xfe, 0x59, 0xe6, PC_SERVICE_PORT, 0xcf };   // sti; push cx; mov cx,128; loop $; pop cx
	routine(rom, PC_DELAY, delay, sizeof(delay));
	routine(rom, PC_COMMAND, plain, sizeof(plain));
	routine(rom, PC_INVALID, plain, sizeof(plain));
	routine(rom, PC_CLOCK_TICK, plain, sizeof(plain));
	routine(rom, PC_ABSOLUTE, absolute, sizeof(absolute));
	routine(rom, PC_ABSOLUTE_WRITE, absolute, sizeof(absolute));
	routine(rom, PC_CD_STRATEGY, called, sizeof(called));
	routine(rom, PC_CD_INTERRUPT, called, sizeof(called));
	static uint8_t const mouse[] = {
		// (The service leaves an address on the stack: the program's routine, which returns to the next one, or that itself)
		0x50, 0x53, 0x51, 0x52, 0x56, 0x57, 0x55, 0x1e, 0x06, 0xfc,          // push ax, bx, cx, dx, si, di, bp, ds, es; cld
		0xe6, PC_SERVICE_PORT, 0xcb,                                         // out; retf
	};
	static uint8_t const mouseEnd[] = {
		0xfa, 0xb0, 0x20, 0xe6, 0x20,                                        // cli; mov al,20h; out 20h,al
		0x07, 0x1f, 0x5d, 0x5f, 0x5e, 0x5a, 0x59, 0x5b, 0x58, 0xcf,          // pop es, ds, bp, di, si, dx, cx, bx, ax; iret
	};
	static uint8_t const cassette[] = {
		// (The service leaves AH=89h as it is if the switch to protected mode, a routine of its own, can be made)
		0x80, 0xfc, 0x89, 0x74, 0x03,                                        // cmp ah,89h; je over
		0xe6, PC_SERVICE_PORT, 0xcf,                                         // out; iret
		0xe6, PC_SERVICE_PORT, 0x80, 0xfc, 0x89, 0x74, 0x01, 0xcf,           // over: out; cmp ah,89h; je far; iret
		0xea, PROTECT_AT & 0xff, PROTECT_AT >> 8, 0x00, 0xf0,                // far: jmp f000:PROTECT_AT
	};
	routine(rom, PC_CASSETTE, cassette, sizeof(cassette));
	enum { NEXT = 68 };
	static uint8_t const protect[] = {
		// The interrupt controller's from BH on, and none let through
		0xfa, 0xb0, 0x11, 0xe6, 0x20, 0x88, 0xf8, 0xe6, 0x21,                // cli; mov al,11h; out 20h,al; mov al,bh; out 21h,al
		0xb0, 0x04, 0xe6, 0x21, 0xb0, 0x01, 0xe6, 0x21,                      // mov al,4; out 21h,al; mov al,1; out 21h,al
		0xb0, 0xff, 0xe6, 0x21,                                              // mov al,ffh; out 21h,al
		// The last of the program's descriptors is for this code
		0x26, 0xc7, 0x44, 0x38, 0xff, 0xff, 0x26, 0xc7, 0x44, 0x3a, 0x00, 0x00,   // mov word es:[si+38h],ffffh; es:[si+3ah],0
		0x26, 0xc7, 0x44, 0x3c, 0x0f, 0x9a, 0x26, 0xc7, 0x44, 0x3e, 0x00, 0x00,   // es:[si+3ch],9a0fh; es:[si+3eh],0
		0x26, 0x0f, 0x01, 0x54, 0x08, 0x26, 0x0f, 0x01, 0x5c, 0x10,          // lgdt es:[si+8]; lidt es:[si+10h]
		0x0f, 0x01, 0xe0, 0x0c, 0x01, 0x0f, 0x01, 0xf0,                      // smsw ax; or al,1; lmsw ax
		0xea, (PROTECT_AT + NEXT + 3) & 0xff, (PROTECT_AT + NEXT + 3) >> 8, 0x38, 0x00,   // jmp 38h:next
		0x90, 0x90, 0x90,
		0xb8, 0x18, 0x00, 0x8e, 0xd8, 0xb8, 0x20, 0x00, 0x8e, 0xc0,          // next: mov ax,18h; mov ds,ax; mov ax,20h; mov es,ax
		0xb8, 0x28, 0x00, 0x8e, 0xd0,                                        // mov ax,28h; mov ss,ax
		0x5d, 0x83, 0xc4, 0x04, 0x6a, 0x30, 0x55, 0x33, 0xc0, 0xcb,          // pop bp; add sp,4; push 30h; push bp; xor ax,ax; retf
	};
	_Static_assert(sizeof(protect) == NEXT + 3 + 25, "NEXT");
	memcpy(rom + PROTECT_AT, protect, sizeof(protect));
	routine(rom, PC_MOUSE_IRQ, mouse, sizeof(mouse));
	routine(rom, PC_MOUSE_END, mouseEnd, sizeof(mouseEnd));
	routine(rom, PC_XMS, far, sizeof(far));
	routine(rom, PC_TIMER, timer, sizeof(timer));
	routine(rom, PC_KEYBOARD, keyboard, sizeof(keyboard));
	memcpy(rom + PAUSE_AT, pause, sizeof(pause));
	routine(rom, PC_CRITICAL, critical, sizeof(critical));
	routine(rom, PC_NOTHING, nothing, sizeof(nothing));
	routine(rom, PC_NO_IRQ, noIrq, sizeof(noIrq));
	routine(rom, PC_MATHS, maths, sizeof(maths));
	// The capital of a letter from 80h on, in AL, in code page 437; those below are the program's own affair
	enum { LETTERS = PC_UPPER_AT + 18 };
	static uint8_t const upper[] = {
		0x3c, 0x80, 0x72, 0x0d, 0x3c, 0xa6, 0x73, 0x09,                      // cmp al,80h; jb over; cmp al,a6h; jae over
		0x53, 0xbb, LETTERS & 0xff, LETTERS >> 8, 0x2c, 0x80, 0x2e, 0xd7, 0x5b, 0xcb,   // push bx; mov bx,LETTERS; sub al,80h; xlat cs:[bx]; pop bx; over: retf
		0x80, 0x9a, 0x45, 0x41, 0x8e, 0x41, 0x8f, 0x80, 0x45, 0x45, 0x45, 0x49, 0x49, 0x49, 0x8e, 0x8f,
		0x90, 0x92, 0x92, 0x4f, 0x99, 0x4f, 0x55, 0x55, 0x59, 0x99, 0x9a, 0x9b, 0x9c, 0x9d, 0x9e, 0x9f, 0x41, 0x49, 0x4f, 0x55, 0xa5, 0xa5,
	};
	memcpy(rom + PC_UPPER_AT, upper, sizeof(upper));
	// Programs read the first half of the font where IBM's ROM has it
	memcpy(rom + FONT_AT, pcFont, 128 * 8);
	memcpy(rom + FONT_HIGH, pcFont + 128, 128 * 8);
	static uint8_t const power[] = {
		0xea, PC_SERVICES & 0xff, PC_SERVICES >> 8, 0x00, 0xf0,              // jmp f000:PC_BOOT's
		'0', '1', '/', '0', '1', '/', '9', '2', 0xff,   // (some games keep to the PC they were put on, by this date)
		0xfe, 0xff,                                                          // the model: a PC XT
	};
	memcpy(rom + POWER_AT, power, sizeof(power));
	// Expanded memory's interrupt has a segment of its own, where programs look for its driver's name
	static uint8_t const expanded[] = {
		0xea, (PC_SERVICES + PC_EMS * PC_SERVICE_SIZE) & 0xff, (PC_SERVICES + PC_EMS * PC_SERVICE_SIZE) >> 8, 0x00, 0xf0,
		0, 0, 0, 0, 0, 'E', 'M', 'M', 'X', 'X', 'X', 'X', '0',
	};
	memcpy(rom + EMS_AT, expanded, sizeof(expanded));
	pcCdRom(rom);
	pcFloppyRom(rom);
}

void pcModelRom(struct Pc* pc) {
	bool const tandy = pcHasTandy(pc);
	// (From the 80286 on the model is a PC AT. What its BIOS says of it, where IBM's has that: AT, of November 1985, with a second interrupt
	// controller and a clock chip)
	static uint8_t const at[] = { 8, 0, 0xfc, 1, 0, 0x60, 0, 0, 0, 0 };
	bool const isAt = pc->m.processor != PC_8088 && !tandy;
	pc->rom[0xfffe] = tandy ? 0xff : isAt ? at[2] : 0xfe;
	for (unsigned n = 0; n < sizeof(at); n++) {
		pc->rom[MODEL_AT + n] = isAt ? at[n] : 0xff;
	}
	pc->rom[0xc000] = tandy ? 0x21 : 0xff;
	memcpy(pc->rom + 0xc010, tandy ? "Tandy" : "\xff\xff\xff\xff\xff", 5);
}

void pcServiceAgain(struct Pc* pc, int service) {
	push16(pc, get16(pc, SEG(X86_SS), SP + 4u) | X86_IF);
	push16(pc, PC_ROM >> 4);
	push16(pc, (uint16_t) (PC_SERVICES + service * PC_SERVICE_SIZE + PC_SERVICE_WAIT));
}

void pcWaitOver(struct Pc* pc) {
	uint16_t const at = bda16(pc, 0x98), segment = bda16(pc, 0x9a);
	put8(pc, 0, PC_WAITING, 0);
	pc->m.gate.clockB &= (uint8_t) ~0x40;
	put8(pc, segment, at, get8(pc, segment, at) | 0x80);
}

// The next thing the program's return goes through is another turn of the wait
static void delayMore(struct Pc* pc) {
	push16(pc, get16(pc, SEG(X86_SS), SP + 4u));
	push16(pc, PC_ROM >> 4);
	push16(pc, PC_SERVICES + PC_DELAY * PC_SERVICE_SIZE);
}

// --- The start

static void vector(struct Pc* pc, unsigned n, int routine) {
	put16(pc, 0, n * 4, (uint16_t) (PC_SERVICES + routine * PC_SERVICE_SIZE));
	put16(pc, 0, n * 4 + 2, PC_ROM >> 4);
}

// After a reset of the processor alone a program may have asked to go on where 40h:67h says
static bool resume(struct Pc* pc) {
	struct PcGate* const g = &pc->m.gate;
	uint8_t const why = g->reset ? g->shutdown : 0;
	g->reset = g->shutdown = 0;
	if (why != 0x05 && why != 0x0a) {
		return false;
	}
	if (why == 0x05) {
		pcBoardOut(pc, 0x20, 0x20);
	}
	uint16_t const ip = bda16(pc, 0x67);
	setSegment(pc, X86_CS, bda16(pc, 0x69));
	pc->m.cpu.ip = ip;
	return true;
}

// What INT 11h says is there. Some games remember the word from when they were set up and won't start on a PC that has another, and
// most of those that are about were set up where it has two serial and three printer ports, a game port with the sound card, and
// floppy drives only while there are disks. (The ports themselves aren't here, and the BIOS's data has no addresses for them)
enum { TWO_DRIVES = 0x41 };
static uint16_t equipment(const struct Pc* pc) {
	if (pc->m.processor == PC_8088) {
		return 0x6d;                 // two drives, all of the board's memory, an 80-column colour display
	}
	return (uint16_t) (0xc424 | (pc->m.processor >= PC_80486 ? 2 : 0) | (pc->m.sound.card >= PC_SOUND_SB2 ? 0x1000 : 0));
}
static uint16_t drivesNow(const struct Pc* pc) {
	return pc->m.floppies.boots || pcFloppySize(pc, 0) || pcFloppySize(pc, 1) ? TWO_DRIVES : 0;
}

static void boot(struct Pc* pc) {
	static uint8_t const chips[][2] = {
		{ 0xa0, 0x00 }, { 0x63, 0x99 }, { 0x61, 0xc8 }, { 0x61, 0x48 },      // no NMI; the 8255, and the keyboard cleared
		{ 0x43, 0x36 }, { 0x40, 0x00 }, { 0x40, 0x00 },                      // 18.2 ticks a second
		{ 0x43, 0x54 }, { 0x41, 0x12 }, { 0x43, 0xb6 }, { 0x42, 0x33 }, { 0x42, 0x05 },
		{ 0x0d, 0x00 }, { 0x01, 0xff }, { 0x01, 0xff }, { 0x0b, 0x58 }, { 0x0b, 0x41 }, { 0x0b, 0x42 }, { 0x0b, 0x43 },
		{ 0x08, 0x00 }, { 0x0a, 0x00 },                                      // the memory's refresh
		{ 0x20, 0x13 }, { 0x21, 0x08 }, { 0x21, 0x09 }, { 0x21, 0xac },
	};
	static uint8_t const vectors[][2] = {
		{ 0x00, PC_DIVIDE }, { 0x08, PC_TIMER }, { 0x09, PC_KEYBOARD }, { 0x10, PC_VIDEO }, { 0x11, PC_EQUIPMENT }, { 0x12, PC_MEMORY },
		{ 0x13, PC_DISKS }, { 0x14, PC_SERIAL }, { 0x15, PC_CASSETTE }, { 0x16, PC_KEYS }, { 0x17, PC_PRINTER }, { 0x18, PC_BOOT },
		{ 0x19, PC_BOOT }, { 0x1a, PC_TIME }, { 0x20, PC_DOS_END }, { 0x21, PC_DOS }, { 0x22, PC_SHELL }, { 0x23, PC_DOS_BREAK },
		{ 0x24, PC_CRITICAL }, { 0x25, PC_ABSOLUTE }, { 0x26, PC_ABSOLUTE_WRITE }, { 0x27, PC_DOS_STAY }, { 0x29, PC_FAST_OUT }, { 0x2e, PC_COMMAND }, { 6, PC_INVALID }, { 0x70, PC_CLOCK_TICK }, { 0x2f, PC_MULTIPLEX },
		{ 0x0c, PC_MOUSE_IRQ }, { 0x33, PC_MOUSE }, { 0x75, PC_MATHS },
	};
	if (resume(pc)) {
		return;
	}
	pcXmsStart(pc);
	for (unsigned n = 0; n < 0x700; n++) {
		pcWrite8(pc, n, 0);
	}
	for (unsigned n = 0; n < sizeof(chips) / sizeof(*chips); n++) {
		pcBoardOut(pc, chips[n][0], chips[n][1]);
	}
	if (pc->m.processor != PC_8088) {        // the second controller's line is open, and the clock chip's on it isn't
		pc->m.slave = (struct PcSlave) { 0 };
		pc->m.gate.clockA = pc->m.gate.clockB = pc->m.gate.clockC = 0;
		pcBoardOut(pc, 0x21, 0xa8);
	}
	for (unsigned n = 0; n < 0x78; n++) {
		if (n < 0x60 || n >= 0x68) {
			vector(pc, n, n >= 0x0a && n < 0x10 ? PC_NO_IRQ : PC_NOTHING);
		}
	}
	for (unsigned n = 0; n < sizeof(vectors) / sizeof(*vectors); n++) {
		vector(pc, vectors[n][0], vectors[n][1]);
	}
	if (pcHasEms(pc)) {
		put16(pc, 0, 0x67 * 4, 0);
		put16(pc, 0, 0x67 * 4 + 2, (PC_ROM + EMS_AT) >> 4);
	}
	put16(pc, 0, 0x1e * 4, PC_FLOPPY_TABLE);
	put16(pc, 0, 0x1e * 4 + 2, PC_ROM >> 4);
	put16(pc, 0, 0x1f * 4, FONT_HIGH);
	put16(pc, 0, 0x1f * 4 + 2, PC_ROM >> 4);
	setBda16(pc, 0x10, equipment(pc) | drivesNow(pc));
	if (pcHasHerc(pc)) {
		setBda16(pc, 0x10, bda16(pc, 0x10) | 0x30);   // a monochrome one
	}
	setBda16(pc, 0x13, (pcHasTandy(pc) ? PC_TANDY_LOW_RAM : PC_LOW_RAM) >> 10);
	setBda16(pc, 0x1a, 0x1e);
	setBda16(pc, 0x1c, 0x1e);
	setBda16(pc, 0x80, 0x1e);
	setBda16(pc, 0x82, 0x3e);
	setBda8(pc, 0x96, 0x10);         // a keyboard with F11 and F12
	if (pcHasVga(pc)) {
		setBda8(pc, 0x89, 0x11);     // 400 lines for text
		setBda8(pc, 0x8a, 0x0b);
	}
	pcSetMode(pc, pcHasHerc(pc) ? 7 : 3);
	pcMouseStart(pc);
	pcDiskLoaded(pc);                // (the frontend may have put the player's changes there)
	pcHardStart(pc);
	if (pc->m.floppies.boots && pcFloppyBoot(pc)) {
		// (What is DOS's and its drivers' isn't there)
		for (unsigned n = 0x20; n < 0x40; n++) {
			vector(pc, n, PC_NOTHING);
		}
		put16(pc, 0, 0x67 * 4, 0);
		put16(pc, 0, 0x67 * 4 + 2, 0);
		return;
	}
	pcDosStart(pc);
}

// --- The keyboard: codes to characters

enum { PAUSED = 8 };                 // (of the second byte of them)
enum { SHIFT_RIGHT = 1, SHIFT_LEFT = 2, CONTROL = 4, ALT = 8, SCROLL_LOCK = 16, NUM_LOCK = 32, CAPS_LOCK = 64, INSERT = 128 };

static uint8_t const plainKeys[0x3a] = {
	0, 27, '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', '-', '=', 8, 9,
	'q', 'w', 'e', 'r', 't', 'y', 'u', 'i', 'o', 'p', '[', ']', 13, 0, 'a', 's',
	'd', 'f', 'g', 'h', 'j', 'k', 'l', ';', '\'', '`', 0, '\\', 'z', 'x', 'c', 'v',
	'b', 'n', 'm', ',', '.', '/', 0, '*', 0, ' ',
};
static uint8_t const shiftedKeys[0x3a] = {
	0, 27, '!', '@', '#', '$', '%', '^', '&', '*', '(', ')', '_', '+', 8, 0,
	'Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I', 'O', 'P', '{', '}', 13, 0, 'A', 'S',
	'D', 'F', 'G', 'H', 'J', 'K', 'L', ':', '"', '~', 0, '|', 'Z', 'X', 'C', 'V',
	'B', 'N', 'M', '<', '>', '?', 0, 0, 0, ' ',
};

// The buffer's word for a key, its code above its character; 0 none
static uint16_t keyWord(uint8_t code, uint8_t flags) {
	bool const shift = flags & (SHIFT_RIGHT | SHIFT_LEFT);
	if (code < 0x3a) {
		uint8_t const plain = plainKeys[code];
		bool const letter = plain >= 'a' && plain <= 'z';
		if (flags & ALT) {
			if (code >= 2 && code <= 13) {
				return (uint16_t) ((code + 0x76) << 8);
			}
			return letter ? (uint16_t) (code << 8) : plain == ' ' ? 0x3920 : 0;
		}
		if (flags & CONTROL) {
			switch (code) {
			case 0x03: return 0x0300;        // ^@
			case 0x07: return 0x071e;
			case 0x0c: return 0x0c1f;
			case 0x0e: return 0x0e7f;
			case 0x1a: return 0x1a1b;
			case 0x1b: return 0x1b1d;
			case 0x1c: return 0x1c0a;
			case 0x2b: return 0x2b1c;
			case 0x37: return 0x7200;
			case 0x01: case 0x39: return (uint16_t) (code << 8 | plain);
			default: return letter ? (uint16_t) (code << 8 | (plain - 'a' + 1)) : 0;
			}
		}
		if (code == 0x0f && shift) {
			return 0x0f00;
		}
		uint8_t const character = (letter ? shift != !!(flags & CAPS_LOCK) : shift) ? shiftedKeys[code] : plain;
		return character ? (uint16_t) (code << 8 | character) : 0;
	}
	if (code >= 0x3b && code <= 0x44) {
		return (uint16_t) ((code + (flags & ALT ? 0x2d : flags & CONTROL ? 0x23 : shift ? 0x19 : 0)) << 8);
	}
	if (code == 0x57 || code == 0x58) {
		return (uint16_t) ((code + (flags & ALT ? 0x34 : flags & CONTROL ? 0x32 : shift ? 0x30 : 0x2e)) << 8);
	}
	if (code >= 0x47 && code <= 0x53) {
		static uint8_t const digits[] = "789-456+1230.", controls[13] = { 0x77, 0, 0x84, 0, 0x73, 0, 0x74, 0, 0x75, 0, 0x76, 0, 0 };
		uint8_t const digit = digits[code - 0x47];
		if (flags & ALT) {
			return 0;
		}
		if (flags & CONTROL) {
			return (uint16_t) (controls[code - 0x47] << 8);
		}
		if (digit == '-' || digit == '+' || shift != !!(flags & NUM_LOCK)) {
			return (uint16_t) (code << 8 | digit);
		}
		return code == 0x4c ? 0 : (uint16_t) (code << 8);
	}
	return 0;
}

static void keyStore(struct Pc* pc, uint16_t key) {
	uint16_t const tail = bda16(pc, 0x1c);
	uint16_t next = (uint16_t) (tail + 2);
	next = next == bda16(pc, 0x82) ? bda16(pc, 0x80) : next;
	if (next != bda16(pc, 0x1a)) {   // (full, it's lost)
		put16(pc, 0x40, tail, key);
		setBda16(pc, 0x1c, next);
	}
}

bool pcKeyWaiting(const struct Pc* pc, uint16_t* key) {
	uint16_t const head = bda16(pc, 0x1a);
	*key = get16(pc, 0x40, head);
	return head != bda16(pc, 0x1c);
}

void pcKeyTaken(struct Pc* pc) {
	uint16_t const next = (uint16_t) (bda16(pc, 0x1a) + 2);
	setBda16(pc, 0x1a, next == bda16(pc, 0x82) ? bda16(pc, 0x80) : next);
}

// The routine has read the code; it's cleared here. Carry asks for INT 1Bh, and the sign for a wait while the pause is on
static void keyboard(struct Pc* pc) {
	uint8_t const code = AL, key = code & 0x7f, lines = AH;
	bool const down = !(code & 0x80);
	pcBoardOut(pc, 0x61, lines | 0x80);
	pcBoardOut(pc, 0x61, lines & 0x7f);
	pc->m.cpu.flags &= ~(uint32_t) (X86_CF | X86_SF);
	uint8_t flags = bda8(pc, 0x17), held = bda8(pc, 0x18);
	static uint8_t const holds[][2] = { { 0x36, SHIFT_RIGHT }, { 0x2a, SHIFT_LEFT }, { 0x1d, CONTROL }, { 0x38, ALT } };
	static uint8_t const locks[][2] = { { 0x46, SCROLL_LOCK }, { 0x45, NUM_LOCK }, { 0x3a, CAPS_LOCK }, { 0x52, INSERT } };
	for (unsigned n = 0; n < 4; n++) {
		if (key == holds[n][0]) {
			flags = (uint8_t) (down ? flags | holds[n][1] : flags & ~holds[n][1]);
			setBda8(pc, 0x17, flags);
			if (holds[n][1] >= CONTROL) {
				uint8_t const left = holds[n][1] == CONTROL ? 1 : 2;
				setBda8(pc, 0x18, (uint8_t) (down ? held | left : held & ~left));
			}
			// A character typed by its number with Alt held
			if (key == 0x38 && !down && bda8(pc, 0x19)) {
				keyStore(pc, bda8(pc, 0x19));
				setBda8(pc, 0x19, 0);
			}
			return;
		}
	}
	// Any other key ends a pause, and is nothing else
	if (held & PAUSED) {
		if (down && key != 0x45) {
			setBda8(pc, 0x18, held & ~PAUSED);
		}
		return;
	}
	if (key == 0x45 && down && flags & CONTROL) {
		setBda8(pc, 0x18, held | PAUSED);
		pc->m.cpu.flags |= X86_SF;
		return;
	}
	if (key == 0x46 && down && flags & CONTROL) {
		setBda8(pc, 0x71, 0x80);
		setBda16(pc, 0x1a, bda16(pc, 0x80));
		setBda16(pc, 0x1c, bda16(pc, 0x80));
		keyStore(pc, 0);
		pc->m.cpu.flags |= X86_CF;
		return;
	}
	for (unsigned n = 0; n < 4; n++) {
		if (key == locks[n][0] && !(flags & (CONTROL | ALT)) &&
				!(key == 0x52 && !(flags & (SHIFT_LEFT | SHIFT_RIGHT)) != !(flags & NUM_LOCK))) {
			if (down && !(held & locks[n][1])) {
				setBda8(pc, 0x17, flags ^ locks[n][1]);
			}
			setBda8(pc, 0x18, (uint8_t) (down ? held | locks[n][1] : held & ~locks[n][1]));
			if (key != 0x52) {
				return;
			}
		}
	}
	if (!down) {
		return;
	}
	if (flags & ALT && !(flags & CONTROL) && key >= 0x47 && key <= 0x52 && key != 0x4a && key != 0x4e) {
		static uint8_t const digits[12] = { 7, 8, 9, 0, 4, 5, 6, 0, 1, 2, 3, 0 };
		setBda8(pc, 0x19, (uint8_t) (bda8(pc, 0x19) * 10 + digits[key - 0x47]));
		return;
	}
	if (key == 0x53 && (flags & (CONTROL | ALT)) == (CONTROL | ALT)) {
		pcBoardOut(pc, 0x20, 0x20);
		boot(pc);
		push16(pc, 0);               // (the routine still pops AX)
		return;
	}
	uint16_t const word = keyWord(key, flags);
	if (word || (key == 3 && flags & CONTROL)) {
		keyStore(pc, word);
	}
}

static void keys(struct Pc* pc) {
	uint16_t key;
	bool waiting = pcKeyWaiting(pc, &key);
	// (The older calls throw F11 and F12 away)
	while (waiting && AH < 2 && !(key & 0xff) && key >= 0x8500 && key <= 0x8c00) {
		pcKeyTaken(pc);
		waiting = pcKeyWaiting(pc, &key);
	}
	switch (AH) {
	case 0x00: case 0x10:
		if (!waiting) {
			pcServiceAgain(pc, PC_KEYS);
			return;
		}
		pcKeyTaken(pc);
		AX = key;
		break;
	case 0x01: case 0x11:
		setFlag(pc, X86_ZF, !waiting);
		AX = waiting ? key : AX;
		setFlag(pc, X86_IF, true);   // (IBM's throws the caller's flags away here, and has interrupts on)
		break;
	case 0x02: AL = bda8(pc, 0x17); break;
	case 0x05: keyStore(pc, CX); AL = 0; break;
	case 0x12: AX = (uint16_t) ((bda8(pc, 0x18) & 0x73) << 8 | bda8(pc, 0x17)); break;
	default: break;
	}
}

// --- The time

enum { DAY = 0x1800b0 };             // a day's ticks

static void timer(struct Pc* pc) {
	uint32_t ticks = (bda16(pc, 0x6c) | (uint32_t) bda16(pc, 0x6e) << 16) + 1;
	if (ticks >= DAY) {
		ticks = 0;
		setBda8(pc, 0x70, 1);
	}
	setBda16(pc, 0x6c, (uint16_t) ticks);
	setBda16(pc, 0x6e, (uint16_t) (ticks >> 16));
	if (pc->m.speaker.beep && !--pc->m.speaker.beep) {
		pcBoardOut(pc, 0x61, i8255Output(&pc->m.ppi, 1) & ~3);
	}
	if (bda8(pc, 0x40)) {
		setBda8(pc, 0x40, (uint8_t) (bda8(pc, 0x40) - 1));
	}
}

// The clock's registers, in BCD. The PC is always switched on at the same time, the start of 1990, so that all goes the same way again
uint8_t pcClockRead(const struct Pc* pc, uint8_t at) {
	uint32_t const seconds = (uint32_t) (pc->m.clock * 22 / 315000000), of = seconds % 86400;
	unsigned day = seconds / 86400, month = 0, value;
	static uint8_t const days[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
	unsigned const week = (day + 1) % 7 + 1;      // (it was a Monday)
	while (day >= days[month]) {
		day -= days[month];
		month = (month + 1) % 12;
	}
	switch (at) {
	case 0x00: value = of % 60; break;
	case 0x02: value = of / 60 % 60; break;
	case 0x04: value = of / 3600; break;
	case 0x06: value = week; break;
	case 0x07: value = day + 1; break;
	case 0x08: value = month + 1; break;
	case 0x09: value = 90; break;
	case 0x32: value = 19; break;
	case 0x0a: return 0x26;
	case 0x0b: return 0x02;
	case 0x0d: return 0x80;
	// The memory, in KB: below 640 KB, and above 1 MB, in two places
	case 0x15: return PC_LOW_RAM >> 10 & 0xff;
	case 0x16: return PC_LOW_RAM >> 18;
	case 0x17: case 0x30: return (uint8_t) ((pc->ramSize >> 10) - 1024);
	case 0x18: case 0x31: return (uint8_t) (((pc->ramSize >> 10) - 1024) >> 8);
	default: return 0;
	}
	return (uint8_t) (value / 10 << 4 | value % 10);
}

static void timeOfDay(struct Pc* pc) {
	if (AH == 0xb1 && pc->m.voodoo.there) {
		pcPciService(pc);
		return;
	}
	switch (AH) {
	case 0:
		AL = bda8(pc, 0x70);
		CX = bda16(pc, 0x6e);
		DX = bda16(pc, 0x6c);
		setBda8(pc, 0x70, 0);
		break;
	case 1:
		setBda16(pc, 0x6e, CX);
		setBda16(pc, 0x6c, DX);
		setBda8(pc, 0x70, 0);
		break;
	// An AT's clock that runs while it's off, which an XT doesn't have
	case 2: case 4:
		if (pc->m.processor == PC_8088) {
			setFlag(pc, X86_CF, true);
			break;
		}
		CH = pcClockRead(pc, AH == 2 ? 0x04 : 0x32);
		CL = pcClockRead(pc, AH == 2 ? 0x02 : 0x09);
		DH = pcClockRead(pc, AH == 2 ? 0x00 : 0x08);
		DL = AH == 2 ? 0 : pcClockRead(pc, 0x07);
		AH = 0;
		setFlag(pc, X86_CF, false);
		break;
	default: setFlag(pc, X86_CF, pc->m.processor == PC_8088 || AH > 7); break;   // (it can't be set, nor its alarm)
	}
}

uint32_t pcPaged(const struct Pc* pc, uint32_t linear) {
	uint32_t at = pc->m.cpu.cr3 & ~0xfffu, entry = 0;
	for (unsigned shift = 22; shift >= 12; shift -= 10) {
		at |= (linear >> shift & 0x3ff) << 2;
		if (at + 4 > pc->ramSize) {
			return UINT32_MAX;
		}
		memcpy(&entry, pc->ram + at, 4);
		if (!(entry & 1)) {
			return UINT32_MAX;
		}
		at = entry & ~0xfffu;
	}
	return at | (linear & 0xfff);
}

// --- All of them

void pcService(struct Pc* pc, int service) {
	switch (service) {
	case PC_BOOT: boot(pc); break;
	case PC_SHELL: pcShell(pc); break;
	case PC_TIMER: timer(pc); break;
	case PC_KEYBOARD: keyboard(pc); break;
	case PC_VIDEO: pcVideo(pc); break;
	case PC_EQUIPMENT: AX = (uint16_t) (bda16(pc, 0x10) | drivesNow(pc) | pc->m.joystick.there << 12); break;
	case PC_MEMORY: AX = bda16(pc, 0x13); break;
	case PC_DISKS:
		pcFloppyService(pc);
		setFlag(pc, X86_IF, true);   // (as above: some programs only get theirs back this way)
		break;
	case PC_SERIAL: AX = 0x8000; break;          // timed out
	case PC_PRINTER: AH = 0x01; break;
	case PC_CASSETTE:
		if (AH == 0x89 && pc->m.processor != PC_8088 && !(pc->m.cpu.cr0 & 1)) {
			pc->m.gate.a20 = 1;
			break;
		}
		if (AH == 0x84 && DX < 2) {
			// (IBM's range for a joystick of 250 kilohms is 0 to 416, so these are 0 to 166)
			struct PcJoystick const* const j = &pc->m.joystick;
			if (DX == 0) {
				AL = j->there ? (uint8_t) (0xc0 | (~j->buttons & 3) << 4) : 0;
			} else {
				AX = j->there ? (uint16_t) (j->x * 166 / 255) : 0;
				BX = j->there ? (uint16_t) (j->y * 166 / 255) : 0;
				CX = DX = 0;
			}
			setFlag(pc, X86_CF, false);
			break;
		}
		if (pcExtendedMemory(pc)) {
			break;
		}
		// The PC AT's waits, of CX:DX millionths of a second: for a byte whose highest bit is set then, while the program goes on, or not
		if (AH == 0x83 && pc->m.processor != PC_8088 && AL == 1) {
			put8(pc, 0, PC_WAITING, 0);
			pc->m.gate.clockB &= (uint8_t) ~0x40;
			setFlag(pc, X86_CF, false);
			break;
		}
		if ((AH == 0x83 || AH == 0x86) && pc->m.processor != PC_8088 && get8(pc, 0, PC_WAITING) & 1) {
			setFlag(pc, X86_CF, true);
			break;
		}
		if (AH == 0x83 && pc->m.processor != PC_8088) {
			pc->m.delay = pcBoardNow() + ((uint64_t) CX << 16 | DX) * 315 / 22;
			setBda16(pc, 0x98, BX);
			setBda16(pc, 0x9a, SEG(X86_ES));
			setBda16(pc, 0x9c, DX);
			setBda16(pc, 0x9e, CX);
			put8(pc, 0, PC_WAITING, 1);
			// (The AT counts it by the clock chip's interrupt, which programs take for a clock of their own)
			pc->m.slave.open |= 1;
			pcBoardOut(pc, 0x70, 0x0b);
			pcBoardOut(pc, 0x71, (uint8_t) ((pc->m.gate.clockB ^ 2) | 0x40));
			AH = 0;
			setFlag(pc, X86_CF, false);
			break;
		}
		if (AH == 0x86 && pc->m.processor != PC_8088) {
			pc->m.delay = pcBoardNow() + ((uint64_t) CX << 16 | DX) * 315 / 22;
			setFlag(pc, X86_CF, false);
			delayMore(pc);
			break;
		}
		if (AH == 0xc0 && pc->rom[MODEL_AT] == 8) {
			setSegment(pc, X86_ES, PC_ROM >> 4);
			BX = MODEL_AT;
			AH = 0;
			setFlag(pc, X86_CF, false);
			break;
		}
		AH = 0x86;
		setFlag(pc, X86_CF, true);
		break;
	case PC_DELAY:
		if (pcBoardNow() < pc->m.delay) {
			delayMore(pc);
		}
		break;
	case PC_KEYS: keys(pc); break;
	case PC_TIME: timeOfDay(pc); break;
	case PC_CLOCK_TICK:
		pc->m.gate.clockC &= 1;
		pcBoardOut(pc, 0xa0, 0x20);
		pcBoardOut(pc, 0x20, 0x20);
		break;
	case PC_INVALID: {
		// An instruction the processor hasn't got would come again for ever. Before the 80386, LOCK went before any, and some
		// games have it before MOVS and STOS: they go on without it
		uint16_t const ip = get16(pc, SEG(X86_SS), SP);
		if (get8(pc, get16(pc, SEG(X86_SS), SP + 2u), ip) == 0xf0) {
			put16(pc, SEG(X86_SS), SP, (uint16_t) (ip + 1));
		}
		break;
	}
	case PC_MULTIPLEX:
		if (!pcCdMultiplex(pc)) {
			pcMultiplex(pc);
		}
		break;
	case PC_CD_STRATEGY: case PC_CD_INTERRUPT: pcCdDriver(pc, service == PC_CD_STRATEGY); break;
	case PC_EMS: pcEms(pc); break;
	case PC_XMS: pcXms(pc); break;
	case PC_MOUSE: pcMouseService(pc); break;
	case PC_MOUSE_IRQ: pcMouseMoved(pc); break;
	default: pcDosService(pc, service); break;
	}
}
