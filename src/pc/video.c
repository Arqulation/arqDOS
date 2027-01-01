/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// INT 10h, the BIOS's video services, for the CGA's modes, the EGA's with an Enhanced Color Display, the VGA's, the Tandy 1000's
// and the monochrome text

#include "service.h"

#include <string.h>

// The EGA's and VGA's ROM: the fonts at places of our own, and the letters programs look for
enum { CARD = PC_CARD_ROM >> 4, TALL_AT = 0x0200, LOW_AT = 0x1000, HIGH_AT = LOW_AT + 128 * 8, NONE_AT = 0x1800, CAN_AT = 0x1810, FULL_AT = 0x1900 };

void pcCardRom(uint8_t* rom) {
	memset(rom, 0, PC_CARD_ROM_SIZE);
	static uint8_t const start[] = { 0x55, 0xaa, PC_CARD_ROM_SIZE / 512, 0xcb };   // (retf)
	memcpy(rom, start, sizeof(start));
	memcpy(rom + 0x1e, "IBM COMPATIBLE", 14);
	memcpy(rom + TALL_AT, pcFontTall, sizeof(pcFontTall));
	memcpy(rom + LOW_AT, pcFont, sizeof(pcFont));
	memcpy(rom + FULL_AT, pcFontFull, sizeof(pcFontFull));
	// What the VGA's BIOS says of itself: its modes, three heights of text, eight fonts, two at once
	static uint8_t const can[16] = { 0x7f, 0x60, 0x0f, 0, 0, 0, 0, 7, 8, 2, 0xfe, 0x0c, 0, 0, 0, 0 };
	memcpy(rom + CAN_AT, can, sizeof(can));
	pcVesaRom(rom);
}

static bool isText(uint8_t mode) { return mode < 4 || mode == 7; }
static bool isLinear(uint8_t mode) { return mode == 19; }
static bool isPlanar(uint8_t mode) { return mode >= 13 && !isLinear(mode); }
// The Tandy's own, 8 to 10: 160 and 320 dots of 16 colours, and 640 of four
static bool isTandy(uint8_t mode) { return mode >= 8 && mode <= 10; }
static unsigned columns(const struct Pc* pc) { return bda16(pc, 0x4a); }
static unsigned lastRow(const struct Pc* pc) { return pcHasEga(pc) ? bda8(pc, 0x84) : 24; }
static unsigned tall(const struct Pc* pc) { return pcHasEga(pc) ? bda16(pc, 0x85) & 31 : 8; }

static void crtc(struct Pc* pc, uint8_t reg, uint8_t data) {
	unsigned const port = pcHasHerc(pc) ? 0x3b4 : 0x3d4;
	pcBoardOut(pc, (uint16_t) port, reg);
	pcBoardOut(pc, (uint16_t) (port + 1), data);
}
static void crtc16(struct Pc* pc, uint8_t reg, unsigned data) {
	crtc(pc, reg, (uint8_t) (data >> 8));
	crtc(pc, reg + 1, (uint8_t) data);
}

static uint16_t cursorOf(const struct Pc* pc, unsigned page) { return bda16(pc, 0x50 + (page & 7) * 2); }

static void setCursor(struct Pc* pc, unsigned page, uint16_t at) {
	setBda16(pc, 0x50 + (page & 7) * 2, at);
	if ((page & 7) == bda8(pc, 0x62) && isText(bda8(pc, 0x49))) {
		crtc16(pc, 14, bda16(pc, 0x4e) / 2u + (at >> 8) * columns(pc) + (at & 0xff));
	}
}
void pcSetCursor(struct Pc* pc, unsigned page, unsigned row, unsigned column) { setCursor(pc, page, (uint16_t) (row << 8 | column)); }

static void tandy(struct Pc* pc, uint8_t reg, uint8_t value) {
	pcBoardOut(pc, 0x3da, reg);
	pcBoardOut(pc, 0x3de, value);
}

static void setPalette(struct Pc* pc, uint8_t reg, uint8_t value) {
	pc->m.ega.attributeData = 0;
	pcBoardOut(pc, 0x3c0, reg);
	pcBoardOut(pc, 0x3c0, value);
	pcBoardOut(pc, 0x3c0, 0x20);
}

static void setColor(struct Pc* pc, uint8_t color) {
	setBda8(pc, 0x66, color);
	if (pcHasEga(pc)) {
		// (What the CGA's register did, with the palette)
		uint8_t const mode = bda8(pc, 0x49), bright = color & 0x10, front = (uint8_t) ((color & 7) | (color & 8) << 1);
		if (mode < 4) {
			setPalette(pc, 17, front);
		} else if (mode < 6) {
			setPalette(pc, 17, front);
			setPalette(pc, 0, front);
			for (uint8_t n = 1; n < 4; n++) {
				setPalette(pc, n, (uint8_t) (bright | n << 1 | color >> 5));
			}
		}
		return;
	}
	if (pcHasTandy(pc) && isTandy(bda8(pc, 0x49))) {
		tandy(pc, 16, color & 15);
		tandy(pc, 2, color & 15);
	}
	pcBoardOut(pc, 0x3d9, color);
}

// Mode 13h's bytes, four planes' in turn
static uint8_t* linear(struct Pc* pc, uint32_t offset) {
	uint32_t const at = pcPlanesAt(pc) + (offset & 0xfffc) * 4 + (offset & 3);
	pcTouch(pc, at);
	return pc->ram + at;
}

static uint32_t inEga(const struct Pc* pc, uint32_t offset) { return pcPlanesAt(pc) + (offset & 0xffff) * 4; }

// Characters' dots put in the second plane, where each has room for 32 lines
static void loadFont(struct Pc* pc, uint16_t segment, uint16_t offset, unsigned first, unsigned count, unsigned high, unsigned block) {
	for (unsigned n = 0; n < count && first + n < 256; n++) {
		for (unsigned line = 0; line < high && line < 32; line++) {
			uint32_t const at = inEga(pc, (block & 3) << 14 | (pcHasVga(pc) ? block >> 2 & 1 : 0) << 13 | (first + n) << 5 | line) + 2;
			pc->ram[at] = get8(pc, segment, offset + n * high + line);
			pcTouch(pc, at);
		}
	}
}

// The registers of a cursor given as for the CGA: made for taller characters unless a program has said not to, and with the
// line after the last as its end
static void shapeCursor(struct Pc* pc, uint16_t shape) {
	unsigned start = shape >> 8 & 0x3f, end = shape & 31;
	if (pcHasEga(pc)) {
		unsigned const high = tall(pc);
		if (!(bda8(pc, 0x87) & 1) && high > 8 && start < 8 && end < 8) {
			start += start > 3 ? high - 9 : 0;
			end += end > 3 ? high - 9 : 0;
		}
		if (pcHasVga(pc)) {
			// (The VGA's end is the last line, and it has a bit to hide it)
		} else if (start & 0x20) {
			start = end = 31;            // (hidden: a line no character has)
		} else {
			end = end + 1 < high ? end + 1 : 0;
		}
	}
	crtc(pc, 10, (uint8_t) start);
	crtc(pc, 11, (uint8_t) end);
}

// How many lines the VGA's text has, as a program chose
static unsigned textLines(const struct Pc* pc) { return bda8(pc, 0x89) & 0x80 ? 200 : bda8(pc, 0x89) & 0x10 ? 400 : 350; }

// Another height for the text mode's characters
static void setTall(struct Pc* pc, unsigned high) {
	if (high < 1 || high > 32) {
		return;
	}
	bool const vga = pcHasVga(pc), twice = vga && pc->m.ega.crtc[9] & 0x80;
	unsigned const rows = (vga ? textLines(pc) : 350) / high, lines = (rows * high << twice) - 1;
	crtc(pc, 9, (uint8_t) ((vga ? pc->m.ega.crtc[9] & 0xe0u : 0) | (high - 1)));
	crtc(pc, 18, (uint8_t) lines);
	setBda8(pc, 0x84, (uint8_t) (rows - 1));
	setBda16(pc, 0x85, (uint16_t) high);
	setBda16(pc, 0x4c, (uint16_t) ((rows * columns(pc) * 2 + 0xff) & ~0xffu));
	shapeCursor(pc, bda16(pc, 0x60));
}

