/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// The VGA against IBM's Technical Reference: its registers, its memory's ways to write and read, its modes' pictures dot by dot as
// our BIOS sets them and as games change them, colours changed while the picture is drawn, the services, and save states.

#include "../src/pc/service.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct Pc machine, *const pc = &machine;
static int failed;
#define CHECK(ok) do { if (!(ok)) { printf("%s:%d: %s\n", __FILE__, __LINE__, #ok); failed = 1; } } while (0)

static uint32_t seed = 1;
static unsigned rnd(void) { return (seed = seed * 1103515245 + 12345) >> 16 & 0x7fff; }

static void set(unsigned port, uint8_t reg, uint8_t data) {
	pcEgaOut(pc, port, reg);
	pcEgaOut(pc, port + 1, data);
}
static uint8_t get(unsigned port, uint8_t reg) {
	pcEgaOut(pc, port, reg);
	return pcEgaIn(pc, port + 1);
}
static void attribute(uint8_t reg, uint8_t data) {
	pcEgaIn(pc, 0x3da);
	pcEgaOut(pc, 0x3c0, reg);
	pcEgaOut(pc, 0x3c0, data);
	pcEgaOut(pc, 0x3c0, 0x20);
}
static void color(uint8_t n, uint8_t r, uint8_t g, uint8_t b) {
	pcEgaOut(pc, 0x3c8, n);
	pcEgaOut(pc, 0x3c9, r), pcEgaOut(pc, 0x3c9, g), pcEgaOut(pc, 0x3c9, b);
}
static void video(uint16_t ax, uint16_t bx, uint16_t cx, uint16_t dx) {
	AX = ax, BX = bx, CX = cx, DX = dx;
	pcVideo(pc);
}
static void frames(unsigned n) {
	while (n--) {
		pcRunFrame(pc);
	}
}

static uint32_t shown(uint8_t n) {
	uint8_t const* const c = pc->m.ega.dac[n];
	return (uint32_t) (c[0] * 4 + c[0] / 16) << 16 | (uint32_t) (c[1] * 4 + c[1] / 16) << 8 | (uint32_t) (c[2] * 4 + c[2] / 16);
}
static uint8_t plane(unsigned p, unsigned at) { return pc->ram[pcPlanesAt(pc) + (at & 0xffff) * 4 + p]; }
static void fill(void) {
	for (unsigned at = 0; at < PC_EGA_SIZE; at++) {
		pc->ram[pcPlanesAt(pc) + at] = (uint8_t) rnd();
		pcTouch(pc, pcPlanesAt(pc) + at);
	}
	for (unsigned n = 0; n < 256; n++) {
		color((uint8_t) n, rnd() & 63, rnd() & 63, rnd() & 63);
	}
}

static unsigned compare(unsigned width, unsigned height, uint32_t (*want)(unsigned x, unsigned y)) {
	unsigned wrong = pc->width != width || pc->height != height;
	for (unsigned n = 0; n < width * height && !wrong; n++) {
		if (pc->picture[n] != want(n % width, n / width)) {
			wrong++;
			printf("dot %u,%u is %06x, not %06x\n", n % width, n / width, pc->picture[n], want(n % width, n / width));
		}
	}
	return wrong;
}

