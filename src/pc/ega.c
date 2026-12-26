/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// The Enhanced Graphics Adapter and the VGA, from IBM's Technical References, a character at a time. Where the picture lies on the screen isn't
// followed: what is displayed is in its middle, with the border's colour around it.
//
// Where the manual contradicts itself or the values IBM gives for its modes, those values decide: the page bit of 3C2h, the
// "don't care" register's sense, and the vertical total, which like the horizontal one is two less.
// The VGA's table of address outputs has bits 12 and 13 as the lowest of doublewords; mode 13h would then have gaps, and by the
// words' pattern they are 14 and 15.
//
// Not here yet: the EGA's monochrome display, blinking graphics, its two ways to share 64 KB, the light pen, the skews, the VGA's
// slower loads of its shift registers, and the waits when the processor and the picture want the memory at once.

#include "pc.h"

#include <string.h>

enum {
	TOTAL = 0, DISPLAYED = 1, V_TOTAL = 6, OVERFLOW = 7, PRESET = 8, ROW_LINES = 9, CURSOR_START = 10, CURSOR_END = 11, START = 12,
	CURSOR = 14, V_SYNC = 16, V_SYNC_END = 17, V_DISPLAYED = 18, OFFSET = 19, UNDERLINE = 20, MODE = 23, COMPARE = 24,
	START_HIGH = 0x69, BANK = 0x6a,
	PALETTE = 16, OVERSCAN = 17, PLANES = 18, PAN = 19, SELECT = 20,
	LINES_LOW = 200,
};

// The VESA modes', at 60 pictures a second or, with up to 400 lines, 70. (153h, 320x200 with a memory all in one, is a number of our own)
struct PcSvgaMode const pcSvgaModes[PC_SVGA_MODES + 1] = {
	{ 0 },
	{ 0x100, 640, 400, 8, 0, 11077, 6300, 800, 449, 412 },
	{ 0x101, 640, 480, 8, 0, 11077, 6300, 800, 525, 490 },
	{ 0x103, 800, 600, 8, 0, 176, 63, 1056, 628, 601 },
	{ 0x105, 1024, 768, 8, 0, 286, 63, 1344, 806, 771 },
	{ 0x107, 1280, 1024, 8, 0, 264, 35, 1688, 1066, 1025 },
	{ 0x10d, 320, 200, 15, 1, 11077, 6300, 800, 449, 412 },
	{ 0x10e, 320, 200, 16, 1, 11077, 6300, 800, 449, 412 },
	{ 0x10f, 320, 200, 32, 1, 11077, 6300, 800, 449, 412 },
	{ 0x110, 640, 480, 15, 0, 11077, 6300, 800, 525, 490 },
	{ 0x111, 640, 480, 16, 0, 11077, 6300, 800, 525, 490 },
	{ 0x112, 640, 480, 32, 0, 11077, 6300, 800, 525, 490 },
	{ 0x113, 800, 600, 15, 0, 176, 63, 1056, 628, 601 },
	{ 0x114, 800, 600, 16, 0, 176, 63, 1056, 628, 601 },
	{ 0x115, 800, 600, 32, 0, 176, 63, 1056, 628, 601 },
	{ 0x116, 1024, 768, 15, 0, 286, 63, 1344, 806, 771 },
	{ 0x117, 1024, 768, 16, 0, 286, 63, 1344, 806, 771 },
	{ 0x153, 320, 200, 8, 1, 11077, 6300, 800, 449, 412 },
};
static inline struct PcSvgaMode const* modeOf(const struct PcEga* e) { return &pcSvgaModes[e->svga]; }

// The clocks a dot can have, as fractions of the crystal's: that itself, the EGA's 16.257 MHz, and the VGA's 25.175 and 28.322
struct Rate { uint32_t dots, clocks; };
static inline struct Rate rate(const struct PcEga* e) {
	if (e->svga) {
		return (struct Rate) { modeOf(e)->dots, modeOf(e)->clocks };
	}
	static struct Rate const rates[4] = { { 1, 1 }, { 59609, 52500 }, { 11077, 6300 }, { 155771, 78750 } };
	return rates[e->vga << 1 | ((e->misc >> 2 & 3) == 1)];
}

