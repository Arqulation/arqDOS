/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// The S3 Trio64 (86C764) with 2 MB on a VESA local bus, from S3's data book of March 1995; ega.c shows its pictures.
//
// What the data book leaves open: a polygon has its left edge's dots and not its right's, nor its last row; copies leave the current position
// as it was; locked registers read as ones.
//
// Not here yet: the time drawing takes (the engine is always done), its modes of 4 bits a dot, its own interrupts but for the sync's, and
// interlaced pictures.

#include "pc.h"

#include <string.h>

enum { MEMORY = PC_VRAM_SIZE - 1 };
enum { CUR_Y, CUR_X, DEST_Y, DEST_X, ERROR, MAJOR, COMMAND, STROKES, BACK, FORE, WRITE_MASK, READ_MASK, COLOR, BACK_MIX, FORE_MIX, MORE, PIXELS = 24, PATTERN = 26 };
enum { HEIGHT = 0, TOP = 1, LEFT = 2, BOTTOM = 3, RIGHT = 4, CONTROL = 10, BASES = 13, MISC = 14, READ = 15 };
enum { ACROSS = 2, NOT_LAST = 4, RADIAL = 8, DRAWS = 16, X_UP = 32, Y_MAJOR = 64, Y_UP = 128, WAITS = 256, SWAPPED = 1 << 12 };

static inline uint8_t reg(const struct PcS3* s, unsigned n) { return s->crtc[n - S3_VGA]; }

// --- The registers

static bool isOpen(const struct PcS3* s, unsigned n) {
	return n < 0x40 ? (reg(s, 0x38) & 0xcc) == 0x48 : (reg(s, 0x39) & 0xe0) == 0xa0;
}

// Where the memory shows
static void settle(struct PcS3* s) {
	uint32_t const old = (reg(s, 0x35) & 15) | (reg(s, 0x51) >> 2 & 3) << 4, bank = reg(s, 0x6a) & 0x3f ? reg(s, 0x6a) & 0x3f : old;
	s->window = reg(s, 0x31) & 1 ? bank << 16 & MEMORY : 0;
	s->windowed = reg(s, 0x31) >> 3 & 1;
	s->mapped = reg(s, 0x40) & 1 && (reg(s, 0x53) & 0x10 || s->advanced & 0x20);
	static uint32_t const sizes[4] = { 1 << 16, 1 << 20, 2 << 20, 4 << 20 };
	uint32_t const size = sizes[reg(s, 0x58) & 3];
	s->linearSize = reg(s, 0x58) & 0x10 || s->advanced & 0x10 ? size : 0;
	s->linear = ((uint32_t) reg(s, 0x59) << 24 | (uint32_t) reg(s, 0x5a) << 16) & ~(size - 1);
	s->linearFirst = size == 1 << 16 ? s->window : 0;
}

void pcS3Clock(struct PcS3* s) {
	unsigned const low = s->sequencer[0x12 - S3_CLOCKS], high = s->sequencer[0x13 - S3_CLOCKS];
	s->dots = (uint8_t) ((high & 0x7f) + 2);
	s->divider = (uint8_t) (((low & 31) + 2) | (low >> 5 & 3) << 6);
}

