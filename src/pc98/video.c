/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// The PC-98's display: a graphics display controller for the text and one for the dots, the characters' ROM, the colours, and the GRCG
// that stands between the processor and the four planes.

#include "pc98.h"
#include "over.h"

#include <stddef.h>
#include <string.h>

// Port 68h's flip-flops and 6Ah's, by their numbers
enum { SIMPLE = 1, MONO = 2, WIDE = 4, TALL = 8, HIDES_ODD = 16, DOTS = 32, UNLOCKED = 64, ON = 128 };
enum { SIXTEEN = 1 };
enum { SHOWN = 1, BLINKS = 2, REVERSED = 4, UNDER = 8, BESIDE = 16 };   // the text's attributes; the colour is above
// One of the controller's clocks is four dots, two of them to a character: of 21.0526 MHz, which is the machine's own clock here, or of 25.175 for 31.47 kHz
enum { PARTS = 200, SLOW_DOTS = 4 * PARTS, SWIFT_DOTS = 669 };

static void forget(struct Pc98* pc) {
	for (unsigned y = 0; y < PC98_TALLEST; y++) {
		pc->drawn[y].known = false;
	}
}
void pc98VideoPower(struct Pc98* pc) {
	pc->quiet = 0;
	pc->deepKnown = false;
	forget(pc);
	struct Pc98Video* const v = &pc->m.video;
	upd7220Power(&v->text);
	upd7220Power(&v->graphics);
	v->modes = TALL;
	v->digital[0] = 0x37;
	v->digital[1] = 0x15;
	v->digital[2] = 0x26;
	v->digital[3] = 0x04;
}

// --- What a character looks like

static bool kept(const struct Pc98* pc) { return pc->switches[0][(0x8e1e - 0x841e) >> 8] & 4; }

// Its dots in one line, from the code as the text memory has it: the first byte is the character's own, or the row of a two-byte one less
// 20h, and the second its column, as JIS has them
static uint8_t dots(const struct Pc98* pc, unsigned low, unsigned high, unsigned line, bool right) {
	uint8_t const* const font = pc->roms->font;
	if (line >= 16) {
		return 0;
	}
	if (!high) {
		return font[0x800 + low * 16 + line];
	}
	unsigned const row = low & 0x7f, column = high & 0x7f;
	if (row >= 0x56 && row <= 0x57) {
		return pc->ownFont[kept(pc)][((row - 0x56) * 128 + column) * 32 + (right ? 16 : 0) + line];
	}
	if (row < 1 || row > 92 || column < 32) {
		return 0;
	}
	return font[0x1800 + ((row - 1) * 96 + column - 32) * 32 + (right ? 16 : 0) + line];
}

// Whether a character's right half is in the next cell: for JIS's own rows whatever code that has. The others, but for rows 9 to 11 that are
// one cell wide, may have something else there, and then only their left half is seen
static bool isPair(const uint8_t cell[2], const uint8_t next[2]) {
	unsigned const row = cell[0] & 0x7f;
	if (!cell[1] || !row || (row >= 9 && row <= 11)) {
		return false;
	}
	return row <= 8 || (row >= 16 && row <= 84) || (!((cell[0] ^ next[0]) & 0x7f) && !((cell[1] ^ next[1]) & 0x7f));
}

// --- The picture

static uint32_t digital(unsigned color) {
	return (color & 4 ? 0x00ff00u : 0) | (color & 2 ? 0xff0000u : 0) | (color & 1 ? 0x0000ffu : 0);
}
static uint32_t colorOf(const struct Pc98Video* v, unsigned color) {
	if (v->modes2 & SIXTEEN) {
		uint8_t const* const c = v->analog[color & 15];
		return (uint32_t) (c[1] * 17) << 16 | (uint32_t) (c[0] * 17) << 8 | (uint32_t) (c[2] * 17);
	}
	static uint8_t const pairs[4] = { 3, 1, 2, 0 };   // (ports A8h to AEh: colours 3 and 7, 1 and 5, 2 and 6, 0 and 4)
	uint8_t const two = v->digital[pairs[color & 3]];
	return digital(color & 4 ? two : two >> 4);
}

