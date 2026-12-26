/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// The Enhanced Graphics Adapter, from IBM's Technical Reference, a character at a time. Where the picture lies on the screen isn't
// followed: what is displayed is in its middle, with the border's colour around it.
//
// Where the manual contradicts itself or the values IBM gives for its modes, those values decide: the page bit of 3C2h, the
// "don't care" register's sense, and the vertical total, which like the horizontal one is two less.
//
// Not here yet: a monochrome display with its nine dots a character and underlines, blinking graphics, the two ways to share
// 64 KB, the light pen, the skews, and the waits when the processor and the picture want the memory at once.

#include "pc.h"

#include <string.h>

enum {
	TOTAL = 0, DISPLAYED = 1, V_TOTAL = 6, OVERFLOW = 7, PRESET = 8, ROW_LINES = 9, CURSOR_START = 10, CURSOR_END = 11, START = 12,
	CURSOR = 14, V_SYNC = 16, V_SYNC_END = 17, V_DISPLAYED = 18, OFFSET = 19, MODE = 23, COMPARE = 24,
	// The card's clock is 16.257 MHz, which is 59609/52500 of the crystal's
	FAST = 59609, FAST_CLOCK = 52500,
	LINES_LOW = 200,
};

static inline unsigned pair(const uint8_t* regs, unsigned at) { return (unsigned) regs[at] << 8 | regs[at + 1]; }
// The counts of lines have their ninth bits in one register
static inline unsigned nine(const struct PcEga* e, unsigned reg, unsigned bit) {
	return e->crtc[reg] | (unsigned) (e->crtc[OVERFLOW] >> bit & 1) << 8;
}
static inline unsigned halved(const struct PcEga* e) { return e->crtc[MODE] >> 2 & 1; }
static inline unsigned lines(const struct PcEga* e) { return (nine(e, V_TOTAL, 0) + 2) << halved(e); }
static inline unsigned displayed(const struct PcEga* e) { return (nine(e, V_DISPLAYED, 1) + 1) << halved(e); }
static inline unsigned syncLine(const struct PcEga* e) { return nine(e, V_SYNC, 2) << halved(e); }
static inline unsigned width(const struct PcEga* e) { return e->sequencer[1] & 8 ? 16 : 8; }   // a character's, on the screen
static inline unsigned characterDots(const struct PcEga* e) { return (e->sequencer[1] & 1 ? 8u : 9u) << (e->sequencer[1] >> 3 & 1); }
static inline bool isFast(const struct PcEga* e) { return (e->misc >> 2 & 3) == 1; }
// The display tells its two sizes apart by the sync's polarity
static inline unsigned height(const struct PcEga* e) { return e->misc & 0x80 ? PC_HEIGHT_MOST : LINES_LOW; }

static unsigned left(const struct PcEga* e) {
	unsigned const all = (e->crtc[DISPLAYED] + 1u) * width(e);
	return all < PC_WIDTH ? (PC_WIDTH - all) / 2 : 0;
}
static unsigned top(const struct PcEga* e) { return displayed(e) < height(e) ? (height(e) - displayed(e)) / 2 : 0; }

// --- The picture

// A byte's bits as eight dots, the first dot the lowest byte
static uint64_t spread(uint8_t bits) {
	// (Each copy of the byte keeps one bit of its own, which is then made its lowest)
	uint64_t const some = bits * 0x0101010101010101u & 0x0102040810204080u;
	return ((some + 0x7f7e7c7870604000u) >> 7) & 0x0101010101010101u;
}

static inline uint8_t cga(unsigned color) { return (uint8_t) ((color & 7) | (color >> 1 & 8)); }

static uint32_t rgb(const struct PcEga* e, uint8_t color) {
	if (!(e->misc & 0x80)) {
		return pcColors[cga(color)];
	}
	return ((color >> 2 & 1) * 0xaau + (color >> 5 & 1) * 0x55u) << 16 | ((color >> 1 & 1) * 0xaau + (color >> 4 & 1) * 0x55u) << 8 |
		((color & 1) * 0xaau + (color >> 3 & 1) * 0x55u);
}