uint8_t pcS3Crtc(struct Pc* pc, unsigned n) {
	struct PcS3* const s = &pc->m.ega.s3;
	if (n == 0x38 || n == 0x39) {
		return reg(s, n);
	}
	if (n < 0x2d || n >= S3_VGA + S3_REGS || !isOpen(s, n)) {
		return 0xff;
	}
	if (n == 0x45) {
		s->stacked = 0;
	}
	switch (n) {
	case 0x2d: return 0x88;
	case 0x2e: return 0x11;
	case 0x2f: return 0;
	case 0x30: return 0xe1;
	case 0x4a: case 0x4b: return s->stacked < 3 ? s->stack[n - 0x4a][s->stacked] : 0xff;
	default: return reg(s, n);
	}
}
void pcS3SetCrtc(struct Pc* pc, unsigned n, uint8_t data) {
	struct PcS3* const s = &pc->m.ega.s3;
	bool const lock = n == 0x38 || n == 0x39;
	if (n <= 0x30 || n >= S3_VGA + S3_REGS || (!lock && !isOpen(s, n))) {
		return;
	}
	if (n == 0x36 || n == 0x37 || n == 0x68) {
		if (reg(s, 0x39) != 0xa5) {
			return;
		}
		data = n == 0x36 ? (uint8_t) ((data & ~3) | (reg(s, n) & 3)) : data;
	}
	if (n == 0x4a || n == 0x4b) {
		if (s->stacked < 3) {
			s->stack[n - 0x4a][s->stacked++] = data;
		}
		return;
	}
	s->crtc[n - S3_VGA] = data;
	settle(s);
}

uint8_t pcS3Sequencer(const struct Pc* pc, unsigned n) {
	struct PcS3 const* const s = &pc->m.ega.s3;
	return n == 8 || (s->sequencer[0] & 15) == 6 ? s->sequencer[n - S3_CLOCKS] : 0xff;
}
void pcS3SetSequencer(struct Pc* pc, unsigned n, uint8_t data) {
	struct PcS3* const s = &pc->m.ega.s3;
	if (n != 8 && (s->sequencer[0] & 15) != 6) {
		return;
	}
	s->sequencer[n - S3_CLOCKS] = data;
	if ((n == 0x15 && data & 0x20) || (s->sequencer[0x15 - S3_CLOCKS] & 2 && (pc->m.ega.misc & 12) == 12)) {
		pcS3Clock(s);
	}
}

void pcS3Power(struct Pc* pc) {
	struct PcS3* const s = &pc->m.ega.s3;
	memset(s, 0, sizeof(*s));
	if (!pcHasSvga(pc)) {
		return;
	}
	// (How the board is made: a VESA local bus, 2 MB, 64 bits of it at once)
	s->crtc[0x36 - S3_VGA] = 0x99;
	s->crtc[0x37 - S3_VGA] = 0xff;
	s->crtc[0x40 - S3_VGA] = 0x30;
	s->crtc[0x68 - S3_VGA] = 0xf0;
	// 25.175 and 45 MHz, as near as it gets
	static uint8_t const clocks[4] = { 0x49, 0x57, 0x49, 0x30 };
	memcpy(s->sequencer + 0x10 - S3_CLOCKS, clocks, 4);
	pcS3Clock(s);
	s->more[MISC] = 0;
	settle(s);
}

// --- The engine

static inline unsigned bytesOf(const struct PcS3* s) { return reg(s, 0x50) & 0x20 ? 4 : reg(s, 0x50) & 0x10 ? 2 : 1; }
static unsigned widthOf(const struct PcS3* s) {
	static uint16_t const widths[8] = { 1024, 640, 800, 1280, 1152, 1024, 1600, 1024 };
	unsigned const which = reg(s, 0x50) >> 6 | (reg(s, 0x50) & 1) << 2;
	return !which && reg(s, 0x31) & 2 ? 2048 : widths[which];
}
static inline int32_t position(unsigned word) { return (int32_t) ((word & 0xfff) ^ 0x800) - 0x800; }
static inline int32_t step(unsigned word) { return (int32_t) ((word & 0x3fff) ^ 0x2000) - 0x2000; }
static inline uint32_t whole(const struct PcS3* s, unsigned n) { return s->words[n][0] | (uint32_t) s->words[n][1] << 16; }

