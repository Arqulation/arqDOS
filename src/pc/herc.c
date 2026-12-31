/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// The Hercules Graphics Card, a 6845 character at a time: 9 dots of its 16.257 MHz with text, 16 with graphics. Text is the
// Monochrome Display Adapter's, from IBM's Technical Reference; the rest from the ports in Ralf Brown's Interrupt List.
//
// Not here: the light pen, the printer port, and the later cards' characters in RAM.

#include "pc.h"

#include <string.h>

enum {
	MODE_GRAPHICS = 0x02, MODE_ON = 0x08, MODE_BLINK = 0x20, MODE_SECOND = 0x80,
	ALLOW_GRAPHICS = 0x01, ALLOW_SECOND = 0x02,
	WIDTH = PC_WIDTH_MOST, HEIGHT = 350, SIZE = WIDTH * HEIGHT,
	PART = 59609, DOT = 52500,       // 16.257 MHz's dots in the crystal's clocks
};
// A dot. The picture being drawn has them in its bytes' lower halves, and the finished one in the upper: at 50 a second the first frame after
// a state is loaded often finishes none, and shows that
enum { DARK, PLAIN, BRIGHT, DOTS = 3, FINISHED = 4 };

static inline bool isGraphics(const struct PcHerc* h) { return h->mode & MODE_GRAPHICS; }
static inline unsigned wide(const struct PcHerc* h) { return isGraphics(h) ? 16 : 9; }

static void character(const struct Pc* pc, const struct PcHerc* h, uint8_t out[16]) {
	uint8_t const* const memory = pc->ram + PC_HERC;
	if (isGraphics(h)) {
		// Four lines' in turn, 8 KB from each other
		uint8_t const* const at = memory + ((h->mode & MODE_SECOND ? 0x8000 : 0) | (h->crtc.line & 3) << 13 | (h->crtc.ma << 1 & 0x1ffe));
		unsigned const bits = (unsigned) at[0] << 8 | at[1];
		for (unsigned n = 0; n < 16; n++) {
			out[n] = bits >> (15 - n) & 1 ? PLAIN : DARK;
		}
		return;
	}
	uint8_t const* const at = memory + (h->crtc.ma << 1 & 0xffe);
	uint8_t const attribute = at[1], letter = at[0];
	uint8_t bits = h->crtc.line < 14 ? pcFontTall[letter][h->crtc.line] : 0;
	// (The boxes' and blocks' ninth dot is as their eighth)
	unsigned dots = (unsigned) bits << 1 | (letter >= 0xc0 && letter < 0xe0 ? bits & 1 : 0);
	uint8_t front = attribute & 8 ? BRIGHT : PLAIN, back = DARK;
	bool const blinks = h->mode & MODE_BLINK;
	if ((attribute & 0x77) == 0x70) {
		// (The other way about; without blinking the highest bit is for a bright background)
		back = !blinks && attribute & 0x80 ? BRIGHT : PLAIN;
		front = DARK;
	} else if (!(attribute & 0x77)) {
		front = DARK;
	} else if ((attribute & 7) == 1 && h->crtc.line == 12) {
		dots = 0x1ff;
	}
	if (blinks && attribute & 0x80 && h->frames & 16) {
		dots = 0;
	}
	if (h->crtc.cursor && !(h->frames & 8)) {
		dots = 0x1ff;
		front = front == DARK && back == DARK ? PLAIN : front;
	}
	for (unsigned n = 0; n < 9; n++) {
		out[n] = dots >> (8 - n) & 1 ? front : back;
	}
}

static void show(struct Pc* pc, unsigned half) {
	static uint32_t const phosphors[PC_PHOSPHORS][3] = {
		{ 0x000000, 0x00b428, 0x32ff64 }, { 0x000000, 0xc87800, 0xffb428 }, { 0x000000, 0xaaaaaa, 0xffffff },
	};
	uint32_t const* const colors = phosphors[pc->phosphor < PC_PHOSPHORS ? pc->phosphor : 0];
	uint8_t const* const from = pc->ram + pcDrawn(pc);
	pc->width = WIDTH;
	pc->height = HEIGHT;
	pc->shownAs = 0;
	for (unsigned n = 0; n < SIZE; n++) {
		unsigned const dot = from[n] >> half & DOTS;
		pc->picture[n] = colors[dot < 3 ? dot : 0];
	}
}