// The dots' controller has a word of 16 dots where the text's has a character, or two of its words with the clock of 5 MHz
static unsigned textClock(const struct Pc98Video* v) { return v->swift ? SWIFT_DOTS : SLOW_DOTS; }
static unsigned graphicsClock(const struct Pc98Video* v) { return textClock(v) * (v->clocks == 3 ? 1 : 2); }
// How many clocks of a controller go into the time up to there, that so many have gone by, and when the next so many will have
static uint64_t clocksTo(const struct Pc98Video* v, unsigned which, uint64_t to, unsigned each) {
	return to > v->ran[which] ? arqOverAny((to - v->ran[which]) * PARTS - v->parts[which], each) : 0;
}
static void goes(struct Pc98Video* v, unsigned which, uint64_t clocks, unsigned each) {
	uint64_t const parts = clocks * each + v->parts[which];
	uint64_t const whole = arqOver(parts, PARTS);
	v->ran[which] += whole;
	v->parts[which] = (uint8_t) (parts - whole * PARTS);
}
static uint64_t timeOf(const struct Pc98Video* v, unsigned which, uint64_t clocks, unsigned each) { return v->ran[which] + arqOver(clocks * each + v->parts[which] + PARTS - 1, PARTS); }

// Four bits, a byte for each with the leftmost first
#define FOUR(n) ((n) >> 3 & 1u) | ((n) >> 2 & 1u) << 8 | ((n) >> 1 & 1u) << 16 | ((n) & 1u) << 24
static uint32_t const apart[16] = { FOUR(0), FOUR(1), FOUR(2), FOUR(3), FOUR(4), FOUR(5), FOUR(6), FOUR(7), FOUR(8), FOUR(9), FOUR(10), FOUR(11), FOUR(12), FOUR(13),
	FOUR(14), FOUR(15) };
#undef FOUR