struct Drawing {
	struct Pc* pc;
	struct PcS3* s;
	uint8_t* memory;
	unsigned bytes, width, command, from;   // what chooses between the two mixes
	uint32_t to, source;             // the megabytes drawn to and copied from
	uint32_t all, back, fore, writes, reads, compared;
	int32_t top, left, bottom, right;
};
static struct Drawing prepare(struct Pc* pc) {
	struct PcS3* const s = &pc->m.ega.s3;
	unsigned const old = s->more[MISC], bases = s->more[BASES], bytes = bytesOf(s);
	return (struct Drawing) {
		.pc = pc, .s = s, .memory = pc->ram + pcVram(pc), .bytes = bytes, .width = widthOf(s), .command = s->words[COMMAND][0],
		.from = s->more[CONTROL] >> 6 & 3,
		.to = (bases & 7 ? bases & 7 : old & 3) << 20, .source = (bases & 0x70 ? bases >> 4 & 7 : old >> 2 & 3) << 20,
		.all = bytes == 4 ? UINT32_MAX : (1u << 8 * bytes) - 1, .back = whole(s, BACK), .fore = whole(s, FORE),
		.writes = whole(s, WRITE_MASK), .reads = whole(s, READ_MASK), .compared = whole(s, COLOR),
		.top = s->more[TOP] & 0xfff, .left = s->more[LEFT] & 0xfff, .bottom = s->more[BOTTOM] & 0xfff, .right = s->more[RIGHT] & 0xfff,
	};
}
static inline uint32_t at(const struct Drawing* d, uint32_t base, int32_t x, int32_t y) {
	return (base + ((uint32_t) y * d->width + (uint32_t) x) * d->bytes) & MEMORY & ~(d->bytes - 1);
}
static inline uint32_t get(const struct Drawing* d, uint32_t from) {
	uint32_t data = 0;
	memcpy(&data, d->memory + from, d->bytes);
	return data;
}

// A dot: the bit the processor gave for it, or its colour, and the colour in the memory it is copied from
static void dot(const struct Drawing* d, int32_t x, int32_t y, bool bit, uint32_t given, uint32_t copied) {
	struct PcS3 const* const s = d->s;
	bool const inside = x >= d->left && x <= d->right && y >= d->top && y <= d->bottom;
	if (!(d->command & DRAWS) || inside == (s->more[MISC] >> 5 & 1)) {
		return;
	}
	bool const first = d->from == 2 ? bit : d->from == 3 ? !(~copied & d->reads & d->all) : true;
	unsigned const mix = s->words[first ? FORE_MIX : BACK_MIX][0];
	uint32_t const source = (mix >> 5 & 3) == 0 ? d->back : (mix >> 5 & 3) == 1 ? d->fore : (mix >> 5 & 3) == 2 ? given : copied;
	if (s->more[MISC] & 0x100 && (((source ^ d->compared) & d->all) == 0) != (s->more[MISC] >> 7 & 1)) {
		return;
	}
	uint32_t const place = at(d, d->to, x, y), old = get(d, place);
	uint32_t made;
	switch (mix & 15) {
	case 0: made = ~old; break;
	case 1: made = 0; break;
	case 2: made = UINT32_MAX; break;
	case 3: made = old; break;
	case 4: made = ~source; break;
	case 5: made = old ^ source; break;
	case 6: made = ~(old ^ source); break;
	case 7: made = source; break;
	case 8: made = ~old | ~source; break;
	case 9: made = old | ~source; break;
	case 10: made = ~old | source; break;
	case 11: made = old | source; break;
	case 12: made = old & source; break;
	case 13: made = ~old & source; break;
	case 14: made = old & ~source; break;
	default: made = ~old & ~source; break;
	}
	made = (made & d->writes) | (old & ~d->writes);
	memcpy(d->memory + place, &made, d->bytes);
	d->pc->touched[(pcVram(d->pc) + place) >> PC_PAGE] = 0xff;
}

static uint32_t patterned(const struct Drawing* d, unsigned px, unsigned py, int32_t x, int32_t y) {
	return get(d, at(d, d->source, position(px) + (x & 7), position(py) + (y & 7)));
}

