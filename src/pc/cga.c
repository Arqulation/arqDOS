/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// The Color/Graphics Monitor Adapter, from IBM's Technical Reference, a 6845 character at a time: 8 dots of the 14.318 MHz clock
// with 80 columns, 16 with 40 and in the graphics modes.
//
// Not here yet: the snow and the waits when the processor and the picture want the memory at once,
// the light pen, and the border around the picture.

#include "pc.h"

#include <string.h>

enum {
	MODE_80 = 0x01, MODE_GRAPHICS = 0x02, MODE_GRAY = 0x04, MODE_ON = 0x08, MODE_640 = 0x10, MODE_BLINK = 0x20,
	COLOR_BRIGHT = 0x10, COLOR_CYAN = 0x20,
	// Where the 640 by 200 are, by the syncs: IBM's settings put them there
	LEFT = 192, TOP = 38, LINE_BYTES = PC_WIDTH / 2,
	// The monitor starts a line or a picture by itself when no sync comes
	DOTS_MOST = 1024, LINES_MOST = 312,
};

uint32_t const pcColors[16] = {
	0x000000, 0x0000aa, 0x00aa00, 0x00aaaa, 0xaa0000, 0xaa00aa, 0xaa5500, 0xaaaaaa,
	0x555555, 0x5555ff, 0x55ff55, 0x55ffff, 0xff5555, 0xff55ff, 0xffff55, 0xffffff,
};

// Eight dots of two colours, by a byte's bits: four bits a dot, the first dot the lowest
static inline uint32_t dots(uint8_t bits, unsigned front, unsigned back) {
	uint32_t mask = 0;
	for (unsigned n = 0; n < 8; n++) {
		mask |= (bits >> (7 - n) & 1) * (15u << 4 * n);
	}
	return (mask & front * 0x11111111u) | (~mask & back * 0x11111111u);
}

// The same with each dot twice as wide
static inline void wide(uint32_t* out, uint8_t bits, unsigned front, unsigned back) {
	static uint8_t const twice[16] = {
		0x00, 0x03, 0x0c, 0x0f, 0x30, 0x33, 0x3c, 0x3f, 0xc0, 0xc3, 0xcc, 0xcf, 0xf0, 0xf3, 0xfc, 0xff,
	};
	out[0] = dots(twice[bits >> 4], front, back);
	out[1] = dots(twice[bits & 15], front, back);
}

static void character(const struct Pc* pc, const struct PcCga* c, uint32_t* out) {
	uint8_t const* const memory = pc->ram + PC_CGA;
	uint8_t const color = c->color & 15;
	if (!(c->mode & MODE_ON) || (!c->crtc.de && c->mode & MODE_640)) {
		out[0] = out[1] = 0;
		return;
	}
	if (!c->crtc.de) {
		out[0] = out[1] = color * 0x11111111u;
		return;
	}
	if (!(c->mode & MODE_GRAPHICS)) {
		uint8_t const* const at = memory + (c->crtc.ma << 1 & 0x3ffe);
		uint8_t const attribute = at[1];
		uint8_t bits = pcFont[at[0]][c->crtc.line & 7];
		unsigned back = attribute >> 4;
		if (c->mode & MODE_BLINK) {
			back &= 7;
			if (attribute & 0x80 && c->frames & 16) {
				bits = 0;
			}
		}
		if (c->crtc.cursor && !(c->frames & 8)) {
			bits = 0xff;
		}
		if (c->mode & MODE_80) {
			out[0] = dots(bits, attribute & 15, back);
		} else {
			wide(out, bits, attribute & 15, back);
		}
		return;
	}
	uint8_t const* const at = memory + ((c->crtc.ma << 1 & 0x1ffe) | (c->crtc.line & 1) << 13);
	if (c->mode & MODE_640) {
		out[0] = dots(at[0], color, 0);
		out[1] = dots(at[1], color, 0);
		return;
	}
	// The colours are the byte's bits as red and green, with blue from the register; without colour, blue follows the low bit
	unsigned const bright = c->color & COLOR_BRIGHT ? 8 : 0, blue = c->color & COLOR_CYAN && !(c->mode & MODE_GRAY);
	for (unsigned n = 0; n < 2; n++) {
		uint32_t some = 0;
		for (unsigned dot = 0; dot < 4; dot++) {
			unsigned const value = at[n] >> (6 - 2 * dot) & 3;
			unsigned const shown = value ? bright | value << 1 | (c->mode & MODE_GRAY ? value & 1 : blue) : color;
			some |= shown * 0x11u << 8 * dot;
		}
		out[n] = some;
	}
}

