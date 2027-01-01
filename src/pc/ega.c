/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// The Enhanced Graphics Adapter and the VGA, from IBM's Technical References, a character at a time, and the pictures of the S3 Trio64
// (s3.c), whole. Where the picture lies on the screen isn't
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
#include "over.h"

#include <string.h>
#ifdef __ARM_NEON
#include <arm_neon.h>
#endif

enum {
	TOTAL = 0, DISPLAYED = 1, V_TOTAL = 6, OVERFLOW = 7, PRESET = 8, ROW_LINES = 9, CURSOR_START = 10, CURSOR_END = 11, START = 12,
	CURSOR = 14, V_SYNC = 16, V_SYNC_END = 17, V_DISPLAYED = 18, OFFSET = 19, UNDERLINE = 20, V_BLANK = 21, V_BLANK_END = 22, MODE = 23, COMPARE = 24,
	PALETTE = 16, OVERSCAN = 17, PLANES = 18, PAN = 19, SELECT = 20,
	LINES_LOW = 200,
};

static inline unsigned more(const struct PcEga* e, unsigned reg) { return e->s3.crtc[reg - S3_VGA]; }
static inline bool isDoubled(const struct PcEga* e) { return more(e, 0x67) >> 4 == 1; }   // two dots to a clock
// The bits of a dot that is in one place, 0 with planes
static inline unsigned bits(const struct PcEga* e) {
	switch (more(e, 0x67) >> 4) {
	case 3: return 15;
	case 5: return 16;
	case 13: return 32;
	default: return more(e, 0x3a) & 0x10 ? 8 : 0;
	}
}

// The clocks a dot can have, as fractions of the crystal's: that itself, the EGA's 16.257 MHz, and the VGA's 25.175 and 28.322
struct Rate { uint32_t dots, clocks; };
static inline struct Rate rate(const struct PcEga* e) {
	if (e->s3.dots && (e->misc & 12) == 12) {
		unsigned const half = e->s3.sequencer[0x15 - S3_CLOCKS] & 0x10 && !isDoubled(e);
		return (struct Rate) { e->s3.dots, (e->s3.divider & 0x3fu) << (e->s3.divider >> 6) << half };
	}
	static struct Rate const rates[4] = { { 1, 1 }, { 59609, 52500 }, { 11077, 6300 }, { 155771, 78750 } };
	return rates[e->vga << 1 | ((e->misc >> 2 & 3) == 1)];
}

static inline unsigned pair(const uint8_t* regs, unsigned at) { return (unsigned) regs[at] << 8 | regs[at + 1]; }
// The counts of lines have their ninth bits in one register, and the VGA's their tenth, and the S3's an eleventh
static inline unsigned count(const struct PcEga* e, unsigned reg, unsigned bit, unsigned tenth, unsigned last) {
	unsigned const over = e->crtc[OVERFLOW];
	return e->crtc[reg] | (over >> bit & 1) << 8 | (e->vga ? over >> tenth & 1 : 0) << 9 | (more(e, 0x5e) >> last & 1) << 10;
}
static inline unsigned halved(const struct PcEga* e) { return e->crtc[MODE] >> 2 & 1; }
static inline unsigned lines(const struct PcEga* e) { return (count(e, V_TOTAL, 0, 5, 0) + 2) << halved(e); }
static inline unsigned displayed(const struct PcEga* e) { return (count(e, V_DISPLAYED, 1, 6, 1) + 1) << halved(e); }
static inline unsigned syncLine(const struct PcEga* e) { return count(e, V_SYNC, 2, 7, 4) << halved(e); }
static inline unsigned splitLine(const struct PcEga* e) {
	return e->crtc[COMPARE] | (e->crtc[OVERFLOW] >> 4 & 1u) << 8 | (e->vga ? e->crtc[ROW_LINES] >> 6 & 1u : 0) << 9 | (more(e, 0x5e) >> 6 & 1) << 10;
}
static inline unsigned counts(const struct PcEga* e) { return more(e, 0x43) >> 7; }   // twice the characters
static inline unsigned across(const struct PcEga* e) {   // the characters of a whole line
	return ((e->crtc[TOTAL] | (more(e, 0x5d) & 1) << 8) + (e->vga ? 5u : 2u)) << counts(e);
}
static inline unsigned wide(const struct PcEga* e) { return 1u + (e->sequencer[1] >> 3 & 1); }         // a dot is
// (With 15 or 16 bits a dot, a character is what it is with 8: eight bytes)
static inline unsigned characterDots(const struct PcEga* e) {
	unsigned const each = bits(e);
	return (each == 15 || each == 16 ? 4 : each || e->sequencer[1] & 1 ? 8 : 9) * wide(e);
}
// The characters displayed in a line, less one
static inline unsigned lastShown(const struct PcEga* e) { return ((e->crtc[DISPLAYED] | (more(e, 0x5d) >> 1 & 1) << 8) + 1u) * (1 + counts(e)) - 1; }
// A character's dots on the screen. (The EGA's ninth is only a monochrome display's)
static inline unsigned width(const struct PcEga* e) { return e->vga ? characterDots(e) : 8 * wide(e); }
// Where the vertical blanking is, which makes what is displayed there black: some programs cut a picture's bottom off with it
struct Blank { unsigned from, to; };
static struct Blank blanked(const struct PcEga* e) {
	if (!e->vga) {
		return (struct Blank) { UINT32_MAX, UINT32_MAX };
	}
	unsigned const last = e->crtc[V_BLANK] | (e->crtc[OVERFLOW] >> 3 & 1u) << 8 | (e->crtc[ROW_LINES] >> 5 & 1u) << 9;
	unsigned const some = (e->crtc[V_BLANK_END] - last) & 0xff;
	return (struct Blank) { (last + 1) << halved(e), (last + (some ? some : 256)) << halved(e) };
}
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