// A line's next place
static void along(const struct Drawing* d, unsigned way, int32_t* x, int32_t* y, int32_t* error, int32_t axial, int32_t diagonal) {
	if (d->command & RADIAL) {
		static int8_t const ways[8][2] = { { 1, 0 }, { 1, -1 }, { 0, -1 }, { -1, -1 }, { -1, 0 }, { -1, 1 }, { 0, 1 }, { 1, 1 } };
		*x += ways[way >> 5 & 7][0];
		*y += ways[way >> 5 & 7][1];
		return;
	}
	int32_t const right = way & X_UP ? 1 : -1, down = way & Y_UP ? 1 : -1;
	bool const both = *error >= 0;
	*error += both ? diagonal : axial;
	*x += both || !(way & Y_MAJOR) ? right : 0;
	*y += both || way & Y_MAJOR ? down : 0;
}

static void placed(struct PcS3* s, int32_t x, int32_t y) {
	s->words[CUR_X][0] = x & 0xfff;
	s->words[CUR_Y][0] = y & 0xfff;
}

static void line(const struct Drawing* d, unsigned way, unsigned dots, int32_t error, int32_t axial, int32_t diagonal) {
	int32_t x = position(d->s->words[CUR_X][0]), y = position(d->s->words[CUR_Y][0]);
	for (unsigned n = 0; n <= dots; n++) {
		if (n < dots || !(d->command & NOT_LAST)) {
			dot(d, x, y, true, 0, 0);
		}
		if (n < dots) {
			along(d, way, &x, &y, &error, axial, diagonal);
		}
	}
	placed(d->s, x, y);
}
static unsigned apart(int32_t a, int32_t b) { return (unsigned) (a < b ? b - a : a - b); }
// From the current position to another, with the numbers the data book gives for it
static void lineTo(const struct Drawing* d) {
	int32_t const x = position(d->s->words[CUR_X][0]), y = position(d->s->words[CUR_Y][0]);
	int32_t const toX = position(d->s->words[DEST_X][0]), toY = position(d->s->words[DEST_Y][0]);
	unsigned const across = apart(x, toX), down = apart(y, toY), most = across > down ? across : down, least = across > down ? down : across;
	unsigned const way = (toX > x ? X_UP : 0) | (toY > y ? Y_UP : 0) | (down > across ? Y_MAJOR : 0);
	line(d, way, most, 2 * (int32_t) least - (int32_t) most - (toX <= x), 2 * (int32_t) least, 2 * ((int32_t) least - (int32_t) most));
}