static void registers(void) {
	video(3, 0, 0, 0);
	// Everything written can be read, by its own bits
	for (unsigned n = 0; n < 2000; n++) {
		uint8_t const data = (uint8_t) rnd();
		unsigned const reg = rnd() % 9;
		set(0x3ce, (uint8_t) reg, data);
		CHECK(get(0x3ce, (uint8_t) reg) == data && pcEgaIn(pc, 0x3ce) == reg);
		set(0x3c4, 2, data);
		CHECK(get(0x3c4, 2) == data && pcEgaIn(pc, 0x3c4) == 2);
	}
	CHECK(pcEgaIn(pc, 0x3cc) == 0x67 && pcEgaIn(pc, 0x3c6) == 0xff);
	pcEgaIn(pc, 0x3da);
	pcEgaOut(pc, 0x3c0, 0x10);
	CHECK(pcEgaIn(pc, 0x3c1) == 0x0c && pcEgaIn(pc, 0x3c0) == 0x10);
	pcEgaOut(pc, 0x3c0, 0x4c);           // (reads don't change which is next)
	CHECK(pcEgaIn(pc, 0x3c1) == 0x4c);
	// The palette stays as it is while it's looked at
	pcEgaOut(pc, 0x3c0, 0x25);
	pcEgaOut(pc, 0x3c0, 0x3a);
	CHECK(pc->m.ega.attribute[5] == 5);
	// The first eight of the CRT's are protected, but for a bit
	CHECK(get(0x3d4, 17) == 0x8e && get(0x3d4, 0) == 0x5f);
	set(0x3d4, 0, 0x11);
	set(0x3d4, 7, 0x00);
	CHECK(get(0x3d4, 0) == 0x5f && get(0x3d4, 7) == 0x0f);
	set(0x3d4, 17, 0x0e);
	set(0x3d4, 0, 0x11);
	CHECK(get(0x3d4, 0) == 0x11);
	// The colours, three at a time, each address its own
	for (unsigned n = 0; n < 256; n++) {
		color((uint8_t) n, (uint8_t) n, (uint8_t) (n * 3), (uint8_t) (255 - n));
	}
	CHECK(pcEgaIn(pc, 0x3c7) == 0);
	pcEgaOut(pc, 0x3c7, 0);
	CHECK(pcEgaIn(pc, 0x3c7) == 3);
	for (unsigned n = 0; n < 256; n++) {
		uint8_t const r = pcEgaIn(pc, 0x3c9), g = pcEgaIn(pc, 0x3c9), b = pcEgaIn(pc, 0x3c9);
		CHECK(r == (n & 63) && g == (n * 3 & 63) && b == ((255 - n) & 63));
	}
	// The other place for the CRT's
	pcEgaOut(pc, 0x3c2, 0x66);
	CHECK(pcEgaIn(pc, 0x3d5) == 0xff && pcEgaIn(pc, 0x3b4) == 0);
}

static void memory(void) {
	// Mode 13h: a byte each, in the planes in turn
	video(0x13, 0, 0, 0);
	for (unsigned n = 0; n < 0x10000; n++) {
		pcWrite8(pc, 0xa0000 + n, (uint8_t) (n * 7 >> 3));
	}
	for (unsigned n = 0; n < 0x10000; n++) {
		CHECK(pcRead8(pc, 0xa0000 + n) == (uint8_t) (n * 7 >> 3) && plane(n & 3, n & ~3u) == (uint8_t) (n * 7 >> 3));
	}
	CHECK(pcRead8(pc, 0xb8000) == 0xff);
	// Unchained, all four at once, and the mode of writing only it has
	set(0x3c4, 4, 6);
	for (unsigned n = 0; n < 50000; n++) {
		uint8_t g[9], latch[4], was[4];
		for (uint8_t r = 0; r < 9; r++) {
			g[r] = (uint8_t) (r == 5 ? 3 : r == 6 ? 5 : rnd());
			set(0x3ce, r, g[r]);
		}
		uint8_t const mask = rnd() & 15, data = (uint8_t) rnd();
		set(0x3c4, 2, mask);
		unsigned const from = rnd() & 0xffff, to = rnd() & 0xffff;
		CHECK(pcRead8(pc, 0xa0000 + from) == plane(g[4] & 3, from));
		for (unsigned p = 0; p < 4; p++) {
			latch[p] = plane(p, from), was[p] = plane(p, to);
		}
		pcWrite8(pc, 0xa0000 + to, data);
		for (unsigned p = 0; p < 4; p++) {
			uint8_t want = 0;
			for (unsigned bit = 0; bit < 8; bit++) {
				bool const on = data >> ((bit + g[3]) & 7) & g[8] >> bit & 1, old = latch[p] >> bit & 1;
				bool value = g[0] >> p & 1;
				unsigned const function = g[3] >> 3 & 3;
				value = function == 1 ? value && old : function == 2 ? value || old : function == 3 ? value != old : value;
				want |= (uint8_t) ((on ? value : old) << bit);
			}
			CHECK(plane(p, to) == (mask >> p & 1 ? want : was[p]));
		}
		if (failed) {
			return;
		}
	}
}