static void graphicsFont(struct Pc* pc, uint16_t segment, uint16_t offset, unsigned high, unsigned rows) {
	put16(pc, 0, 0x43 * 4, offset);
	put16(pc, 0, 0x43 * 4 + 2, segment);
	setBda16(pc, 0x85, (uint16_t) high);
	setBda8(pc, 0x84, (uint8_t) (rows - 1));
}

enum { TEXT_40, TEXT_80, FOUR, TWO, LOW, WIDE, HIGH, BIGGER, LINEAR };
struct ModeSet { uint8_t misc, sequencer[4], graphics[4], control, planes, crtc[25]; };

// The VGA's: 400 lines for text and for each of 200 twice, 350 and 480, by the timing its display wants
static struct ModeSet vgaSet(const struct Pc* pc, unsigned set) {
	static uint8_t const lines[3][9] = {     // the vertical counts: total, overflow, sync and its end, displayed, blanking and its end; the row's flags; the size
		{ 0xbf, 0x1f, 0x9c, 0x8e, 0x8f, 0x96, 0xb9, 0x40, 0x40 },
		{ 0xbf, 0x1f, 0x83, 0x85, 0x5d, 0x63, 0xba, 0x40, 0x80 },
		{ 0x0b, 0x3e, 0xea, 0x8c, 0xdf, 0xe7, 0x04, 0x40, 0xc0 },
	};
	static uint8_t const across[4][6] = {    // the horizontal ones, for 40 and 80 characters of 8 dots, and of text's 9
		{ 0x2d, 0x27, 0x28, 0x90, 0x2b, 0x80 }, { 0x5f, 0x4f, 0x50, 0x82, 0x54, 0x80 },
		{ 0x2d, 0x27, 0x28, 0x90, 0x2b, 0xa0 }, { 0x5f, 0x4f, 0x50, 0x82, 0x55, 0x81 },
	};
	static struct { uint8_t sequencer[4], graphics[4], control, planes, row, offset, under, mode; } const kinds[] = {
		[TEXT_40] = { { 0x08, 0x03, 0x00, 0x02 }, { 0x10, 0x0e, 0x00, 0xff }, 0x0c, 0x0f, 0x0f, 0x14, 0x1f, 0xa3 },
		[TEXT_80] = { { 0x00, 0x03, 0x00, 0x02 }, { 0x10, 0x0e, 0x00, 0xff }, 0x0c, 0x0f, 0x0f, 0x28, 0x1f, 0xa3 },
		[FOUR] = { { 0x09, 0x03, 0x00, 0x02 }, { 0x30, 0x0f, 0x00, 0xff }, 0x01, 0x03, 0x81, 0x14, 0x00, 0xa2 },
		[TWO] = { { 0x01, 0x01, 0x00, 0x06 }, { 0x00, 0x0d, 0x00, 0xff }, 0x01, 0x01, 0x81, 0x28, 0x00, 0xc2 },
		[LOW] = { { 0x09, 0x0f, 0x00, 0x06 }, { 0x00, 0x05, 0x0f, 0xff }, 0x01, 0x0f, 0x80, 0x14, 0x00, 0xe3 },
		[WIDE] = { { 0x01, 0x0f, 0x00, 0x06 }, { 0x00, 0x05, 0x0f, 0xff }, 0x01, 0x0f, 0x80, 0x28, 0x00, 0xe3 },
		[HIGH] = { { 0x01, 0x0f, 0x00, 0x06 }, { 0x00, 0x05, 0x0f, 0xff }, 0x01, 0x0f, 0x00, 0x28, 0x0f, 0xe3 },
		[BIGGER] = { { 0x01, 0x0f, 0x00, 0x06 }, { 0x00, 0x05, 0x0f, 0xff }, 0x01, 0x0f, 0x00, 0x28, 0x00, 0xe3 },
		[LINEAR] = { { 0x01, 0x0f, 0x00, 0x0e }, { 0x40, 0x05, 0x0f, 0xff }, 0x41, 0x0f, 0x01, 0x28, 0x40, 0xa3 },
	};
	bool const text = set <= TEXT_80, narrow = kinds[set].sequencer[0] & 8;
	unsigned const chosen = text ? textLines(pc) : 0;
	uint8_t const* const v = lines[set == BIGGER ? 2 : set == HIGH || chosen == 350];
	struct ModeSet m = { .misc = (uint8_t) (v[8] | 0x23 | text << 2), .control = kinds[set].control, .planes = kinds[set].planes };
	memcpy(m.sequencer, kinds[set].sequencer, 4);
	memcpy(m.graphics, kinds[set].graphics, 4);
	memcpy(m.crtc, across[text * 2 + !narrow], 6);
	uint8_t const row = !text || chosen == 400 ? kinds[set].row : chosen == 350 ? 13 : 0x87;
	uint8_t const rest[19] = { v[0], v[1], 0, (uint8_t) (v[7] | row), text ? row >= 13 && row < 16 ? row - 2 : 6 : 0, text ? row >= 13 && row < 16 ? row - 1 : 7 : 0, 0, 0, 0, 0,
		v[2], v[3], v[4], kinds[set].offset, kinds[set].under, v[5], v[6], kinds[set].mode, 0xff };
	memcpy(m.crtc + 6, rest, sizeof(rest));
	return m;
}

static void setDac(struct Pc* pc, uint8_t color, uint32_t rgb) {
	pcBoardOut(pc, 0x3c8, color);
	for (unsigned shift = 24; shift; shift -= 8) {
		pcBoardOut(pc, 0x3c9, (uint8_t) (rgb >> (shift - 8) & 63));
	}
}
static uint32_t getDac(const struct Pc* pc, uint8_t color) {
	uint8_t const* const c = pc->m.ega.dac[color];
	return (uint32_t) c[0] << 16 | (uint32_t) c[1] << 8 | c[2];
}
// Its brightness: 30% red, 59% green and 11% blue
static uint32_t gray(uint32_t rgb) { return ((rgb >> 16) * 77 + (rgb >> 8 & 63) * 151 + (rgb & 63) * 28 + 128) / 256 * 0x010101; }

// The colours a mode starts with: the CGA's, all of the EGA's display, or mode 13h's: those 16, grays, and 24 hues at three
// strengths and three brightnesses
static void setColors(struct Pc* pc, unsigned set, bool fine) {
	static uint8_t const grays[16] = { 0, 5, 8, 11, 14, 17, 20, 24, 28, 32, 36, 40, 45, 50, 56, 63 };
	static uint8_t const steps[9][5] = {
		{ 0, 16, 31, 47, 63 }, { 31, 39, 47, 55, 63 }, { 45, 49, 54, 58, 63 }, { 0, 7, 14, 21, 28 }, { 14, 17, 21, 24, 28 },
		{ 20, 22, 24, 26, 28 }, { 0, 4, 8, 12, 16 }, { 8, 10, 12, 14, 16 }, { 11, 12, 13, 15, 16 },
	};
	bool const gives = bda8(pc, 0x89) & 2;
	for (unsigned n = 0; n < (set == LINEAR ? 256 : 64); n++) {
		uint32_t rgb = 0;
		if (set == LINEAR && n >= 32) {
			unsigned const hue = (n - 32) % 24, group = (n - 32) / 72 * 3 + (n - 32) / 24 % 3;
			for (unsigned part = 0; part < 3 && group < 9; part++) {
				// (Each of the three rises for four hues, stays for eight and falls for four)
				unsigned const at = (hue + part * 16) % 24;
				rgb = rgb << 8 | steps[group][at < 4 ? at : at <= 12 ? 4 : at < 16 ? 16 - at : 0];
			}
		} else if (set == LINEAR && n >= 16) {
			rgb = grays[n - 16] * 0x010101u;
		} else if (set == LINEAR || !fine) {
			rgb = pcColors[set == LINEAR ? n : (n & 7) | (n >> 1 & 8)] >> 2 & 0x3f3f3f;
		} else {
			rgb = ((n >> 2 & 1) * 42 + (n >> 5 & 1) * 21) << 16 | ((n >> 1 & 1) * 42 + (n >> 4 & 1) * 21) << 8 | ((n & 1) * 42 + (n >> 3 & 1) * 21);
		}
		setDac(pc, (uint8_t) n, gives ? gray(rgb) : rgb);
	}
}