// Each of the two has lines of its own number, and starts with the other: 480 of dots go with 475 of 25 rows of text
unsigned pc98Lines(const struct Pc98Video* v) {
	unsigned const lines = v->graphics.across && v->graphics.down > v->text.down ? v->graphics.down : v->text.down;
	return lines < PC98_TALLEST ? lines : PC98_TALLEST;
}
// Whether any of it was the text's
static bool paintLine(const struct Pc98* pc, uint32_t* out, struct Upd7220Line graphics, struct Upd7220Line line, const uint32_t colors[16]) {
	struct Pc98Video const* const v = &pc->m.video;
	if (!graphics.shown) {
		memset(out, 0, PC98_WIDTH * 4);
	}
	if (graphics.shown && v->deep) {
		uint32_t const* const deepColors = pc->deepShown;
		// (The controller counts 16 dots to a word here too)
		uint32_t const page = v->deepWhole ? 0 : (uint32_t) v->shown << 18, within = v->deepWhole ? PC98_DEEP - 1 : PC98_DEEP / 2 - 1;
		for (unsigned x = 0; x < PC98_WIDTH; ) {
			uint32_t const at = (graphics.place * 16 + x) & within, left = within + 1 - at, end = left < PC98_WIDTH - x ? x + left : PC98_WIDTH;
			uint8_t const* from = pc->deep + (page | at);
			// (Four at a time, and most often two and two are the same)
			for (; x + 4 <= end; x += 4, from += 4) {
				uint32_t four;
				memcpy(&four, from, 4);
				uint32_t const c0 = deepColors[four & 255], c2 = deepColors[four >> 16 & 255];
				bool const twice = !((four ^ four >> 8) & 0x00ff00ff);
				out[x] = c0;
				out[x + 1] = twice ? c0 : deepColors[four >> 8 & 255];
				out[x + 2] = c2;
				out[x + 3] = twice ? c2 : deepColors[four >> 24];
			}
			for (; x < end; x++) {
				out[x] = deepColors[*from++];
			}
		}
	} else if (graphics.shown) {
		uint8_t const (*const planes)[PC98_PLANE] = pc->planes[v->shown];
		bool const sixteen = v->modes2 & SIXTEEN;
		for (unsigned x = 0; x < 80; x++) {
			unsigned const at = (graphics.place * 2 + x) & (PC98_PLANE - 1);
			unsigned const b = planes[0][at], r = planes[1][at], g = planes[2][at], i = sixteen ? planes[3][at] : 0;
			if (!(b | r | g | i)) {
				for (unsigned n = 0; n < 8; n++) {
					out[x * 8 + n] = colors[0];
				}
				continue;
			}
			for (unsigned half = 0; half < 2; half++) {
				unsigned const by = half ? 0 : 4;
				uint32_t const four = apart[b >> by & 15] | apart[r >> by & 15] << 1 | apart[g >> by & 15] << 2 | apart[i >> by & 15] << 3;
				uint32_t* const to = out + x * 8 + half * 4;
				to[0] = colors[four & 15];
				to[1] = colors[four >> 8 & 15];
				to[2] = colors[four >> 16 & 15];
				to[3] = colors[four >> 24];
			}
		}
	}
	if (!line.shown) {
		return false;
	}
	unsigned any = 0;
	bool const wide = v->modes & WIDE;
	uint8_t const* const cursor = v->text.cursor;
	bool const slow = v->frames & 32;   // (blinking text is off for a quarter of the time)
	uint8_t const* const font = pc->roms->font + 0x800 + (line.scan & 15);
	unsigned const at = v->text.place & 0xfff;
	enum { PLAIN = UNDER | BESIDE | REVERSED };
	uint8_t const* before = NULL;    // the cell whose right half comes next
	for (unsigned x = 0; x < 80; x += wide ? 2 : 1) {
		unsigned const place = (line.place + x) & 0xfff;
		uint8_t const* const cell = pc->text + place * 2;
		uint8_t const how = pc->text[0x2000 + place * 2];
		// (Most cells of a game's are blank: a narrow character with nothing on this line, no line of its own and no cursor, not after a wide one)
		if (!cell[1] && !(before && before[1]) && !(how & PLAIN) && place != at && line.scan < 16 && !font[cell[0] * 16]) {
			before = NULL;
			continue;
		}
		uint8_t const* const left = before && isPair(before, cell) ? before : NULL;
		before = left || cell[0] & 0x80 ? NULL : cell;
		unsigned bits = 0;
		if (how & SHOWN && !(how & BLINKS && slow && v->frames & 16)) {
			bits = !left && !cell[1] && line.scan < 16 ? pc->roms->font[0x800 + cell[0] * 16 + line.scan] : left ? dots(pc, left[0], left[1], line.scan, true) : dots(pc, cell[0], cell[1], line.scan, cell[0] & 0x80);
			if (how & BESIDE && v->modes & SIMPLE) {
				// The code's bits are blocks, as the PC-8001's: 0 to 3 down the left half, 4 to 7 down the right one
				unsigned const n = line.scan >> 2 & 3;
				bits = (cell[0] >> n & 1 ? 0xf0u : 0) | (cell[0] >> (n + 4) & 1 ? 0x0fu : 0);
			}
			if (how & UNDER && line.scan == v->lines[1]) {
				bits = 0xff;
			}
			if (how & BESIDE && !(v->modes & SIMPLE)) {
				bits |= 0x08;
			}
			if (how & REVERSED) {
				bits ^= 0xff;
			}
		}
		if (cursor[0] & 0x80 && place == at && line.scan >= (cursor[1] & 31) && line.scan <= cursor[2] >> 3 &&
				(cursor[1] & 0x20 || !(v->frames & 16))) {
			bits ^= 0xff;
		}
		any |= bits;
		if (!bits) {
			continue;
		}
		uint32_t const color = digital(how >> 5);
		for (unsigned n = 0; n < (wide ? 16 : 8); n++) {
			if (bits >> (7 - (wide ? n / 2 : n)) & 1) {
				out[x * 8 + n] = color;
			}
		}
	}
	return any;
}