static unsigned stride, startAt, pan, split, double_, pinned;
static uint32_t chained(unsigned x, unsigned y) { return shown(pcRead8(pc, 0xa0000 + (y / 2 * 320 + x / 2))); }
static uint32_t unchained(unsigned x, unsigned y) {
	bool const low = y > split;
	unsigned const row = (low ? y - split - 1 : y) / double_, dot = x / 2 + (low && pinned ? 0 : pan / 2);
	return shown(plane(dot & 3, (low ? 0 : startAt) + row * stride + dot / 4));
}
static unsigned sixteen(unsigned at, unsigned x) {
	unsigned c = 0;
	for (unsigned p = 0; p < 4; p++) {
		c |= (unsigned) (plane(p, at + x / 8) >> (7 - x % 8) & 1) << p;
	}
	return c;
}
static unsigned wide, twice;
static uint32_t planar(unsigned x, unsigned y) { return shown(pc->m.ega.attribute[sixteen(y / twice * wide, x * wide / 80)]); }
static uint32_t four(unsigned x, unsigned y) {
	y /= 2;
	return shown(pc->m.ega.attribute[pcRead8(pc, 0xb8000 + (y >> 1) * 80 + (y & 1) * 0x2000 + (x >> 3)) >> (6 - (x >> 1 & 3) * 2) & 3]);
}
static uint32_t two(unsigned x, unsigned y) {
	y /= 2;
	return shown(pc->m.ega.attribute[pcRead8(pc, 0xb8000 + (y >> 1) * 80 + (y & 1) * 0x2000 + (x >> 3)) >> (7 - (x & 7)) & 1]);
}
static unsigned high, linesEach;
static uint32_t text(unsigned x, unsigned y) {
	unsigned const across = 720 / wide, column = x / across, dot = x % across / (80 / wide), rows = pc->height / linesEach / high;
	y /= linesEach;
	unsigned const row = y / high;
	if (row >= rows) {
		return shown(0);
	}
	uint8_t const c = pcRead8(pc, 0xb8000 + (row * wide + column) * 2), a = pcRead8(pc, 0xb8001 + (row * wide + column) * 2);
	uint8_t const bits = high == 16 ? pcFontFull[c][y % high] : high == 14 ? pcFontTall[c][y % high] : pcFont[c][y % high];
	bool const on = dot < 8 ? bits >> (7 - dot) & 1 : c >= 0xc0 && c < 0xe0 && bits & 1;
	return shown(pc->m.ega.attribute[on ? a & 15 : a >> 4]);
}

static uint32_t bars[480];