// The rows between two edges. (The pattern's place is that of the registers for it)
static void span(const struct Drawing* d, int32_t y, int32_t a, int32_t b, bool pattern) {
	int32_t const from = a < b ? a : b, to = a < b ? b : a;
	for (int32_t x = from; x < to; x++) {
		dot(d, x, y, true, 0, pattern ? patterned(d, d->s->words[PATTERN][1], d->s->words[PATTERN][0], x, y) : 0);
	}
}
static int32_t between(int32_t y, int32_t y0, int32_t x0, int32_t y1, int32_t x1) {
	int32_t const high = y1 - y0, part = (x1 - x0) * (y - y0);
	return high > 0 ? x0 + (part - (part < 0 ? high - 1 : 0)) / high : x1;
}
static void polygon(const struct Drawing* d, bool flat, bool pattern) {
	struct PcS3* const s = d->s;
	int32_t x[2], y[2], toX[2], toY[2];
	for (unsigned n = 0; n < 2; n++) {
		x[n] = position(s->words[CUR_X][n]);
		y[n] = position(s->words[CUR_Y][flat ? 0 : n]);
		toX[n] = position(s->words[DEST_X][n]);
		toY[n] = position(s->words[DEST_Y][flat ? 0 : n]);
	}
	int32_t const end = toY[0] < toY[1] ? toY[0] : toY[1];
	for (int32_t row = y[0]; row < end; row++) {
		span(d, row, between(row, y[0], x[0], toY[0], toX[0]), between(row, y[1], x[1], toY[1], toX[1]), pattern);
	}
	for (unsigned n = 0; n < 2; n++) {
		s->words[CUR_X][n] = between(end, y[n], x[n], toY[n], toX[n]) & 0xfff;
		s->words[CUR_Y][n] = end & 0xfff;
	}
}
static void stepped(const struct Drawing* d, bool pattern) {
	struct PcS3* const s = d->s;
	int32_t x[2], y[2], error[2];
	unsigned left[2];
	unsigned const ways[2] = { d->command | Y_UP, s->words[COMMAND][1] | Y_UP };
	for (unsigned n = 0; n < 2; n++) {
		x[n] = position(s->words[CUR_X][n]);
		y[n] = position(s->words[CUR_Y][0]);
		error[n] = step(s->words[ERROR][n]);
		left[n] = (s->words[MAJOR][n] & 0xfff) + 1;
	}
	for (int32_t row = y[0]; left[0] && left[1]; row++) {
		span(d, row, x[0], x[1], pattern);
		for (unsigned n = 0; n < 2; n++) {
			for (; left[n] && y[n] == row; left[n]--) {
				along(d, ways[n], &x[n], &y[n], &error[n], step(s->words[DEST_Y][n]), step(s->words[DEST_X][n]));
			}
		}
	}
	for (unsigned n = 0; n < 2; n++) {
		s->words[CUR_X][n] = x[n] & 0xfff;
		s->words[CUR_Y][n] = y[n] & 0xfff;
	}
}

static void copy(const struct Drawing* d, bool pattern) {
	struct PcS3* const s = d->s;
	int32_t const right = d->command & X_UP ? 1 : -1, down = d->command & Y_UP ? 1 : -1;
	int32_t const fromX = position(s->words[CUR_X][0]), fromY = position(s->words[CUR_Y][0]), toX = position(s->words[DEST_X][0]), toY = position(s->words[DEST_Y][0]);
	int32_t const wide = (s->words[MAJOR][0] & 0xfff) + 1, high = (s->more[HEIGHT] & 0xfff) + 1;
	for (int32_t row = 0; row < high; row++) {
		for (int32_t n = 0; n < wide; n++) {
			int32_t const x = toX + n * right, y = toY + row * down;
			dot(d, x, y, true, 0, pattern ? patterned(d, s->words[CUR_X][0], s->words[CUR_Y][0], x, y) : get(d, at(d, d->source, fromX + n * right, fromY + row * down)));
		}
	}
}

static void rectangle(const struct Drawing* d) {
	struct PcS3* const s = d->s;
	int32_t const right = d->command & X_UP ? 1 : -1, down = d->command & Y_UP ? 1 : -1;
	int32_t const x = position(s->words[CUR_X][0]), y = position(s->words[CUR_Y][0]);
	int32_t const wide = (s->words[MAJOR][0] & 0xfff) + 1, high = (s->more[HEIGHT] & 0xfff) + 1;
	for (int32_t row = 0; row < high; row++) {
		for (int32_t n = 0; n < wide; n++) {
			dot(d, x + n * right, y + row * down, true, 0, 0);
		}
	}
	placed(s, x, y + high * down);
}