static inline unsigned pair(const uint8_t* regs, unsigned at) { return (unsigned) regs[at] << 8 | regs[at + 1]; }
// The counts of lines have their ninth bits in one register, and the VGA's their tenth
static inline unsigned count(const struct PcEga* e, unsigned reg, unsigned bit, unsigned tenth) {
	unsigned const over = e->crtc[OVERFLOW];
	return e->crtc[reg] | (over >> bit & 1) << 8 | (e->vga ? over >> tenth & 1 : 0) << 9;
}
static inline unsigned halved(const struct PcEga* e) { return !e->svga && e->crtc[MODE] >> 2 & 1; }
static inline unsigned lines(const struct PcEga* e) { return e->svga ? modeOf(e)->down : (count(e, V_TOTAL, 0, 5) + 2) << halved(e); }
static inline unsigned displayed(const struct PcEga* e) { return e->svga ? (unsigned) modeOf(e)->height << modeOf(e)->twice : (count(e, V_DISPLAYED, 1, 6) + 1) << halved(e); }
static inline unsigned syncLine(const struct PcEga* e) { return e->svga ? modeOf(e)->sync : count(e, V_SYNC, 2, 7) << halved(e); }
static inline unsigned splitLine(const struct PcEga* e) {
	return e->crtc[COMPARE] | (e->crtc[OVERFLOW] >> 4 & 1u) << 8 | (e->vga ? e->crtc[ROW_LINES] >> 6 & 1u : 0) << 9;
}
static inline unsigned across(const struct PcEga* e) { return e->svga ? modeOf(e)->across / 8u : e->crtc[TOTAL] + (e->vga ? 5u : 2u); }   // the characters of a whole line
static inline unsigned wide(const struct PcEga* e) { return 1u + (e->sequencer[1] >> 3 & 1); }         // a dot is
static inline unsigned characterDots(const struct PcEga* e) { return e->svga ? 8 : (e->sequencer[1] & 1 ? 8 : 9) * wide(e); }
// The characters displayed in a line, less one
static inline unsigned lastShown(const struct PcEga* e) { return e->svga ? ((unsigned) modeOf(e)->width << modeOf(e)->twice) / 8 - 1 : e->crtc[DISPLAYED]; }
// A character's dots on the screen. (The EGA's ninth is only a monochrome display's)
static inline unsigned width(const struct PcEga* e) { return e->vga ? characterDots(e) : 8 * wide(e); }
// The display tells its sizes apart by the syncs' polarities
static inline unsigned height(const struct PcEga* e) {
	static uint16_t const sizes[4] = { 400, 400, 350, 480 };
	return e->vga ? sizes[e->misc >> 6] : e->misc & 0x80 ? 350 : LINES_LOW;
}
static inline unsigned screen(const struct PcEga* e) { return e->vga && (e->misc >> 2 & 3) == 1 ? PC_WIDTH_MOST : PC_WIDTH; }