static void character(struct Pc* pc, struct PcEga* e, unsigned y) {
	uint8_t const* const memory = pc->ram + PC_EGA;
	uint8_t const mode = e->crtc[MODE], reach = e->sequencer[4] & 2 ? 0xff : 0x3f;
	unsigned const count = (e->row + (e->column >> (mode >> 3 & 1))) & 0xffff;
	unsigned at = mode & 0x40 ? count : count << 1 | (count >> (mode & 0x20 ? 15 : 13) & 1);
	at = mode & 1 ? at : (at & ~0x2000u) | (e->scan & 1u) << 13;
	at = mode & 2 ? at : (at & ~0x4000u) | (e->scan & 2u) << 13;
	uint8_t const* const from = memory + (at & (reach << 8 | 0xffu)) * 4;
	uint64_t dots;
	if (!(e->attribute[16] & 1)) {
		uint8_t const attribute = from[1], maps = e->sequencer[3];
		unsigned const map = reach == 0xff ? (attribute & 8 ? maps >> 2 : maps) & 3u : 0;
		uint8_t bits = memory[(map << 14 | (unsigned) from[0] << 5 | e->scan) * 4 + 2];
		unsigned back = attribute >> 4;
		if (e->attribute[16] & 8) {
			back &= 7;
			if (attribute & 0x80 && e->frames & 16) {
				bits = 0;
			}
		}
		// (The end is the first line without it, and may be in the next row)
		unsigned const start = e->crtc[CURSOR_START] & 31, end = e->crtc[CURSOR_END] & 31;
		bool const inside = start == end ? e->scan == start : start < end ? e->scan >= start && e->scan < end : e->scan >= start || e->scan < end;
		if (count == pair(e->crtc, CURSOR) && inside && !(e->frames & 8)) {
			bits = 0xff;
		}
		uint64_t const front = spread(bits);
		dots = front * (attribute & 15) | (front ^ 0x0101010101010101u) * back;
	} else if (e->graphics[5] & 0x20) {
		// Two bits a dot: four dots from the even planes, then four from the odd
		dots = 0;
		for (unsigned n = 0; n < 8; n++) {
			unsigned const odd = n >> 2, shift = 6 - 2 * (n & 3);
			dots |= (uint64_t) ((from[odd] >> shift & 3) | (from[2 + odd] >> shift & 3) << 2) << 8 * n;
		}
	} else {
		dots = spread(from[0]) | spread(from[1]) << 1 | spread(from[2]) << 2 | spread(from[3]) << 3;
	}
	dots &= (e->attribute[18] & 15) * 0x0101010101010101u;
	uint8_t out[16];
	unsigned const wide = width(e) / 8;
	bool const on = e->attributeAt & 0x20;
	for (unsigned n = 0; n < 8; n++) {
		uint8_t const color = on ? e->attribute[dots >> 8 * n & 15] : e->attribute[17];
		out[n * wide] = out[n * wide + wide - 1] = color & 0x3f;
	}
	e->shown = out[0];
	unsigned const pan = (e->attribute[19] & 15) < 8 ? e->attribute[19] & 7 : 0;
	int const x = (int) (left(e) + e->column * 8 * wide) - (int) (pan * wide);
	uint32_t const line = pcDrawn(pc) + y * PC_WIDTH;
	int const first = x < 0 ? -x : 0, end = x + (int) (8 * wide) > PC_WIDTH ? PC_WIDTH - x : (int) (8 * wide);
	if (first < end) {
		memcpy(pc->ram + line + x + first, out + first, (size_t) (end - first));
		pcTouch(pc, line + (uint32_t) (x + first));
		pcTouch(pc, line + (uint32_t) (x + end - 1));
	}
}