static void command(struct Pc* pc) {
	struct Drawing const d = prepare(pc);
	struct PcS3* const s = d.s;
	unsigned const which = d.command >> 13 | (d.command >> 8 & 8);
	s->waiting = 0;
	s->given = 0;
	s->data = 0;
	if (d.command & WAITS && (which == 1 || which == 2)) {
		s->waiting = 1;
		s->x = position(s->words[CUR_X][0]);
		s->y = position(s->words[CUR_Y][0]);
		s->error = step(s->words[ERROR][0]);
		s->left = (s->words[MAJOR][0] & 0xfff) + 1u;
		s->rows = which == 1 ? 1 : (s->more[HEIGHT] & 0xfff) + 1u;
		return;
	}
	switch (which) {
	case 1: line(&d, d.command, s->words[MAJOR][0] & 0xfff, step(s->words[ERROR][0]), step(s->words[DEST_Y][0]), step(s->words[DEST_X][0])); break;
	case 2: rectangle(&d); break;
	case 3: case 11: polygon(&d, false, which & 8); break;
	case 4: case 12: polygon(&d, true, which & 8); break;
	case 5: case 13: stepped(&d, which & 8); break;
	case 6: copy(&d, false); break;
	case 7: copy(&d, true); break;
	case 9: lineTo(&d); break;
	default: break;
	}
}

// The dots of what the processor has given: a bit for each, or as many bytes as they have
static void given(struct Pc* pc, uint8_t data) {
	struct PcS3* const s = &pc->m.ega.s3;
	unsigned const command = s->words[COMMAND][0], size = command >> 9 & 3 ? command & 0x400 ? 4 : 2 : 1;
	if (!s->waiting) {
		return;
	}
	s->data |= (uint32_t) data << 8 * s->given;
	if (++s->given < size) {
		return;
	}
	struct Drawing const d = prepare(pc);
	uint32_t all = s->data;
	if (size > 1 && !(command & SWAPPED)) {
		all = (all & 0x00ff00ff) << 8 | (all >> 8 & 0x00ff00ff);
	}
	s->data = 0;
	s->given = 0;
	bool const line = command >> 13 == 1, bits = command & ACROSS;
	unsigned const count = bits ? size * 8 : size / d.bytes ? size / d.bytes : 1;
	if (!bits && size < d.bytes) {
		// (32 bits a dot, in two halves)
		if (!(s->waiting & 2)) {
			s->first = all;
			s->waiting |= 2;
			return;
		}
		all = s->first | all << 8 * size;
		s->waiting &= 1;
	}
	for (unsigned n = 0; n < count && s->left; n++) {
		// (Each byte's highest bit is the first dot)
		bool const bit = all >> ((n & ~7u) + 7 - (n & 7)) & 1;
		uint32_t const color = bits ? 0 : d.bytes == 4 ? all : all >> 8 * d.bytes * n;
		s->left--;
		if (!line || s->left || !(command & NOT_LAST)) {
			dot(&d, s->x, s->y, bit, color, 0);
		}
		if (!line) {
			s->x += command & X_UP ? 1 : -1;
		} else if (s->left) {
			along(&d, command, &s->x, &s->y, &s->error, step(s->words[DEST_Y][0]), step(s->words[DEST_X][0]));
		}
	}
	if (s->left) {
		return;
	}
	// The rest of it is no one's: a row starts with what comes next
	if (!line) {
		s->x = position(s->words[CUR_X][0]);
		s->y += command & Y_UP ? 1 : -1;
		s->left = (s->words[MAJOR][0] & 0xfff) + 1u;
	}
	if (--s->rows == 0) {
		s->waiting = 0;
		placed(s, s->x, s->y);
	}
}

static void strokes(struct Pc* pc, unsigned both) {
	struct PcS3* const s = &pc->m.ega.s3;
	for (unsigned n = 0; n < 2; n++) {
		unsigned const stroke = both >> (s->words[COMMAND][0] & SWAPPED ? 8 * n : 8 - 8 * n) & 0xff;
		struct Drawing d = prepare(pc);
		d.command = (d.command & ~DRAWS) | (stroke & DRAWS) | RADIAL;
		line(&d, stroke, stroke & 15, 0, 0, 0);
	}
}

// --- The engine's ports

static bool isColor(unsigned n) { return n >= BACK && n <= COLOR; }