static void setEgaMode(struct Pc* pc, uint8_t mode, bool keep) {
	// IBM's values with an Enhanced Color Display and all the memory
	static struct ModeSet const sets[] = {
		[TEXT_40] = { 0xa7, { 0x0b, 0x03, 0x00, 0x03 }, { 0x10, 0x0e, 0x00, 0xff }, 0x08, 0x0f,
			{ 0x2d, 0x27, 0x2b, 0x2d, 0x28, 0x6d, 0x6c, 0x1f, 0, 0x0d, 0x0b, 0x0c, 0, 0, 0, 0, 0x5e, 0x2b, 0x5d, 0x14, 0x0f, 0x5e, 0x0a, 0xa3, 0xff } },
		[TEXT_80] = { 0xa7, { 0x01, 0x03, 0x00, 0x03 }, { 0x10, 0x0e, 0x00, 0xff }, 0x08, 0x0f,
			{ 0x5b, 0x4f, 0x53, 0x37, 0x51, 0x5b, 0x6c, 0x1f, 0, 0x0d, 0x0b, 0x0c, 0, 0, 0, 0, 0x5e, 0x2b, 0x5d, 0x28, 0x0f, 0x5e, 0x0a, 0xa3, 0xff } },
		[FOUR] = { 0x23, { 0x0b, 0x03, 0x00, 0x02 }, { 0x30, 0x0f, 0x00, 0xff }, 0x01, 0x03,
			{ 0x37, 0x27, 0x2d, 0x37, 0x30, 0x14, 0x04, 0x11, 0, 0x01, 0, 0, 0, 0, 0, 0, 0xe1, 0x24, 0xc7, 0x14, 0x00, 0xe0, 0xf0, 0xa2, 0xff } },
		[TWO] = { 0x23, { 0x01, 0x01, 0x00, 0x06 }, { 0x00, 0x0d, 0x00, 0xff }, 0x01, 0x01,
			{ 0x70, 0x4f, 0x59, 0x2d, 0x5e, 0x06, 0x04, 0x11, 0, 0x01, 0, 0, 0, 0, 0, 0, 0xe0, 0x23, 0xc7, 0x28, 0x00, 0xdf, 0xef, 0xc2, 0xff } },
		[LOW] = { 0x23, { 0x0b, 0x0f, 0x00, 0x06 }, { 0x00, 0x05, 0x0f, 0xff }, 0x01, 0x0f,
			{ 0x37, 0x27, 0x2d, 0x37, 0x30, 0x14, 0x04, 0x11, 0, 0x00, 0, 0, 0, 0, 0, 0, 0xe1, 0x24, 0xc7, 0x14, 0x00, 0xe0, 0xf0, 0xe3, 0xff } },
		[WIDE] = { 0x23, { 0x01, 0x0f, 0x00, 0x06 }, { 0x00, 0x05, 0x0f, 0xff }, 0x01, 0x0f,
			{ 0x70, 0x4f, 0x59, 0x2d, 0x5e, 0x06, 0x04, 0x11, 0, 0x00, 0, 0, 0, 0, 0, 0, 0xe0, 0x23, 0xc7, 0x28, 0x00, 0xdf, 0xef, 0xe3, 0xff } },
		[HIGH] = { 0xa7, { 0x01, 0x0f, 0x00, 0x06 }, { 0x00, 0x05, 0x0f, 0xff }, 0x01, 0x0f,
			{ 0x5b, 0x4f, 0x53, 0x37, 0x52, 0x00, 0x6c, 0x1f, 0, 0x00, 0, 0, 0, 0, 0, 0, 0x5e, 0x2b, 0x5d, 0x28, 0x0f, 0x5f, 0x0a, 0xe3, 0xff } },
	};
	static uint8_t const four[4] = { 0x00, 0x13, 0x15, 0x17 };
	static uint8_t const controls[7] = { 0x2c, 0x28, 0x2d, 0x29, 0x2a, 0x2e, 0x1e };
	unsigned const set = mode < 2 ? TEXT_40 : mode < 4 ? TEXT_80 : mode < 6 ? FOUR : mode == 6 ? TWO : mode == 13 ? LOW : mode == 14 ? WIDE : mode == 16 ? HIGH : isLinear(mode) ? LINEAR : BIGGER;
	bool const text = isText(mode), vga = pcHasVga(pc);
	struct ModeSet const s = vga ? vgaSet(pc, set) : sets[set];
	// (The height of a character, and whether the display has the EGA's 64 colours)
	unsigned const all = vga && text ? textLines(pc) : set == HIGH || text ? 350 : 0;
	unsigned const tall = set == BIGGER || all == 400 ? 16 : all == 350 ? 14 : 8;
	bool const high = all >= 350 || set == BIGGER;
	uint16_t const font = tall == 16 ? FULL_AT : tall == 14 ? TALL_AT : LOW_AT;
	pc->m.ega.attributeData = 0;
	pcBoardOut(pc, 0x3c0, 0);
	pcVesaLeave(pc);
	pcBoardOut(pc, 0x3c4, 0);
	pcBoardOut(pc, 0x3c5, 1);
	for (uint8_t n = 0; n < 4; n++) {
		pcBoardOut(pc, 0x3c4, n + 1);
		pcBoardOut(pc, 0x3c5, s.sequencer[n]);
	}
	pcBoardOut(pc, 0x3c2, s.misc);
	pcBoardOut(pc, 0x3c4, 0);
	pcBoardOut(pc, 0x3c5, 3);
	crtc(pc, 17, 0x20);              // (the VGA protects some)
	for (uint8_t n = 0; n < 25; n++) {
		crtc(pc, n, s.crtc[n]);
	}
	pcBoardOut(pc, 0x3da, 0);
	for (uint8_t n = 0; n < 9; n++) {
		pcBoardOut(pc, 0x3ce, n);
		pcBoardOut(pc, 0x3cf, n < 5 ? 0 : s.graphics[n - 5]);
	}
	for (uint8_t n = 0; n < 16; n++) {
		uint8_t const plain = (uint8_t) ((n & 7) | (n & 8) << 1), rich = n == 6 ? 0x14 : n < 8 ? n : n | 0x30;
		setPalette(pc, n, set == LINEAR ? n : mode == 17 ? (n ? 0x3f : 0) : set == TWO ? (n ? 0x17 : 0) : set == FOUR && n < 4 ? four[n] : set == FOUR && n < 7 ? (uint8_t) ((n - 3) * 2) : high ? rich : plain);
	}
	setPalette(pc, 16, s.control);
	setPalette(pc, 17, 0);
	setPalette(pc, 18, s.planes);
	setPalette(pc, 19, vga && text ? 8 : 0);
	if (vga) {
		setPalette(pc, 20, 0);
		pcBoardOut(pc, 0x3c6, 0xff);
		if (!(bda8(pc, 0x89) & 8)) {
			setColors(pc, set, high);
		}
	}
	if (!keep) {
		uint32_t const blank = text ? 0x0720 : 0;
		for (uint32_t at = pcPlanesAt(pc), end = at + PC_EGA_SIZE; at < end; at += 4) {
			memcpy(pc->ram + at, &blank, 4);
			pcTouch(pc, at);
		}
	}
	unsigned const wide = set == TEXT_40 || set == FOUR || set == LOW || set == LINEAR ? 40 : 80;
	setBda8(pc, 0x49, mode);
	setBda16(pc, 0x4a, (uint16_t) wide);
	setBda16(pc, 0x4c, set == TEXT_40 ? 0x800 : set == TEXT_80 ? 0x1000 : set == LOW ? 0x2000 : set == HIGH ? 0x8000 : set == BIGGER ? 0xa000 : set == LINEAR ? 0xfa00 : 0x4000);
	setBda16(pc, 0x4e, 0);
	for (unsigned n = 0; n < 8; n++) {
		setBda16(pc, 0x50 + n * 2, 0);
	}
	setBda8(pc, 0x62, 0);
	setBda16(pc, 0x63, 0x3d4);
	setBda8(pc, 0x65, mode < 7 ? controls[mode] : 0x29);
	setBda8(pc, 0x66, mode == 6 ? 0x3f : 0x30);
	setBda8(pc, 0x87, (uint8_t) (0x60 | keep << 7 | (bda8(pc, 0x87) & 1)));   // (all the memory)
	setBda8(pc, 0x88, PC_EGA_SWITCHES);
	setBda16(pc, 0xa8, NONE_AT);     // (no tables of a program's own)
	setBda16(pc, 0xaa, CARD);
	graphicsFont(pc, CARD, font, tall, set == BIGGER ? 30 : 25);
	setBda16(pc, 0x60, 0x0607);
	if (text) {
		loadFont(pc, CARD, font, 0, 256, tall, 0);
		shapeCursor(pc, 0x0607);
	}
}

