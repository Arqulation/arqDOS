/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// The VESA BIOS extensions, version 2.0: INT 10h, functions 4F00h to 4F0Ah, for the modes that the S3 Trio64's 2 MB have room for, set by its
// registers. The larger texts aren't there.

#include "service.h"

#include <string.h>

enum { CARD = PC_CARD_ROM >> 4, MODES_AT = 0x2a00, NAME_AT = 0x2a80, WINDOW_AT = 0x2ac0, WAIT_AT = 0x2ad0, TABLE_AT = 0x2b00 };

// At 60 pictures a second or, with up to 400 lines, 70. (153h to 157h, 320x200 with a memory all in one and 320x240, are numbers of our own)
struct PcSvgaMode const pcSvgaModes[PC_SVGA_MODES + 1] = {
	{ 0 },
	{ 0x100, 640, 400, 8, 0, { 0 }, 800, 449, 412 },
	{ 0x101, 640, 480, 8, 0, { 0 }, 800, 525, 490 },
	{ 0x103, 800, 600, 8, 0, { 0x49, 121 }, 1056, 628, 601 },
	{ 0x105, 1024, 768, 8, 0, { 0x44, 107 }, 1344, 806, 771 },
	{ 0x107, 1280, 1024, 8, 0, { 0x26, 119 }, 1688, 1066, 1025 },
	{ 0x10d, 320, 200, 15, 1, { 0 }, 800, 449, 412 },
	{ 0x10e, 320, 200, 16, 1, { 0 }, 800, 449, 412 },
	{ 0x10f, 320, 200, 32, 1, { 0 }, 800, 449, 412 },
	{ 0x110, 640, 480, 15, 0, { 0 }, 800, 525, 490 },
	{ 0x111, 640, 480, 16, 0, { 0 }, 800, 525, 490 },
	{ 0x112, 640, 480, 32, 0, { 0 }, 800, 525, 490 },
	{ 0x113, 800, 600, 15, 0, { 0x49, 121 }, 1056, 628, 601 },
	{ 0x114, 800, 600, 16, 0, { 0x49, 121 }, 1056, 628, 601 },
	{ 0x115, 800, 600, 32, 0, { 0x49, 121 }, 1056, 628, 601 },
	{ 0x116, 1024, 768, 15, 0, { 0x44, 107 }, 1344, 806, 771 },
	{ 0x117, 1024, 768, 16, 0, { 0x44, 107 }, 1344, 806, 771 },
	{ 0x153, 320, 200, 8, 1, { 0 }, 800, 449, 412 },
	{ 0x102, 800, 600, 4, 0, { 0x49, 121 }, 1056, 628, 601 },
	{ 0x104, 1024, 768, 4, 0, { 0x44, 107 }, 1344, 806, 771 },
	{ 0x106, 1280, 1024, 4, 0, { 0x26, 119 }, 1688, 1066, 1025 },
	// (Save states have a mode's place here: new ones come last)
	{ 0x154, 320, 240, 8, 1, { 0 }, 800, 525, 490 },
	{ 0x155, 320, 240, 15, 1, { 0 }, 800, 525, 490 },
	{ 0x156, 320, 240, 16, 1, { 0 }, 800, 525, 490 },
	{ 0x157, 320, 240, 32, 1, { 0 }, 800, 525, 490 },
};