static void nextPicture(struct Pc* pc) {
	struct PcHerc* const h = &pc->m.herc;
	h->frames++;
	show(pc, 0);
	// (What the next one doesn't draw is dark)
	uint32_t const at = pcDrawn(pc);
	for (uint32_t n = 0; n < SIZE; n++) {
		pc->ram[at + n] = (uint8_t) ((pc->ram[at + n] & DOTS) << FINISHED | DARK);
	}
	for (uint32_t n = 0; n < SIZE; n += 1u << PC_PAGE) {
		pcTouch(pc, at + n);
	}
	pcTouch(pc, at + SIZE - 1);
	h->y = 0;
	h->drew = 0;
}

void pcHercRun(struct Pc* pc, uint64_t to) {
	struct PcHerc* const h = &pc->m.herc;
	for (;;) {
		unsigned const width = wide(h);
		uint32_t const part = h->part + width * DOT;
		if (h->run + part / PART > to) {
			return;
		}
		h->run += part / PART;
		h->part = part % PART;
		uint8_t const hsync = h->crtc.hsync, vsync = h->crtc.vsync;
		mc6845Step(&h->crtc);
		if (h->crtc.hsync && !hsync) {
			h->y = (uint16_t) (h->y + h->drew);
			h->x = h->drew = 0;
		}
		if (h->crtc.vsync && !vsync) {
			nextPicture(pc);
		}
		h->lit = 0;
		if (!h->crtc.de) {
			continue;
		}
		h->drew = 1;
		uint8_t dots[16];
		character(pc, h, dots);
		// The picture in the middle, from its first dot and line: the display's knobs are for that
		unsigned const all = h->crtc.regs[1] * width, lines = h->crtc.regs[6] * (h->crtc.regs[9] + 1u);
		unsigned const x = h->x + (all < WIDTH ? (WIDTH - all) / 2 : 0), y = h->y + (lines < HEIGHT ? (HEIGHT - lines) / 2 : 0);
		h->x = (uint16_t) (h->x + (h->x < 4096 ? width : 0));
		if (h->mode & MODE_ON && x < WIDTH && y < HEIGHT) {
			uint8_t* const to = pc->ram + pcDrawn(pc) + y * WIDTH + x;
			for (unsigned n = 0, most = x + width <= WIDTH ? width : WIDTH - x; n < most; n++) {
				to[n] = (uint8_t) ((to[n] & DOTS << FINISHED) | dots[n]);
			}
			h->lit = dots[width - 1] != DARK;
		}
	}
}

uint8_t pcHercIn(struct Pc* pc, unsigned port) {
	struct PcHerc const* const h = &pc->m.herc;
	switch (port & 15) {
	case 1: case 3: case 5: case 7: return mc6845Read(&h->crtc);
	// (The highest bit is this card's, by which programs tell it from IBM's: low in the vertical sync)
	case 10: return (uint8_t) ((h->crtc.vsync ? 0 : 0x80) | h->lit << 3 | h->crtc.hsync);
	default: return 0xff;
	}
}

void pcHercOut(struct Pc* pc, unsigned port, uint8_t data) {
	struct PcHerc* const h = &pc->m.herc;
	switch (port & 15) {
	case 0: case 2: case 4: case 6: mc6845Address(&h->crtc, data); break;
	case 1: case 3: case 5: case 7: mc6845Write(&h->crtc, data); break;
	case 8:
		h->mode = data & (MODE_ON | MODE_BLINK | (h->allowed & ALLOW_GRAPHICS ? MODE_GRAPHICS : 0) | (h->allowed & ALLOW_SECOND ? MODE_SECOND : 0));
		break;
	case 15: h->allowed = data & 3; break;
	default: break;
	}
}

void pcHercPower(struct Pc* pc) { mc6845Power(&pc->m.herc.crtc, MC6845_MC6845); }

void pcHercLoaded(struct Pc* pc) {
	struct PcHerc* const h = &pc->m.herc;
	mc6845Loaded(&h->crtc);
	h->mode &= MODE_ON | MODE_BLINK | MODE_GRAPHICS | MODE_SECOND;
	h->allowed &= 3;
	h->lit = h->lit != 0;
	h->drew = h->drew != 0;
	h->part %= PART;
	h->x &= 8191;
	h->y &= 4095;
	memset(h->reserved, 0, sizeof(h->reserved));
	if (h->run > pc->m.clock || pc->m.clock - h->run >= 32) {
		h->run = pc->m.clock;
	}
}

void pcHercPicture(struct Pc* pc) {
	uint8_t const* const from = pc->ram + pcDrawn(pc);
	unsigned any = 0;
	for (unsigned n = 0; n < SIZE; n++) {
		any |= from[n] >> FINISHED;
	}
	if (any) {                       // (a state from before has none)
		show(pc, FINISHED);
	}
}