// The monochrome text, which is all the Hercules's BIOS has; programs set its graphics themselves
static void setMonochrome(struct Pc* pc, bool keep) {
	static uint8_t const timing[12] = { 0x61, 0x50, 0x52, 0x0f, 0x19, 0x06, 0x19, 0x19, 0x02, 0x0d, 0x0b, 0x0c };
	pcBoardOut(pc, 0x3b8, 0x01);
	for (uint8_t n = 0; n < 12; n++) {
		crtc(pc, n, timing[n]);
	}
	crtc16(pc, 12, 0);
	crtc16(pc, 14, 0);
	for (unsigned n = 0; n < 80 * 25 * 2 && !keep; n++) {
		pcWrite8(pc, PC_HERC + n, n & 1 ? 7 : ' ');
	}
	setBda8(pc, 0x49, 7);
	setBda16(pc, 0x4a, 80);
	setBda16(pc, 0x4c, 0x1000);
	setBda16(pc, 0x4e, 0);
	for (unsigned n = 0; n < 8; n++) {
		setBda16(pc, 0x50 + n * 2, 0);
	}
	setBda16(pc, 0x60, 0x0b0c);
	setBda8(pc, 0x62, 0);
	setBda16(pc, 0x63, 0x3b4);
	setBda8(pc, 0x65, 0x29);
	pcBoardOut(pc, 0x3b8, 0x29);
}

void pcSetMode(struct Pc* pc, uint8_t mode) {
	pc->m.dos.colored = 0;           // (a program that sets its own screen doesn't get an earlier one's colors)
	static uint8_t const timings[4][12] = {
		{ 0x38, 0x28, 0x2d, 0x0a, 0x1f, 6, 0x19, 0x1c, 2, 7, 6, 7 },
		{ 0x71, 0x50, 0x5a, 0x0a, 0x1f, 6, 0x19, 0x1c, 2, 7, 6, 7 },
		{ 0x38, 0x28, 0x2d, 0x0a, 0x7f, 6, 0x64, 0x70, 2, 1, 6, 7 },
		{ 0x71, 0x50, 0x5a, 0x0a, 0x3f, 6, 0x32, 0x38, 2, 3, 6, 7 },
	};
	static uint8_t const controls[11] = { 0x2c, 0x28, 0x2d, 0x29, 0x2a, 0x2e, 0x1e, 0, 0x0a, 0x0b, 0x0b };
	bool const keep = mode & 0x80;
	mode &= 0x7f;
	if (pcHasEga(pc)) {
		if (mode < 7 || mode == 13 || mode == 14 || mode == 16 || (pcHasVga(pc) && mode >= 17 && mode <= 19)) {
			setEgaMode(pc, mode, keep);
		}
		return;
	}
	if (pcHasHerc(pc)) {
		if (mode == 7 || mode == 2 || mode == 3) {
			setMonochrome(pc, keep);
		}
		return;
	}
	bool const own = pcHasTandy(pc) && isTandy(mode), large = own && mode > 8;
	if (mode > 6 && !own) {
		return;                      // (this card hasn't got it)
	}
	pcBoardOut(pc, 0x3d8, controls[mode] & ~8);
	for (uint8_t n = 0; n < 12; n++) {
		crtc(pc, n, timings[mode < 2 ? 0 : mode < 4 ? 1 : large ? 3 : 2][n]);
	}
	crtc16(pc, 12, 0);
	crtc16(pc, 14, 0);
	if (pcHasTandy(pc)) {
		// Its last 16 KB, or 32 before those, seen and written
		pcBoardOut(pc, 0x3df, mode < 4 ? 0x3f : large ? 0xf6 : 0x7f);
		tandy(pc, 1, 15);
		tandy(pc, 2, 0);
		tandy(pc, 3, mode == 10 ? 0x08 : own ? 0x10 : 0);
		static uint8_t const four[4] = { 0, 3, 5, 15 };
		for (uint8_t n = 0; n < 16; n++) {
			tandy(pc, n | 16, mode == 10 && n < 4 ? four[n] : n);
		}
		pcBoardOut(pc, 0x3da, 0);
	}
	for (unsigned n = 0; n < (large ? 2u : 1u) * PC_CGA_SIZE && !keep; n++) {
		pcWrite8(pc, PC_CGA + n, mode < 4 && n & 1 ? 7 : mode < 4 ? ' ' : 0);
	}
	setBda8(pc, 0x49, mode);
	setBda16(pc, 0x4a, mode == 2 || mode == 3 || mode == 6 || mode == 10 ? 80 : mode == 8 ? 20 : 40);
	setBda16(pc, 0x4c, mode < 2 ? 0x800 : mode < 4 ? 0x1000 : large ? 0x8000 : 0x4000);
	setBda16(pc, 0x4e, 0);
	for (unsigned n = 0; n < 8; n++) {
		setBda16(pc, 0x50 + n * 2, 0);
	}
	setBda16(pc, 0x60, 0x0607);
	setBda8(pc, 0x62, 0);
	setBda16(pc, 0x63, 0x3d4);
	setBda8(pc, 0x65, controls[mode]);
	setColor(pc, own ? 0 : mode == 6 ? 0x3f : 0x30);
	pcBoardOut(pc, 0x3d8, controls[mode]);
}

// Where a character is in the card's memory: its two bytes, or its first row of dots. (With the planes, the address in each)
uint32_t pcCell(const struct Pc* pc, unsigned page, unsigned row, unsigned column) {
	uint8_t const mode = bda8(pc, 0x49);
	if (isTandy(mode)) {
		return (row * 8) << 16 | column * 8;      // (its first dot: they're drawn one by one)
	}
	if (isText(mode) && pcHasHerc(pc)) {
		return PC_HERC + ((row * columns(pc) + column) * 2 & 0xfff);
	}
	if (isText(mode)) {
		unsigned const size = pcHasEga(pc) ? 2 * PC_CGA_SIZE : PC_CGA_SIZE;
		return PC_CGA + (((page & 7) * bda16(pc, 0x4c) + (row * columns(pc) + column) * 2) & (size - 1));
	}
	if (isPlanar(mode)) {
		return page * bda16(pc, 0x4c) + row * columns(pc) * tall(pc) + column;
	}
	if (isLinear(mode)) {
		return (row * 320 * tall(pc) + column * 8) & 0xffff;
	}
	return PC_CGA + ((row * 320 + column * (mode == 6 ? 1u : 2u)) & 0x1fff);
}
static uint32_t dots(uint32_t cell, unsigned line) { return cell + (line >> 1) * 80 + (line & 1) * 0x2000; }

// The four planes at once, without the registers a program may have changed
static uint32_t planes(const struct Pc* pc, uint32_t offset) {
	uint32_t data;
	memcpy(&data, pc->ram + inEga(pc, offset), 4);
	return data;
}
static void setPlanes(struct Pc* pc, uint32_t offset, uint32_t data) {
	memcpy(pc->ram + inEga(pc, offset), &data, 4);
	pcTouch(pc, inEga(pc, offset));
}

static uint8_t glyph(const struct Pc* pc, uint8_t character, unsigned line) {
	if (pcHasEga(pc) && (character < 128 || bda8(pc, 0x49) >= 13)) {
		return get8(pc, get16(pc, 0, 0x43 * 4 + 2), get16(pc, 0, 0x43 * 4) + character * tall(pc) + line);
	}
	if (character < 128) {
		return pcFont[character][line];
	}
	return get8(pc, get16(pc, 0, 0x1f * 4 + 2), get16(pc, 0, 0x1f * 4) + (character - 128) * 8u + line);
}