// (tools/vesa.asm)
static uint8_t const table[] = {
	0x08, 0x00, 0x17, 0x00, 0x39, 0x00, 0x80, 0x00, 0x50, 0x52, 0x88, 0xd4, 0xb0, 0x6a, 0x66, 0xba, 0xd4, 0x03, 0x66, 0xef, 0x5a, 0x58, 0xc3, 0x50,
	0x51, 0x52, 0x88, 0xd4, 0xb0, 0x69, 0x66, 0xba, 0xd4, 0x03, 0x66, 0xef, 0xb0, 0x0c, 0x88, 0xec, 0x66, 0xef, 0xb0, 0x0d, 0x88, 0xcc, 0x66, 0xef,
	0xe8, 0x33, 0x00, 0x00, 0x00, 0x5a, 0x59, 0x58, 0xc3, 0x50, 0x51, 0x52, 0x57, 0xe8, 0x26, 0x00, 0x00, 0x00, 0x0f, 0xb7, 0xc9, 0xe3, 0x1c, 0x88,
	0xd0, 0x66, 0xba, 0xc8, 0x03, 0xee, 0x42, 0x26, 0x8a, 0x47, 0x02, 0xee, 0x26, 0x8a, 0x47, 0x01, 0xee, 0x26, 0x8a, 0x07, 0xee, 0x83, 0xc7, 0x04,
	0x49, 0x75, 0xec, 0x5f, 0x5a, 0x59, 0x58, 0xc3, 0xf6, 0xc3, 0x80, 0x74, 0x12, 0x50, 0x52, 0x66, 0xba, 0xda, 0x03, 0xec, 0xa8, 0x08, 0x75, 0xfb,
	0xec, 0xa8, 0x08, 0x74, 0xfb, 0x5a, 0x58, 0xc3, 0xc8, 0x03, 0xc9, 0x03, 0xd4, 0x03, 0xd5, 0x03, 0xda, 0x03, 0xff, 0xff, 0xff, 0xff,
};

void pcVesaRom(uint8_t* rom) {
	static uint8_t const window[] = { 0xb8, 0x05, 0x4f, 0xcd, 0x10, 0xcb };  // mov ax,4f05h; int 10h; retf
	static uint8_t const wait[] = {
		// (A sync's start: push ax, dx; mov dx,3dah; until bit 3 is clear, then until it is set; pop dx, ax; iret)
		0x50, 0x52, 0xba, 0xda, 0x03, 0xec, 0xa8, 0x08, 0x75, 0xfb, 0xec, 0xa8, 0x08, 0x74, 0xfb, 0x5a, 0x58, 0xcf,
	};
	unsigned at = MODES_AT;
	for (unsigned n = 1; n <= PC_SVGA_MODES; n++) {
		uint16_t const number = pcSvgaModes[n].number;
		rom[at++] = (uint8_t) number;
		rom[at++] = (uint8_t) (number >> 8);
	}
	rom[at++] = 0xff;
	rom[at] = 0xff;
	memcpy(rom + NAME_AT, "arqDOS, S3 Trio64", 18);
	memcpy(rom + WINDOW_AT, window, sizeof(window));
	memcpy(rom + WAIT_AT, wait, sizeof(wait));
	memcpy(rom + TABLE_AT, table, sizeof(table));
}

static void fill(struct Pc* pc, const uint8_t* from, unsigned size) {
	for (unsigned n = 0; n < size; n++) {
		put8(pc, SEG(X86_ES), DI + n, from[n]);
	}
}
static void in16(uint8_t* at, unsigned data) {
	at[0] = (uint8_t) data;
	at[1] = (uint8_t) (data >> 8);
}
static void far(uint8_t* at, unsigned offset) {
	in16(at, offset);
	in16(at + 2, CARD);
}

static unsigned find(unsigned number) {
	for (unsigned n = 1; n <= PC_SVGA_MODES; n++) {
		if (pcSvgaModes[n].number == number) {
			return n;
		}
	}
	return 0;
}
static bool isPlanes(const struct PcSvgaMode* mode) { return mode->bits == 4; }
// The bytes of some dots, in each of the planes if there are any
static unsigned bytes(const struct PcSvgaMode* mode, unsigned dots) { return isPlanes(mode) ? dots / 8 : dots * ((mode->bits + 7u) / 8); }

// The card's registers. (The BIOS leaves its locks open)
static void crtc(struct Pc* pc, uint8_t reg, unsigned data) {
	pcBoardOut(pc, 0x3d4, reg);
	pcBoardOut(pc, 0x3d5, (uint8_t) data);
}
static uint8_t get(const struct Pc* pc, unsigned reg) { return pc->m.ega.s3.crtc[reg - S3_VGA]; }
static void sequencer(struct Pc* pc, uint8_t reg, unsigned data) {
	pcBoardOut(pc, 0x3c4, reg);
	pcBoardOut(pc, 0x3c5, (uint8_t) data);
}
enum { MODE = 0x6c };                // (one of those that are the BIOS's own)
unsigned pcSvgaMode(const struct Pc* pc) {
	unsigned const n = pcHasSvga(pc) ? get(pc, MODE) : 0;
	return n <= PC_SVGA_MODES ? n : 0;
}