static void pictures(void) {
	video(0x13, 0, 0, 0);
	fill();
	frames(4);
	CHECK(!compare(640, 400, chained));
	// 70 pictures a second: 25.175 MHz / 800 / 449
	uint64_t const at = pc->m.ega.synced;
	frames(60);
	unsigned const clocks = (unsigned) (pc->m.ega.synced - at), pictures = (clocks + 102183) / 204320;
	double const rate = PC_CLOCK_RATE * pictures / clocks;
	CHECK(rate > 70.08 && rate < 70.10 && !pc->m.ega.steady);
	CHECK(pc->m.frameEnd % PC_FRAME_CLOCKS == (pc->m.frameEnd - PC_FRAME_CLOCKS) % PC_FRAME_CLOCKS);
	printf("mode 13h: %.3f pictures a second\n", rate);
	// Unchained, as games have it: pages, panning and a split
	set(0x3c4, 4, 6);
	set(0x3d4, 20, 0);
	set(0x3d4, 23, 0xe3);
	stride = 80, startAt = pan = 0, split = 1023, double_ = 2;
	frames(3);
	CHECK(!compare(640, 400, unchained));
	startAt = 0x3e81, pan = 6;
	set(0x3d4, 12, 0x3e);
	set(0x3d4, 13, 0x81);
	attribute(19, 6);
	frames(3);
	CHECK(!compare(640, 400, unchained));
	split = 299;
	set(0x3d4, 24, 299 & 255);
	set(0x3d4, 9, 0x01);
	for (pinned = 0; pinned < 2; pinned++) {
		attribute(16, pinned ? 0x61 : 0x41);
		frames(3);
		CHECK(!compare(640, 400, unchained));
	}
	pinned = 0;
	// 320x240: 480 lines, 60 a second and in step with the frames
	set(0x3d4, 9, 0x41);
	set(0x3d4, 7, 0x1f);
	set(0x3d4, 24, 0xff);
	pcEgaOut(pc, 0x3c2, 0xe3);
	static uint8_t const more[][2] = { { 17, 0x0c }, { 6, 0x0d }, { 7, 0x3e }, { 16, 0xea }, { 17, 0xac }, { 18, 0xdf }, { 21, 0xe7 }, { 22, 0x06 } };
	for (unsigned n = 0; n < 8; n++) {
		set(0x3d4, more[n][0], more[n][1]);
	}
	attribute(16, 0x41);
	split = 1023;
	frames(6);
	CHECK(pc->m.ega.steady && !compare(640, 480, unchained));
	// Each of the planar modes, as the services set them
	static struct { uint8_t mode, wide, twice; uint16_t height; } const planes[] = { { 13, 40, 2, 400 }, { 14, 80, 2, 400 }, { 16, 80, 1, 350 }, { 17, 80, 1, 480 }, { 18, 80, 1, 480 } };
	for (unsigned n = 0; n < 5; n++) {
		video(planes[n].mode, 0, 0, 0);
		fill();
		wide = planes[n].wide, twice = planes[n].twice;
		frames(5);
		CHECK(!compare(640, planes[n].height, planar));
	}
	CHECK(pc->m.ega.steady);
	for (unsigned mode = 4; mode < 7; mode++) {
		video((uint16_t) mode, 0, 0, 0);
		fill();
		frames(4);
		CHECK(!compare(640, 400, mode < 6 ? four : two));
	}
	// Text of each height, and with other fonts in it
	static struct { uint8_t lines, font, high, each; uint16_t height; } const texts[] = {
		{ 2, 0, 16, 1, 400 }, { 2, 0x12, 8, 1, 400 }, { 2, 0x11, 14, 1, 400 }, { 1, 0, 14, 1, 350 }, { 1, 0x12, 8, 1, 350 }, { 0, 0, 8, 2, 400 },
	};
	for (unsigned n = 0; n < 12; n++) {
		unsigned const t = n / 2;
		if (t == 2 || t == 4) {
			continue;                    // (rows that don't fill the screen)
		}
		video((uint16_t) (0x1200 | texts[t].lines), 0x30, 0, 0);
		CHECK(AL == 0x12);
		video(n & 1 ? 3 : 1, 0, 0, 0);
		if (texts[t].font) {
			video(0x1100 | texts[t].font, 0, 0, 0);
			CHECK(bda8(pc, 0x84) == 49 && bda8(pc, 0x85) == 8);
		}
		video(0x1003, 0, 0, 0);
		video(0x0100, 0, 0x2000, 0);
		wide = n & 1 ? 80 : 40, high = texts[t].high, linesEach = texts[t].each;
		for (unsigned at_ = 0; at_ < 0x4000; at_++) {
			pcWrite8(pc, 0xb8000 + at_, (uint8_t) rnd());
		}
		frames(4);
		CHECK(!compare(720, texts[t].height, text));
	}
	video(0x1202, 0x30, 0, 0);
	// The cursor: the letter's last two lines but one
	video(3, 0, 0, 0);
	while (pc->m.ega.frames & 8) {
		frames(1);
	}
	frames(2);
	for (unsigned y = 0; y < 16; y++) {
		CHECK((pc->picture[y * 720 + 4] != 0) == (y == 13 || y == 14));
	}
	// A colour changed while the picture is drawn has the rest of it, and all of the next
	video(0x13, 0, 0, 0);
	color(0, 0, 0, 0);
	frames(3);
	uint64_t const line = 912 / 2;
	while (pc->m.ega.line < 448 || pc->m.ega.line >= 449) {
		pcEgaRun(pc, pc->m.ega.run + 20);
	}
	for (unsigned n = 0; n < 40; n++) {
		pcEgaRun(pc, pc->m.ega.run + line * 7);
		unsigned const y = pc->m.ega.line, x = pc->m.ega.column;
		color(0, (uint8_t) (n + 1), 0, (uint8_t) (63 - n));
		uint32_t const now = shown(0);
		for (unsigned l = y < 400 ? y + (x > 0) : 480; l < 480; l++) {
			bars[l] = now;
		}
	}
	unsigned const wasFrame = pc->m.ega.frames;
	while (pc->m.ega.frames == wasFrame) {
		pcEgaRun(pc, pc->m.ega.run + 100);
	}
	// (Where in its line a change is depends on when it was made; whole lines are looked at)
	unsigned wrong = 0, seen = 0;
	for (unsigned y = 8; y < 399; y++) {
		if (bars[y] == bars[y - 1] && bars[y] == bars[y + 1]) {
			seen++;
			wrong += pc->picture[y * 640 + 320] != bars[y];
		}
	}
	CHECK(seen > 200 && !wrong);
	// The mask, the colour select, and the screen turned off
	video(0x12, 0, 0, 0);
	fill();
	attribute(16, 0x81);
	attribute(20, 0x0e);
	for (uint8_t n = 0; n < 16; n++) {
		pcEgaIn(pc, 0x3da);
		pcEgaOut(pc, 0x3c0, n);
		pcEgaOut(pc, 0x3c0, n | 0x30);
	}
	pcEgaOut(pc, 0x3c0, 0x20);
	pcEgaOut(pc, 0x3c6, 0xf7);
	frames(4);
	for (unsigned x = 0; x < 640; x++) {
		CHECK(pc->picture[x] == shown((uint8_t) ((sixteen(0, x) | 0xe0) & 0xf7)));
	}
	set(0x3c4, 1, 0x21);
	color(0, 0, 0, 0);
	frames(4);
	for (unsigned x = 0; x < 640; x++) {
		CHECK(!pc->picture[x]);
	}
}