// A row of a character's dots as mode 4 and 5 have them, two bits each
static uint16_t widen(uint8_t bits) {
	uint16_t wide = 0;
	for (unsigned n = 0; n < 8; n++) {
		wide |= (uint16_t) ((bits >> n & 1) * 3u << (n * 2));
	}
	return wide;
}

static void draw(struct Pc* pc, uint32_t at, uint8_t character, uint8_t color, uint8_t back) {
	if (isTandy(bda8(pc, 0x49))) {
		for (unsigned n = 0; n < 64; n++) {
			bool const set = glyph(pc, character, n / 8) << (n % 8) & 0x80;
			if (set || !(color & 0x80)) {
				pcDot(pc, 0, (at & 0xffff) + n % 8, (at >> 16) + n / 8, set ? color : 0);
			}
		}
		return;
	}
	if (isLinear(bda8(pc, 0x49))) {
		for (unsigned n = 0; n < tall(pc) * 8; n++) {
			*linear(pc, at + n / 8 * 320 + n % 8) = glyph(pc, character, n / 8) << (n % 8) & 0x80 ? color : back;
		}
		return;
	}
	bool const over = color & 0x80, fine = bda8(pc, 0x49) == 6;
	if (isPlanar(bda8(pc, 0x49))) {
		for (unsigned line = 0; line < tall(pc); line++, at += columns(pc)) {
			uint32_t const bits = glyph(pc, character, line) * 0x01010101u & pcPlanes(color);
			setPlanes(pc, at, over ? planes(pc, at) ^ bits : bits);
		}
		return;
	}
	for (unsigned line = 0; line < 8; line++) {
		uint32_t const to = dots(at, line);
		uint8_t const bits = glyph(pc, character, line);
		if (fine) {
			pcWrite8(pc, to, over ? pcRead8(pc, to) ^ bits : bits);
			continue;
		}
		uint16_t const wide = (uint16_t) (widen(bits) & (color & 3) * 0x5555u);
		pcWrite8(pc, to, (uint8_t) (over ? pcRead8(pc, to) ^ wide >> 8 : wide >> 8));
		pcWrite8(pc, to + 1, (uint8_t) (over ? pcRead8(pc, to + 1) ^ wide : wide));
	}
}

// The character whose dots are there, 0 none
static uint8_t recognize(struct Pc* pc, uint32_t at) {
	uint8_t bits[32] = { 0 };
	bool const planar = isPlanar(bda8(pc, 0x49)), flat = isLinear(bda8(pc, 0x49));
	unsigned const high = planar || flat ? tall(pc) : 8;
	for (unsigned n = 0; n < high * 8 && flat; n++) {
		bits[n / 8] |= (uint8_t) ((*linear(pc, at + n / 8 * 320 + n % 8) != 0) << (7 - n % 8));
	}
	for (unsigned line = 0; line < high && planar; line++) {
		uint32_t const all = planes(pc, at + line * columns(pc));
		bits[line] = (uint8_t) (all | all >> 8 | all >> 16 | all >> 24);
	}
	bool const own = isTandy(bda8(pc, 0x49));
	for (unsigned n = 0; n < 64 && own; n++) {
		bits[n / 8] |= (uint8_t) ((pcDot(pc, 0, (at & 0xffff) + n % 8, (at >> 16) + n / 8, -1) != 0) << (7 - n % 8));
	}
	for (unsigned line = 0; line < 8 && !planar && !flat && !own; line++) {
		uint32_t const from = dots(at, line);
		bits[line] = pcRead8(pc, from);
		if (bda8(pc, 0x49) != 6) {
			unsigned const wide = (unsigned) bits[line] << 8 | pcRead8(pc, from + 1);
			bits[line] = 0;
			for (unsigned n = 0; n < 8; n++) {
				bits[line] |= (uint8_t) ((wide >> (n * 2) & 3 ? 1 : 0) << n);
			}
		}
	}
	for (unsigned character = 0; character < 256; character++) {
		unsigned line = 0;
		while (line < high && glyph(pc, (uint8_t) character, line) == bits[line]) {
			line++;
		}
		if (line == high) {
			return (uint8_t) character;
		}
	}
	return 0;
}

static void blank(struct Pc* pc, uint32_t at, uint8_t fill) {
	for (unsigned n = 0; n < 64 && isTandy(bda8(pc, 0x49)); n++) {
		pcDot(pc, 0, (at & 0xffff) + n % 8, (at >> 16) + n / 8, fill & 15);
	}
	if (isTandy(bda8(pc, 0x49))) {
		return;
	}
	if (isText(bda8(pc, 0x49))) {
		pcWrite8(pc, at, ' ');
		pcWrite8(pc, at + 1, fill);
		return;
	}
	if (isLinear(bda8(pc, 0x49))) {
		for (unsigned n = 0; n < tall(pc) * 8; n++) {
			*linear(pc, at + n / 8 * 320 + n % 8) = fill;
		}
		return;
	}
	for (unsigned line = 0; line < tall(pc) && isPlanar(bda8(pc, 0x49)); line++) {
		setPlanes(pc, at + line * columns(pc), pcPlanes(fill));
	}
	if (isPlanar(bda8(pc, 0x49))) {
		return;
	}
	for (unsigned line = 0; line < 8; line++) {
		pcWrite8(pc, dots(at, line), fill);
		if (bda8(pc, 0x49) != 6) {
			pcWrite8(pc, dots(at, line) + 1, fill);
		}
	}
}

static void copy(struct Pc* pc, uint32_t to, uint32_t from) {
	for (unsigned n = 0; n < 64 && isTandy(bda8(pc, 0x49)); n++) {
		pcDot(pc, 0, (to & 0xffff) + n % 8, (to >> 16) + n / 8, pcDot(pc, 0, (from & 0xffff) + n % 8, (from >> 16) + n / 8, -1));
	}
	if (isTandy(bda8(pc, 0x49))) {
		return;
	}
	if (isLinear(bda8(pc, 0x49))) {
		for (unsigned n = 0; n < tall(pc) * 8; n++) {
			*linear(pc, to + n / 8 * 320 + n % 8) = *linear(pc, from + n / 8 * 320 + n % 8);
		}
		return;
	}
	bool const text = isText(bda8(pc, 0x49)), planar = isPlanar(bda8(pc, 0x49));
	for (unsigned line = 0; line < tall(pc) && planar; line++) {
		setPlanes(pc, to + line * columns(pc), planes(pc, from + line * columns(pc)));
	}
	for (unsigned line = 0; line < (text ? 1 : 8) && !planar; line++) {
		uint32_t const a = text ? to : dots(to, line), b = text ? from : dots(from, line);
		pcWrite8(pc, a, pcRead8(pc, b));
		if (bda8(pc, 0x49) != 6) {
			pcWrite8(pc, a + 1, pcRead8(pc, b + 1));
		}
	}
}

// A window moved by some rows, all of it cleared for 0
static void scroll(struct Pc* pc, unsigned rows, bool down, uint8_t fill, uint16_t from, uint16_t to) {
	unsigned const top = from >> 8, left = from & 0xff, page = bda8(pc, 0x62);
	unsigned const bottom = to >> 8 < lastRow(pc) ? to >> 8 : lastRow(pc), right = (to & 0xff) < columns(pc) ? to & 0xff : columns(pc) - 1;
	if (top > bottom || left > right) {
		return;
	}
	unsigned const height = bottom - top + 1;
	rows = rows && rows < height ? rows : height;
	for (unsigned n = 0; n < height; n++) {
		unsigned const row = down ? bottom - n : top + n;
		for (unsigned column = left; column <= right; column++) {
			if (n + rows < height) {
				copy(pc, pcCell(pc, page, row, column), pcCell(pc, page, down ? row - rows : row + rows, column));
			} else {
				blank(pc, pcCell(pc, page, row, column), fill);
			}
		}
	}
}

