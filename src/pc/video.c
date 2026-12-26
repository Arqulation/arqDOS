/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// INT 10h, the BIOS's video services, for the CGA's modes and the EGA's with an Enhanced Color Display

#include "service.h"

#include <string.h>

// The EGA's ROM: the fonts at places of our own, and the letters programs look for
enum { CARD = PC_CARD_ROM >> 4, TALL_AT = 0x0200, LOW_AT = 0x1000, HIGH_AT = LOW_AT + 128 * 8, NONE_AT = 0x1800 };

void pcCardRom(uint8_t* rom) {
	memset(rom, 0, PC_CARD_ROM_SIZE);
	static uint8_t const start[] = { 0x55, 0xaa, PC_CARD_ROM_SIZE / 512, 0xcb };   // (retf)
	memcpy(rom, start, sizeof(start));
	memcpy(rom + 0x1e, "IBM COMPATIBLE", 14);
	memcpy(rom + TALL_AT, pcFontTall, sizeof(pcFontTall));
	memcpy(rom + LOW_AT, pcFont, sizeof(pcFont));
}

static bool isText(uint8_t mode) { return mode < 4 || mode == 7; }
static bool isPlanar(uint8_t mode) { return mode >= 13; }
static unsigned columns(const struct Pc* pc) { return bda16(pc, 0x4a); }
static unsigned lastRow(const struct Pc* pc) { return pcHasEga(pc) ? bda8(pc, 0x84) : 24; }
static unsigned tall(const struct Pc* pc) { return pcHasEga(pc) ? bda16(pc, 0x85) & 31 : 8; }

static void crtc(struct Pc* pc, uint8_t reg, uint8_t data) {
	pcBoardOut(pc, 0x3d4, reg);
	pcBoardOut(pc, 0x3d5, data);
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
	pcBoardOut(pc, 0x3d9, color);
}

static uint32_t inEga(uint32_t offset) { return PC_EGA + (offset & 0xffff) * 4; }