_Static_assert(sizeof(struct Pc98LineHow) == 88, "struct Pc98LineHow has no padding");
// Whether what a line is from is as it was, which it is from then on
static bool stays(uint8_t* was, const uint8_t* is, size_t size) {
	if (!memcmp(was, is, size)) {
		return true;
	}
	memcpy(was, is, size);
	return false;
}
static void drawLine(struct Pc98* pc, unsigned y) {
	struct Pc98Video const* const v = &pc->m.video;
	struct Pc98Line* const l = &pc->drawn[y];
	struct Upd7220Line graphics = { .shown = false }, line = { .shown = false };
	struct Pc98LineHow how;
	memset(&how, 0, sizeof(how));
	if (v->modes & ON && v->graphics.shown && y < v->graphics.down && !(v->modes & HIDES_ODD && y & 1)) {
		graphics = upd7220Line(&v->graphics, y);
	}
	if (v->modes & ON && v->text.shown && y < v->text.down) {
		line = upd7220Line(&v->text, y);
	}
	bool same = l->known && !l->own;
	if (graphics.shown && v->deep) {
		for (unsigned n = 0; n < 256 && !pc->deepKnown; n++) {
			uint8_t const* const c = v->deepColors[n];
			pc->deepShown[n] = (uint32_t) c[1] << 16 | (uint32_t) c[0] << 8 | c[2];
		}
		pc->deepPalettes += !pc->deepKnown;
		pc->deepKnown = true;
		how.deep = v->deepWhole ? 2 : 1;
		how.deepColors = pc->deepPalettes;
		how.place = graphics.place;
		how.page = v->deepWhole ? 0 : v->shown;
		uint32_t const size = v->deepWhole ? PC98_DEEP : PC98_DEEP / 2, at = graphics.place * 16 & (size - 1);
		same = at + PC98_WIDTH <= size && stays(l->dots, pc->deep + how.page * (PC98_DEEP / 2) + at, PC98_WIDTH) && same;
	} else if (graphics.shown) {
		for (unsigned n = 0; n < 16; n++) {
			how.colors[n] = colorOf(v, n);
		}
		how.deep = 3;
		how.modes2 = v->modes2 & SIXTEEN;
		how.place = graphics.place;
		how.page = v->shown;
		unsigned const at = graphics.place * 2 & (PC98_PLANE - 1);
		same = at + 80 <= PC98_PLANE && same;
		for (unsigned n = 0; n < (how.modes2 ? 4 : 3) && at + 80 <= PC98_PLANE; n++) {
			same = stays(l->dots + 80 * n, pc->planes[v->shown][n] + at, 80) && same;
		}
	}
	uint8_t const* const cursor = v->text.cursor;
	bool alike = l->known && !l->own;
	if (line.shown) {
		unsigned const at = line.place & 0xfff;
		how.modes = v->modes & (ON | SIMPLE | WIDE);
		how.text = (uint16_t) at;
		how.scan = line.scan;
		how.under = v->lines[1];
		how.cursor = cursor[0] & 0x80 ? v->text.place & 0xfff : 0xffff;
		how.from = cursor[0] & 0x80 ? cursor[1] : 0;
		how.to = cursor[0] & 0x80 ? cursor[2] >> 3 : 0;
		// (What goes on from the memory's end at its start is always drawn)
		alike = at + 80 <= 0x1000 && stays(l->cells[0], pc->text + at * 2, 160) && alike;
		alike = at + 80 <= 0x1000 && stays(l->cells[1], pc->text + 0x2000 + at * 2, 160) && alike;
		how.phase = l->blinks ? v->frames & 48 : 0;
	}
	uint32_t* const out = pc->picture + y * PC98_WIDTH;
	enum { TEXT = offsetof(struct Pc98LineHow, text) };
	alike = alike && !memcmp(&how.text, &l->how.text, sizeof(how) - TEXT);
	if (same && alike && !memcmp(&how, &l->how, TEXT)) {
#ifdef PC98_CHECK_LINES
		// (For trying it out: that it would have been the same)
		static uint32_t again[PC98_WIDTH];
		paintLine(pc, again, graphics, line, how.colors);
		PC98_CHECK_LINES(!memcmp(again, out, sizeof(again)), y);
#endif
		return;
	}
	if (alike && l->bare) {
		line.shown = false;
	}
	bool const written = paintLine(pc, out, graphics, line, how.colors);
	if (!alike) {
		l->bare = !written;
		l->blinks = l->own = false;
	}
	if (!alike && line.shown) {
		l->blinks = cursor[0] & 0x80 && !(cursor[1] & 0x20);
		for (unsigned x = 0; x < 80; x++) {
			unsigned const at = ((line.place + x) & 0xfff) * 2, row = pc->text[at] & 0x7f;
			l->blinks |= (pc->text[0x2000 + at] & BLINKS) != 0;
			l->own |= pc->text[at + 1] && (row == 0x56 || row == 0x57);
		}
		how.phase = l->blinks ? v->frames & 48 : 0;
	}
	l->how = how;
	l->known = true;
}