static unsigned left(const struct PcEga* e) {
	unsigned const all = (e->crtc[DISPLAYED] + 1u) * width(e);
	return all < screen(e) ? (screen(e) - all) / 2 : 0;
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

static inline bool isPinned(const struct PcEga* e) { return e->below && e->attribute[PALETTE] & 0x20; }

// Where the picture is panned to by dots: with nine to a character 8 is none, and 0 one
static unsigned panned(const struct PcEga* e) {
	unsigned const pan = e->attribute[PAN] & 15;
	if (e->vga && isPinned(e)) {
		return 0;
	}
	return pan >= 8 ? 0 : e->vga && !(e->sequencer[1] & 1) ? pan + 1 : pan;
}

// A character's place in the third plane, by the half of the memory's fonts it is from
static inline unsigned fontAt(const struct PcEga* e, bool second) {
	unsigned const maps = e->sequencer[3];
	unsigned const at = (second ? maps >> 2 : maps) & 3;
	return at << 14 | (e->vga ? maps >> (second ? 5 : 4) & 1 : 0) << 13;
}

// The attributes' colours made the table's of colours: 8 bits, some of them a register's
static inline uint8_t colorOf(const struct PcEga* e, unsigned dot) {
	unsigned const color = e->attribute[dot] & 0x3f, select = e->attribute[SELECT];
	return (uint8_t) (!e->vga ? color : (e->attribute[PALETTE] & 0x80 ? (color & 15) | (select & 3) << 4 : color) | (select & 12) << 4);
}

// Some characters of a line, all with the registers as they are
static void characters(struct Pc* pc, struct PcEga* e, unsigned y, unsigned column, unsigned past) {
	uint8_t const* const memory = pc->ram + PC_EGA;
	uint8_t const mode = e->crtc[MODE], under = e->vga ? e->crtc[UNDERLINE] : 0, control = e->attribute[PALETTE];
	unsigned const reach = e->sequencer[4] & 2 ? 0xffff : 0x3fff, slow = under & 0x20 ? 2 : mode >> 3 & 1;
	unsigned const base = e->row + (e->vga && !isPinned(e) ? e->crtc[PRESET] >> 5 & 3 : 0), cursor = pair(e->crtc, CURSOR);
	unsigned const across = width(e), each = wide(e), planes = e->attribute[PLANES] & 15;
	uint64_t const shownPlanes = planes * 0x0101010101010101u;
	bool const off = !(e->attributeAt & 0x20) || (e->vga && e->sequencer[1] & 0x20);
	uint8_t const mask = e->vga ? e->dacMask : 0x3f;
	enum { TEXT, BYTES, PAIRS, BITS } const kind = !(control & 1) ? TEXT : e->vga && e->graphics[5] & 0x40 ? BYTES : e->graphics[5] & 0x20 ? PAIRS : BITS;
	bool const halves = e->vga && control & 0x40;   // a colour from two of the dots
	uint8_t colors[16];
	bool plain = kind == BYTES && halves && planes == 15 && mask == 0xff && !off;
	for (unsigned n = 0; n < 16; n++) {
		// (The screen turned off is black, but for the border's colour, which nearly always is that too)
		colors[n] = off ? e->attribute[OVERSCAN] & mask : halves ? e->attribute[n] & 15 : colorOf(e, n) & mask;
		plain = plain && colors[n] == n;
	}
	// Text's: the fonts, and which line has the cursor's and the underline's dots
	unsigned const fonts[2] = { (reach == 0xffff ? fontAt(e, false) : 0) | e->scan, (reach == 0xffff ? fontAt(e, true) : 0) | e->scan };
	unsigned const start = e->crtc[CURSOR_START] & 31, end = e->crtc[CURSOR_END] & 31;
	// (The EGA's end is the first line without it, and may be in the next row)
	bool const inside = !(e->frames & 8) && (e->vga ? !(e->crtc[CURSOR_START] & 0x20) && e->scan >= start && e->scan <= end :
		start == end ? e->scan == start : start < end ? e->scan >= start && e->scan < end : e->scan >= start || e->scan < end);
	bool const underlined = e->vga && e->scan == (under & 31), blinks = control & 8, dark = e->frames & 16;
	int const most = (int) screen(e), from0 = (int) left(e) - (int) (panned(e) * each);
	uint32_t const line = pcDrawn(pc) + y * (unsigned) most;
	int low = most, high = 0;
	// Whole characters of 256 colours that are the DAC's as they are, which is how most such programs have them
	bool const quick = plain && each == 1 && across == 8 && !slow && (mode & 3) == 3 && (under | mode) & 0x40;
	for (; column < past; column++) {
		int const start0 = from0 + (int) (column * across);
		if (quick && start0 >= 0 && start0 + 8 <= most) {
			unsigned const whole = (unsigned) (most - start0) / 8, all = past - column < whole ? past - column : whole;
			uint8_t* out = pc->ram + line + start0;
			for (unsigned n = 0; n < all; n++, out += 8) {
				unsigned const counted = (base + column + n) & 0xffff;
				uint32_t four;
				memcpy(&four, memory + ((under & 0x40 ? counted << 2 | counted >> 14 : counted) & reach) * 4, 4);
				uint64_t dots = four;
				dots = (dots | dots << 16) & 0x0000ffff0000ffffu;
				dots = (dots | dots << 8) & 0x00ff00ff00ff00ffu;
				dots |= dots << 8;
				memcpy(out, &dots, 8);
			}
			e->shown = out[-8];
			low = low < start0 ? low : start0;
			high = start0 + (int) all * 8;
			column += all;
			if (column >= past) {
				break;
			}
		}
		unsigned const counted = (base + (column >> slow)) & 0xffff;
		unsigned at = under & 0x40 ? counted << 2 | counted >> 14 :
			mode & 0x40 ? counted : counted << 1 | (counted >> (mode & 0x20 ? 15 : 13) & 1);
		at = mode & 1 ? at : (at & ~0x2000u) | (e->scan & 1u) << 13;
		at = mode & 2 ? at : (at & ~0x4000u) | (e->scan & 2u) << 13;
		uint8_t const* const from = memory + (at & reach) * 4;
		uint8_t edge[18];
		int const x = from0 + (int) (column * across);
		bool const whole = x >= 0 && x + (int) across <= most;
		uint8_t* const out = whole ? pc->ram + line + x : edge;
		uint64_t dots;
		unsigned ninth = 0;
		switch (kind) {
		case TEXT: {
			uint8_t const attribute = from[1];
			uint8_t bits = memory[(fonts[attribute >> 3 & 1] | (unsigned) from[0] << 5) * 4 + 2];
			bool joined = control & 4 && from[0] >= 0xc0 && from[0] < 0xe0;
			unsigned back = attribute >> 4;
			if (blinks) {
				back &= 7;
				bits = attribute & 0x80 && dark ? 0 : bits;
			}
			if ((underlined && (attribute & 7) == 1) || (inside && counted == cursor)) {
				bits = 0xff;
				joined = true;
			}
			uint64_t const front = spread(bits);
			dots = front * (attribute & 15) | (front ^ 0x0101010101010101u) * back;
			ninth = joined && bits & 1 ? attribute & 15u : back;
			break;
		}
		case BYTES:
			// A byte of each plane for two dots, its upper half first
			if (plain) {
				for (unsigned n = 0; n < 4; n++) {
					memset(out + n * 2 * each, from[n], 2 * each);
				}
				if (across > 8 * each) {
					memset(out + 8 * each, 0, each);
				}
				goto drawn;
			}
			dots = 0;
			for (unsigned n = 0; n < 4; n++) {
				dots |= (uint64_t) (from[n] >> 4 | (from[n] & 15) << 8) << 16 * n;
			}
			break;
		case PAIRS:
			// Two bits a dot: four dots from the even planes, then four from the odd
			dots = 0;
			for (unsigned n = 0; n < 8; n++) {
				unsigned const odd = n >> 2, shift = 6 - 2 * (n & 3);
				dots |= (uint64_t) ((from[odd] >> shift & 3) | (from[2 + odd] >> shift & 3) << 2) << 8 * n;
			}
			break;
		default: dots = spread(from[0]) | spread(from[1]) << 1 | spread(from[2]) << 2 | spread(from[3]) << 3; break;
		}
		dots &= shownPlanes;
		if (halves && !off) {
			for (unsigned n = 0; n < 8; n += 2) {
				unsigned const color = (unsigned) colors[dots >> 8 * n & 15] << 4 | colors[dots >> (8 * n + 8) & 15];
				memset(out + n * each, (int) (color & mask), 2 * each);
			}
		} else if (each == 1) {
			for (unsigned n = 0; n < 8; n++) {
				out[n] = colors[dots >> 8 * n & 15];
			}
		} else {
			for (unsigned n = 0; n < 8; n++) {
				out[n * 2] = out[n * 2 + 1] = colors[dots >> 8 * n & 15];
			}
		}
		if (across > 8 * each) {
			memset(out + 8 * each, halves && !off ? 0 : colors[ninth & planes], each);
		}
	drawn:
		e->shown = out[0];
		int const first = x < 0 ? -x : 0, last = x + (int) across > most ? most - x : (int) across;
		if (first < last) {
			if (!whole) {
				memcpy(pc->ram + line + x + first, edge + first, (size_t) (last - first));
			}
			low = low < x + first ? low : x + first;
			high = x + last;
		}
	}
	if (low < high) {
		pcTouch(pc, line + (uint32_t) low);
		pcTouch(pc, line + (uint32_t) high - 1);
	}
}

// --- The VGA's colours. The picture is numbers of them until it's whole, so a colour changed while it's drawn is noted with its place

struct Change { uint32_t at; uint8_t color, rgb[3]; };
_Static_assert(PC_CHANGES_AT + PC_CHANGES_MOST * sizeof(struct Change) + 16 <= PC_EGA_DRAWN_SIZE, "the latches are behind all this");

static inline uint32_t eightBits(const uint8_t* rgb) {
	uint32_t const all = (uint32_t) rgb[0] << 16 | (uint32_t) rgb[1] << 8 | rgb[2];
	return all << 2 | (all >> 4 & 0x030303);
}
static void setFirst(struct Pc* pc, unsigned color, const uint8_t* rgb) {
	uint32_t const at = pcDrawn(pc) + PC_COLORS_AT + color * 4, value = eightBits(rgb);
	memcpy(pc->ram + at, &value, 4);
	pcTouch(pc, at);
}

static void setColor(struct Pc* pc, const uint8_t* rgb) {
	struct PcEga* const e = &pc->m.ega;
	memcpy(e->dac[e->dacAt], rgb, 3);
	if (e->svga) {
		return;
	}
	unsigned const y = e->line + top(e);
	bool const drawing = e->line < displayed(e) && e->line < syncLine(e) && (e->line || e->column);
	if ((!drawing && e->line >= syncLine(e)) || !(e->line || e->column) || e->changes >= PC_CHANGES_MOST) {
		setFirst(pc, e->dacAt, rgb);
		return;
	}
	unsigned const x = left(e) + e->column * width(e), most = screen(e);
	uint32_t const at = drawing ? y * most + (x < most ? x : most) : UINT32_MAX;
	struct Change const change = { at, e->dacAt, { rgb[0], rgb[1], rgb[2] } };
	uint32_t const to = pcDrawn(pc) + PC_CHANGES_AT + e->changes++ * (uint32_t) sizeof(change);
	memcpy(pc->ram + to, &change, sizeof(change));
	pcTouch(pc, to);
	pcTouch(pc, to + sizeof(change) - 1);
}

// A picture of the modes of more, whole as its sync begins: a program that changes it before then isn't seen at it
static void showSvga(struct Pc* pc) {
	struct PcEga* const e = &pc->m.ega;
	struct PcSvgaMode const* const mode = modeOf(e);
	unsigned const wide = mode->width, twice = mode->twice, each = (mode->bits + 7u) / 8;
	uint8_t const* const from = pc->ram + pcVram(pc);
	uint32_t colors[256];
	for (unsigned n = 0; n < 256 && each == 1; n++) {
		uint8_t const* const c = e->dac[n & e->dacMask];
		colors[n] = e->fine ? (uint32_t) c[0] << 16 | (uint32_t) c[1] << 8 | c[2] : eightBits(c);
	}
	pc->width = wide << twice;
	pc->height = (unsigned) mode->height << twice;
	uint32_t line[PC_PICTURE_WIDTH];
	for (unsigned y = 0; y < mode->height; y++) {
		uint32_t at = (e->start + y * (uint32_t) e->pitch) & (PC_VRAM_SIZE - 1);
		for (unsigned x = 0; x < wide; x++, at = (at + each) & (PC_VRAM_SIZE - 1)) {
			if (each == 1) {
				line[x] = colors[from[at]];
				continue;
			}
			uint32_t const c = from[at] | (uint32_t) from[(at + 1) & (PC_VRAM_SIZE - 1)] << 8;
			if (each == 4) {
				line[x] = c | (uint32_t) from[(at + 2) & (PC_VRAM_SIZE - 1)] << 16;
			} else {
				unsigned const more = mode->bits == 16;
				uint32_t const red = c >> (10 + more) & 31, green = more ? c >> 5 & 63 : (c >> 5 & 31) << 1 | (c >> 9 & 1), blue = c & 31;
				line[x] = (red << 3 | red >> 2) << 16 | (green << 2 | green >> 4) << 8 | (blue << 3 | blue >> 2);
			}
		}
		uint32_t* const to = pc->picture + (y << twice) * pc->width;
		if (!twice) {
			memcpy(to, line, wide * sizeof(*line));
			continue;
		}
		for (unsigned x = 0; x < wide; x++) {
			to[2 * x] = to[2 * x + 1] = line[x];
		}
		memcpy(to + pc->width, to, pc->width * sizeof(*to));
	}
}

static void show(struct Pc* pc) {
	struct PcEga* const e = &pc->m.ega;
	if (e->svga) {
		showSvga(pc);
		return;
	}
	uint32_t colors[256];
	if (e->vga) {
		memcpy(colors, pc->ram + pcDrawn(pc) + PC_COLORS_AT, sizeof(colors));
	} else {
		for (unsigned n = 0; n < 64; n++) {
			colors[n] = rgb(e, (uint8_t) n);
		}
	}
	uint8_t const* const changes = pc->ram + pcDrawn(pc) + PC_CHANGES_AT;
	unsigned const x = left(e), y = top(e), high = displayed(e), most = screen(e);
	uint8_t const* const from = pc->ram + pcDrawn(pc);
	uint8_t const border = e->attribute[OVERSCAN] & (e->vga ? e->dacMask : 0x3f);
	pc->width = most;
	pc->height = height(e);
	unsigned done = 0;
	for (uint32_t line = 0; line < pc->height; line++) {
		bool const in = line >= y && line - y < high;
		uint32_t at = line * most, end = at + most;
		while (at < end) {
			struct Change change = { .at = UINT32_MAX };
			for (; done < e->changes; done++) {
				memcpy(&change, changes + done * sizeof(change), sizeof(change));
				if (change.at > at) {
					break;
				}
				colors[change.color] = eightBits(change.rgb);
				change.at = UINT32_MAX;
			}
			uint32_t const until = change.at < end ? change.at : end;
			uint32_t const begins = in ? line * most + x : end, ends = in ? end - x : end;
			for (; at < until && at < begins; at++) {
				pc->picture[at] = colors[border];
			}
			for (; at < until && at < ends; at++) {
				pc->picture[at] = colors[from[at]];
			}
			for (; at < until; at++) {
				pc->picture[at] = colors[border];
			}
		}
	}
	if (e->vga && e->changes) {
		for (unsigned n = 0; n < 256; n++) {
			setFirst(pc, n, e->dac[n]);
		}
		e->changes = 0;
	}
}

static void sync(struct Pc* pc, bool real) {
	struct PcEga* const e = &pc->m.ega;
	uint64_t const apart = e->run - e->synced;
	uint32_t const off = e->vga ? PC_FRAME_CLOCKS / 32 : PC_FRAME_CLOCKS / 4;
	e->steady = real && apart > PC_FRAME_CLOCKS - off && apart < PC_FRAME_CLOCKS + off;
	e->period = e->steady ? (uint32_t) apart : PC_FRAME_CLOCKS;
	e->synced = e->run;
	e->next = (uint16_t) pair(e->crtc, START);
	e->start = ((uint32_t) e->startHigh << 16 | e->next) * 4 & (PC_VRAM_SIZE - 1);
	e->frames++;
	e->below = 0;
	e->pending |= e->crtc[V_SYNC_END] >> 4 & 1;
	show(pc);
}

static void nextLine(struct Pc* pc) {
	struct PcEga* const e = &pc->m.ega;
	unsigned const half = halved(e), all = lines(e), at = syncLine(e);
	e->twice = e->vga && e->crtc[ROW_LINES] & 0x80 ? !e->twice : 0;
	if (e->line == ((splitLine(e) << half) | half)) {
		e->row = 0;
		e->scan = 0;
		e->twice = 0;
		e->below = 1;
	} else if (e->twice) {
		// (the same again)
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
		e->twice = 0;
		e->scan = e->crtc[PRESET] & 31;
		e->row = e->next;
	}
	if (e->line == at) {
		e->vsync = 1;
		sync(pc, true);
	} else if (e->vsync && (e->svga ? e->line - at > 2 : (e->line >> half & 15) == (e->crtc[V_SYNC_END] & 15))) {
		e->vsync = 0;
	}
}

void pcEgaRun(struct Pc* pc, uint64_t to) {
	struct PcEga* const e = &pc->m.ega;
	while (e->run <= to) {
		// As many characters as end by then, but no more than the line has
		struct Rate const r = rate(e);
		uint32_t const each = characterDots(e) * r.clocks;
		uint64_t const passed = (to - e->run + 1) * r.dots - 1 - e->part;
		if (passed < each) {
			return;
		}
		uint64_t const fit = passed / each;
		unsigned const all = across(e), rest = e->column < all ? all - e->column : 1, count = fit < rest ? (unsigned) fit : rest;
		uint64_t const part = e->part + (uint64_t) count * each;
		e->run += part / r.dots;
		e->part = (uint32_t) (part % r.dots);
		// (One character more than is displayed, for what panning brings in)
		unsigned const y = e->line + top(e), most = e->crtc[DISPLAYED] + 2u, past = e->column + count < most ? e->column + count : most;
		if (!e->svga && e->column < past && e->line < displayed(e) && y < height(e)) {
			characters(pc, e, y, e->column, past);
		}
		e->column = (uint16_t) (e->column + count);
		if (e->column >= all) {
			e->column = 0;
			nextLine(pc);
		}
	}
}

// --- The memory

static inline bool isChained(const struct PcEga* e) { return e->vga && e->sequencer[4] & 8; }

bool pcSvgaAt(const struct Pc* pc, uint32_t address, unsigned size, uint32_t* at) {
	struct PcEga const* const e = &pc->m.ega;
	uint32_t place;
	if (!e->svga) {
		return false;
	}
	if (address - 0xa0000 <= 0x10000 - size) {
		place = (uint32_t) e->bank << 16 | (address & 0xffff);
	} else if (e->linear && address - PC_LINEAR <= PC_VRAM_SIZE - size) {
		place = address - PC_LINEAR;
	} else {
		return false;
	}
	*at = pcVram(pc) + place;
	return true;
}

static bool decode(const struct PcEga* e, uint32_t address, uint32_t* at) {
	static struct { uint32_t base, size; } const places[4] = { { 0xa0000, 0x20000 }, { 0xa0000, 0x10000 }, { 0xb0000, 0x8000 }, { 0xb8000, 0x8000 } };
	unsigned const place = e->graphics[6] >> 2 & 3;
	uint32_t offset = address - places[place].base;
	if (!(e->misc & 2) || offset >= places[place].size) {
		return false;
	}
	if (isChained(e)) {
		offset &= ~3u;               // (the two lowest bits are the plane's number)
	} else if (e->graphics[6] & 2) {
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
	if (pcSvgaAt(pc, address, 1, &at)) {
		return pc->ram[at];
	}
	if (!decode(e, address, &at)) {
		return 0xff;
	}
	uint32_t const data = get(pc, at);
	put(pc, pcLatch(pc), data);
	if (e->graphics[5] & 8) {
		uint32_t const other = (data ^ pcPlanes(e->graphics[2])) & pcPlanes(e->graphics[7]);
		return (uint8_t) ~(other | other >> 8 | other >> 16 | other >> 24);
	}
	unsigned const plane = isChained(e) ? address & 3 : e->graphics[5] & 0x10 ? (e->graphics[4] & 2u) | (address & 1) : e->graphics[4] & 3u;
	return (uint8_t) (data >> 8 * plane);
}

void pcEgaWrite(struct Pc* pc, uint32_t address, uint8_t data) {
	struct PcEga const* const e = &pc->m.ega;
	uint32_t at;
	if (pcSvgaAt(pc, address, 1, &at)) {
		pc->ram[at] = data;
		pcTouch(pc, at);
		return;
	}
	if (!decode(e, address, &at)) {
		return;
	}
	uint32_t const latch = get(pc, pcLatch(pc));
	uint32_t value = latch;
	unsigned const how = e->graphics[5] & 3;
	if (!(how & 1) || (how == 3 && e->vga)) {
		unsigned bits = e->graphics[8];
		if (how == 3) {
			unsigned const turn = e->graphics[3] & 7;
			bits &= data >> turn | data << (8 - turn);
			value = pcPlanes(e->graphics[0]);
		} else if (how == 2) {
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
		uint32_t const mask = bits * 0x01010101u;
		value = (value & mask) | (latch & ~mask);
	}
	unsigned const planes = e->sequencer[2] & (isChained(e) ? 1u << (address & 3) : e->sequencer[4] & 4 ? 15u : address & 1 ? 10u : 5u);
	uint32_t const mask = pcPlanes(planes);
	put(pc, at, (get(pc, at) & ~mask) | (value & mask));
}

// --- The ports: 3C0h to 3CFh, and 3D0h to 3DFh or 3B0h to 3BFh as the card is set

static bool answers(const struct PcEga* e, unsigned port) { return (port & 0x3f0) == 0x3c0 || (port & 0x3f0) == (e->misc & 1 ? 0x3d0 : 0x3b0); }

// What only the VGA tells
static uint8_t vgaIn(struct PcEga* e, unsigned port) {
	switch (port) {
	case 0: return e->attributeAt;
	case 1: return (e->attributeAt & 31) <= SELECT ? e->attribute[e->attributeAt & 31] : 0;
	case 2: return (uint8_t) (e->pending << 7 | 0x10);
	case 3: return 1;
	case 4: return e->sequencerAt;
	case 5: return e->sequencerAt < 5 ? e->sequencer[e->sequencerAt] : 0;
	case 6: return e->dacMask;
	case 7: return e->dacReading ? 3 : 0;
	case 8: return e->dacAt;
	case 9: {
		uint8_t const data = e->dac[e->dacAt][e->dacPart];
		if (++e->dacPart == 3) {
			e->dacPart = 0;
			e->dacAt++;
		}
		return data;
	}
	case 10: return e->feature;
	case 12: return e->misc;
	case 14: return e->graphicsAt;
	case 15: return e->graphicsAt < 9 ? e->graphics[e->graphicsAt] : 0;
	default: return 0xff;
	}
}

uint8_t pcEgaIn(struct Pc* pc, unsigned port) {
	struct PcEga* const e = &pc->m.ega;
	if (!answers(e, port)) {
		return 0xff;
	}
	if (e->vga && (port & 0x3f0) == 0x3c0) {
		return vgaIn(e, port & 15);
	}
	if ((port & 0x3f0) == 0x3c0) {
		// (The switches: an Enhanced Color Display with its 350 lines)
		return (port & 15) == 2 ? (uint8_t) (e->pending << 7 | (PC_EGA_SWITCHES >> (3 - (e->misc >> 2 & 3)) & 1) << 4) : 0xff;
	}
	switch (port & 15) {
	case 4: return e->vga ? e->crtcAt : 0xff;
	case 5:
		if (e->vga) {
			return e->crtcAt <= COMPARE ? e->crtc[e->crtcAt] : e->crtcAt == START_HIGH ? e->startHigh : e->crtcAt == BANK ? e->bank : 0xff;
		}
		return e->crtcAt >= START && e->crtcAt < V_SYNC ? e->crtc[e->crtcAt] : e->crtcAt < V_SYNC || e->crtcAt > V_SYNC_END ? 0xff : 0;
	case 10: {
		static uint8_t const pairs[4][2] = { { 0, 2 }, { 1, 3 }, { 4, 5 }, { 6, 7 } };
		uint8_t const* const seen = pairs[e->attribute[18] >> 4 & 3];
		bool const off = e->column > lastShown(e) || e->line >= displayed(e);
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
			e->crtcAt = data & (pcHasSvga(pc) ? 0x7f : 31);
		} else if (e->crtcAt > 31) {
			// (Where an S3 card has them, but for its locks)
			if ((port & 15) == 5 && e->crtcAt == START_HIGH) {
				e->startHigh = data & 7;
			} else if ((port & 15) == 5 && e->crtcAt == BANK) {
				e->bank = data & ((PC_VRAM_SIZE >> 16) - 1);
			}
		} else if ((port & 15) == 5) {
			if (e->vga && e->crtcAt <= OVERFLOW && e->crtc[V_SYNC_END] & 0x80) {
				// (Protected, but for the split's bit)
				data = e->crtcAt == OVERFLOW ? (uint8_t) ((e->crtc[OVERFLOW] & ~0x10) | (data & 0x10)) : e->crtc[e->crtcAt];
			}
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
			unsigned const reg = e->attributeAt & 31;
			// (The VGA's palette can only be changed while it isn't looked at)
			if (!e->vga || reg >= PALETTE || !(e->attributeAt & 0x20)) {
				e->attribute[reg] = data & (e->vga && (reg == PALETTE || reg == OVERSCAN) ? 0xff : 0x3f);
			}
		} else {
			e->attributeAt = data & 0x3f;
		}
		e->attributeData ^= 1;
		break;
	case 2: {
		// (The part of a clock it is ahead is counted by the dots' own rate)
		uint32_t const was = rate(e).dots;
		e->misc = data;
		e->part = (uint32_t) ((uint64_t) e->part * rate(e).dots / was);
		break;
	}
	case 4: e->sequencerAt = data & 15; break;
	case 5:
		if (e->sequencerAt < 5) {
			e->sequencer[e->sequencerAt] = data;
		}
		break;
	case 6: e->dacMask = e->vga ? data : e->dacMask; break;
	case 7: case 8:
		e->dacAt = data;
		e->dacPart = 0;
		e->dacReading = (port & 15) == 7;
		break;
	case 9:
		if (e->dacPart < 2) {
			e->dacGiven[e->dacPart++] = data & (e->fine ? 0xff : 0x3f);
		} else if (e->vga) {
			setColor(pc, (uint8_t const[3]) { e->dacGiven[0], e->dacGiven[1], data & (e->fine ? 0xff : 0x3f) });
			e->dacPart = 0;
			e->dacAt++;
		}
		break;
	case 14: e->graphicsAt = data & 15; break;
	case 15: e->graphics[e->graphicsAt] = data; break;
	default: break;                  // (the graphics chips' positions, which only one setting works for)
	}
}

bool pcEgaInterrupts(const struct Pc* pc) { return (pc->m.ega.crtc[V_SYNC_END] & 0x30) == 0x10; }
bool pcEgaLine(const struct Pc* pc) { return pcEgaInterrupts(pc) && pc->m.ega.pending; }

uint64_t pcEgaNext(const struct Pc* pc) {
	struct PcEga const* const e = &pc->m.ega;
	unsigned const at = syncLine(e), all = lines(e);
	uint64_t const characters = (uint64_t) (e->line < at ? at - e->line : e->line < all ? all - e->line + at : at + 1u) * across(e);
	uint64_t const dots = (characters > e->column ? characters - e->column : 1) * characterDots(e);
	struct Rate const r = rate(e);
	return e->run + (dots * r.clocks + e->part + r.dots - 1) / r.dots;
}

// Another mode's dots and lines from here on
void pcEgaSvga(struct Pc* pc, unsigned mode, bool linear) {
	struct PcEga* const e = &pc->m.ega;
	uint32_t const was = rate(e).dots;
	bool const had = e->svga;
	e->svga = (uint8_t) mode;
	e->part = (uint32_t) ((uint64_t) e->part * rate(e).dots / was);
	e->linear = linear;
	e->bank = e->startHigh = 0;
	e->start = 0;
	e->pitch = (uint16_t) (mode ? modeOf(e)->width * ((modeOf(e)->bits + 7u) / 8) : 8);
	pcEgaColorBits(pc, false);
	if (mode || had) {
		e->crtc[START] = e->crtc[START + 1] = 0;
		e->line = e->column = 0;
		e->vsync = 0;
	}
	if (had && !mode) {
		for (unsigned n = 0; n < 256; n++) {
			setFirst(pc, n, e->dac[n]);
		}
		e->changes = 0;
	}
}
void pcEgaColorBits(struct Pc* pc, bool fine) {
	struct PcEga* const e = &pc->m.ega;
	for (unsigned n = 0; n < 256 * 3u && fine != e->fine; n++) {
		uint8_t* const c = &e->dac[n / 3][n % 3];
		*c = (uint8_t) (fine ? *c << 2 | *c >> 4 : *c >> 2);
	}
	e->fine = fine;
}

void pcEgaPower(struct Pc* pc) {
	struct PcEga* const e = &pc->m.ega;
	e->period = PC_FRAME_CLOCKS;
	e->vga = pcHasVga(pc);
	e->dacMask = 0xff;
	e->crtc[V_SYNC_END] = 0x20;      // (no interrupts until the BIOS has set it up)
}

void pcEgaLoaded(struct Pc* pc) {
	struct PcEga* const e = &pc->m.ega;
	e->vga = pcHasVga(pc);
	e->svga = pcHasSvga(pc) && e->svga <= PC_SVGA_MODES ? e->svga : 0;
	e->part %= rate(e).dots;
	e->twice = e->twice != 0;
	e->below = e->below != 0;
	e->dacPart %= 3;
	e->dacReading = e->dacReading != 0;
	e->changes = e->changes <= PC_CHANGES_MOST ? e->changes : 0;
	e->crtcAt &= pcHasSvga(pc) ? 0x7f : 31;
	e->bank &= (PC_VRAM_SIZE >> 16) - 1;
	e->start &= PC_VRAM_SIZE - 1;
	e->startHigh &= 7;
	e->pitch = e->pitch ? e->pitch : 8;
	e->sequencerAt &= 15;
	e->graphicsAt &= 15;
	e->attributeAt &= 0x3f;
	e->scan &= 31;
	e->line &= 2047;
	e->column &= 511;
	e->attributeData = e->attributeData != 0;
	e->steady = e->steady != 0;
	e->vsync = e->vsync != 0;
	e->pending = e->pending != 0;
	if (e->period <= PC_FRAME_CLOCKS * 3 / 4 || e->period >= PC_FRAME_CLOCKS * 5 / 4) {
		e->period = PC_FRAME_CLOCKS;
	}
	if (e->run > pc->m.clock || pc->m.clock - e->run >= 18) {
		e->run = pc->m.clock;
	}
	e->synced = e->synced <= e->run ? e->synced : e->run;
}