// --- The composite output, as a television decodes it. From the card's circuit (sheet 5 of its diagrams): the output adds up a dot's
// red, green, blue and intensity through 2, 1, 3 and 0.68 kilohms, and through 0.75 one of six square waves of the colour
// carrier, chosen by the dot's colour. The carrier is four dots long, so patterns of dots make colours too.

enum { LEVELS = 4 };                 // the dots of a carrier's wave
// The waves, in halves, by the dot's place in the carrier: yellow, which is also the burst, red a dot later and magenta half a
// dot more; blue, cyan and green are those inverted. (Where the carrier starts isn't in the diagrams' sheet: from the
// colours that 640-dot patterns are known to give)
static uint8_t const waves[8][LEVELS] = {
	{ 0, 0, 0, 0 }, { 0, 2, 2, 0 }, { 1, 0, 1, 2 }, { 0, 0, 2, 2 }, { 2, 2, 0, 0 }, { 1, 2, 1, 0 }, { 2, 0, 0, 2 }, { 2, 2, 2, 2 },
};

static inline uint32_t level(int32_t value) { return value < 0 ? 0 : value >= 255 << 16 ? 255 : (uint32_t) value >> 16; }

static void showComposite(struct Pc* pc) {
	struct PcCga const* const c = &pc->m.cga;
	// The burst starts seven of the slow character's clocks into the sync, which is too short for it with 80 columns
	unsigned const sync = (c->crtc.regs[3] & 15u) * (c->mode & MODE_80 ? 8 : 16);
	bool const gray = c->mode & MODE_GRAY, burst = !gray && sync > 7 * 16;
	int32_t signal[16][LEVELS];      // in units of 1/300 mS
	for (unsigned color = 0; color < 16; color++) {
		for (unsigned n = 0; n < LEVELS; n++) {
			unsigned const wave = gray && color & 7 ? 2 : waves[color & 7][n];
			signal[color][n] = (int32_t) ((color >> 2 & 1) * 150 + (color >> 1 & 1) * 300 + (color & 1) * 100 + (color >> 3) * 441 + wave * 200);
		}
	}
	uint8_t const border = c->mode & MODE_640 && c->mode & MODE_GRAPHICS ? 0 : c->color & 15;
	uint8_t const* from = pc->ram + PC_DRAWN;
	uint32_t* to = pc->picture;
	for (unsigned y = 0; y < PC_HEIGHT; y++, from += LINE_BYTES, to += PC_WIDTH) {
		// (Two dots more at each side)
		int32_t s[PC_WIDTH + 4], u[PC_WIDTH + 4], v[PC_WIDTH + 4];
		for (unsigned n = 0; n < PC_WIDTH + 4; n++) {
			unsigned const x = n - 2, place = x & 3;
			uint8_t const color = x < PC_WIDTH ? from[x >> 1] >> (x & 1) * 4 & 15 : border;
			s[n] = signal[color][place];
			u[n] = place == 1 || place == 2 ? s[n] : -s[n];
			v[n] = place < 2 ? s[n] : -s[n];
		}
		for (unsigned x = 0; x < PC_WIDTH; x++) {
			if (!burst) {
				// (No colour, and so nothing taken out of the brightness)
				to[x] = level(s[x + 2] * 8 * 1502) * 0x010101u;
				continue;
			}
			// Weights 1, 2, 2, 2, 1 take the carrier out of the brightness, and the brightness out of the colour
			#define FILTER(a) (a[x] + 2 * (a[x + 1] + a[x + 2] + a[x + 3]) + a[x + 4])
			int32_t const bright = FILTER(s) * 1502, first = FILTER(u), second = FILTER(v);
			// (The burst is 20 IRE and the sync 40, bright white the most there is; then NTSC's matrix, in 65536ths)
			to[x] = level(bright + 1889 * second) << 16 | level(bright - 654 * first - 963 * second) << 8 | level(bright + 3367 * first);
		}
	}
}