// --- The planes. The graphics controller's words are changed through the GRCG as well

static uint16_t draw(void* on, uint32_t place, uint16_t mask, uint16_t pattern, enum Upd7220Logic logic, bool reads) {
	struct Pc98* const pc = on;
	struct Pc98Video* const v = &pc->m.video;
	// (Its planes are 16 K words apart: blue, red, green and the fourth at 4000h, 8000h, C000h and 0)
	unsigned const plane = ((place >> 14) + 3) & 3, at = (place & 0x3fff) * 2;
	uint8_t* const p = pc->planes[v->drawn][plane] + at;
	uint16_t const was = (uint16_t) (p[0] | p[1] << 8);
	if (reads) {
		return was;
	}
	if (v->charge & 0x80) {
		uint16_t const bits = v->charge & 0x40 ? (uint16_t) (mask & pattern) : 0xffff;
		for (unsigned n = 0; n < 4; n++) {
			if (!(v->charge >> n & 1)) {
				uint8_t* const q = pc->planes[v->drawn][n] + at;
				q[0] = (uint8_t) ((q[0] & ~bits) | (v->tiles[n] & bits));
				q[1] = (uint8_t) ((q[1] & ~(bits >> 8)) | (v->tiles[n] & bits >> 8));
			}
		}
		return was;
	}
	uint16_t const is = upd7220Change(was, mask, pattern, logic);
	p[0] = (uint8_t) is;
	p[1] = (uint8_t) (is >> 8);
	return was;
}
static uint16_t drawText(void* on, uint32_t place, uint16_t mask, uint16_t pattern, enum Upd7220Logic logic, bool reads) {
	struct Pc98* const pc = on;
	uint8_t* const p = pc->text + (place & 0x1fff) * 2;
	uint16_t const was = (uint16_t) (p[0] | p[1] << 8);
	if (!reads && (place & 0x1fff) * 2 < PC98_SWITCHES) {
		uint16_t const is = upd7220Change(was, mask, pattern, logic);
		p[0] = (uint8_t) is;
		p[1] = (uint8_t) (is >> 8);
	}
	return was;
}

static void graphicsRun(struct Pc98* pc, uint64_t to) {
	struct Pc98Video* const v = &pc->m.video;
	unsigned const each = graphicsClock(v);
	uint64_t const clocks = clocksTo(v, 1, to, each);
	upd7220Run(&v->graphics, (uint32_t) clocks, draw, pc);
	goes(v, 1, clocks, each);
}
void pc98VideoRun(struct Pc98* pc, uint64_t to) {
	struct Pc98Video* const v = &pc->m.video;
	unsigned const each = textClock(v);
	while (v->ran[0] < to) {
		uint32_t const next = upd7220Next(&v->text), line = v->text.line;
		uint64_t const room = clocksTo(v, 0, to, each);
		if (!room) {
			break;
		}
		if (next == UINT32_MAX) {
			upd7220Run(&v->text, (uint32_t) room, drawText, pc);
			goes(v, 0, room, each);
			break;
		}
		uint32_t const clocks = room < next ? (uint32_t) room : next;
		bool const was = upd7220InSync(&v->text);
		upd7220Run(&v->text, clocks, drawText, pc);
		goes(v, 0, clocks, each);
		if (clocks == next) {
			if (line < pc98Lines(v)) {
				drawLine(pc, line);
			}
			if (!was && upd7220InSync(&v->text)) {
				v->frames++;
				graphicsRun(pc, v->ran[0]);
				upd7220Follow(&v->graphics);
				if (v->armed) {
					v->armed = 0;
					v->waiting = 1;
				}
			}
		}
	}
	graphicsRun(pc, to);
	uint32_t const line = upd7220Next(&v->text);
	pc->quiet = v->graphics.drawing ? 0 : line == UINT32_MAX ? UINT64_MAX : timeOf(v, 0, line, each);
}