// The blanking moved into the picture: black from the line after its start to where its end is, and the picture again below
static void blanking(void) {
	static struct { uint8_t start, end; unsigned from, to; } const ways[] = {
		{ 0x8f, 0x04, 400, 480 }, { 0x8f, 0xa4, 400, 420 }, { 0xe7, 0x04, 480, 480 },
	};
	for (unsigned way = 0; way < sizeof(ways) / sizeof(*ways); way++) {
		video(0x12, 0, 0, 0);
		fill();
		for (unsigned n = 0; n < 256; n++) {
			color((uint8_t) n, 63, 63, 63);
		}
		set(0x3d4, 0x15, ways[way].start);
		set(0x3d4, 0x16, ways[way].end);
		frames(3);
		unsigned wrong = 0;
		for (unsigned y = 0; y < 480; y++) {
			for (unsigned x = 0; x < 640; x++) {
				wrong += pc->picture[y * 640 + x] != (y >= ways[way].from && y < ways[way].to ? 0 : 0xffffff);
			}
		}
		CHECK(pc->height == 480 && !wrong);
	}
	video(0x13, 0, 0, 0);
}

static void services(void) {
	video(0x1a00, 0, 0, 0);
	CHECK(AL == 0x1a && BX == 8);
	setSegment(pc, X86_ES, 0x5000);
	DI = 0;
	video(0x13, 0, 0, 0);
	video(0x1b00, 0, 0, 0);
	CHECK(AL == 0x1b && get8(pc, 0x5000, 4) == 0x13 && get16(pc, 0x5000, 0x27) == 256 && get16(pc, 0x5000, 5) == 40 && get8(pc, 0x5000, 0x2a) == 0);
	CHECK(get8(pc, get16(pc, 0x5000, 2), get16(pc, 0x5000, 0) + 2u) == 0x0f);
	// Mode 13h's own colours
	CHECK(shown(4) == 0xaa0000 && shown(6) == 0xaa5500 && shown(15) == 0xffffff && shown(31) == 0xffffff);
	CHECK(shown(32) == 0x0000ff && shown(40) == 0xff0000 && shown(48) == 0x00ff00 && shown(44) == 0xffff00 && shown(52) == 0x00ffff && shown(255) == 0);
	// One and many of them
	video(0x1010, 77, 0x0a14, 0x1e00);
	video(0x1015, 77, 0, 0);
	CHECK(DH == 0x1e && CH == 0x0a && CL == 0x14);
	for (unsigned n = 0; n < 30; n++) {
		put8(pc, 0x5000, 0x100 + n, (uint8_t) n);
	}
	video(0x1012, 100, 10, 0x100);
	video(0x1017, 101, 9, 0x200);
	for (unsigned n = 0; n < 27; n++) {
		CHECK(get8(pc, 0x5000, 0x200 + n) == n + 3);
	}
	// A character drawn, found and scrolled, and dots, in the modes with new shapes
	static uint8_t const modes[3] = { 17, 18, 19 };
	for (unsigned n = 0; n < 3; n++) {
		video(modes[n], 0, 0, 0);
		CHECK(bda8(pc, 0x84) == (n < 2 ? 29 : 24) && bda8(pc, 0x85) == (n < 2 ? 16 : 8));
		video(0x0200, 0, 0, 0x0305);
		video(0x0941, 0x000e, 1, 0);
		video(0x0800, 0, 0, 0);
		CHECK(AL == 'A');
		video(0x0601, 0, 0, 0x1d4f);
		video(0x0200, 0, 0, 0x0205);
		video(0x0800, 0, 0, 0);
		CHECK(AL == 'A');
		video(0x0cab, 0, 123, 77);
		video(0x0d00, 0, 123, 77);
		CHECK(AL == (n < 2 ? 11 : 0xab));
	}
	video(0x1130, 0x0600, 0, 0);
	CHECK(!memcmp(pc->cardRom + BP, pcFontFull, 4096) && SEG(X86_ES) == 0xc000);
}