// Eight dots, a byte each and below 16, in their colours
static inline uint64_t colored(const uint8_t colors[16], uint64_t dots) {
	uint8_t out[8];
#if defined(__aarch64__) && defined(__ARM_NEON)
	vst1_u8(out, vqtbl1_u8(vld1q_u8(colors), vcreate_u8(dots)));
#elif defined(__ARM_NEON)
	uint8x8x2_t const all = { { vld1_u8(colors), vld1_u8(colors + 8) } };
	vst1_u8(out, vtbl2_u8(all, vcreate_u8(dots)));
#else
	for (unsigned n = 0; n < 8; n++) {
		out[n] = colors[dots >> 8 * n & 15];
	}
#endif
	uint64_t all8;
	memcpy(&all8, out, 8);
	return all8;
}

// Some characters of a line, all with the registers as they are
static void characters(struct Pc* pc, struct PcEga* e, unsigned y, unsigned column, unsigned past) {
	uint8_t const* const memory = pc->ram + pcPlanesAt(pc);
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
			unsigned n = 0;
			for (; n + 4 <= all; n += 4, out += 32) {
				uint8_t four[16];
				for (unsigned k = 0; k < 4; k++) {
					unsigned const counted = (base + column + n + k) & 0xffff;
					memcpy(four + 4 * k, memory + ((under & 0x40 ? counted << 2 | counted >> 14 : counted) & reach) * 4, 4);
				}
				typedef uint8_t Dots __attribute__((vector_size(16)));
				Dots dots;
				memcpy(&dots, four, 16);
#ifdef __clang__
				Dots const low = __builtin_shufflevector(dots, dots, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7);
				Dots const high = __builtin_shufflevector(dots, dots, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13, 14, 14, 15, 15);
#else
				Dots const low = __builtin_shuffle(dots, (Dots) { 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7 });
				Dots const high = __builtin_shuffle(dots, (Dots) { 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13, 14, 14, 15, 15 });
#endif
				memcpy(out, &low, 16);
				memcpy(out + 16, &high, 16);
			}
			for (; n < all; n++, out += 8) {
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
			uint64_t const eight = colored(colors, dots);
			memcpy(out, &eight, 8);
		} else {
			uint64_t const eight = colored(colors, dots);
			for (unsigned n = 0; n < 2; n++) {
				uint64_t four = eight >> 32 * n & 0xffffffffu;
				four = (four | four << 16) & 0x0000ffff0000ffffu;
				four = (four | four << 8) & 0x00ff00ff00ff00ffu;
				four |= four << 8;
				memcpy(out + n * 8, &four, 8);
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

static uint32_t highColor(unsigned c, unsigned bits) {
	unsigned const more = bits == 16;
	uint32_t const red = c >> (10 + more) & 31, green = more ? c >> 5 & 63 : (c >> 5 & 31) << 1 | (c >> 9 & 1), blue = c & 31;
	return (red << 3 | red >> 2) << 16 | (green << 2 | green >> 4) << 8 | (blue << 3 | blue >> 2);
}

// From a line to the next, in bytes of all the planes
static uint32_t pitchOf(const struct PcEga* e) {
	unsigned const high = more(e, 0x51) >> 4 & 3, offset = e->crtc[OFFSET] | (high ? high : more(e, 0x43) >> 2 & 1) << 8;
	return bits(e) || more(e, 0x31) & 8 || e->crtc[UNDERLINE] & 0x40 ? offset * 8 : offset * (e->crtc[MODE] & 0x40 ? 8 : 16);
}

// The S3's own cursor: 64 dots of 64 rows, by the words two bits for each. (Without a colour of its own, a dot can be the screen's turned over)
static void showCursor(const struct Pc* pc, const struct PcEga* e, unsigned y, unsigned wide, unsigned bits, const uint32_t* colors, uint32_t* line) {
	int const top = (int) ((more(e, 0x48) & 7) << 8 | more(e, 0x49)), left = (int) ((more(e, 0x46) & 7) << 8 | more(e, 0x47));
	unsigned const row = y - (unsigned) top + (more(e, 0x4f) & 63), first = more(e, 0x4e) & 63;
	if (!(more(e, 0x45) & 1) || !(e->s3.advanced & 1) || (int) y < top || row > 63) {
		return;
	}
	uint8_t const* const from = pc->ram + pcVram(pc) + ((((more(e, 0x4c) & 15) << 8 | more(e, 0x4d)) << 10 | row << 4) & (PC_VRAM_SIZE - 1));
	uint32_t shown[2];
	for (unsigned n = 0; n < 2; n++) {
		uint8_t const* const c = e->s3.stack[n];
		shown[n] = bits == 32 ? c[0] | (uint32_t) c[1] << 8 | (uint32_t) c[2] << 16 : bits > 8 ? highColor(c[0] | (unsigned) c[1] << 8, bits) : colors[c[0]];
	}
	for (unsigned n = first; n < 64 && (unsigned) left + n - first < wide; n++) {
		unsigned const at = (n >> 4) * 4 + (n >> 3 & 1), bit = 7 - (n & 7);
		bool const keep = from[at] >> bit & 1, other = from[at + 2] >> bit & 1;
		uint32_t* const dot = line + left + n - first;
		if (more(e, 0x55) & 0x10) {
			*dot = keep ? shown[!other] : *dot;
		} else {
			*dot = !keep ? shown[!other] : other ? *dot ^ 0xffffff : *dot;
		}
	}
}

// A picture of more than a VGA's, whole as its sync begins: a program that changes it before then isn't seen at it
// Dots by their colours, two at a time
static inline void paint(uint32_t* to, const uint8_t* from, const uint32_t* colors, unsigned count) {
	for (; count >= 8; count -= 8, from += 8, to += 8) {
		uint64_t eight;
		memcpy(&eight, from, 8);
		for (unsigned n = 0; n < 8; n += 2, eight >>= 16) {
			uint32_t one = colors[eight & 0xff], other = colors[eight >> 8 & 0xff];
#ifdef __aarch64__
			// (Kept out of the vector registers, where the compiler would put them together: a small processor waits for that)
			__asm__("" : "+r"(one), "+r"(other));
#endif
			to[n] = one;
			to[n + 1] = other;
		}
	}
	for (; count; count--) {
		*to++ = colors[*from++];
	}
}

// Whether a row's bytes were written since the picture was last made of them, by a bit of the marks that is no state's; and the marks taken back
enum { SHOWN_BIT = 0x80, SVGA_SHOWN = 2 };   // (pc->shownAs, which is odd for the VGA's own)
_Static_assert(!(PC_DISK_SIZE & ((1 << PC_PAGE) - 1)) && !(PC_EGA_DRAWN_SIZE & ((1 << PC_PAGE) - 1)), "the video memory begins with a page");
_Static_assert(PC_PLACES < 8, "the picture has the last bit of the marks");
static bool rowWritten(const struct Pc* pc, uint32_t at, uint32_t bytes) {
	for (uint32_t n = 0; n < (((at & ((1u << PC_PAGE) - 1)) + bytes - 1) >> PC_PAGE) + 1; n++) {
		if (pc->touched[(pcVram(pc) + ((at + (n << PC_PAGE)) & (PC_VRAM_SIZE - 1))) >> PC_PAGE] & SHOWN_BIT) {
			return true;
		}
	}
	return false;
}
static void rowSeen(struct Pc* pc, uint32_t at, uint32_t bytes) {
	for (uint32_t n = 0; n < (((at & ((1u << PC_PAGE) - 1)) + bytes - 1) >> PC_PAGE) + 1; n++) {
		pc->touched[(pcVram(pc) + ((at + (n << PC_PAGE)) & (PC_VRAM_SIZE - 1))) >> PC_PAGE] &= (uint8_t) ~SHOWN_BIT;
	}
}

static void showSvga(struct Pc* pc) {
	struct PcEga* const e = &pc->m.ega;
	unsigned const each = bits(e), bytes = (each + 7) / 8, characters = lastShown(e) + 1;
	unsigned const dots = characters * (each == 15 || each == 16 ? 4 : 8), twice = wide(e) - 1, all = displayed(e);
	unsigned const across = dots << twice < PC_PICTURE_WIDTH ? dots : (unsigned) PC_PICTURE_WIDTH >> twice, down = all < PC_PICTURE_HEIGHT ? all : PC_PICTURE_HEIGHT;
	unsigned const rowLines = ((e->crtc[ROW_LINES] & 31) + 1u) << (e->crtc[ROW_LINES] >> 7) << halved(e), split = splitLine(e) << halved(e);
	bool const off = !(e->attributeAt & 0x20) || e->sequencer[1] & 0x20;
	uint32_t const pitch = pitchOf(e);
	uint8_t const* const from = pc->ram + pcVram(pc);
	uint32_t colors[256];
	for (unsigned n = 0; n < 256 && each <= 8; n++) {
		uint8_t const* const c = e->dac[(each ? n : colorOf(e, n & 15)) & e->dacMask];
		colors[n] = e->fine ? (uint32_t) c[0] << 16 | (uint32_t) c[1] << 8 | c[2] : eightBits(c);
	}
	pc->width = across << twice;
	pc->height = down;
	uint32_t line[PC_PICTURE_WIDTH];
	// The rows nothing was written to stay, unless the picture lies elsewhere now or has other colours, or a cursor goes over it
	uint32_t const lies[8] = { across | down << 16, twice | each << 8 | rowLines << 16, split, off, pitch, e->start, e->attribute[PLANES], 0 };
	unsigned const span = each ? across * bytes : (across + 7) / 8 * 4;
	bool const cursor = more(e, 0x45) & 1;
	bool const stays = pc->shownAs == SVGA_SHOWN && !cursor && !memcmp(pc->shownLies, lies, sizeof(lies)) && (each > 8 || !memcmp(pc->shownColors, colors, sizeof(colors)));
	for (unsigned y = 0; y < down; y++) {
		uint32_t* const to = pc->picture + y * pc->width;
		bool const below = y > split;
		unsigned const row = (below ? y - split - 1 : y) / rowLines;
		if (y && !more(e, 0x45) && below == (y - 1 > split) && (below ? y - split - 2 : y - 1) / rowLines == row) {
			memcpy(to, to - pc->width, pc->width * sizeof(*to));
			continue;
		}
		uint32_t at = ((below ? 0 : e->start) + row * pitch) & (PC_VRAM_SIZE - 1);
		if (stays && !rowWritten(pc, at, span)) {
			continue;
		}
		if (each == 8 && !off && !twice && !cursor && at + across <= PC_VRAM_SIZE) {
			paint(to, from + at, colors, across);
			continue;
		}
		if (off) {
			memset(line, 0, sizeof(line));
		} else if (!each) {
			for (unsigned x = 0; x < across; x += 8, at = (at + 4) & (PC_VRAM_SIZE - 1)) {
				uint64_t const eight = spread(from[at]) | spread(from[at + 1]) << 1 | spread(from[at + 2]) << 2 | spread(from[at + 3]) << 3;
				for (unsigned n = 0; n < 8; n++) {
					line[x + n] = colors[eight >> 8 * n & e->attribute[PLANES] & 15];
				}
			}
		} else {
			for (unsigned x = 0; x < across; x++, at = (at + bytes) & (PC_VRAM_SIZE - 1)) {
				line[x] = bytes == 1 ? colors[from[at]] : bytes == 2 ? highColor(from[at] | (unsigned) from[at + 1] << 8, each) :
					from[at] | (uint32_t) from[at + 1] << 8 | (uint32_t) from[at + 2] << 16;
			}
		}
		if (each && !off) {
			showCursor(pc, e, y, across, each, colors, line);
		}
		if (!twice) {
			memcpy(to, line, across * sizeof(*line));
			continue;
		}
		for (unsigned x = 0; x < across; x++) {
			to[2 * x] = to[2 * x + 1] = line[x];
		}
	}
	for (unsigned row = 0; row <= (down - 1) / rowLines; row++) {
		rowSeen(pc, (e->start + row * pitch) & (PC_VRAM_SIZE - 1), span);
		if (split < down) {
			rowSeen(pc, row * pitch & (PC_VRAM_SIZE - 1), span);
		}
	}
	memcpy(pc->shownLies, lies, sizeof(lies));
	if (each <= 8) {
		memcpy(pc->shownColors, colors, sizeof(colors));
	}
	pc->shownAs = cursor ? 0 : SVGA_SHOWN;
}

static void show(struct Pc* pc) {
	struct PcEga* const e = &pc->m.ega;
	if (e->svga) {
		showSvga(pc);
		return;
	}
	uint32_t colors[256] = { 0 };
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
	uint64_t const as = 1 | (uint64_t) border << 1 | (uint64_t) most << 9 | (uint64_t) pc->height << 19 | (uint64_t) x << 28 | (uint64_t) high << 38;
	struct Blank const blank = blanked(e);
	bool const cut = blank.from < high;
	bool const stays = !cut && pc->shownAs == as && !e->changes && !memcmp(pc->shownColors, colors, sizeof(colors));
	unsigned done = 0;
	bool same = false;                 // the line before had these colours from its first dot to its last
	for (uint32_t line = 0; line < pc->height; line++) {
		bool const in = line >= y && line - y < high;
		uint32_t at = line * most, end = at + most;
		if (stays && (!in || !memcmp(pc->shown + at, from + at, most))) {
			same = true;
			continue;
		}
		if (!e->changes && in) {
			memcpy(pc->shown + at, from + at, most);
		}
		// (Most lines of 200 are there twice)
		if (done == e->changes && line > y && in && !memcmp(from + at, from + at - most, most)) {
			if (same) {
				memcpy(pc->picture + at, pc->picture + at - most, most * sizeof(*pc->picture));
				continue;
			}
			same = true;
		} else {
			same = done == e->changes;
		}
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
			if (at < until && at < ends) {
				uint32_t const last = until < ends ? until : ends;
				paint(pc->picture + at, from + at, colors, last - at);
				at = last;
			}
			for (; at < until; at++) {
				pc->picture[at] = colors[border];
			}
		}
	}
	if (!stays) {
		memcpy(pc->shownColors, colors, sizeof(colors));
	}
	for (unsigned line = blank.from; cut && line < blank.to && line < high && y + line < pc->height; line++) {
		memset(pc->picture + (y + line) * most, 0, most * sizeof(*pc->picture));
	}
	pc->shownAs = e->changes || cut ? 0 : as;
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
	e->steady = real && (pc->ownRate ? apart > PC_FRAME_CLOCKS / 2 && apart < PC_FRAME_CLOCKS * 5 / 4 : apart > PC_FRAME_CLOCKS - off && apart < PC_FRAME_CLOCKS + off);
	e->period = e->steady ? (uint32_t) apart : PC_FRAME_CLOCKS;
	e->synced = e->run;
	e->next = (uint16_t) pair(e->crtc, START);
	unsigned const high = more(e, 0x69) & 15;
	e->start = ((high ? high : (more(e, 0x31) >> 4 & 3) | (more(e, 0x51) & 3) << 2) << 16 | e->next) * 4 & (PC_VRAM_SIZE - 1);
	e->s3.events |= pcHasSvga(pc);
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
	} else if (e->vsync && (e->line >> half & 15) == (e->crtc[V_SYNC_END] & 15)) {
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
		uint64_t const fit = arqOverAny(passed, each);
		unsigned const all = across(e), rest = e->column < all ? all - e->column : 1, count = fit < rest ? (unsigned) fit : rest;
		uint64_t const part = e->part + (uint64_t) count * each;
		uint64_t const whole = arqOverAny(part, r.dots);
		e->run += whole;
		e->part = (uint32_t) (part - whole * r.dots);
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

// Until the end of this line nothing is drawn but it, and of the memory only what it is from can matter to that
static void hush(struct Pc* pc) {
	struct PcEga const* const e = &pc->m.ega;
	struct Rate const r = rate(e);
	unsigned const all = across(e), rest = e->column < all ? all - e->column : 1;
	pc->quiet = e->run + arqOverAny((uint64_t) rest * characterDots(e) * r.clocks + e->part, r.dots);
	pc->quietFrom = pc->quietSize = 0;
	if (e->svga || e->line >= displayed(e)) {
		return;
	}
	uint8_t const mode = e->crtc[MODE], under = e->vga ? e->crtc[UNDERLINE] : 0;
	unsigned const reach = e->sequencer[4] & 2 ? 0xffff : 0x3fff, slow = under & 0x20 ? 2 : mode >> 3 & 1;
	unsigned const first = e->row + (e->vga && !isPinned(e) ? e->crtc[PRESET] >> 5 & 3 : 0), last = first + ((e->crtc[DISPLAYED] + 2u) >> slow);
	unsigned const shift = under & 0x40 ? 2 : mode & 0x40 ? 0 : 1, end = ((last + 1) << shift) - 1;
	// (Text is from its fonts too, and the CGA's modes and what goes round the memory's end from more than one place: then it's all of it)
	bool const simple = e->attribute[PALETTE] & 1 && (mode & 3) == 3 && end <= reach;
	pc->quietFrom = simple ? pcPlanesAt(pc) + (first << shift) * 4 : 0;
	pc->quietSize = simple ? (end + 1 - (first << shift)) * 4 : UINT32_MAX;
}

// --- The memory

static inline bool isChained(const struct PcEga* e) { return e->vga && e->sequencer[4] & 8; }

bool pcSvgaAt(const struct Pc* pc, uint32_t address, unsigned size, uint32_t* at) {
	struct PcS3 const* const s = &pc->m.ega.s3;
	uint32_t place;
	if (s->linearSize && address - s->linear <= s->linearSize - size) {
		place = s->linearFirst + (address - s->linear);
	} else if (s->windowed && !s->mapped && address - 0xa0000 <= 0x10000 - size) {
		place = s->window + (address & 0xffff);
	} else {
		return false;
	}
	*at = pcVram(pc) + (place & (PC_VRAM_SIZE - 1));
	return true;
}

static bool decode(const struct Pc* pc, uint32_t address, uint32_t* at) {
	struct PcEga const* const e = &pc->m.ega;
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
	offset = (offset & (e->sequencer[4] & 2 ? 0xffff : 0x3fff)) * 4;
	*at = pcPlanesAt(pc) + (e->s3.window ? (offset + e->s3.window) & (PC_VRAM_SIZE - 1) : offset);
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
	if (e->s3.mapped && address - 0xa0000 < 0x10000) {
		return pcS3Read((struct Pc*) (uintptr_t) pc, address & 0xffff);
	}
	if (pcSvgaAt(pc, address, 1, &at)) {
		return pc->ram[at];
	}
	if (!decode(pc, address, &at)) {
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

// (The place is 4 bytes', one of each plane, or one's)
static inline void before(struct Pc* pc, uint32_t at, uint64_t to) {
	if (to >= pc->quiet || at - pc->quietFrom < pc->quietSize) {
		pcEgaRun(pc, to);
		if (to >= pc->quiet) {
			hush(pc);
		}
	}
}

static inline void store(struct Pc* pc, uint32_t address, uint8_t data, bool timed, uint64_t to) {
	struct PcEga const* const e = &pc->m.ega;
	uint32_t at;
	if (e->s3.mapped && address - 0xa0000 < 0x10000) {
		if (timed) {
			pcEgaRun(pc, to);
		}
		pcS3Write(pc, address & 0xffff, 1, data);
		return;
	}
	if (pcSvgaAt(pc, address, 1, &at)) {
		if (timed) {
			before(pc, at, to);
		}
		pc->ram[at] = data;
		pcTouch(pc, at);
		return;
	}
	if (!decode(pc, address, &at)) {
		return;
	}
	if (timed) {
		before(pc, at, to);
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

// Most programs of 256 colours write bytes as they are, to all planes by the address's two lowest bits or to some of them at once
enum { ASK = PC_EGA_ASK, MANY = PC_EGA_MANY, CHAINED = PC_EGA_CHAINED, APART = PC_EGA_APART };
static __attribute__((noinline)) void ask(struct Pc* pc) {
	struct PcEga const* const e = &pc->m.ega;
	uint8_t const* const g = e->graphics;
	bool const plain = e->vga && e->misc & 2 && (g[6] & 14) == 4 && e->sequencer[4] & 2 && !e->s3.window && !e->s3.windowed && !(g[5] & 3) && !(g[3] & 31) && !(g[1] & 15) && g[8] == 0xff;
	pc->simplePlanes = pcPlanes(e->sequencer[2]);
	pc->simple = !plain ? MANY : isChained(e) ? (e->sequencer[2] & 15) == 15 ? CHAINED : MANY : e->sequencer[4] & 4 ? APART : MANY;
}
bool pcEgaWriteWhole(struct Pc* pc, uint32_t address, unsigned n, uint32_t data, uint64_t to) {
	if (pc->simple == ASK) {
		ask(pc);
	}
	uint32_t const offset = address - 0xa0000;
	if (pc->simple == MANY || offset >= 0x10000 || pc->m.ega.s3.mapped) {
		return false;
	}
	if (pc->simple == CHAINED) {
		if ((offset & 3) + n > 4) {
			return false;
		}
		uint32_t const at = pcPlanesAt(pc) + (offset & ~3u) * 4;
		before(pc, at, to);
		if (n == 4) {
			memcpy(pc->ram + at, &data, 4);
		} else {
			for (unsigned i = 0; i < n; i++) {
				pc->ram[at + (offset & 3) + i] = (uint8_t) (data >> 8 * i);
			}
		}
		pc->touched[at >> PC_PAGE] = 0xff;
		return true;
	}
	if (offset + n > 0x10000) {
		return false;
	}
	uint32_t const mask = pc->simplePlanes;
	for (unsigned i = 0; i < n; i++) {
		uint32_t const at = pcPlanesAt(pc) + (offset + i) * 4;
		before(pc, at, to);
		put(pc, at, (get(pc, at) & ~mask) | ((data >> 8 * i & 0xff) * 0x01010101u & mask));
	}
	return true;
}

// So many bytes at once, all before pc->quiet: from memory, or n of data's again and again. False when each has to be asked about
bool pcEgaWriteMany(struct Pc* pc, uint32_t address, const uint8_t* from, uint32_t data, unsigned n, uint32_t size) {
	if (pc->simple == ASK) {
		ask(pc);
	}
	uint32_t const offset = address - 0xa0000, last = offset + size - 1;
	if (pc->simple == MANY || offset >= 0x10000 || last >= 0x10000 || pc->m.ega.s3.mapped || pc->quietSize == UINT32_MAX) {
		return false;
	}
	bool const chained = pc->simple == CHAINED;
	uint32_t const planes = pcPlanesAt(pc), low = planes + (chained ? offset & ~3u : offset) * 4, high = planes + (chained ? last & ~3u : last) * 4 + 4;
	if (low < pc->quietFrom + pc->quietSize && high > pc->quietFrom) {
		return false;
	}
	uint32_t const mask = pc->simplePlanes;
	uint32_t i = 0;
	if (chained) {
		// Whole screens come this way: four bytes at a time, as they lie in the four planes
		uint8_t* const to = pc->ram + planes;
		bool const fours = from || n == 4;
		for (uint32_t const ahead = -offset & 3; i < size && (!fours || i < ahead); i++) {
			to[((offset + i) & ~3u) * 4 + ((offset + i) & 3)] = from ? from[i] : (uint8_t) (data >> 8 * (i & (n - 1)));
		}
		uint8_t* at = to + (offset + i) * 4;
		if (from) {
			for (; size - i >= 4; i += 4, at += 16) {
				memcpy(at, from + i, 4);
			}
		} else if (i < size) {
			uint32_t const turned = data >> 8 * (i & 3) | (uint64_t) data << (32 - 8 * (i & 3));
			for (; size - i >= 4; i += 4, at += 16) {
				memcpy(at, &turned, 4);
			}
		}
		for (; i < size; i++) {
			to[((offset + i) & ~3u) * 4 + ((offset + i) & 3)] = from ? from[i] : (uint8_t) (data >> 8 * (i & (n - 1)));
		}
	}
	for (; i < size; i++) {
		uint32_t const at = planes + (offset + i) * 4;
		put(pc, at, (get(pc, at) & ~mask) | ((from ? from[i] : (uint8_t) (data >> 8 * (i & (n - 1)))) * 0x01010101u & mask));
	}
	for (uint32_t page = low >> PC_PAGE; page <= (high - 1) >> PC_PAGE; page++) {
		pc->touched[page] = 0xff;
	}
	return true;
}

bool pcEgaPortIsApart(const struct Pc* pc, unsigned port) {
	struct PcEga const* const e = &pc->m.ega;
	return port == 0x3c4 || port == 0x3ce || (port == 0x3c5 && e->sequencerAt == 2) || (port == 0x3cf && (e->graphicsAt < 5 || e->graphicsAt == 8));
}

void pcEgaWrite(struct Pc* pc, uint32_t address, uint8_t data) { store(pc, address, data, false, 0); }
void pcEgaWriteAt(struct Pc* pc, uint32_t address, uint8_t data, uint64_t to) { store(pc, address, data, true, to); }

// --- The ports: 3C0h to 3CFh, and 3D0h to 3DFh or 3B0h to 3BFh as the card is set

// The S3 can lock some of the VGA's registers, or some of their bits
static uint8_t locked(const struct PcEga* e, unsigned reg, uint8_t data) {
	static uint8_t const down[25] = { [V_TOTAL] = 0xff, [OVERFLOW] = 0xad, [ROW_LINES] = 0x20, [V_SYNC] = 0xff, [V_SYNC_END] = 15, [21] = 0xff, [22] = 0xff };
	static uint8_t const over[25] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, [MODE] = 4 };
	unsigned const locks = more(e, 0x35), kept = reg > COMPARE ? 0 : (locks & 0x10 ? down[reg] : 0) | (locks & 0x20 ? over[reg] : 0);
	return (uint8_t) ((e->crtc[reg] & kept) | (data & ~kept));
}

static bool answers(const struct PcEga* e, unsigned port) { return (port & 0x3f0) == 0x3c0 || (port & 0x3f0) == (e->misc & 1 ? 0x3d0 : 0x3b0); }

static uint8_t status(const struct PcEga* e, unsigned column, uint8_t shown) {
	static uint8_t const pairs[4][2] = { { 0, 2 }, { 1, 3 }, { 4, 5 }, { 6, 7 } };
	uint8_t const* const seen = pairs[e->attribute[18] >> 4 & 3];
	bool const off = column > lastShown(e) || e->line >= displayed(e);
	return (uint8_t) (off | e->vsync << 3 | (shown >> seen[0] & 1) << 4 | (shown >> seen[1] & 1) << 5);
}

// Programs ask for the status over and over as they wait for the beam. Where it is in the same line still, what it has come to is worked out
// and nothing drawn: that is done at once later, up to where it is by then. Only for 256 colours that are the DAC's as they are
bool pcEgaStatus(struct Pc* pc, unsigned port, uint64_t to, uint8_t* data) {
	struct PcEga* const e = &pc->m.ega;
	if ((port & 15) != 10 || !answers(e, port) || !e->vga || e->svga || e->run > to) {
		return false;
	}
	struct Rate const r = rate(e);
	uint32_t const each = characterDots(e) * r.clocks;
	uint64_t const passed = (to - e->run + 1) * r.dots - 1 - e->part, fit = passed < each ? 0 : arqOverAny(passed, each);
	unsigned const all = across(e), y = e->line + top(e), most = e->crtc[DISPLAYED] + 2u;
	if (e->column + fit >= all) {
		return false;
	}
	unsigned const column = e->column + (unsigned) fit, past = column < most ? column : most;
	uint8_t shown = e->shown;
	if (e->column < past && e->line < displayed(e) && y < height(e)) {
		uint8_t const mode = e->crtc[MODE], under = e->crtc[UNDERLINE], control = e->attribute[PALETTE];
		uint64_t colors[2];
		memcpy(colors, e->attribute, 16);
		uint64_t const low = 0x0f0f0f0f0f0f0f0fu, first = 0x0706050403020100u;
		if ((control & 0x41) != 0x41 || !(e->graphics[5] & 0x40) || (e->attribute[PLANES] & 15) != 15 || e->dacMask != 0xff || !(e->attributeAt & 0x20) ||
			e->sequencer[1] & 0x20 || (colors[0] & low) != first || (colors[1] & low) != first + 0x0808080808080808u ||
			under & 0x20 || (mode & 11) != 3 || !((under | mode) & 0x40)) {
			return false;
		}
		unsigned const reach = e->sequencer[4] & 2 ? 0xffff : 0x3fff;
		unsigned const counted = (e->row + (!isPinned(e) ? e->crtc[PRESET] >> 5 & 3 : 0u) + past - 1) & 0xffff;
		shown = pc->ram[pcPlanesAt(pc) + ((under & 0x40 ? counted << 2 | counted >> 14 : counted) & reach) * 4];
	}
	e->attributeData = 0;
	*data = status(e, column, shown);
	return true;
}

// What only the VGA tells
static uint8_t vgaIn(struct Pc* pc, unsigned port) {
	struct PcEga* const e = &pc->m.ega;
	switch (port) {
	case 0: return e->attributeAt;
	case 1: return (e->attributeAt & 31) <= SELECT ? e->attribute[e->attributeAt & 31] : 0;
	case 2: return (uint8_t) (e->pending << 7 | 0x10);
	case 3: return 1;
	case 4: return e->sequencerAt;
	case 5: return e->sequencerAt < 5 ? e->sequencer[e->sequencerAt] : e->sequencerAt >= S3_CLOCKS && pcHasSvga(pc) ? pcS3Sequencer(pc, e->sequencerAt) : 0;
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
		return vgaIn(pc, port & 15);
	}
	if ((port & 0x3f0) == 0x3c0) {
		// (The switches: an Enhanced Color Display with its 350 lines)
		return (port & 15) == 2 ? (uint8_t) (e->pending << 7 | (PC_EGA_SWITCHES >> (3 - (e->misc >> 2 & 3)) & 1) << 4) : 0xff;
	}
	switch (port & 15) {
	case 4: return e->vga ? e->crtcAt : 0xff;
	case 5:
		if (e->vga) {
			return e->crtcAt <= COMPARE ? e->crtc[e->crtcAt] : pcHasSvga(pc) ? pcS3Crtc(pc, e->crtcAt) : 0xff;
		}
		return e->crtcAt >= START && e->crtcAt < V_SYNC ? e->crtc[e->crtcAt] : e->crtcAt < V_SYNC || e->crtcAt > V_SYNC_END ? 0xff : 0;
	case 10: e->attributeData = 0; return status(e, e->column, e->shown);
	default: return 0xff;
	}
}

static void write(struct Pc* pc, unsigned port, uint8_t data) {
	struct PcEga* const e = &pc->m.ega;
	if (!answers(e, port) || (more(e, 0x33) & 0x10 && port >= 0x3c6 && port <= 0x3c9)) {
		return;
	}
	if ((port & 0x3f0) != 0x3c0) {
		if ((port & 15) == 4) {
			e->crtcAt = data & (pcHasSvga(pc) ? 0x7f : 31);
		} else if (e->crtcAt > 31) {
			if ((port & 15) == 5) {
				pcS3SetCrtc(pc, e->crtcAt, data);
			}
		} else if ((port & 15) == 5) {
			if (e->vga && e->crtcAt <= OVERFLOW && e->crtc[V_SYNC_END] & 0x80) {
				// (Protected, but for the split's bit)
				uint8_t const free = more(e, 0x33) & 2 ? 0x52 : 0x10;
				data = e->crtcAt == OVERFLOW ? (uint8_t) ((e->crtc[OVERFLOW] & ~free) | (data & free)) : e->crtc[e->crtcAt];
			}
			data = locked(e, e->crtcAt, data);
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
			if (!e->vga || (reg >= PALETTE ? reg != OVERSCAN || !(more(e, 0x33) & 0x40) : !(e->attributeAt & 0x20) && !(more(e, 0x33) & 0x40))) {
				e->attribute[reg] = data & (e->vga && (reg == PALETTE || reg == OVERSCAN) ? 0xff : 0x3f);
			}
		} else {
			e->attributeAt = data & 0x3f;
		}
		e->attributeData ^= 1;
		break;
	case 2:
		e->misc = data;
		if (pcHasSvga(pc) && (data & 12) == 12 && e->s3.sequencer[0x15 - S3_CLOCKS] & 2) {
			pcS3Clock(&e->s3);
		}
		break;
	case 4: e->sequencerAt = data & (pcHasSvga(pc) ? 31 : 15); break;
	case 5:
		if (e->sequencerAt < 5) {
			e->sequencer[e->sequencerAt] = data;
		} else if (e->sequencerAt >= S3_CLOCKS && pcHasSvga(pc)) {
			pcS3SetSequencer(pc, e->sequencerAt, data);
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

// Whether the picture is one of more: dots that are in one place, or more planes' dots than a VGA's display has
static void look(struct Pc* pc) {
	struct PcEga* const e = &pc->m.ega;
	bool const had = e->svga, large = e->attribute[PALETTE] & 1 && !(e->graphics[5] & 0x60) &&
		(((lastShown(e) + 1) * characterDots(e) > PC_WIDTH_MOST) || displayed(e) > PC_HEIGHT_MOST);
	e->svga = pcHasSvga(pc) && (bits(e) || large);
	if (had && !e->svga) {
		for (unsigned n = 0; n < 256; n++) {
			setFirst(pc, n, e->dac[n]);
		}
		e->changes = 0;
	}
}

void pcEgaOut(struct Pc* pc, unsigned port, uint8_t data) {
	struct PcEga* const e = &pc->m.ega;
	if ((port & 15) >= 6 && (port & 0x3ff) <= 0x3c9) {
		write(pc, port, data);       // (nothing of what follows)
		return;
	}
	if (pcEgaPortIsApart(pc, port)) {
		write(pc, port, data);
		if (port == 0x3c5 && pc->simple == APART) {
			pc->simplePlanes = pcPlanes(e->sequencer[2]);
		} else if (port & 1) {
			pc->simple = ASK;
		}
		return;
	}
	pc->simple = ASK;
	pc->quiet = 0;
	// (The part of a clock it is ahead is counted by the dots' own rate)
	uint32_t const was = rate(e).dots;
	write(pc, port, data);
	uint32_t const is = rate(e).dots;
	e->part = is == was ? e->part : (uint32_t) ((uint64_t) e->part * is / was);
	if (pcHasSvga(pc)) {
		look(pc);
	}
}

void pcEgaKeep(const struct Pc* pc, uint8_t* to) {
	struct PcEga const* const e = &pc->m.ega;
	memset(to, 0, PC_EGA_KEPT);
	memcpy(to, e->crtc, 32);
	memcpy(to + 32, e->sequencer, 8);
	memcpy(to + 40, e->graphics, 16);
	memcpy(to + 56, e->attribute, 32);
	uint8_t const more[14] = {
		e->crtcAt, e->sequencerAt, e->graphicsAt, e->attributeAt, e->misc, e->feature, e->dacMask, e->fine, (uint8_t) e->s3.advanced, (uint8_t) (e->s3.advanced >> 8),
		e->s3.dots, e->s3.divider, e->s3.stacked, 0,
	};
	memcpy(to + 88, more, sizeof(more));
	memcpy(to + 102, e->s3.crtc, S3_REGS);
	memcpy(to + 166, e->s3.sequencer, S3_CLOCK_REGS);
}
void pcEgaBack(struct Pc* pc, const uint8_t* from) {
	struct PcEga* const e = &pc->m.ega;
	uint32_t const was = rate(e).dots;
	uint8_t const* const more = from + 88;
	pc->quiet = pc->simple = 0;
	pcEgaColorBits(pc, more[7] & 1);
	memcpy(e->crtc, from, 32);
	memcpy(e->sequencer, from + 32, 8);
	memcpy(e->graphics, from + 40, 16);
	memcpy(e->attribute, from + 56, 32);
	e->attributeAt = more[3] & 0x3f;
	e->attributeData = 0;
	e->misc = more[4];
	e->feature = more[5];
	e->dacMask = more[6];
	if (pcHasSvga(pc)) {
		e->s3.advanced = (uint16_t) (more[8] | more[9] << 8);
		e->s3.dots = more[10];
		e->s3.divider = more[11];
		e->s3.stacked = more[12];
		memcpy(e->s3.crtc, from + 102, S3_REGS);
		memcpy(e->s3.sequencer, from + 166, S3_CLOCK_REGS);
		pcS3Loaded(pc);
	}
	e->crtcAt = more[0] & (pcHasSvga(pc) ? 0x7f : 31);
	e->sequencerAt = more[1] & (pcHasSvga(pc) ? 31 : 15);
	e->graphicsAt = more[2] & 15;
	e->part = (uint32_t) ((uint64_t) e->part * rate(e).dots / was);
	if (pcHasSvga(pc)) {
		look(pc);
	}
}

static bool isAsked(const struct PcEga* e) { return more(e, 0x32) & 0x10 && e->s3.wanted & 1; }
bool pcEgaInterrupts(const struct Pc* pc) { return (pc->m.ega.crtc[V_SYNC_END] & 0x30) == 0x10 || isAsked(&pc->m.ega); }
bool pcEgaLine(const struct Pc* pc) {
	struct PcEga const* const e = &pc->m.ega;
	return ((e->crtc[V_SYNC_END] & 0x30) == 0x10 && e->pending) || (isAsked(e) && e->s3.events & 1);
}

uint64_t pcEgaNext(const struct Pc* pc) {
	struct PcEga const* const e = &pc->m.ega;
	unsigned const at = syncLine(e), all = lines(e);
	uint64_t const characters = (uint64_t) (e->line < at ? at - e->line : e->line < all ? all - e->line + at : at + 1u) * across(e);
	uint64_t const dots = (characters > e->column ? characters - e->column : 1) * characterDots(e);
	struct Rate const r = rate(e);
	return e->run + (dots * r.clocks + e->part + r.dots - 1) / r.dots;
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
	pc->quiet = pc->simple = 0;
	e->period = PC_FRAME_CLOCKS;
	e->vga = pcHasVga(pc);
	e->dacMask = 0xff;
	e->crtc[V_SYNC_END] = 0x20;      // (no interrupts until the BIOS has set it up)
	pcS3Power(pc);
}

void pcEgaLoaded(struct Pc* pc) {
	struct PcEga* const e = &pc->m.ega;
	pc->quiet = pc->simple = 0;
	e->vga = pcHasVga(pc);
	pcS3Loaded(pc);
	e->svga = e->svga && pcHasSvga(pc);
	e->part %= rate(e).dots;
	e->twice = e->twice != 0;
	e->below = e->below != 0;
	e->dacPart %= 3;
	e->dacReading = e->dacReading != 0;
	e->changes = e->changes <= PC_CHANGES_MOST ? e->changes : 0;
	e->crtcAt &= pcHasSvga(pc) ? 0x7f : 31;
	e->start &= PC_VRAM_SIZE - 4;
	e->sequencerAt &= pcHasSvga(pc) ? 31 : 15;
	e->graphicsAt &= 15;
	e->attributeAt &= 0x3f;
	e->scan &= 31;
	e->line &= 2047;
	e->column &= 1023;
	e->attributeData = e->attributeData != 0;
	e->steady = e->steady != 0;
	e->vsync = e->vsync != 0;
	e->pending = e->pending != 0;
	if (e->period <= PC_FRAME_CLOCKS / 2 || e->period >= PC_FRAME_CLOCKS * 5 / 4) {
		e->period = PC_FRAME_CLOCKS;
	}
	if (e->run > pc->m.clock || pc->m.clock - e->run >= 18) {
		e->run = pc->m.clock;
	}
	e->synced = e->synced <= e->run ? e->synced : e->run;
}