static void teletype(struct Pc* pc, uint8_t character, uint8_t color) {
	unsigned const page = bda8(pc, 0x62), last = lastRow(pc);
	unsigned row = cursorOf(pc, page) >> 8, column = cursorOf(pc, page) & 0xff;
	switch (character) {
	case 7:
		// A beep of about 900 Hz; the timer's interrupt ends it
		pcBoardOut(pc, 0x43, 0xb6);
		pcBoardOut(pc, 0x42, 0x33);
		pcBoardOut(pc, 0x42, 0x05);
		pcBoardOut(pc, 0x61, i8255Output(&pc->m.ppi, 1) | 3);
		pc->m.speaker.beep = 4;
		return;
	case 8: column -= column > 0; break;
	case 10: row++; break;
	case 13: column = 0; break;
	default: {
		uint32_t const at = pcCell(pc, page, row, column);
		if (isText(bda8(pc, 0x49))) {
			pcWrite8(pc, at, character);
		} else {
			draw(pc, at, character, color, 0);
		}
		if (++column >= columns(pc)) {
			column = 0;
			row++;
		}
		break;
	}
	}
	if (row > last) {
		row = last;
		uint8_t const fill = isText(bda8(pc, 0x49)) ? pcRead8(pc, pcCell(pc, page, last, column) + 1) : 0;
		scroll(pc, 1, false, fill, 0, (uint16_t) (last << 8 | (columns(pc) - 1)));
	}
	setCursor(pc, page, (uint16_t) (row << 8 | column));
}

void pcType(struct Pc* pc, uint8_t character) { teletype(pc, character, 3); }

// --- DOS's screen: ESC [, numbers with semicolons between them, and a letter

static void colors(struct PcDos* d) {
	static uint8_t const order[8] = { 0, 4, 2, 6, 1, 5, 3, 7 };      // (theirs has red first, the PC's blue)
	unsigned const count = d->codeCount < sizeof(d->codes) ? d->codeCount + 1u : sizeof(d->codes);
	uint8_t c = d->colored ? d->color : 7;
	for (unsigned n = 0; n < count; n++) {
		unsigned const code = d->codes[n];
		if (code == 0) {
			c = 7;
		} else if (code == 1) {
			c |= 8;
		} else if (code == 5) {
			c |= 0x80;
		} else if (code == 7) {
			c = (uint8_t) ((c & 0x88) | (c & 7) << 4 | (c >> 4 & 7));
		} else if (code == 8) {
			c = (uint8_t) ((c & 0xf0) | (c >> 4 & 7));
		} else if (code >= 30 && code <= 37) {
			c = (uint8_t) ((c & 0xf8) | order[code - 30]);
		} else if (code >= 40 && code <= 47) {
			c = (uint8_t) ((c & 0x8f) | order[code - 40] << 4);
		}
	}
	d->color = c;
	d->colored = 1;
}

static void control(struct Pc* pc, uint8_t letter) {
	struct PcDos* const d = &pc->m.dos;
	unsigned const page = bda8(pc, 0x62), last = lastRow(pc), most = columns(pc) - 1;
	unsigned const first = d->codes[0], by = first ? first : 1, second = d->codeCount ? d->codes[1] : 0;
	unsigned row = cursorOf(pc, page) >> 8, column = cursorOf(pc, page) & 0xff;
	uint8_t const fill = !isText(bda8(pc, 0x49)) ? 0 : d->colored ? d->color : 7;
	switch (letter) {
	case 'H': case 'f':
		row = by - 1;
		column = second ? second - 1 : 0;
		break;
	case 'A': row = row > by ? row - by : 0; break;
	case 'B': row += by; break;
	case 'C': column += by; break;
	case 'D': column = column > by ? column - by : 0; break;
	case 's': d->place = (uint16_t) (row << 8 | column); return;
	case 'u':
		row = d->place >> 8;
		column = d->place & 0xff;
		break;
	case 'J':
		// (ANSI.SYS always clears all of it)
		scroll(pc, 0, false, fill, 0, (uint16_t) (last << 8 | most));
		row = column = 0;
		break;
	case 'K': scroll(pc, 0, false, fill, (uint16_t) (row << 8 | column), (uint16_t) (row << 8 | most)); return;
	case 'm': colors(d); return;
	default: return;                 // (modes, keys and questions: nothing is done)
	}
	setCursor(pc, page, (uint16_t) ((row < last ? row : last) << 8 | (column < most ? column : most)));
}

void pcConsole(struct Pc* pc, uint8_t character) {
	struct PcDos* const d = &pc->m.dos;
	if (d->code == 2) {
		if (character >= '0' && character <= '9') {
			if (d->codeCount < sizeof(d->codes)) {
				unsigned const number = d->codes[d->codeCount] * 10u + character - '0';
				d->codes[d->codeCount] = (uint8_t) (number < 255 ? number : 255);
			}
		} else if (character == ';') {
			d->codeCount += d->codeCount < sizeof(d->codes);
		} else if (character != '=' && character != '?') {
			d->code = 0;
			control(pc, character);
		}
		return;
	}
	if (d->code == 1) {
		d->code = character == '[' ? 2 : 0;
		if (d->code) {
			d->codeCount = 0;
			memset(d->codes, 0, sizeof(d->codes));
			return;
		}
		pcType(pc, 27);              // (an arrow to the left, as it was)
	}
	if (character == 27) {
		d->code = 1;
		return;
	}
	if (d->colored && character != 7 && character != 8 && character != 10 && character != 13 && isText(bda8(pc, 0x49))) {
		unsigned const page = bda8(pc, 0x62), at = cursorOf(pc, page);
		pcWrite8(pc, pcCell(pc, page, at >> 8, at & 0xff) + 1, d->color);
	}
	teletype(pc, character, d->colored ? d->color & 15 : 3);
}

uint8_t pcDot(struct Pc* pc, unsigned page, unsigned x, unsigned y, int color) {
	if (isLinear(bda8(pc, 0x49))) {
		uint8_t* const at = linear(pc, y * 320 + x);
		uint8_t const was = *at;
		*at = color >= 0 ? (uint8_t) color : was;
		return was;
	}
	if (isPlanar(bda8(pc, 0x49))) {
		uint32_t const at = page * bda16(pc, 0x4c) + y * columns(pc) + (x >> 3), was = planes(pc, at), bit = (0x80u >> (x & 7)) * 0x01010101u;
		if (color >= 0) {
			uint32_t const bits = pcPlanes((unsigned) color) & bit;
			setPlanes(pc, at, color & 0x80 ? was ^ bits : (was & ~bit) | bits);
		}
		uint32_t const seen = was >> (7 - (x & 7)) & 0x01010101u;
		return (uint8_t) ((seen | seen >> 7 | seen >> 14 | seen >> 21) & 15);
	}
	uint8_t const mode = bda8(pc, 0x49);
	if (mode == 10) {
		uint32_t const at = PC_CGA + (((y >> 2) * 160 + (x >> 3) * 2) & 0x1fff) + (y & 3) * 0x2000, bit = 0x80 >> (x & 7);
		uint8_t const low = pcRead8(pc, at), high = pcRead8(pc, at + 1), was = (uint8_t) ((low & bit ? 1 : 0) | (high & bit ? 2 : 0));
		if (color >= 0) {
			unsigned const value = ((unsigned) color ^ (color & 0x80 ? was : 0)) & 3;
			pcWrite8(pc, at, (uint8_t) ((low & ~bit) | (value & 1 ? bit : 0)));
			pcWrite8(pc, at + 1, (uint8_t) ((high & ~bit) | (value & 2 ? bit : 0)));
		}
		return was;
	}
	if (isTandy(mode)) {
		uint32_t const at = PC_CGA + (mode == 8 ? (((y >> 1) * 80 + (x >> 1)) & 0x1fff) + (y & 1) * 0x2000 : (((y >> 2) * 160 + (x >> 1)) & 0x1fff) + (y & 3) * 0x2000);
		unsigned const shift = x & 1 ? 0 : 4;
		uint8_t const all = pcRead8(pc, at), was = all >> shift & 15;
		if (color >= 0) {
			unsigned const value = ((unsigned) color ^ (color & 0x80 ? was : 0)) & 15;
			pcWrite8(pc, at, (uint8_t) ((all & ~(15u << shift)) | value << shift));
		}
		return was;
	}
	bool const fine = mode == 6;
	uint32_t const at = PC_CGA + (((y >> 1) * 80 + (x >> (fine ? 3 : 2))) & 0x1fff) + (y & 1) * 0x2000;
	unsigned const shift = fine ? 7 - (x & 7) : (3 - (x & 3)) * 2, mask = fine ? 1 : 3;
	uint8_t const was = pcRead8(pc, at);
	if (color >= 0) {
		unsigned const bits = ((unsigned) color & mask) << shift;
		pcWrite8(pc, at, (uint8_t) (color & 0x80 ? was ^ bits : (was & ~(mask << shift)) | bits));
	}
	return (uint8_t) (was >> shift & mask);
}