void pcVesaLeave(struct Pc* pc) {
	pcEgaColorBits(pc, false);
	if (!pcHasSvga(pc)) {
		return;
	}
	pcBoardOut(pc, 0x3c2, pc->m.ega.misc | 1);   // (the CRTC is at 3D4h)
	crtc(pc, 0x38, 0x48);
	crtc(pc, 0x39, 0xa5);
	crtc(pc, 0x40, 0x31);
	pcBoardOut(pc, 0x4ae8, 0);
	pcBoardOut(pc, 0x4ae9, 0);
	static uint8_t const none[] = { 0x31, 0x32, 0x33, 0x34, 0x35, 0x3a, 0x43, 0x45, 0x50, 0x51, 0x53, 0x55, 0x58, 0x5a, 0x5d, 0x5e, 0x67, 0x69, 0x6a, MODE };
	for (unsigned n = 0; n < sizeof(none); n++) {
		crtc(pc, none[n], 0);
	}
	crtc(pc, 0x59, PC_LINEAR >> 24);
	sequencer(pc, 8, 6);
	sequencer(pc, 0x15, 2);
	sequencer(pc, 0x18, 0);
}

static void setPitch(struct Pc* pc, const struct PcSvgaMode* mode, unsigned pitch) {
	unsigned const offset = isPlanes(mode) ? pitch / 2 : pitch / 8;
	crtc(pc, 19, offset);
	crtc(pc, 0x51, offset >> 4 & 0x30);
}
static unsigned pitchOf(const struct Pc* pc, const struct PcSvgaMode* mode) {
	unsigned const offset = pc->m.ega.crtc[19] | (get(pc, 0x51) & 0x30u) << 4;
	return isPlanes(mode) ? offset * 2 : offset * 8;
}

static void enter(struct Pc* pc, unsigned n, bool linear) {
	struct PcSvgaMode const* const mode = &pcSvgaModes[n];
	bool const planes = isPlanes(mode), high = mode->bits == 15 || mode->bits == 16, doubled = mode->number == 0x107;
	unsigned const own = high ? 4 : 8, each = own << mode->twice, shown = mode->width / own, all = mode->across / each;
	unsigned const total = mode->down - 2, last = (mode->height << mode->twice) - 1u, sync = mode->sync, most = 0x7ff;
	crtc(pc, 17, 0);                 // (which protects some)
	uint8_t const timing[25] = {
		(uint8_t) (all - 5), (uint8_t) (shown - 1), (uint8_t) shown, (uint8_t) (0x80 | ((all - 1) & 31)), (uint8_t) (shown + (all - shown) / 4),
		(uint8_t) (((all - 1) >> 5 & 1) << 7 | ((shown + (all - shown) / 2) & 31)), (uint8_t) total,
		(uint8_t) ((total >> 8 & 1) | (last >> 8 & 1) << 1 | (sync >> 8 & 1) << 2 | (last >> 8 & 1) << 3 | 0x10 | (total >> 9 & 1) << 5 | (last >> 9 & 1) << 6 | (sync >> 9 & 1) << 7),
		0, (uint8_t) (0x40 | (last >> 9 & 1) << 5 | mode->twice), 0, 0, 0, 0, 0, 0, (uint8_t) sync, (uint8_t) (0xa0 | ((sync + 3) & 15)), (uint8_t) last, 0,
		(uint8_t) (planes ? 0 : 0x40), (uint8_t) last, (uint8_t) total, (uint8_t) (planes ? 0xe3 : 0xa3), most & 0xff,
	};
	for (uint8_t reg = 0; reg < 25; reg++) {
		if (reg != 17) {
			crtc(pc, reg, timing[reg]);
		}
	}
	crtc(pc, 17, timing[17]);
	crtc(pc, 0x5d, ((all - 5) >> 8 & 1) | ((shown - 1) >> 8 & 1) << 1 | (shown >> 8 & 1) << 2 | ((shown + (all - shown) / 4) >> 8 & 1) << 4);
	crtc(pc, 0x5e, (total >> 10 & 1) | (last >> 10 & 1) << 1 | (last >> 10 & 1) << 2 | (sync >> 10 & 1) << 4 | 0x40);
	sequencer(pc, 1, 1 | mode->twice << 3);
	pcBoardOut(pc, 0x3c2, (uint8_t) ((mode->height == 480 ? 0xe3 : mode->height < 480 ? 0x63 : 0x23) | (mode->clock[0] ? 12 : 0)));
	if (mode->clock[0]) {
		sequencer(pc, 0x12, mode->clock[0]);
		sequencer(pc, 0x13, mode->clock[1]);
		sequencer(pc, 0x15, 0x22);
	}
	sequencer(pc, 0x15, doubled ? 0x12 : 2);
	sequencer(pc, 0x18, doubled ? 0x80 : 0);
	crtc(pc, 0x67, mode->bits == 15 ? 0x30 : mode->bits == 16 ? 0x50 : mode->bits == 32 ? 0xd0 : doubled ? 0x10 : 0);
	crtc(pc, 0x3a, planes ? 0x05 : 0x15);
	crtc(pc, 0x31, planes ? 1 : 9);
	unsigned const engine = mode->width == 640 ? 0x40 : mode->width == 800 ? 0x80 : mode->width == 1280 ? 0xc0 : 0;
	crtc(pc, 0x50, engine | (high ? 0x10 : mode->bits == 32 ? 0x30 : 0));
	setPitch(pc, mode, bytes(mode, mode->width));
	pcBoardOut(pc, 0x4ae8, planes ? 0 : 1);
	pcBoardOut(pc, 0x4ae9, 0);
	crtc(pc, 0x58, linear && !planes ? 0x12 : 0x02);
	crtc(pc, MODE, n);
}