uint64_t pc98VideoNext(const struct Pc98* pc) {
	uint32_t const next = upd7220NextSync(&pc->m.video.text);
	return next == UINT32_MAX ? UINT64_MAX : timeOf(&pc->m.video, 0, next, textClock(&pc->m.video));
}

// --- The processor's side

static int planeOf(uint32_t address) {
	return address >= 0xe0000 ? 3 : address >= 0xb8000 ? 2 : address >= 0xb0000 ? 1 : address >= 0xa8000 ? 0 : -1;
}

// --- The later machines' 256 colours

enum { DEEP_REGISTERS = 0xe0000, DEEP_BANKS = 4, DEEP_PLANES = 0x100, DEEP_FLAT = 0x102 };

uint8_t pc98DeepRead(struct Pc98* pc, uint32_t at) {
	struct Pc98Video const* const v = &pc->m.video;
	uint32_t const place = pc98DeepAt(pc, at);
	if (place != UINT32_MAX) {
		return pc->deep[place];
	}
	switch (at - DEEP_REGISTERS) {
	case DEEP_BANKS: case DEEP_BANKS + 2: return v->deepBanks[at >> 1 & 1];
	case DEEP_PLANES: return v->deepPlanes;
	case DEEP_FLAT: return v->deepFlat;
	default: return 0;
	}
}
void pc98DeepWrite(struct Pc98* pc, uint32_t at, uint8_t data) {
	struct Pc98Video* const v = &pc->m.video;
	uint32_t const place = pc98DeepAt(pc, at);
	if (place != UINT32_MAX) {
		pc->deep[place] = data;
		return;
	}
	switch (at - DEEP_REGISTERS) {
	case DEEP_BANKS: case DEEP_BANKS + 2: v->deepBanks[at >> 1 & 1] = data & 15; break;
	case DEEP_PLANES: v->deepPlanes = data & 1; break;
	case DEEP_FLAT: v->deepFlat = data & 1; break;
	default: break;
	}
}

// Port 9A0h: how one of the flip-flops stands, by the number it was given before
static uint8_t standing(const struct Pc98Video* v) {
	bool on = false;
	switch (v->asked) {
	case 0: return 0xff;
	case 0x01: on = v->modes & MONO; break;
	case 0x02: on = !(v->modes & HIDES_ODD); break;
	case 0x03: on = v->modes & ON; break;
	case 0x04: on = v->modes2 & SIXTEEN; break;
	case 0x07: on = v->modes2 & 4; break;
	case 0x08: on = v->modes2 & 8; break;
	case 0x09: on = v->clocks & 1; break;
	case 0x0a: on = v->deep; break;
	case 0x0d: on = v->deepWhole; break;
	default: break;
	}
	return (uint8_t) (0xfc | (v->clocks == 3 ? 2 : 0) | on);
}