// A string, each character with its attribute or all with one, the cursor moved after it or not
static void writeString(struct Pc* pc) {
	uint16_t const was = cursorOf(pc, BH);
	uint8_t const page = bda8(pc, 0x62), how = AL;
	setBda8(pc, 0x62, BH & 7);
	setCursor(pc, BH, DX);
	unsigned at = BP;
	for (unsigned n = 0; n < CX; n++) {
		uint8_t const character = get8(pc, SEG(X86_ES), at++), color = how & 2 ? get8(pc, SEG(X86_ES), at++) : BL;
		uint16_t const cursor = cursorOf(pc, BH);
		if (isText(bda8(pc, 0x49)) && character != 7 && character != 8 && character != 10 && character != 13) {
			pcWrite8(pc, pcCell(pc, BH, cursor >> 8, cursor & 0xff) + 1, color);
		}
		teletype(pc, character, color);
	}
	if (!(how & 1)) {
		setCursor(pc, BH, was);
	}
	setBda8(pc, 0x62, page);
}

// The EGA's fonts: the text modes' in its memory, the graphics modes' where INT 43h's vector says
static void fonts(struct Pc* pc) {
	uint16_t const segment = SEG(X86_ES), offset = BP;
	static uint8_t const rows[4] = { 0, 14, 25, 43 };
	unsigned const asked = (BL & 3) ? rows[BL & 3] : DL;
	switch (AL) {
	case 0x00: case 0x10: loadFont(pc, segment, offset, DX, CX, BH, BL); break;
	case 0x01: case 0x11: loadFont(pc, CARD, TALL_AT, 0, 256, 14, BL); break;
	case 0x02: case 0x12: loadFont(pc, CARD, LOW_AT, 0, 256, 8, BL); break;
	case 0x04: case 0x14: loadFont(pc, CARD, FULL_AT, 0, 256, 16, BL); break;
	case 0x03:
		pcBoardOut(pc, 0x3c4, 3);
		pcBoardOut(pc, 0x3c5, BL);
		return;
	case 0x20:
		put16(pc, 0, 0x1f * 4, offset);
		put16(pc, 0, 0x1f * 4 + 2, segment);
		return;
	case 0x21: graphicsFont(pc, segment, offset, CX, asked); return;
	case 0x22: graphicsFont(pc, CARD, TALL_AT, 14, asked); return;
	case 0x23: graphicsFont(pc, CARD, LOW_AT, 8, asked); return;
	case 0x24: graphicsFont(pc, CARD, FULL_AT, 16, asked); return;
	case 0x30: {
		static uint16_t const places[8] = { 0, 0, TALL_AT, LOW_AT, HIGH_AT, NONE_AT, FULL_AT, NONE_AT };
		unsigned const vector = BH == 0 ? 0x1f : 0x43;
		if (BH < (pcHasVga(pc) ? 8 : 6)) {
			BP = BH < 2 ? get16(pc, 0, vector * 4) : places[BH];
			setSegment(pc, X86_ES, BH < 2 ? get16(pc, 0, vector * 4 + 2) : CARD);
		}
		CX = bda16(pc, 0x85);
		DL = bda8(pc, 0x84);
		return;
	}
	default: return;
	}
	if (AL & 0x10 && isText(bda8(pc, 0x49))) {
		setTall(pc, AL == 0x10 ? BH : AL == 0x11 ? 14 : AL == 0x14 ? 16 : 8);
	}
}

static void vgaPalette(struct Pc* pc) {
	struct PcEga const* const e = &pc->m.ega;
	bool const sixteens = e->attribute[16] & 0x80;
	switch (AL) {
	case 0x07: BH = e->attribute[BL & 31]; break;
	case 0x08: BH = e->attribute[17]; break;
	case 0x09:
		for (unsigned n = 0; n < 17; n++) {
			put8(pc, SEG(X86_ES), DX + n, e->attribute[n < 16 ? n : 17]);
		}
		break;
	case 0x10: {
		uint32_t const rgb = (uint32_t) (DH & 63) << 16 | (uint32_t) (CH & 63) << 8 | (CL & 63);
		setDac(pc, BL, bda8(pc, 0x89) & 2 ? gray(rgb) : rgb);
		break;
	}
	case 0x12:
		for (unsigned n = 0; n < CX && n < 256; n++) {
			uint32_t const rgb = (uint32_t) (get8(pc, SEG(X86_ES), DX + n * 3) & 63) << 16 | (uint32_t) (get8(pc, SEG(X86_ES), DX + n * 3 + 1) & 63) << 8 |
				(get8(pc, SEG(X86_ES), DX + n * 3 + 2) & 63);
			setDac(pc, (uint8_t) (BX + n), bda8(pc, 0x89) & 2 ? gray(rgb) : rgb);
		}
		break;
	case 0x13:
		if (BL == 0) {
			setPalette(pc, 16, (uint8_t) ((e->attribute[16] & 0x7f) | (BH & 1) << 7));
		} else if (BL == 1) {
			setPalette(pc, 20, (uint8_t) (sixteens ? BH & 15 : (BH & 3) << 2));
		}
		break;
	case 0x15: {
		uint8_t const* const c = e->dac[BL];
		DH = c[0], CH = c[1], CL = c[2];
		break;
	}
	case 0x17:
		for (unsigned n = 0; n < CX * 3u && n < 768; n++) {
			put8(pc, SEG(X86_ES), DX + n, e->dac[(BX + n / 3) & 255][n % 3]);
		}
		break;
	case 0x18: pcBoardOut(pc, 0x3c6, BL); break;
	case 0x19: BL = e->dacMask; break;
	case 0x1a:
		BL = sixteens;
		BH = sixteens ? e->attribute[20] & 15 : e->attribute[20] >> 2 & 3;
		break;
	case 0x1b:
		for (unsigned n = 0; n < CX && n < 256; n++) {
			setDac(pc, (uint8_t) (BX + n), gray(getDac(pc, (uint8_t) (BX + n))));
		}
		break;
	default: break;
	}
}

// The Tandy's, as the PCjr's BIOS has it
static void tandyPalette(struct Pc* pc) {
	switch (AL) {
	case 0: tandy(pc, (BL & 15) | 16, BH & 15); break;
	case 1: tandy(pc, 2, BH & 15); break;
	case 2:
		for (uint8_t n = 0; n < 17; n++) {
			tandy(pc, n < 16 ? n | 16 : 2, get8(pc, SEG(X86_ES), DX + n) & 15);
		}
		break;
	case 3:
		setBda8(pc, 0x65, (uint8_t) ((bda8(pc, 0x65) & ~0x20) | (BL & 1) << 5));
		pcBoardOut(pc, 0x3d8, bda8(pc, 0x65));
		break;
	default: break;
	}
	pcBoardOut(pc, 0x3da, 0);
}

static void palette(struct Pc* pc) {
	switch (AL) {
	case 0: setPalette(pc, BL & 31, BH); break;
	case 1: setPalette(pc, 17, BH); break;
	case 2:
		for (uint8_t n = 0; n < 17; n++) {
			setPalette(pc, n < 16 ? n : 17, get8(pc, SEG(X86_ES), DX + n));
		}
		break;
	case 3: setPalette(pc, 16, (uint8_t) ((pc->m.ega.attribute[16] & ~8) | (BL & 1) << 3)); break;
	default:
		if (pcHasVga(pc)) {
			vgaPalette(pc);
		}
		break;
	}
}