// Which half of a colour of 32 bits 16 are for: with registers of 16 bits they take turns
static unsigned half(struct PcS3* s, bool past) {
	if (bytesOf(s) != 4 || s->more[MISC] & 0x200) {
		return 0;
	}
	unsigned const which = s->more[MISC] >> 4 & 1;
	s->more[MISC] ^= past ? 0x10 : 0;
	return which;
}

static void done(struct Pc* pc, unsigned n, unsigned which) {
	struct PcS3* const s = &pc->m.ega.s3;
	if (n == COMMAND && !which) {
		command(pc);
	} else if (n == STROKES && !which) {
		strokes(pc, s->words[STROKES][0]);
	} else if (n == MORE && !which) {
		unsigned const all = s->words[MORE][0];
		s->more[all >> 12] = all & 0xfff;
		if (all >> 12 == READ) {
			s->readAt = all & 15;
		}
	}
}

static uint16_t more(struct PcS3* s) {
	static uint8_t const which[7] = { HEIGHT, TOP, LEFT, BOTTOM, RIGHT, CONTROL, MISC };
	unsigned const n = s->readAt;
	return n < 7 ? s->more[which[n]] : n == 7 ? s->words[COMMAND][0] & 0x1fff : n == 8 ? s->events & 0xf : n == 10 ? s->more[BASES] : 0xffff;
}

static uint16_t readWord(struct PcS3* s, unsigned port, bool high) {
	unsigned const n = port >> 10, which = port >> 1 & 1;
	switch (n) {
	case 0x10: return which ? 0xffff : s->events | 0x80;
	case 0x12: return which ? 0xffff : s->advanced;
	case 0x20 + COMMAND: return which ? 0xffff : s->waiting ? 0x600 : 0x400;   // (room for everything)
	case 0x20 + MORE: {
		uint16_t const data = more(s);
		s->readAt = high ? (s->readAt + 1) & 15 : s->readAt;
		return data;
	}
	default: break;
	}
	if (n < 0x20) {
		return 0xffff;
	}
	return isColor(n - 0x20) && !which ? s->words[n - 0x20][half(s, high)] : s->words[n - 0x20][which];
}
static bool answers(const struct PcS3* s) { return reg(s, 0x40) & 1 && !(s->mapped && s->sequencer[9 - S3_CLOCKS] & 0x80); }

uint8_t pcS3In(struct Pc* pc, unsigned port) {
	struct PcS3* const s = &pc->m.ega.s3;
	return answers(s) ? (uint8_t) (readWord(s, port, port & 1) >> (port & 1) * 8) : 0xff;
}

static void byteTo(struct Pc* pc, unsigned n, unsigned which, bool high, uint8_t data) {
	uint16_t* const word = &pc->m.ega.s3.words[n][which];
	*word = high ? (uint16_t) ((*word & 0xff) | data << 8) : (uint16_t) ((*word & 0xff00) | data);
	if (high) {
		done(pc, n, which);
	}
}
void pcS3Out(struct Pc* pc, unsigned port, uint8_t data) {
	pc->quiet = pc->simple = 0;
	struct PcS3* const s = &pc->m.ega.s3;
	unsigned const n = port >> 10, which = port >> 1 & 1;
	bool const high = port & 1;
	if (!answers(s)) {
		return;
	}
	if (n == 0x10 && !which) {
		if (high) {
			s->wanted = data & 15;
			if (data >> 6 == 2) {
				s->waiting = 0;
				s->given = 0;
			}
		} else {
			s->events &= ~data & 15;
		}
	} else if (n == 0x12 && !which) {
		s->advanced = high ? (uint16_t) ((s->advanced & 0xff) | data << 8) : (uint16_t) ((s->advanced & 0xff00) | data);
		settle(s);
	} else if (n == 0x20 + PIXELS) {
		given(pc, data);
	} else if (n >= 0x20) {
		byteTo(pc, n - 0x20, isColor(n - 0x20) && !which ? half(s, high) : which, high, data);
	}
}