int main(void) {
	if (!pcCreate(pc, 1 << 20)) {
		return 1;
	}
	pc->card = PC_CARD_VGA;
	pcPower(pc);
	frames(30);
	CHECK(bda8(pc, 0x49) == 3 && bda8(pc, 0x84) == 24 && bda8(pc, 0x85) == 16 && pc->width == 720 && pc->height == 400);
	registers();
	memory();
	pictures();
	blanking();
	services();
	// The same again after a state, whole or quick, with the colours changing all the time
	video(0x13, 0, 0, 0);
	fill();
	size_t const size = pcStateSize(pc);
	uint8_t* const state = malloc(size), * const after = malloc(size), * const other = malloc(size);
	static uint32_t seen[PC_WIDTH_MOST * PC_HEIGHT_MOST];
	for (unsigned quick = 0; quick < 2; quick++) {
		memset(state, 0, size);
		(quick ? pcSaveQuick : pcSaveState)(pc, state);
		for (unsigned again = 0; again < 2; again++) {
			for (unsigned n = 0; n < 7; n++) {
				frames(1);
				color((uint8_t) n, (uint8_t) (n * 9), 1, 2);
			}
			frames(1);
			pcSaveState(pc, again ? other : after);
			if (!again) {
				memcpy(seen, pc->picture, sizeof(seen));
				if (!quick) {
					pc->card = PC_CARD_CGA;
					pcPower(pc);
					frames(5);
				}
				CHECK(pcLoadState(pc, state, size));
			}
		}
		CHECK(!memcmp(after, other, size));
		CHECK(!memcmp(seen, pc->picture, pc->width * pc->height * sizeof(*seen)));
	}
	// Any state at all is survived
	for (unsigned round = 0; round < 40; round++) {
		memcpy(other, after, size);
		for (unsigned n = 0; n < sizeof(struct PcEga); n++) {
			other[16 + offsetof(struct PcState, ega) + n] = (uint8_t) rnd();
		}
		for (unsigned n = 0; n < PC_CHANGES_MOST * 8; n++) {
			other[16 + sizeof(struct PcState) + pcDrawn(pc) + PC_CHANGES_AT + n] = (uint8_t) rnd();
		}
		CHECK(pcLoadState(pc, other, size));
		frames(2);
	}
	// Its 70 pictures a second, each in a frame of its own
	pc->card = PC_CARD_VGA;
	pcPower(pc);
	frames(30);
	video(0x13, 0, 0, 0);
	fill();
	for (unsigned own = 0; own < 2; own++) {
		pc->ownRate = own;
		frames(10);
		uint64_t const from = pc->m.frameEnd;
		uint32_t const drawn = pc->m.ega.frames;
		unsigned count = 0;
		for (unsigned n = 0; n < 60; n++) {
			frames(1);
			count += pc->soundCount;
		}
		uint32_t const apart = (uint32_t) ((pc->m.frameEnd - from) / 60), pictures = pc->m.ega.frames - drawn;
		CHECK(own ? apart > 204000 && apart < 204600 && pc->frameClocks - apart < 2 && pictures == 60 : apart == PC_FRAME_CLOCKS && (pictures == 70 || pictures == 71));
		CHECK(count * 60ull > (own ? 51 : 60) * (uint64_t) (PC_SOUND_RATE - 200) && count * 60ull < (own ? 52 : 61) * (uint64_t) (PC_SOUND_RATE + 200));
	}
	pc->ownRate = false;
	free(state), free(after), free(other);
	pcDestroy(pc);
	puts(failed ? "FAILED" : "OK");
	return failed;
}