uint8_t pc98VideoRead(struct Pc98* pc, uint32_t address) {
	struct Pc98Video const* const v = &pc->m.video;
	int const plane = planeOf(address);
	if (plane >= 0) {
		unsigned const at = address & (PC98_PLANE - 1);
		if ((v->charge & 0xc0) == 0x80) {
			unsigned differ = 0;
			for (unsigned n = 0; n < 4; n++) {
				if (!(v->charge >> n & 1)) {
					differ |= pc->planes[v->drawn][n][at] ^ v->tiles[n];
				}
			}
			return (uint8_t) ~differ;
		}
		return plane == 3 && !(v->modes2 & SIXTEEN) ? 0xff : pc->planes[v->drawn][plane][at];
	}
	if (address < PC98_CG_WINDOW) {
		unsigned const at = address - PC98_TEXT;
		return at & 1 && at >= 0x2000 && at < PC98_SWITCHES ? 0xff : pc->text[at];   // (the attributes are bytes at even addresses)
	}
	// The window on the character: a wide one's left half at the even addresses and its right one at the odd ones. One that is narrow, or of the
	// rows for lines, the player's own and the additional ones, is at the odd ones alone, by the half the port says
	unsigned const row = v->codeLow & 0x7f;
	bool const half = !v->codeHigh || (row >= 0x0c && row <= 0x0f) || row == 0x56 || row == 0x57 || (row >= 0x59 && row <= 0x5c);
	if (address >= PC98_CG_WINDOW + 0x1000 || (half && !(address & 1))) {
		return 0xff;
	}
	return dots(pc, v->codeLow, v->codeHigh, address >> 1 & 15, half ? !(v->codeLine & 0x20) : address & 1);
}

static void ownWrite(struct Pc98* pc, unsigned line, uint8_t data) {
	struct Pc98Video const* const v = &pc->m.video;
	unsigned const row = v->codeLow & 0x7f, column = v->codeHigh & 0x7f;
	if (row >= 0x56 && row <= 0x57) {
		pc->ownFont[kept(pc)][((row - 0x56) * 128 + column) * 32 + (v->codeLine & 0x20 ? 0 : 16) + (line & 15)] = data;
	}
}

void pc98VideoWrite(struct Pc98* pc, uint32_t address, uint8_t data) {
	struct Pc98Video const* const v = &pc->m.video;
	int const plane = planeOf(address);
	if (plane >= 0) {
		unsigned const at = address & (PC98_PLANE - 1);
		if (v->charge & 0x80) {
			uint8_t const bits = v->charge & 0x40 ? data : 0xff;
			for (unsigned n = 0; n < 4; n++) {
				if (!(v->charge >> n & 1)) {
					uint8_t* const p = pc->planes[v->drawn][n] + at;
					*p = (uint8_t) ((*p & ~bits) | (v->tiles[n] & bits));
				}
			}
		} else if (plane < 3 || v->modes2 & SIXTEEN) {
			pc->planes[v->drawn][plane][at] = data;
		}
		return;
	}
	if (address < PC98_CG_WINDOW) {
		unsigned const at = address - PC98_TEXT;
		if (at < PC98_SWITCHES || v->modes & UNLOCKED) {
			pc->text[at] = data;
		}
	} else if (address < PC98_CG_WINDOW + 0x1000 && address & 1) {
		ownWrite(pc, address >> 1 & 15, data);
	}
}

bool pc98VideoIn(struct Pc98* pc, uint16_t port, uint8_t* data) {
	struct Pc98Video* const v = &pc->m.video;
	switch (port) {
	case 0x60: *data = upd7220Status(&v->text); return true;
	case 0x62: *data = upd7220Read(&v->text); return true;
	case 0xa0: *data = upd7220Status(&v->graphics); return true;
	case 0xa2: *data = upd7220Read(&v->graphics); return true;
	case 0xa4: *data = v->shown; return true;
	case 0xa6: *data = v->drawn; return true;
	case 0xa9: *data = dots(pc, v->codeLow, v->codeHigh, v->codeLine & 31, !(v->codeLine & 0x20)); return true;
	case 0x9a0: *data = standing(v); return true;
	case 0x9a8: *data = (uint8_t) (0xfe | v->swift); return true;
	case 0xa8: *data = v->deep ? v->deepIndex : v->index; return true;
	case 0xaa: case 0xac: case 0xae: *data = v->deep ? v->deepColors[v->deepIndex][(port - 0xaa) >> 1] : v->analog[v->index][(port - 0xaa) >> 1]; return true;
	default: return false;
	}
}