// What the VGA's BIOS tells of the mode, 64 bytes
static void describe(struct Pc* pc) {
	uint8_t out[64] = { CAN_AT & 0xff, CAN_AT >> 8, CARD & 0xff, CARD >> 8 };
	struct PcEga const* const e = &pc->m.ega;
	uint8_t const mode = bda8(pc, 0x49), maps = e->sequencer[3];
	for (unsigned n = 0; n < 30; n++) {
		out[4 + n] = bda8(pc, 0x49 + n);
	}
	unsigned const colors = isLinear(mode) ? 256 : mode == 6 || mode == 17 ? 2 : mode == 4 || mode == 5 ? 4 : 16, size = bda16(pc, 0x4c);
	unsigned const pages = isText(mode) ? 8 : mode < 7 || mode > 16 ? 1 : 0x10000 / size;
	unsigned const lines = isText(mode) ? textLines(pc) : mode == 16 ? 350 : mode == 17 || mode == 18 ? 480 : 200;
	out[0x22] = bda8(pc, 0x84);
	out[0x23] = bda8(pc, 0x85);
	out[0x25] = 8;
	out[0x27] = (uint8_t) colors;
	out[0x28] = (uint8_t) (colors >> 8);
	out[0x29] = (uint8_t) (pages < 8 ? pages : 8);
	out[0x2a] = lines == 480 ? 3 : lines == 400 ? 2 : lines == 350;
	out[0x2b] = (maps & 3) | (maps >> 2 & 4);
	out[0x2c] = (maps >> 2 & 3) | (maps >> 3 & 4);
	out[0x2d] = (uint8_t) (1 | (bda8(pc, 0x89) & 2) | (bda8(pc, 0x89) & 8) | !(bda8(pc, 0x87) & 1) << 4 | (e->attribute[16] >> 3 & 1) << 5);
	out[0x31] = 3;
	out[0x33] = 4;
	for (unsigned n = 0; n < sizeof(out); n++) {
		put8(pc, SEG(X86_ES), DI + n, out[n]);
	}
}

// Choices for the VGA's next modes, and others' of the kind
static void choose(struct Pc* pc) {
	uint8_t const flags = bda8(pc, 0x89);
	switch (BL) {
	case 0x30:
		if (AL > 2) {
			return;
		}
		setBda8(pc, 0x89, (uint8_t) ((flags & ~0x90) | (AL == 0 ? 0x80 : AL == 2 ? 0x10 : 0)));
		break;
	case 0x31: setBda8(pc, 0x89, (uint8_t) ((flags & ~8) | (AL & 1) << 3)); break;
	case 0x32: pcBoardOut(pc, 0x3c2, (uint8_t) ((pc->m.ega.misc & ~2) | !(AL & 1) << 1)); break;
	case 0x33: setBda8(pc, 0x89, (uint8_t) ((flags & ~2) | !(AL & 1) << 1)); break;
	case 0x34: setBda8(pc, 0x87, (uint8_t) ((bda8(pc, 0x87) & ~1) | (AL & 1))); break;
	case 0x36:
		pcBoardOut(pc, 0x3c4, 1);
		pcBoardOut(pc, 0x3c5, (uint8_t) ((pc->m.ega.sequencer[1] & ~0x20) | (AL & 1) << 5));
		break;
	default: return;
	}
	AL = 0x12;
}

void pcVideo(struct Pc* pc) {
	uint8_t const mode = bda8(pc, 0x49);
	switch (AH) {
	case 0x00:
		pcSetMode(pc, AL);
		pcMouseMode(pc);
		break;
	case 0x01:
		setBda16(pc, 0x60, CX);
		shapeCursor(pc, CX);
		break;
	case 0x02: setCursor(pc, BH, DX); break;
	case 0x03:
		DX = cursorOf(pc, BH);
		CX = bda16(pc, 0x60);
		break;
	case 0x04: AH = 0; break;        // no light pen
	case 0x05:
		if (AL >= 0x80) {
			if (pcHasTandy(pc)) {
				// Which 16 KB are shown, and which written
				unsigned page = pc->m.cga.page;
				page = AL & 2 ? (page & ~7u) | (BH & 7) : page;
				page = AL & 1 ? (page & ~0x38u) | (BL & 7) << 3 : page;
				pcBoardOut(pc, 0x3df, (uint8_t) page);
				BX = (uint16_t) ((page & 7) << 8 | (page >> 3 & 7));
			}
		} else if (isText(mode)) {
			setBda8(pc, 0x62, AL & 7);
			setBda16(pc, 0x4e, (uint16_t) ((AL & 7) * bda16(pc, 0x4c)));
			crtc16(pc, 12, bda16(pc, 0x4e) / 2u);
			setCursor(pc, AL, cursorOf(pc, AL));
		} else if (isPlanar(mode)) {
			setBda8(pc, 0x62, AL & 7);
			setBda16(pc, 0x4e, (uint16_t) ((AL & 7) * bda16(pc, 0x4c)));
			crtc16(pc, 12, bda16(pc, 0x4e));
		}
		break;
	case 0x06: case 0x07: scroll(pc, AL, AH == 7, BH, CX, DX); break;
	case 0x08: {
		uint16_t const cursor = cursorOf(pc, BH);
		uint32_t const at = pcCell(pc, BH, cursor >> 8, cursor & 0xff);
		if (isText(mode)) {
			AL = pcRead8(pc, at);
			AH = pcRead8(pc, at + 1);
		} else {
			AL = recognize(pc, at);
		}
		break;
	}
	case 0x09: case 0x0a: {
		uint16_t const cursor = cursorOf(pc, BH);
		unsigned row = cursor >> 8, column = cursor & 0xff;
		unsigned const most = isText(mode) ? PC_CGA_SIZE / 2 : 60 * 80;
		for (unsigned n = 0; n < CX && n < most; n++) {
			uint32_t const at = pcCell(pc, BH, row, column);
			if (isText(mode)) {
				pcWrite8(pc, at, AL);
				if (AH == 9) {
					pcWrite8(pc, at + 1, BL);
				}
			} else {
				draw(pc, at, AL, BL, AH == 9 ? BH : 0);
			}
			if (++column >= columns(pc)) {
				column = 0;
				row++;
			}
		}
		break;
	}
	case 0x0b: {
		uint8_t const color = bda8(pc, 0x66);
		setColor(pc, BH ? (uint8_t) ((color & ~0x20) | (BL & 1) << 5) : (uint8_t) ((color & 0x20) | (BL & 0x1f)));
		break;
	}
	case 0x0c: pcDot(pc, BH, CX, DX, AL); break;
	case 0x0d: AL = pcDot(pc, BH, CX, DX, -1); break;
	case 0x0e: teletype(pc, AL, BL); break;
	case 0x0f:
		AL = mode;
		AH = (uint8_t) columns(pc);
		BH = bda8(pc, 0x62);
		break;
	case 0x10: case 0x11: case 0x12:
		// (Without the card they're left as they were, by which programs tell)
		if (pcHasEga(pc) && AH == 0x10) {
			palette(pc);
		} else if (pcHasTandy(pc) && AH == 0x10) {
			tandyPalette(pc);
		} else if (pcHasEga(pc) && AH == 0x11) {
			fonts(pc);
		} else if (pcHasEga(pc) && BL == 0x10) {
			BX = 0x0003;                 // colour, 256 KB
			CX = PC_EGA_SWITCHES;
		} else if (pcHasVga(pc) && AH == 0x12) {
			choose(pc);
		}
		break;
	case 0x1a:
		if (pcHasVga(pc) && AL < 2) {
			BX = AL ? BX : 0x0008;       // a VGA with a colour display, and no other
			AL = 0x1a;
		}
		break;
	case 0x1b:
		if (pcHasVga(pc) && !BX) {
			describe(pc);
			AL = 0x1b;
		}
		break;
	case 0x13: writeString(pc); break;
	case 0x1c:
		if (pcHasVga(pc) && AL < 3 && CX & 7) {
			if (!AL) {
				BX = (uint16_t) (pcVideoStateSize(CX & 7) / 64);
			} else {
				pcVideoState(pc, CX & 7, AL == 2);
			}
			AL = 0x1c;
		}
		break;
	case 0x4f: pcVesa(pc); break;
	default: break;
	}
}