// Those of the registers that are in pairs, by twos: the word, or with bit 7 what is behind BEE8h. FFh is none
static uint8_t const packed[56] = {
	CUR_Y, CUR_X, CUR_Y | 64, CUR_X | 64, DEST_Y, DEST_X, DEST_Y | 64, DEST_X | 64, ERROR, ERROR | 64, 0xff, 0xff, COMMAND, COMMAND | 64, STROKES, 0xff,
	BACK, BACK | 64, FORE, FORE | 64, WRITE_MASK, WRITE_MASK | 64, READ_MASK, READ_MASK | 64, COLOR, COLOR | 64, BACK_MIX, FORE_MIX,
	128 | TOP, 128 | LEFT, 128 | BOTTOM, 128 | RIGHT, 128 | CONTROL, 128 | BASES, 128 | MISC, 128 | READ, 128 | HEIGHT, MAJOR, MAJOR | 64, 0xff,
	0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, PATTERN, PATTERN | 64, 0xff, 0xff,
};

uint8_t pcS3Read(struct Pc* pc, unsigned at) {
	struct PcS3* const s = &pc->m.ega.s3;
	if (at < 0x8000 || (at & 0x3fc) != 0x2e8) {
		return 0xff;
	}
	unsigned const n = (at >> 10) - 0x20, which = at >> 1 & 1;
	return (uint8_t) ((isColor(n) ? s->words[n][which] : readWord(s, at, at & 1)) >> (at & 1) * 8);
}
static void mapped(struct Pc* pc, unsigned at, uint8_t data) {
	struct PcS3* const s = &pc->m.ega.s3;
	bool const high = at & 1;
	if (at < 0x8000 || (at & ~3u) == 0xe2e8) {
		given(pc, data);
	} else if (at >= 0x8100 && at < 0x8170) {
		unsigned const n = packed[(at - 0x8100) >> 1];
		if (n == 0xff) {
			return;
		}
		if (!(n & 128)) {
			byteTo(pc, n & 63, n >> 6 & 1, high, data);
			return;
		}
		uint16_t* const word = &s->more[n & 15];
		*word = high ? (uint16_t) ((*word & 0xff) | (data & 15) << 8) : (uint16_t) ((*word & 0xf00) | data);
		if ((n & 15) == READ && !high) {
			s->readAt = data & 15;
		}
	} else if ((at & 0x3fc) == 0x2e8) {
		byteTo(pc, (at >> 10) - 0x20, at >> 1 & 1, high, data);
	}
}
void pcS3Write(struct Pc* pc, unsigned at, unsigned size, uint32_t data) {
	pc->quiet = pc->simple = 0;
	// (Both commands at once: the second is there before the first starts)
	bool const both = size == 4 && at == 0x8118;
	for (unsigned n = 0; n < size; n++) {
		unsigned const which = both ? n ^ 2 : n;
		mapped(pc, (at + which) & 0xffff, (uint8_t) (data >> 8 * which));
	}
}

void pcS3Loaded(struct Pc* pc) {
	struct PcS3* const s = &pc->m.ega.s3;
	if (!pcHasSvga(pc)) {
		memset(s, 0, sizeof(*s));
		return;
	}
	s->dots = s->dots < 2 ? 2 : s->dots;
	s->divider = (uint8_t) ((s->divider & 0x3f) < 2 ? s->divider | 2 : s->divider);
	s->stacked = s->stacked < 3 ? s->stacked : 3;
	s->readAt &= 15;
	s->events &= 15;
	s->wanted &= 15;
	s->given &= 3;
	s->waiting &= 3;
	if (s->waiting) {
		s->left = s->left && s->left <= 0x1000 ? s->left : 1;
		s->rows = s->rows && s->rows <= 0x1000 ? s->rows : 1;
	}
	s->x = position((unsigned) s->x);
	s->y = position((unsigned) s->y);
	for (unsigned n = 0; n < 16; n++) {
		s->more[n] &= 0xfff;
	}
	settle(s);
}
