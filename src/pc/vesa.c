/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// The VESA BIOS extensions, version 2.0: INT 10h, functions 4F00h to 4F0Ah, for the modes of 256 colours and more that 2 MB have room for.
// The 16-colour modes and the larger texts aren't there.

#include "service.h"

#include <string.h>

enum { CARD = PC_CARD_ROM >> 4, MODES_AT = 0x2a00, NAME_AT = 0x2a80, WINDOW_AT = 0x2ac0, WAIT_AT = 0x2ad0, TABLE_AT = 0x2b00 };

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
	memcpy(rom + NAME_AT, "arqDOS", 7);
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
static unsigned bytes(const struct PcSvgaMode* mode) { return (mode->bits + 7u) / 8; }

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
	unsigned const pitch = mode->width * bytes(mode), images = PC_VRAM_SIZE / (pitch * mode->height);
	uint8_t out[256] = { 0x9b, 0, 7, 0, 64, 0, 64, 0, 0x00, 0xa0 };
	far(out + 12, WINDOW_AT);
	in16(out + 16, pitch);
	in16(out + 18, mode->width);
	in16(out + 20, mode->height);
	out[22] = 8;
	out[23] = mode->height < 400 ? 8 : 16;
	out[24] = 1;
	out[25] = mode->bits == 15 ? 16 : mode->bits;
	out[26] = 1;
	out[27] = mode->bits == 8 ? 4 : 6;
	out[29] = (uint8_t) (images - 1);
	out[30] = 1;
	static uint8_t const fields[3][8] = { { 5, 10, 5, 5, 5, 0, 1, 15 }, { 5, 11, 6, 5, 5, 0, 0, 0 }, { 8, 16, 8, 8, 8, 0, 8, 24 } };
	if (mode->bits > 8) {
		memcpy(out + 31, fields[mode->bits == 15 ? 0 : mode->bits == 16 ? 1 : 2], 8);
	}
	in16(out + 42, PC_LINEAR >> 16);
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
	pcSetMode(pc, 19);                // (its colours to begin with)
	pcEgaSvga(pc, n, BX & 0x4000);
	if (!keep) {
		memset(pc->ram + pcVram(pc), 0, PC_VRAM_SIZE);
		memset(pc->touched + (pcVram(pc) >> PC_PAGE), 0xff, PC_VRAM_SIZE >> PC_PAGE);
	}
	setBda8(pc, 0x49, 0x7f);          // (none of the BIOS's own)
	pcMouseMode(pc);
	return true;
}

static bool pitch(struct Pc* pc) {
	struct PcEga* const e = &pc->m.ega;
	unsigned const each = bytes(&pcSvgaModes[e->svga]), most = 0x3ff8;
	if (BL == 3) {
		BX = most;
		CX = (uint16_t) (most / each);
		return true;
	}
	if (BL > 2) {
		return false;
	}
	if (BL != 1) {
		unsigned const least = pcSvgaModes[e->svga].width * each, wanted = ((BL ? CX : CX * each) + 7u) & ~7u;
		if (wanted > most) {
			return false;
		}
		e->pitch = (uint16_t) (wanted > least ? wanted : least);
	}
	unsigned const lines = PC_VRAM_SIZE / e->pitch;
	BX = e->pitch;
	CX = (uint16_t) (e->pitch / each);
	DX = (uint16_t) lines;
	return true;
}

static void outIndexed(struct Pc* pc, uint8_t reg, uint8_t data) {
	pcBoardOut(pc, 0x3d4, reg);
	pcBoardOut(pc, 0x3d5, data);
}
// What is asked for with a wait is done at once, and the program goes on when the next sync has begun
static void wait(struct Pc* pc) {
	push16(pc, get16(pc, SEG(X86_SS), SP + 4u));
	push16(pc, CARD);
	push16(pc, WAIT_AT);
}

static bool start(struct Pc* pc) {
	struct PcEga* const e = &pc->m.ega;
	unsigned const each = bytes(&pcSvgaModes[e->svga]);
	if (BL == 1) {
		uint32_t const at = ((uint32_t) e->startHigh << 16 | (uint32_t) e->crtc[12] << 8 | e->crtc[13]) * 4;
		BH = 0;
		CX = (uint16_t) (at % e->pitch / each);
		DX = (uint16_t) (at / e->pitch);
		return true;
	}
	uint32_t const at = (uint32_t) DX * e->pitch + CX * each;
	if ((BL & 0x7f) || at >= PC_VRAM_SIZE) {
		return false;
	}
	outIndexed(pc, 0x69, (uint8_t) (at >> 18));
	outIndexed(pc, 12, (uint8_t) (at >> 10));
	outIndexed(pc, 13, (uint8_t) (at >> 2));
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

void pcVesa(struct Pc* pc) {
	struct PcEga* const e = &pc->m.ega;
	if (!pcHasSvga(pc) || AL > 10 || AL == 4) {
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
	case 3: BX = e->svga ? (uint16_t) (pcSvgaModes[e->svga].number | (e->linear ? 0x4000 : 0)) : bda8(pc, 0x49); break;
	case 5:
		done = e->svga && !BL && BH < 2;
		if (done && BH) {
			DX = e->bank;
		} else if (done) {
			done = DX < PC_VRAM_SIZE >> 16;
			outIndexed(pc, 0x6a, done ? DL : e->bank);
		}
		break;
	case 6: done = e->svga && pitch(pc); break;
	case 7:
		waits = BL == 0x80;
		done = e->svga && start(pc);
		break;
	case 8:
		if (BL == 0) {
			pcEgaColorBits(pc, BH >= 8);
		}
		done = BL < 2;
		BH = e->fine ? 8 : 6;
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