static void describeCard(struct Pc* pc) {
	uint8_t out[512] = "VESA";
	bool const later = get8(pc, SEG(X86_ES), DI) == 'V' && get8(pc, SEG(X86_ES), DI + 1u) == 'B' && get8(pc, SEG(X86_ES), DI + 2u) == 'E' && get8(pc, SEG(X86_ES), DI + 3u) == '2';
	in16(out + 4, 0x0200);
	far(out + 6, NAME_AT);
	out[10] = 1;                     // (its colours can have 8 bits)
	far(out + 14, MODES_AT);
	in16(out + 18, PC_VRAM_SIZE >> 16);
	far(out + 22, NAME_AT);
	far(out + 26, NAME_AT);
	far(out + 30, NAME_AT);
	fill(pc, out, later ? 512 : 256);
}

static bool describeMode(struct Pc* pc) {
	unsigned const n = find(CX & 0x1ff);
	if (!n) {
		return false;
	}
	struct PcSvgaMode const* const mode = &pcSvgaModes[n];
	bool const planes = isPlanes(mode);
	unsigned const pitch = bytes(mode, mode->width), images = (planes ? PC_VRAM_SIZE / 4 : PC_VRAM_SIZE) / (pitch * mode->height);
	// (With planes a step of the window is a quarter as many addresses)
	uint8_t out[256] = { planes ? 0x1b : 0x9b, 0, 7, 0, planes ? 16 : 64, 0, 64, 0, 0x00, 0xa0 };
	far(out + 12, WINDOW_AT);
	in16(out + 16, pitch);
	in16(out + 18, mode->width);
	in16(out + 20, mode->height);
	out[22] = 8;
	out[23] = mode->height < 400 ? 8 : 16;
	out[24] = planes ? 4 : 1;
	out[25] = mode->bits == 15 ? 16 : mode->bits;
	out[26] = 1;
	out[27] = planes ? 3 : mode->bits == 8 ? 4 : 6;
	out[29] = (uint8_t) (images - 1);
	out[30] = 1;
	static uint8_t const fields[3][8] = { { 5, 10, 5, 5, 5, 0, 1, 15 }, { 5, 11, 6, 5, 5, 0, 0, 0 }, { 8, 16, 8, 8, 8, 0, 8, 24 } };
	if (mode->bits > 8) {
		memcpy(out + 31, fields[mode->bits == 15 ? 0 : mode->bits == 16 ? 1 : 2], 8);
	}
	in16(out + 42, planes ? 0 : PC_LINEAR >> 16);
	fill(pc, out, sizeof(out));
	return true;
}

