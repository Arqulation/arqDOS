/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// The EGA against IBM's Technical Reference: its memory's ways to write and read, its modes' pictures dot by dot as our BIOS sets
// them, panning, split screens, the vertical interrupt, the services, and save states.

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
static void attribute(uint8_t reg, uint8_t data) {
	pcEgaIn(pc, 0x3da);
	pcEgaOut(pc, 0x3c0, reg);
	pcEgaOut(pc, 0x3c0, data);
	pcEgaOut(pc, 0x3c0, 0x20);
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

// A byte's way to the planes, a bit at a time as the manual says it
static uint8_t planeWritten(unsigned plane, uint8_t data, uint8_t latch, const uint8_t* g) {
	uint8_t result = 0;
	for (unsigned bit = 0; bit < 8; bit++) {
		unsigned value, old = latch >> bit & 1;
		if ((g[5] & 3) == 1) {
			value = old;
		} else {
			value = g[5] & 2 ? data >> plane & 1 : g[1] >> plane & 1 ? g[0] >> plane & 1 : data >> ((bit + g[3]) & 7) & 1;
			unsigned const function = g[3] >> 3 & 3;
			value = function == 1 ? value & old : function == 2 ? value | old : function == 3 ? value ^ old : value;
			value = g[8] >> bit & 1 ? value : old;
		}
		result |= (uint8_t) (value << bit);
	}
	return result;
}

static void memory(void) {
	static uint8_t planes[4][64];
	uint8_t latch[4] = { 0 };
	video(0x0010, 0, 0, 0);
	for (unsigned n = 0; n < 200000; n++) {
		uint8_t g[9];
		for (uint8_t r = 0; r < 9; r++) {
			g[r] = (uint8_t) (r == 5 ? rnd() % 3 | (rnd() & 8) : r == 6 ? 5 : rnd());
			set(0x3ce, r, g[r]);
		}
		uint8_t const mask = rnd() & 15, data = (uint8_t) rnd();
		set(0x3c4, 2, mask);
		unsigned const at = rnd() & 63;
		if (rnd() & 1) {
			uint8_t const got = pcRead8(pc, 0xa0000 + at);
			uint8_t same = 0;
			for (unsigned bit = 0; bit < 8; bit++) {
				bool equal = true;
				for (unsigned p = 0; p < 4; p++) {
					equal = equal && (!(g[7] >> p & 1) || (planes[p][at] >> bit & 1) == (g[2] >> p & 1));
				}
				same |= (uint8_t) (equal << bit);
			}
			for (unsigned p = 0; p < 4; p++) {
				latch[p] = planes[p][at];
			}
			if (got != (g[5] & 8 ? same : planes[g[4] & 3][at])) {
				CHECK(!"a read");
				return;
			}
		} else {
			pcWrite8(pc, 0xa0000 + at, data);
			for (unsigned p = 0; p < 4; p++) {
				if (mask >> p & 1) {
					planes[p][at] = planeWritten(p, data, latch[p], g);
				}
			}
		}
	}
	for (unsigned n = 0; n < 256; n++) {
		CHECK(pc->ram[pcPlanesAt(pc) + n] == planes[n & 3][n >> 2]);
	}
	// In text the even bytes are the first plane's and the odd the second's, 32 KB of them
	video(0x0003, 0, 0, 0);
	for (unsigned n = 0; n < 0x8000; n++) {
		pcWrite8(pc, 0xb8000 + n, (uint8_t) (n * 7 >> 3));
	}
	for (unsigned n = 0; n < 0x8000; n++) {
		CHECK(pcRead8(pc, 0xb8000 + n) == (uint8_t) (n * 7 >> 3));
		CHECK(pc->ram[pcPlanesAt(pc) + (n & ~1u) * 4 + (n & 1)] == (uint8_t) (n * 7 >> 3));
	}
	CHECK(pcRead8(pc, 0xa0000) == 0xff && pcRead8(pc, 0xb0000) == 0xff);
	set(0x3c4, 0, 3);
}

static uint32_t const colors16[16] = {
	0x000000, 0x0000aa, 0x00aa00, 0x00aaaa, 0xaa0000, 0xaa00aa, 0xaa5500, 0xaaaaaa,
	0x555555, 0x5555ff, 0x55ff55, 0x55ffff, 0xff5555, 0xff55ff, 0xffff55, 0xffffff,
};

// How many dots aren't these
static unsigned compare(unsigned height, uint32_t (*want)(unsigned x, unsigned y)) {
	unsigned wrong = pc->height != height;
	for (unsigned n = 0; n < PC_WIDTH * height; n++) {
		wrong += pc->picture[n] != want(n % PC_WIDTH, n / PC_WIDTH);
	}
	return wrong;
}

static unsigned stride, shift, startAt, pan, split;
static uint32_t planar(unsigned x, unsigned y) {
	unsigned at = startAt + y * stride;
	if (y > split) {
		at = (y - split - 1) * stride;
	}
	x = (x >> shift) + pan;
	unsigned color = 0;
	for (unsigned p = 0; p < 4; p++) {
		color |= (unsigned) (pc->ram[pcPlanesAt(pc) + ((at + (x >> 3)) & 0xffff) * 4 + p] >> (7 - (x & 7)) & 1) << p;
	}
	return colors16[color];
}
static uint32_t four(unsigned x, unsigned y) {
	static uint8_t const shown[4] = { 0, 11, 13, 15 };
	return colors16[shown[pcRead8(pc, 0xb8000 + (y >> 1) * 80 + (y & 1) * 0x2000 + (x >> 3)) >> (6 - (x >> 1 & 3) * 2) & 3]];
}
static uint32_t two(unsigned x, unsigned y) {
	return colors16[pcRead8(pc, 0xb8000 + (y >> 1) * 80 + (y & 1) * 0x2000 + (x >> 3)) >> (7 - (x & 7)) & 1 ? 15 : 0];
}
static unsigned wide, high;
static uint32_t text(unsigned x, unsigned y) {
	unsigned const column = x / (640 / wide), dot = x % (640 / wide) / (80 / wide);
	// (43 rows of 8 lines have three more above and below)
	y -= 350 % high / 2;
	unsigned const row = y / high;
	if (row >= 350 / high) {
		return 0;
	}
	uint8_t const c = pcRead8(pc, 0xb8000 + (row * wide + column) * 2), a = pcRead8(pc, 0xb8001 + (row * wide + column) * 2);
	uint8_t const bits = high == 14 ? pcFontTall[c][y % high] : pcFont[c][y % high];
	return colors16[bits >> (7 - dot) & 1 ? a & 15 : a >> 4];
}

static void pictures(void) {
	static uint8_t const modes[3] = { 13, 14, 16 };
	for (unsigned n = 0; n < 3; n++) {
		video(modes[n], 0, 0, 0);
		CHECK(bda8(pc, 0x49) == modes[n]);
		for (unsigned at = 0; at < PC_EGA_SIZE; at++) {
			pc->ram[pcPlanesAt(pc) + at] = (uint8_t) rnd();
			pcTouch(pc, pcPlanesAt(pc) + at);
		}
		stride = n ? 80 : 40, shift = !n, startAt = pan = 0, split = 511;
		unsigned const height = n == 2 ? 350 : 200;
		frames(6);
		CHECK(!compare(height, planar));
		CHECK(pc->m.ega.steady && pc->m.frameEnd - pc->m.ega.synced - 911 < 3);
		// 14.318 MHz / 912 / 262, and 16.257 MHz / 744 / 366
		CHECK(n == 2 ? pc->m.ega.period - 239828 < 2 : pc->m.ega.period == 238944);
		if (n == 2) {
			printf("350 lines: %u clocks a frame, %.3f a second\n", pc->m.ega.period, PC_CLOCK_RATE / pc->m.ega.period);
		}
		startAt = 0x1234, pan = 5;
		set(0x3d4, 12, 0x12);
		set(0x3d4, 13, 0x34);
		attribute(19, 5);
		frames(3);
		CHECK(!compare(height, planar));
		split = 120;
		set(0x3d4, 7, n == 2 ? 0x0f : 0x01);
		set(0x3d4, 24, 120);
		frames(3);
		CHECK(!compare(height, planar));
	}
	for (unsigned mode = 4; mode < 7; mode++) {
		video((uint16_t) mode, 0, 0, 0);
		for (unsigned n = 0; n < 0x4000; n++) {
			pcWrite8(pc, 0xb8000 + n, (uint8_t) rnd());
		}
		for (unsigned n = 0; n < 0x4000; n += 97) {
			uint8_t const data = (uint8_t) rnd();
			pcWrite8(pc, 0xb8000 + n, data);
			CHECK(pcRead8(pc, 0xb8000 + n) == data);
		}
		frames(3);
		CHECK(!compare(200, mode < 6 ? four : two));
	}
	for (unsigned mode = 1; mode < 4; mode += 2) {
		for (unsigned small = 0; small < 2; small++) {
			video((uint16_t) mode, 0, 0, 0);
			if (small) {
				video(0x1112, 0, 0, 0);
				CHECK(bda8(pc, 0x84) == 42 && bda8(pc, 0x85) == 8);
			}
			video(0x1003, 0, 0, 0);          // bright backgrounds
			video(0x0100, 0, 0x2000, 0);     // no cursor
			wide = mode == 1 ? 40 : 80, high = small ? 8 : 14;
			for (unsigned n = 0; n < 0x4000; n++) {
				pcWrite8(pc, 0xb8000 + n, (uint8_t) rnd());
			}
			frames(3);
			CHECK(!compare(350, text));
			video(0x1003, 1, 0, 0);
		}
	}
}

static void services(void) {
	video(0x1200, 0xff10, 0xffff, 0);
	CHECK(BH == 0 && BL == 3 && CL == 9);
	CHECK(!memcmp(pc->cardRom + 0x1e, "IBM", 3) && pcRead8(pc, 0xc001e) == 'I');
	// A character drawn, found and scrolled in each of the planar modes, and dots
	static uint8_t const modes[3] = { 13, 14, 16 };
	for (unsigned n = 0; n < 3; n++) {
		video(modes[n], 0, 0, 0);
		video(0x0200, 0, 0, 0x0305);
		video(0x0941, 0x000e, 1, 0);
		video(0x0800, 0, 0, 0);
		CHECK(AL == 'A');
		video(0x0601, 0, 0, 0x184f);
		video(0x0200, 0, 0, 0x0205);
		video(0x0800, 0, 0, 0);
		CHECK(AL == 'A');
		video(0x0c0b, 0, 123, 77);
		video(0x0d00, 0, 123, 77);
		CHECK(AL == 11);
		video(0x0c83, 0, 123, 77);
		video(0x0d00, 0, 123, 77);
		CHECK(AL == 8);
		video(0x0d00, 0, 124, 77);
		CHECK(AL == 0);
	}
	video(0x1130, 0x0300, 0, 0);
	CHECK(CX == 14 && DL == 24 && !memcmp(pc->cardRom + BP, pcFont, 2048) && SEG(X86_ES) == 0xc000);
	// The text's last line scrolls the screen, wherever it is
	video(0x0003, 0, 0, 0);
	video(0x1112, 0, 0, 0);
	video(0x0200, 0, 0, 0x2a00);
	video(0x0e58, 0, 0, 0);
	video(0x0e0a, 0, 0, 0);
	CHECK(pcRead8(pc, 0xb8000 + 41 * 160) == 'X' && pcRead8(pc, 0xb8000 + 42 * 160) == ' ');
	// The colours: one of 64
	video(0x0003, 0, 0, 0);
	video(0x1000, 0x1a01, 0, 0);
	CHECK(pc->m.ega.attribute[1] == 0x1a);
}

// Another clock for the dots doesn't stop the picture: what part of one it was ahead is still less than one
static void clocks(void) {
	video(0x0010, 0, 0, 0);
	for (unsigned n = 0; n < 50; n++) {
		pcEgaOut(pc, 0x3c2, 0xa7);
		pcEgaRun(pc, pc->m.ega.run + 400 + n);
		pcEgaOut(pc, 0x3c2, 0x23);
		uint64_t const to = pc->m.ega.run + 100;
		pcEgaRun(pc, to);
		CHECK(pc->m.ega.run <= to && to - pc->m.ega.run < 20);
	}
	frames(3);                       // (the machine has to catch up)
}

static void interrupts(void) {
	video(0x0010, 0, 0, 0);
	frames(2);
	CHECK(!pcEgaLine(pc));
	// A line of its own counts them: INT 0Ah leads to a small routine
	static uint8_t const code[] = {
		0x50, 0x52, 0x2e, 0xff, 0x06, 0x40, 0x00,                                // push ax; push dx; inc cs:[40h]
		0xba, 0xd4, 0x03, 0xb0, 0x11, 0xee, 0x42, 0xb0, 0x0b, 0xee, 0xb0, 0x1b, 0xee,   // 3D4h,11h; 0Bh clears it, 1Bh lets it come
		0xb0, 0x20, 0xe6, 0x20, 0x5a, 0x58, 0xcf,
	};
	for (unsigned n = 0; n < sizeof(code); n++) {
		put8(pc, 0x5000, n, code[n]);
	}
	put16(pc, 0, 0x0a * 4, 0);
	put16(pc, 0, 0x0a * 4 + 2, 0x5000);
	pcBoardOut(pc, 0x21, 0xb8);
	set(0x3d4, 17, 0x0b);
	set(0x3d4, 17, 0x1b);
	frames(1);
	unsigned const before = get16(pc, 0x5000, 0x40);
	frames(60);
	CHECK(get16(pc, 0x5000, 0x40) - before == 60);
}

int main(void) {
	if (!pcCreate(pc, 1 << 20)) {
		return 1;
	}
	pc->card = PC_CARD_EGA;
	pcPower(pc);
	frames(30);
	CHECK(bda8(pc, 0x49) == 3 && bda8(pc, 0x84) == 24 && bda8(pc, 0x85) == 14);
	memory();
	pictures();
	services();
	interrupts();
	clocks();
	// The same again after a state, whole or quick, also when the machine had the other card
	size_t const size = pcStateSize(pc);
	uint8_t* const state = malloc(size), * const after = malloc(size), * const other = malloc(size);
	for (unsigned quick = 0; quick < 2; quick++) {
		memset(state, 0, size);
		(quick ? pcSaveQuick : pcSaveState)(pc, state);
		frames(7);
		pcSaveState(pc, after);
		static uint32_t seen[PC_WIDTH_MOST * PC_HEIGHT_MOST];
		memcpy(seen, pc->picture, sizeof(seen));
		if (!quick) {
			pc->card = PC_CARD_CGA;
			pcPower(pc);
			frames(5);
			CHECK(pc->height == 200);
		}
		CHECK(pcLoadState(pc, state, size));
		frames(7);
		pcSaveState(pc, other);
		CHECK(!memcmp(after, other, size));
		CHECK(!memcmp(seen, pc->picture, sizeof(seen)));
	}
	// Any state at all is survived
	for (unsigned round = 0; round < 20; round++) {
		memcpy(other, after, size);
		for (unsigned n = 0; n < sizeof(struct PcEga); n++) {
			other[16 + offsetof(struct PcState, ega) + n] = (uint8_t) rnd();
		}
		CHECK(pcLoadState(pc, other, size));
		frames(2);
	}
	free(state), free(after), free(other);
	pcDestroy(pc);
	puts(failed ? "FAILED" : "OK");
	return failed;
}