static void show(struct Pc* pc) {
	uint8_t const* const from = pc->ram + PC_DRAWN;
	pc->width = PC_WIDTH;
	pc->height = PC_HEIGHT;
	if (pc->composite) {
		showComposite(pc);
		return;
	}
	for (unsigned n = 0; n < PC_WIDTH * PC_HEIGHT / 2; n++) {
		pc->picture[2 * n] = pcColors[from[n] & 15];
		pc->picture[2 * n + 1] = pcColors[from[n] >> 4];
	}
}

void pcCgaRun(struct Pc* pc, uint64_t to) {
	struct PcCga* const c = &pc->m.cga;
	for (;;) {
		unsigned const width = c->mode & MODE_80 ? 8 : 16;
		if (c->run + width > to) {
			return;
		}
		c->run += width;
		uint8_t const hsync = c->crtc.hsync, vsync = c->crtc.vsync;
		mc6845Step(&c->crtc);
		if ((c->crtc.hsync && !hsync) || c->x >= DOTS_MOST) {
			c->x = 0;
			c->y++;
		}
		if ((c->crtc.vsync && !vsync) || c->y >= LINES_MOST) {
			c->y = 0;
			c->frames++;
			uint64_t const apart = c->run - c->synced;
			c->steady = c->crtc.vsync && apart > PC_FRAME_CLOCKS * 3 / 4 && apart < PC_FRAME_CLOCKS * 5 / 4;
			c->synced = c->run;
			show(pc);
		}
		unsigned const x = c->x - LEFT, y = c->y - TOP;
		if (x < PC_WIDTH && y < PC_HEIGHT) {
			uint32_t out[2];
			character(pc, c, out);
			uint32_t const at = PC_DRAWN + y * LINE_BYTES + (x >> 1);
			memcpy(pc->ram + at, out, width == 16 && x + 16 <= PC_WIDTH ? 8 : 4);
			pcTouch(pc, at);
			pcTouch(pc, at + 7);
		}
		c->x += width;
	}
}

uint8_t pcCgaIn(struct Pc* pc, unsigned port) {
	struct PcCga const* const c = &pc->m.cga;
	switch (port & 15) {
	case 1: case 3: case 5: case 7: return mc6845Read(&c->crtc);
	case 10: return (uint8_t) (0xf4 | !c->crtc.de | (c->crtc.vsync ? 8 : 0));   // (no light pen)
	default: return 0xff;
	}
}

void pcCgaOut(struct Pc* pc, unsigned port, uint8_t data) {
	struct PcCga* const c = &pc->m.cga;
	switch (port & 15) {
	case 0: case 2: case 4: case 6: mc6845Address(&c->crtc, data); break;
	case 1: case 3: case 5: case 7: mc6845Write(&c->crtc, data); break;
	case 8: c->mode = data & 0x3f; break;
	case 9: c->color = data & 0x3f; break;
	default: break;
	}
}

void pcCgaPower(struct Pc* pc) { mc6845Power(&pc->m.cga.crtc, MC6845_MC6845); }

void pcCgaLoaded(struct Pc* pc) {
	struct PcCga* const c = &pc->m.cga;
	mc6845Loaded(&c->crtc);
	c->steady = c->steady != 0;
	c->mode &= 0x3f;
	c->color &= 0x3f;
	memset(c->reserved, 0, sizeof(c->reserved));
	if (c->run > pc->m.clock || pc->m.clock - c->run >= 16) {
		c->run = pc->m.clock;
	}
	c->synced = c->synced <= c->run ? c->synced : c->run;
	c->x = c->x <= DOTS_MOST + 16 ? (uint16_t) (c->x & ~7) : 0;
	c->y = c->y <= LINES_MOST ? c->y : 0;
}