static bool setMode(struct Pc* pc) {
	unsigned const number = BX & 0x1ff;
	uint8_t const keep = BX >> 8 & 0x80;
	if (number < 0x100) {
		pcSetMode(pc, (uint8_t) (number | keep));
		pcMouseMode(pc);
		return true;
	}
	unsigned const n = find(number);
	if (!n) {
		return false;
	}
	pcSetMode(pc, isPlanes(&pcSvgaModes[n]) ? 18 : 19);   // (its colours to begin with)
	enter(pc, n, BX & 0x4000);
	if (!keep) {
		memset(pc->ram + pcVram(pc), 0, PC_VRAM_SIZE);
		memset(pc->touched + (pcVram(pc) >> PC_PAGE), 0xff, PC_VRAM_SIZE >> PC_PAGE);
	}
	setBda8(pc, 0x49, 0x7f);          // (none of the BIOS's own)
	pcMouseMode(pc);
	return true;
}

static bool pitch(struct Pc* pc) {
	struct PcSvgaMode const* const mode = &pcSvgaModes[pcSvgaMode(pc)];
	unsigned const most = 1023 * (isPlanes(mode) ? 2 : 8), eight = bytes(mode, 8);
	if (BL == 3) {
		BX = (uint16_t) most;
		CX = (uint16_t) (most * 8 / eight);
		return true;
	}
	if (BL > 2) {
		return false;
	}
	if (BL != 1) {
		unsigned const step = isPlanes(mode) ? 2 : 8, least = bytes(mode, mode->width), wanted = ((BL ? CX : bytes(mode, isPlanes(mode) ? CX + 7u : CX)) + step - 1) & ~(step - 1);
		if (wanted > most) {
			return false;
		}
		setPitch(pc, mode, wanted > least ? wanted : least);
	}
	unsigned const is = pitchOf(pc, mode);
	BX = (uint16_t) is;
	CX = (uint16_t) (is * 8 / eight);
	DX = (uint16_t) ((isPlanes(mode) ? PC_VRAM_SIZE / 4 : PC_VRAM_SIZE) / is);
	return true;
}

// What is asked for with a wait is done at once, and the program goes on when the next sync has begun
static void wait(struct Pc* pc) {
	push16(pc, get16(pc, SEG(X86_SS), SP + 4u));
	push16(pc, CARD);
	push16(pc, WAIT_AT);
}

static bool start(struct Pc* pc) {
	struct PcEga* const e = &pc->m.ega;
	struct PcSvgaMode const* const mode = &pcSvgaModes[pcSvgaMode(pc)];
	unsigned const step = isPlanes(mode) ? 1 : 4, line = pitchOf(pc, mode);   // the bytes of an address
	if (BL == 1) {
		uint32_t const at = ((get(pc, 0x69) & 15u) << 16 | (uint32_t) e->crtc[12] << 8 | e->crtc[13]) * step;
		BH = 0;
		CX = (uint16_t) (at % line * 8 / bytes(mode, 8));
		DX = (uint16_t) (at / line);
		return true;
	}
	uint32_t const at = ((uint32_t) DX * line + bytes(mode, CX)) / step;
	if ((BL & 0x7f) || at >= PC_VRAM_SIZE / 4) {
		return false;
	}
	crtc(pc, 0x69, at >> 16);
	crtc(pc, 12, at >> 8);
	crtc(pc, 13, at);
	return true;
}

static bool colors(struct Pc* pc) {
	if ((BL & 0x7f) > 1 || CX > 256 || DX > 255) {
		return false;
	}
	for (unsigned n = 0; n < CX; n++) {
		unsigned const at = DI + n * 4u;
		uint8_t const color = (uint8_t) (DX + n);
		if (BL == 1) {
			for (unsigned part = 0; part < 3; part++) {
				put8(pc, SEG(X86_ES), at + 2 - part, pc->m.ega.dac[color][part]);
			}
			put8(pc, SEG(X86_ES), at + 3, 0);
			continue;
		}
		pcBoardOut(pc, 0x3c8, color);
		for (unsigned part = 0; part < 3; part++) {
			pcBoardOut(pc, 0x3c9, get8(pc, SEG(X86_ES), at + 2 - part));
		}
	}
	return true;
}