static void show(struct Pc* pc) {
	struct PcEga const* const e = &pc->m.ega;
	uint32_t colors[64];
	for (unsigned n = 0; n < 64; n++) {
		colors[n] = rgb(e, (uint8_t) n);
	}
	uint32_t const border = colors[e->attribute[17] & 0x3f];
	unsigned const x = left(e), y = top(e), high = displayed(e);
	uint8_t const* from = pc->ram + pcDrawn(pc);
	uint32_t* to = pc->picture;
	pc->height = height(e);
	for (unsigned line = 0; line < pc->height; line++, from += PC_WIDTH, to += PC_WIDTH) {
		bool const in = line >= y && line - y < high;
		for (unsigned n = 0; n < PC_WIDTH; n++) {
			to[n] = in && n >= x && n < PC_WIDTH - x ? colors[from[n] & 0x3f] : border;
		}
	}
}

static void sync(struct Pc* pc, bool real) {
	struct PcEga* const e = &pc->m.ega;
	uint64_t const apart = e->run - e->synced;
	e->steady = real && apart > PC_FRAME_CLOCKS * 3 / 4 && apart < PC_FRAME_CLOCKS * 5 / 4;
	e->period = e->steady ? (uint32_t) apart : PC_FRAME_CLOCKS;
	e->synced = e->run;
	e->next = (uint16_t) pair(e->crtc, START);
	e->frames++;
	e->pending |= e->crtc[V_SYNC_END] >> 4 & 1;
	show(pc);
}

static void nextLine(struct Pc* pc) {
	struct PcEga* const e = &pc->m.ega;
	unsigned const half = halved(e), all = lines(e), at = syncLine(e);
	if (e->line == ((nine(e, COMPARE, 4) << half) | half)) {
		e->row = 0;
		e->scan = 0;
	} else if (e->scan == (e->crtc[ROW_LINES] & 31)) {
		e->row = (uint16_t) (e->row + e->crtc[OFFSET] * 2);
		e->scan = 0;
	} else {
		e->scan = (e->scan + 1) & 31;
	}
	e->line++;
	if (e->line >= all) {
		if (at >= all) {
			sync(pc, false);
		}
		e->line = 0;
		e->scan = e->crtc[PRESET] & 31;
		e->row = e->next;
	}
	if (e->line == at) {
		e->vsync = 1;
		sync(pc, true);
	} else if (e->vsync && (e->line >> half & 15) == (e->crtc[V_SYNC_END] & 15)) {
		e->vsync = 0;
	}
}

void pcEgaRun(struct Pc* pc, uint64_t to) {
	struct PcEga* const e = &pc->m.ega;
	for (;;) {
		uint32_t part = e->part;
		uint64_t end = e->run;
		if (isFast(e)) {
			part += characterDots(e) * FAST_CLOCK;
			end += part / FAST;
			part %= FAST;
		} else {
			end += characterDots(e);
		}
		if (end > to) {
			return;
		}
		e->run = end;
		e->part = part;
		// (One character more than is displayed, for what panning brings in)
		unsigned const y = e->line + top(e);
		if (e->column <= e->crtc[DISPLAYED] + 1u && e->line < displayed(e) && y < height(e)) {
			character(pc, e, y);
		}
		if (++e->column >= e->crtc[TOTAL] + 2u) {
			e->column = 0;
			nextLine(pc);
		}
	}
}

// --- The memory

static bool decode(const struct PcEga* e, uint32_t address, uint32_t* at) {
	static struct { uint32_t base, size; } const places[4] = { { 0xa0000, 0x20000 }, { 0xa0000, 0x10000 }, { 0xb0000, 0x8000 }, { 0xb8000, 0x8000 } };
	unsigned const place = e->graphics[6] >> 2 & 3;
	uint32_t offset = address - places[place].base;
	if (!(e->misc & 2) || offset >= places[place].size) {
		return false;
	}
	if (e->graphics[6] & 2) {
		// (The odd bytes are other planes', and the lowest bit comes from above)
		offset = (offset & ~1u) | (place ? !(e->misc & 0x20) : offset >> 16);
	}
	*at = PC_EGA + (offset & (e->sequencer[4] & 2 ? 0xffff : 0x3fff)) * 4;
	return true;
}

