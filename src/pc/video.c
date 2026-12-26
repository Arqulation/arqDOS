/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// INT 10h, the BIOS's video services, for the CGA's modes

#include "service.h"

static bool isText(uint8_t mode) { return mode < 4 || mode == 7; }
static unsigned columns(const struct Pc* pc) { return bda16(pc, 0x4a); }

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

static void setColor(struct Pc* pc, uint8_t color) {
	setBda8(pc, 0x66, color);
	pcBoardOut(pc, 0x3d9, color);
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

// Where a character is in the card's memory: its two bytes, or its first row of dots
static uint32_t cell(const struct Pc* pc, unsigned page, unsigned row, unsigned column) {
	uint8_t const mode = bda8(pc, 0x49);
	if (isText(mode)) {
		return PC_CGA + (((page & 7) * bda16(pc, 0x4c) + (row * columns(pc) + column) * 2) & (PC_CGA_SIZE - 1));
	}
	return PC_CGA + ((row * 320 + column * (mode == 6 ? 1u : 2u)) & 0x1fff);
}
static uint32_t dots(uint32_t cell, unsigned line) { return cell + (line >> 1) * 80 + (line & 1) * 0x2000; }

static uint8_t glyph(const struct Pc* pc, uint8_t character, unsigned line) {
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
	uint8_t bits[8];
	for (unsigned line = 0; line < 8; line++) {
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
		while (line < 8 && glyph(pc, (uint8_t) character, line) == bits[line]) {
			line++;
		}
		if (line == 8) {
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
	for (unsigned line = 0; line < 8; line++) {
		pcWrite8(pc, dots(at, line), fill);
		if (bda8(pc, 0x49) != 6) {
			pcWrite8(pc, dots(at, line) + 1, fill);
		}
	}
}

static void copy(struct Pc* pc, uint32_t to, uint32_t from) {
	bool const text = isText(bda8(pc, 0x49));
	for (unsigned line = 0; line < (text ? 1 : 8); line++) {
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
	unsigned const bottom = to >> 8 < 24 ? to >> 8 : 24, right = (to & 0xff) < columns(pc) ? to & 0xff : columns(pc) - 1;
	if (top > bottom || left > right) {
		return;
	}
	unsigned const height = bottom - top + 1;
	rows = rows && rows < height ? rows : height;
	for (unsigned n = 0; n < height; n++) {
		unsigned const row = down ? bottom - n : top + n;
		for (unsigned column = left; column <= right; column++) {
			if (n + rows < height) {
				copy(pc, cell(pc, page, row, column), cell(pc, page, down ? row - rows : row + rows, column));
			} else {
				blank(pc, cell(pc, page, row, column), fill);
			}
		}
	}
}

static void teletype(struct Pc* pc, uint8_t character, uint8_t color) {
	unsigned const page = bda8(pc, 0x62);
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
		uint32_t const at = cell(pc, page, row, column);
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
	if (row > 24) {
		row = 24;
		uint8_t const fill = isText(bda8(pc, 0x49)) ? pcRead8(pc, cell(pc, page, 24, column) + 1) : 0;
		scroll(pc, 1, false, fill, 0, (uint16_t) (24 << 8 | (columns(pc) - 1)));
	}
	setCursor(pc, page, (uint16_t) (row << 8 | column));
}

void pcType(struct Pc* pc, uint8_t character) { teletype(pc, character, 3); }

static uint8_t dot(struct Pc* pc, unsigned x, unsigned y, int color) {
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

void pcVideo(struct Pc* pc) {
	uint8_t const mode = bda8(pc, 0x49);
	switch (AH) {
	case 0x00: pcSetMode(pc, AL); break;
	case 0x01:
		setBda16(pc, 0x60, CX);
		crtc16(pc, 10, CX);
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
		}
		break;
	case 0x06: case 0x07: scroll(pc, AL, AH == 7, BH, CX, DX); break;
	case 0x08: {
		uint16_t const cursor = cursorOf(pc, BH);
		uint32_t const at = cell(pc, BH, cursor >> 8, cursor & 0xff);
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
		unsigned const most = isText(mode) ? PC_CGA_SIZE / 2 : 25 * 80;
		for (unsigned n = 0; n < CX && n < most; n++) {
			uint32_t const at = cell(pc, BH, row, column);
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
	case 0x0c: dot(pc, CX, DX, AL); break;
	case 0x0d: AL = dot(pc, CX, DX, -1); break;
	case 0x0e: teletype(pc, AL, BL); break;
	case 0x0f:
		AL = mode;
		AH = (uint8_t) columns(pc);
		BH = bda8(pc, 0x62);
		break;
	default: break;                  // (left as it was, by which programs tell that there's no EGA or VGA)
	}
}