// The card's state in a program's memory at ES:BX: with bits of CX its registers, the BIOS's data and the colours, each in 64 bytes' steps.
// (The S3's registers go with the VGA's)
enum { REGISTERS = 192, DATA = 64, COLORS = 832 };
unsigned pcVideoStateSize(unsigned parts) {
	return (parts & 9 ? REGISTERS : 0) + (parts & 2 ? DATA : 0) + (parts & 4 ? COLORS : 0);
}
void pcVideoState(struct Pc* pc, unsigned parts, bool back) {
	static struct { uint8_t from, count; } const places[] = { { 0x49, 30 }, { 0x84, 7 }, { 0xa8, 4 }, { 0x10, 2 } };
	uint8_t regs[PC_EGA_KEPT];
	unsigned at = BX;
	if (parts & 9) {
		pcEgaKeep(pc, regs);
		for (unsigned n = 0; n < sizeof(regs); n++) {
			if (back) {
				regs[n] = get8(pc, SEG(X86_ES), at + n);
			} else {
				put8(pc, SEG(X86_ES), at + n, regs[n]);
			}
		}
		if (back) {
			pcEgaBack(pc, regs);
		}
		at += REGISTERS;
	}
	if (parts & 2) {
		unsigned past = at;
		for (unsigned n = 0; n < sizeof(places) / sizeof(*places); n++) {
			for (unsigned byte = 0; byte < places[n].count; byte++, past++) {
				if (back) {
					setBda8(pc, places[n].from + byte, get8(pc, SEG(X86_ES), past));
				} else {
					put8(pc, SEG(X86_ES), past, bda8(pc, places[n].from + byte));
				}
			}
		}
		at += DATA;
	}
	if (parts & 4) {
		if (back) {
			pcBoardOut(pc, 0x3c8, 0);
		}
		for (unsigned n = 0; n < 768; n++) {
			if (back) {
				pcBoardOut(pc, 0x3c9, get8(pc, SEG(X86_ES), at + n));
			} else {
				put8(pc, SEG(X86_ES), at + n, pc->m.ega.dac[n / 3][n % 3]);
			}
		}
	}
}

void pcVesa(struct Pc* pc) {
	unsigned const is = pcSvgaMode(pc);
	if (!pcHasSvga(pc) || AL > 10) {
		if (pcHasSvga(pc)) {
			AX = 0x014f;
		}
		return;
	}
	bool done = true, waits = false;
	switch (AL) {
	case 0: describeCard(pc); break;
	case 1: done = describeMode(pc); break;
	case 2: done = setMode(pc); break;
	case 3: BX = is ? (uint16_t) (pcSvgaModes[is].number | (get(pc, 0x58) & 0x10 ? 0x4000 : 0)) : bda8(pc, 0x49); break;
	case 4:
		done = DL < 3;
		if (!DL) {
			BX = (uint16_t) (pcVideoStateSize(CX) / 64);
		} else if (done) {
			pcVideoState(pc, CX, DL == 2);
		}
		break;
	case 5:
		done = is && !BL && BH < 2;
		if (done && BH) {
			DX = get(pc, 0x6a) & 0x3f;
		} else if (done) {
			done = DL < PC_VRAM_SIZE >> 16;    // (programs leave anything in DH)
			if (done) {
				crtc(pc, 0x6a, DL);
			}
		}
		break;
	case 6: done = is && pitch(pc); break;
	case 7:
		waits = BL == 0x80;
		done = is && start(pc);
		break;
	case 8:
		if (BL == 0) {
			pcEgaColorBits(pc, BH >= 8);
		}
		done = BL < 2;
		BH = pc->m.ega.fine ? 8 : 6;
		break;
	case 9:
		waits = BL == 0x80;
		done = colors(pc);
		break;
	default:
		done = !BL;
		if (done) {
			setSegment(pc, X86_ES, CARD);
			DI = TABLE_AT;
			CX = sizeof(table);
		}
		break;
	}
	AX = done ? 0x004f : 0x014f;
	if (done && waits) {
		wait(pc);
	}
}