static inline uint32_t get(const struct Pc* pc, uint32_t at) {
	uint32_t data;
	memcpy(&data, pc->ram + at, sizeof(data));
	return data;
}
static inline void put(const struct Pc* pc, uint32_t at, uint32_t data) {
	memcpy(pc->ram + at, &data, sizeof(data));
	pc->touched[at >> PC_PAGE] = 0xff;
}

uint8_t pcEgaRead(const struct Pc* pc, uint32_t address) {
	struct PcEga const* const e = &pc->m.ega;
	uint32_t at;
	if (!decode(e, address, &at)) {
		return 0xff;
	}
	uint32_t const data = get(pc, at);
	put(pc, pcLatch(pc), data);
	if (e->graphics[5] & 8) {
		uint32_t const other = (data ^ pcPlanes(e->graphics[2])) & pcPlanes(e->graphics[7]);
		return (uint8_t) ~(other | other >> 8 | other >> 16 | other >> 24);
	}
	unsigned const plane = e->graphics[5] & 0x10 ? (e->graphics[4] & 2u) | (address & 1) : e->graphics[4] & 3u;
	return (uint8_t) (data >> 8 * plane);
}

void pcEgaWrite(struct Pc* pc, uint32_t address, uint8_t data) {
	struct PcEga const* const e = &pc->m.ega;
	uint32_t at;
	if (!decode(e, address, &at)) {
		return;
	}
	uint32_t const latch = get(pc, pcLatch(pc));
	uint32_t value = latch;
	if (!(e->graphics[5] & 1)) {
		if (e->graphics[5] & 2) {
			value = pcPlanes(data);
		} else {
			unsigned const turn = e->graphics[3] & 7;
			uint32_t const set = pcPlanes(e->graphics[1]);
			value = ((data >> turn | data << (8 - turn)) & 0xffu) * 0x01010101u;
			value = (value & ~set) | (pcPlanes(e->graphics[0]) & set);
		}
		switch (e->graphics[3] >> 3 & 3) {
		case 1: value &= latch; break;
		case 2: value |= latch; break;
		case 3: value ^= latch; break;
		default: break;
		}
		uint32_t const mask = e->graphics[8] * 0x01010101u;
		value = (value & mask) | (latch & ~mask);
	}
	unsigned const planes = e->sequencer[2] & (e->sequencer[4] & 4 ? 15u : address & 1 ? 10u : 5u);
	uint32_t const mask = pcPlanes(planes);
	put(pc, at, (get(pc, at) & ~mask) | (value & mask));
}

// --- The ports: 3C0h to 3CFh, and 3D0h to 3DFh or 3B0h to 3BFh as the card is set

static bool answers(const struct PcEga* e, unsigned port) { return (port & 0x3f0) == 0x3c0 || (port & 0x3f0) == (e->misc & 1 ? 0x3d0 : 0x3b0); }

uint8_t pcEgaIn(struct Pc* pc, unsigned port) {
	struct PcEga* const e = &pc->m.ega;
	if (!answers(e, port)) {
		return 0xff;
	}
	if ((port & 0x3f0) == 0x3c0) {
		// (The switches: an Enhanced Color Display with its 350 lines)
		return (port & 15) == 2 ? (uint8_t) (e->pending << 7 | (PC_EGA_SWITCHES >> (3 - (e->misc >> 2 & 3)) & 1) << 4) : 0xff;
	}
	switch (port & 15) {
	case 5:
		return e->crtcAt >= START && e->crtcAt < V_SYNC ? e->crtc[e->crtcAt] : e->crtcAt < V_SYNC || e->crtcAt > V_SYNC_END ? 0xff : 0;
	case 10: {
		static uint8_t const pairs[4][2] = { { 0, 2 }, { 1, 3 }, { 4, 5 }, { 6, 7 } };
		uint8_t const* const seen = pairs[e->attribute[18] >> 4 & 3];
		bool const off = e->column > e->crtc[DISPLAYED] || e->line >= displayed(e);
		e->attributeData = 0;
		return (uint8_t) (off | e->vsync << 3 | (e->shown >> seen[0] & 1) << 4 | (e->shown >> seen[1] & 1) << 5);
	}
	default: return 0xff;
	}
}