// Characters' dots put in the second plane, where each has room for 32 lines
static void loadFont(struct Pc* pc, uint16_t segment, uint16_t offset, unsigned first, unsigned count, unsigned high, unsigned block) {
	for (unsigned n = 0; n < count && first + n < 256; n++) {
		for (unsigned line = 0; line < high && line < 32; line++) {
			uint32_t const at = inEga((block & 3) << 14 | (first + n) << 5 | line) + 2;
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
		if (start & 0x20) {
			start = end = 31;            // (hidden: a line no character has)
		} else {
			end = end + 1 < high ? end + 1 : 0;
		}
	}
	crtc(pc, 10, (uint8_t) start);
	crtc(pc, 11, (uint8_t) end);
}

// Another height for the text mode's characters
static void setTall(struct Pc* pc, unsigned high) {
	if (high < 1 || high > 32) {
		return;
	}
	unsigned const rows = PC_HEIGHT_MOST / high, lines = rows * high - 1;
	crtc(pc, 9, (uint8_t) (high - 1));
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

static void setEgaMode(struct Pc* pc, uint8_t mode, bool keep) {
	// IBM's values with an Enhanced Color Display and all the memory
	enum { TEXT_40, TEXT_80, FOUR, TWO, LOW, WIDE, HIGH };
	static struct { uint8_t misc, sequencer[4], graphics[4], control, planes, crtc[25]; } const sets[] = {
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
	unsigned const set = mode < 2 ? TEXT_40 : mode < 4 ? TEXT_80 : mode < 6 ? FOUR : mode == 6 ? TWO : mode == 13 ? LOW : mode == 14 ? WIDE : HIGH;
	bool const text = isText(mode), high = set == TEXT_40 || set == TEXT_80 || set == HIGH;
	pc->m.ega.attributeData = 0;
	pcBoardOut(pc, 0x3c0, 0);
	pcBoardOut(pc, 0x3c4, 0);
	pcBoardOut(pc, 0x3c5, 1);
	for (uint8_t n = 0; n < 4; n++) {
		pcBoardOut(pc, 0x3c4, n + 1);
		pcBoardOut(pc, 0x3c5, sets[set].sequencer[n]);
	}
	pcBoardOut(pc, 0x3c2, sets[set].misc);
	pcBoardOut(pc, 0x3c4, 0);
	pcBoardOut(pc, 0x3c5, 3);
	for (uint8_t n = 0; n < 25; n++) {
		crtc(pc, n, sets[set].crtc[n]);
	}
	pcBoardOut(pc, 0x3da, 0);
	for (uint8_t n = 0; n < 9; n++) {
		pcBoardOut(pc, 0x3ce, n);
		pcBoardOut(pc, 0x3cf, n < 5 ? 0 : sets[set].graphics[n - 5]);
	}
	for (uint8_t n = 0; n < 16; n++) {
		uint8_t const plain = (uint8_t) ((n & 7) | (n & 8) << 1), rich = n == 6 ? 0x14 : n < 8 ? n : n | 0x30;
		setPalette(pc, n, set == TWO ? (n ? 0x17 : 0) : set == FOUR && n < 4 ? four[n] : set == FOUR && n < 7 ? (uint8_t) ((n - 3) * 2) : high ? rich : plain);
	}
	setPalette(pc, 16, sets[set].control);
	setPalette(pc, 17, 0);
	setPalette(pc, 18, sets[set].planes);
	setPalette(pc, 19, 0);
	if (!keep) {
		uint32_t const blank = text ? 0x0720 : 0;
		for (uint32_t at = PC_EGA; at < PC_EGA + PC_EGA_SIZE; at += 4) {
			memcpy(pc->ram + at, &blank, 4);
			pcTouch(pc, at);
		}
	}
	unsigned const wide = set == TEXT_40 || set == FOUR || set == LOW ? 40 : 80;
	setBda8(pc, 0x49, mode);
	setBda16(pc, 0x4a, (uint16_t) wide);
	setBda16(pc, 0x4c, set == TEXT_40 ? 0x800 : set == TEXT_80 ? 0x1000 : set == LOW ? 0x2000 : set == HIGH ? 0x8000 : 0x4000);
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
	graphicsFont(pc, CARD, high ? TALL_AT : LOW_AT, high ? 14 : 8, 25);
	setBda16(pc, 0x60, 0x0607);
	if (text) {
		loadFont(pc, CARD, TALL_AT, 0, 256, 14, 0);
		shapeCursor(pc, 0x0607);
	}
}

void pcSetMode(struct Pc* pc, uint8_t mode) {
	static uint8_t const timings[3][12] = {
		{ 0x38, 0x28, 0x2d, 0x0a, 0x1f, 6, 0x19, 0x1c, 2, 7, 6, 7 },
		{ 0x71, 0x50, 0x5a, 0x0a, 0x1f, 6, 0x19, 0x1c, 2, 7, 6, 7 },
		{ 0x38, 0x28, 0x2d, 0x0a, 0x7f, 6, 0x64, 0x70, 2, 1, 6, 7 },
	};
	static uint8_t const controls[7] = { 0x2c, 0x28, 0x2d, 0x29, 0x2a, 0x2e, 0x1e };
	bool const keep = mode & 0x80;
	mode &= 0x7f;
	if (pcHasEga(pc)) {
		if (mode < 7 || mode == 13 || mode == 14 || mode == 16) {
			setEgaMode(pc, mode, keep);
		}
		return;
	}
	if (mode > 6) {
		return;                      // (this card hasn't got it)
	}
	pcBoardOut(pc, 0x3d8, controls[mode] & ~8);
	for (uint8_t n = 0; n < 12; n++) {
		crtc(pc, n, timings[mode < 2 ? 0 : mode < 4 ? 1 : 2][n]);
	}
	crtc16(pc, 12, 0);
	crtc16(pc, 14, 0);
	for (unsigned n = 0; n < PC_CGA_SIZE && !keep; n++) {
		pcWrite8(pc, PC_CGA + n, mode < 4 && n & 1 ? 7 : mode < 4 ? ' ' : 0);
	}
	setBda8(pc, 0x49, mode);
	setBda16(pc, 0x4a, mode == 2 || mode == 3 || mode == 6 ? 80 : 40);
	setBda16(pc, 0x4c, mode < 2 ? 0x800 : mode < 4 ? 0x1000 : 0x4000);
	setBda16(pc, 0x4e, 0);
	for (unsigned n = 0; n < 8; n++) {
		setBda16(pc, 0x50 + n * 2, 0);
	}
	setBda16(pc, 0x60, 0x0607);
	setBda8(pc, 0x62, 0);
	setBda16(pc, 0x63, 0x3d4);
	setBda8(pc, 0x65, controls[mode]);
	setColor(pc, mode == 6 ? 0x3f : 0x30);
	pcBoardOut(pc, 0x3d8, controls[mode]);
}

// Where a character is in the card's memory: its two bytes, or its first row of dots. (With the planes, the address in each)
uint32_t pcCell(const struct Pc* pc, unsigned page, unsigned row, unsigned column) {
	uint8_t const mode = bda8(pc, 0x49);
	if (isText(mode)) {
		unsigned const size = pcHasEga(pc) ? 2 * PC_CGA_SIZE : PC_CGA_SIZE;
		return PC_CGA + (((page & 7) * bda16(pc, 0x4c) + (row * columns(pc) + column) * 2) & (size - 1));
	}
	if (isPlanar(mode)) {
		return page * bda16(pc, 0x4c) + row * columns(pc) * tall(pc) + column;
	}
	return PC_CGA + ((row * 320 + column * (mode == 6 ? 1u : 2u)) & 0x1fff);
}
static uint32_t dots(uint32_t cell, unsigned line) { return cell + (line >> 1) * 80 + (line & 1) * 0x2000; }

// The four planes at once, without the registers a program may have changed
static uint32_t planes(const struct Pc* pc, uint32_t offset) {
	uint32_t data;
	memcpy(&data, pc->ram + inEga(offset), 4);
	return data;
}
static void setPlanes(struct Pc* pc, uint32_t offset, uint32_t data) {
	memcpy(pc->ram + inEga(offset), &data, 4);
	pcTouch(pc, inEga(offset));
}

static uint8_t glyph(const struct Pc* pc, uint8_t character, unsigned line) {
	if (pcHasEga(pc) && (character < 128 || isPlanar(bda8(pc, 0x49)))) {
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

static void draw(struct Pc* pc, uint32_t at, uint8_t character, uint8_t color) {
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
static uint8_t recognize(const struct Pc* pc, uint32_t at) {
	uint8_t bits[32] = { 0 };
	bool const planar = isPlanar(bda8(pc, 0x49));
	unsigned const high = planar ? tall(pc) : 8;
	for (unsigned line = 0; line < high && planar; line++) {
		uint32_t const all = planes(pc, at + line * columns(pc));
		bits[line] = (uint8_t) (all | all >> 8 | all >> 16 | all >> 24);
	}
	for (unsigned line = 0; line < 8 && !planar; line++) {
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
	if (isText(bda8(pc, 0x49))) {
		pcWrite8(pc, at, ' ');
		pcWrite8(pc, at + 1, fill);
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
			draw(pc, at, character, color);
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

uint8_t pcDot(struct Pc* pc, unsigned page, unsigned x, unsigned y, int color) {
	if (isPlanar(bda8(pc, 0x49))) {
		uint32_t const at = page * bda16(pc, 0x4c) + y * columns(pc) + (x >> 3), was = planes(pc, at), bit = (0x80u >> (x & 7)) * 0x01010101u;
		if (color >= 0) {
			uint32_t const bits = pcPlanes((unsigned) color) & bit;
			setPlanes(pc, at, color & 0x80 ? was ^ bits : (was & ~bit) | bits);
		}
		uint32_t const seen = was >> (7 - (x & 7)) & 0x01010101u;
		return (uint8_t) ((seen | seen >> 7 | seen >> 14 | seen >> 21) & 15);
	}
	bool const fine = bda8(pc, 0x49) == 6;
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
	case 0x30: {
		static uint16_t const places[6] = { 0, 0, TALL_AT, LOW_AT, HIGH_AT, NONE_AT };
		unsigned const vector = BH == 0 ? 0x1f : 0x43;
		if (BH < 6) {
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
		setTall(pc, AL == 0x10 ? BH : AL == 0x11 ? 14 : 8);
	}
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
	default: break;
	}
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
		if (isText(mode)) {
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
		unsigned const most = isText(mode) ? PC_CGA_SIZE / 2 : 44 * 80;
		for (unsigned n = 0; n < CX && n < most; n++) {
			uint32_t const at = pcCell(pc, BH, row, column);
			if (isText(mode)) {
				pcWrite8(pc, at, AL);
				if (AH == 9) {
					pcWrite8(pc, at + 1, BL);
				}
			} else {
				draw(pc, at, AL, BL);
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
		} else if (pcHasEga(pc) && AH == 0x11) {
			fonts(pc);
		} else if (pcHasEga(pc) && BL == 0x10) {
			BX = 0x0003;                 // colour, 256 KB
			CX = PC_EGA_SWITCHES;
		}
		break;
	case 0x13: writeString(pc); break;
	default: break;
	}
}