bool pc98VideoOut(struct Pc98* pc, uint16_t port, uint8_t data) {
	pc->quiet = 0;
	struct Pc98Video* const v = &pc->m.video;
	if ((port & 0xfff0) == 0x4a0) {
		if (pc98EgcOn(pc)) {
			pc98EgcOut(pc, port, data);
		}
		return true;
	}
	switch (port) {
	case 0x60: case 0x62: upd7220Write(&v->text, port & 2, data); return true;
	case 0xa0: case 0xa2: upd7220Write(&v->graphics, port & 2, data); return true;
	case 0x64:
		v->armed = 1;
		v->waiting = 0;
		return true;
	case 0x68:
		if (data < 16) {
			v->modes = (uint8_t) ((v->modes & ~(1u << (data >> 1))) | (data & 1u) << (data >> 1));
		}
		return true;
	case 0x6a:
		if (data < 16) {
			v->modes2 = (uint8_t) ((v->modes2 & ~(1u << (data >> 1))) | (data & 1u) << (data >> 1));
		} else if ((data & 0xfe) == 0x20) {
			v->deep = data & 1;
		} else if ((data & 0xfe) == 0x68) {
			v->deepWhole = data & 1;
		} else if (data >= 0x82 && data < 0x86) {
			unsigned const bit = data >> 1 & 1 ? 1 : 2;
			v->clocks = (uint8_t) (data & 1 ? v->clocks | bit : v->clocks & ~bit);
			v->graphics.twice = v->clocks == 3;
		}
		return true;
	case 0x70: case 0x72: case 0x74: case 0x76: case 0x78: case 0x7a: v->lines[(port - 0x70) >> 1] = data; return true;
	case 0x9a0: v->asked = data; return true;
	case 0x9a8: v->swift = data & 1; return true;
	case 0x7c:
		v->charge = data;
		v->tile = 0;
		return true;
	case 0x7e:
		v->tiles[v->tile] = data;
		v->tile = (v->tile + 1) & 3;
		return true;
	case 0xa1: v->codeHigh = data; return true;
	case 0xa3: v->codeLow = data; return true;
	case 0xa5: v->codeLine = data; return true;
	case 0xa9: ownWrite(pc, v->codeLine & 31, data); return true;
	case 0xa4: v->shown = data & 1; return true;
	case 0xa6: v->drawn = data & 1; return true;
	case 0xa8: case 0xaa: case 0xac: case 0xae:
		if (v->deep) {
			if (port == 0xa8) {
				v->deepIndex = data;
			} else {
				v->deepColors[v->deepIndex][(port - 0xaa) >> 1] = data;
				pc->deepKnown = false;
			}
		} else if (!(v->modes2 & SIXTEEN)) {
			v->digital[(port - 0xa8) >> 1] = data;
		} else if (port == 0xa8) {
			v->index = data & 15;
		} else {
			v->analog[v->index][(port - 0xaa) >> 1] = data & 15;
		}
		return true;
	default: return false;
	}
}

void pc98VideoLoaded(struct Pc98* pc) {
	pc->quiet = 0;
	pc->deepKnown = false;
	struct Pc98Video* const v = &pc->m.video;
	upd7220Loaded(&v->text);
	upd7220Loaded(&v->graphics);
	for (unsigned n = 0; n < 2; n++) {
		v->ran[n] = v->ran[n] <= pc->m.clock && pc->m.clock - v->ran[n] < 64 ? v->ran[n] : pc->m.clock;
	}
	v->shown &= 1;
	v->drawn &= 1;
	v->tile &= 3;
	v->armed = v->armed != 0;
	v->waiting = v->waiting != 0;
	v->clocks &= 3;
	v->deep &= 1;
	v->deepFlat &= 1;
	v->deepWhole &= 1;
	v->deepBanks[0] &= 15;
	v->swift &= 1;
	v->parts[0] %= PARTS;
	v->parts[1] %= PARTS;
	v->deepBanks[1] &= 15;
	v->graphics.twice = v->clocks == 3;
}