void pcEgaOut(struct Pc* pc, unsigned port, uint8_t data) {
	struct PcEga* const e = &pc->m.ega;
	if (!answers(e, port)) {
		return;
	}
	if ((port & 0x3f0) != 0x3c0) {
		if ((port & 15) == 4) {
			e->crtcAt = data & 31;
		} else if ((port & 15) == 5) {
			e->crtc[e->crtcAt] = data;
			e->pending = e->crtcAt == V_SYNC_END && !(data & 0x10) ? 0 : e->pending;
		} else if ((port & 15) == 10) {
			e->feature = data & 3;
		}
		return;
	}
	switch (port & 15) {
	case 0: case 1:
		if (e->attributeData) {
			e->attribute[e->attributeAt & 31] = data & 0x3f;
		} else {
			e->attributeAt = data & 0x3f;
		}
		e->attributeData ^= 1;
		break;
	case 2: e->misc = data; break;
	case 4: e->sequencerAt = data & 15; break;
	case 5:
		if (e->sequencerAt < 5) {
			e->sequencer[e->sequencerAt] = data;
		}
		break;
	case 14: e->graphicsAt = data & 15; break;
	case 15: e->graphics[e->graphicsAt] = data; break;
	default: break;                  // (the graphics chips' positions, which only one setting works for)
	}
}

bool pcEgaInterrupts(const struct Pc* pc) { return !(pc->m.ega.crtc[V_SYNC_END] & 0x20); }
bool pcEgaLine(const struct Pc* pc) { return pcEgaInterrupts(pc) && pc->m.ega.pending; }

uint64_t pcEgaNext(const struct Pc* pc) {
	struct PcEga const* const e = &pc->m.ega;
	unsigned const at = syncLine(e), all = lines(e);
	uint64_t const characters = (uint64_t) (e->line < at ? at - e->line : e->line < all ? all - e->line + at : at + 1u) * (e->crtc[TOTAL] + 2u);
	uint64_t const dots = (characters > e->column ? characters - e->column : 1) * characterDots(e);
	return e->run + (isFast(e) ? (dots * FAST_CLOCK + e->part + FAST - 1) / FAST : dots);
}

void pcEgaPower(struct Pc* pc) {
	struct PcEga* const e = &pc->m.ega;
	e->period = PC_FRAME_CLOCKS;
	e->crtc[V_SYNC_END] = 0x20;      // (no interrupts until the BIOS has set it up)
}

void pcEgaLoaded(struct Pc* pc) {
	struct PcEga* const e = &pc->m.ega;
	e->part %= FAST;
	e->crtcAt &= 31;
	e->sequencerAt &= 15;
	e->graphicsAt &= 15;
	e->attributeAt &= 0x3f;
	e->scan &= 31;
	e->line &= 1023;
	e->column &= 511;
	e->attributeData = e->attributeData != 0;
	e->steady = e->steady != 0;
	e->vsync = e->vsync != 0;
	e->pending = e->pending != 0;
	memset(e->reserved, 0, sizeof(e->reserved));
	if (e->period <= PC_FRAME_CLOCKS * 3 / 4 || e->period >= PC_FRAME_CLOCKS * 5 / 4) {
		e->period = PC_FRAME_CLOCKS;
	}
	if (e->run > pc->m.clock || pc->m.clock - e->run >= 18) {
		e->run = pc->m.clock;
	}
	e->synced = e->synced <= e->run ? e->synced : e->run;
}
