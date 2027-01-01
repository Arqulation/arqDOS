/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// The S3 Trio64 against its data book: the locks, the memory's ways to show, the modes with planes, the cursor, and what the engine draws, by
// its ports and by its registers in memory, dot by dot against sums done another way.

#include "../src/pc/service.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct Pc machine, *const pc = &machine;
static int failed;
#define CHECK(ok) do { if (!(ok) && failed++ < 20) { printf("%s:%d: %s\n", __FILE__, __LINE__, #ok); } } while (0)

static uint32_t seed = 1;
static unsigned rnd(void) { return (seed = seed * 1103515245 + 12345) >> 16 & 0x7fff; }
static uint32_t rnd32(void) { return rnd() ^ (uint32_t) rnd() << 11 ^ (uint32_t) rnd() << 22; }

static void crtc(uint8_t reg, uint8_t data) { pcBoardOut(pc, 0x3d4, reg), pcBoardOut(pc, 0x3d5, data); }
static uint8_t crtcIs(uint8_t reg) { return pcBoardOut(pc, 0x3d4, reg), pcEgaIn(pc, 0x3d5); }
static void out(unsigned port, unsigned data) {
	pcBoardOut(pc, (uint16_t) port, (uint8_t) data);
	pcBoardOut(pc, (uint16_t) (port + 1), (uint8_t) (data >> 8));
}
static unsigned in(unsigned port) { unsigned const low = pcS3In(pc, port); return low | (unsigned) pcS3In(pc, port + 1) << 8; }
static void video(uint16_t ax, uint16_t bx, uint16_t cx, uint16_t dx) {
	AX = ax, BX = bx, CX = cx, DX = dx;
	pcVideo(pc);
}

static uint8_t want[PC_VRAM_SIZE];
static uint8_t* memory(void) { return pc->ram + pcVram(pc); }
static bool inMemory;                // the registers are written there
static unsigned bytes, width;
static uint32_t all(void) { return bytes == 4 ? UINT32_MAX : (1u << 8 * bytes) - 1; }

// A register, by its port or where that is in memory
static void set(unsigned port, unsigned data) {
	if (inMemory) {
		pcS3Write(pc, port, 2, data);
	} else {
		out(port, data);
	}
}
static void color(unsigned port, uint32_t data) {
	if (inMemory) {
		pcS3Write(pc, port, 4, data);
		return;
	}
	out(port, data & 0xffff);
	if (bytes == 4) {
		out(port, data >> 16);       // (the halves take turns)
	}
}
static uint32_t get(const uint8_t* from, int x, int y) {
	uint32_t data = 0;
	memcpy(&data, from + ((unsigned) y * width + (unsigned) x) * bytes, bytes);
	return data;
}
static uint32_t mixed(unsigned how, uint32_t old, uint32_t new) {
	// (By its bits: which of the four pairs make a one)
	static uint8_t const pairs[16] = { 3, 0, 15, 12, 5, 6, 9, 10, 7, 13, 11, 14, 8, 2, 4, 1 };
	uint32_t made = 0;
	for (unsigned n = 0; n < 32; n++) {
		made |= (uint32_t) (pairs[how] >> ((old >> n & 1) * 2 + (new >> n & 1)) & 1) << n;
	}
	return made;
}

static struct { unsigned fore, back, choice; uint32_t foreColor, backColor, writes, reads, compared; bool compares, unequal, outside; int top, left, bottom, right; } now;
static void put(int x, int y, bool bit, uint32_t given, uint32_t copied) {
	bool const in = x >= now.left && x <= now.right && y >= now.top && y <= now.bottom;
	if (in == now.outside) {
		return;
	}
	bool const first = now.choice == 0 || (now.choice == 2 ? bit : (copied & now.reads & all()) == (now.reads & all()));
	unsigned const mix = first ? now.fore : now.back;
	uint32_t const sources[4] = { now.backColor, now.foreColor, given, copied }, source = sources[mix >> 5] & all();
	if (now.compares && (source == (now.compared & all())) != now.unequal) {
		return;
	}
	uint32_t const old = get(want, x, y), made = (mixed(mix & 15, old, source) & now.writes) | (old & ~now.writes);
	memcpy(want + ((unsigned) y * width + (unsigned) x) * bytes, &made, bytes);
}
static void setup(unsigned choice, unsigned fore, unsigned back, bool plain) {
	now.fore = fore, now.back = back, now.choice = choice;
	now.foreColor = rnd32(), now.backColor = rnd32(), now.compared = rnd() & 1 ? now.foreColor : rnd32();
	now.writes = rnd() & 1 ? UINT32_MAX : rnd32();
	now.reads = 1u << rnd() % 8;
	now.compares = !plain && !(rnd() & 3), now.unequal = rnd() & 1, now.outside = !plain && !(rnd() & 7);
	now.top = plain ? 0 : (int) (rnd() % 60), now.left = plain ? 0 : (int) (rnd() % 100);
	now.bottom = plain ? 4095 : now.top + (int) (rnd() % 300), now.right = plain ? 4095 : now.left + (int) (rnd() % 500);
	color(0xa6e8, now.foreColor), color(0xa2e8, now.backColor), color(0xb2e8, now.compared), color(0xaae8, now.writes), color(0xaee8, now.reads);
	set(0xbae8, fore), set(0xb6e8, back);
	set(0xbee8, 0x1000 | (unsigned) now.top), set(0xbee8, 0x2000 | (unsigned) now.left), set(0xbee8, 0x3000 | (unsigned) now.bottom), set(0xbee8, 0x4000 | (unsigned) now.right);
	set(0xbee8, 0xa000 | choice << 6), set(0xbee8, 0xd000), set(0xbee8, 0xe000 | now.compares << 8 | now.unequal << 7 | now.outside << 5);
}
static void same(const char* what) {
	uint8_t const* const is = memory();
	for (unsigned n = 0; n < PC_VRAM_SIZE; n++) {
		if (is[n] != want[n]) {
			if (failed++ < 20) {
				printf("%s, %u bytes a dot%s: %u, %u is %02x, not %02x\n", what, bytes, inMemory ? ", in memory" : "", n / bytes % width, n / bytes / width, is[n], want[n]);
			}
			memcpy(want, is, sizeof(want));
			return;
		}
	}
}

static void rectangles(void) {
	int const x = (int) (rnd() % 300), y = (int) (rnd() % 150), wide = 1 + (int) (rnd() % 120), high = 1 + (int) (rnd() % 90);
	unsigned const way = (rnd() & 1) << 5 | (rnd() & 1) << 7;
	setup(0, 0x20 | (rnd() & 15), 0, false);
	int const right = way & 0x20 ? 1 : -1, down = way & 0x80 ? 1 : -1, x0 = x + 130, y0 = y + 100;
	set(0x86e8, (unsigned) x0), set(0x82e8, (unsigned) y0), set(0x96e8, (unsigned) wide - 1), set(0xbee8, (unsigned) high - 1);
	set(0x9ae8, 0x4011 | way);
	for (int n = 0; n < wide * high; n++) {
		put(x0 + n % wide * right, y0 + n / wide * down, true, 0, 0);
	}
	same("a rectangle");
	CHECK(in(0x82e8) == ((unsigned) (y0 + high * down) & 0xfff));
}

static void copies(void) {
	int const wide = 1 + (int) (rnd() % 120), high = 1 + (int) (rnd() % 60);
	int const x = 60 + (int) (rnd() % 100), y = 60 + (int) (rnd() % 80), toX = x + (int) (rnd() % 100) - 50, toY = y + (int) (rnd() % 60) - 30;
	bool const one = rnd() & 1;
	setup(one ? 3 : 0, one ? 0x27 : 0x60 | (rnd() & 15), 0x05, false);
	// As the data book has it for those that overlap
	int const right = x > toX ? 1 : -1, down = y > toY ? 1 : -1, offX = right < 0 ? wide - 1 : 0, offY = down < 0 ? high - 1 : 0;
	static uint8_t was[PC_VRAM_SIZE];
	memcpy(was, want, sizeof(was));
	set(0x86e8, (unsigned) (x + offX)), set(0x82e8, (unsigned) (y + offY)), set(0x8ee8, (unsigned) (toX + offX)), set(0x8ae8, (unsigned) (toY + offY));
	set(0x96e8, (unsigned) wide - 1), set(0xbee8, (unsigned) high - 1);
	set(0x9ae8, 0xc011 | (right > 0 ? 0x20u : 0) | (down > 0 ? 0x80u : 0) | (one ? 2u : 0));
	for (int n = 0; n < wide * high; n++) {
		put(toX + n % wide, toY + n / wide, true, 0, get(was, x + n % wide, y + n / wide));
	}
	same("a copy");
}

static void patterns(void) {
	int const x = 8 * (int) (rnd() % 40), y = 300 + (int) (rnd() % 20), toX = (int) (rnd() % 200), toY = (int) (rnd() % 150), wide = 1 + (int) (rnd() % 90), high = 1 + (int) (rnd() % 60);
	bool const one = rnd() & 1;
	setup(one ? 3 : 0, one ? 0x27 : 0x67, 0x07, false);
	set(0x86e8, (unsigned) x), set(0x82e8, (unsigned) y), set(0x8ee8, (unsigned) toX), set(0x8ae8, (unsigned) toY), set(0x96e8, (unsigned) wide - 1), set(0xbee8, (unsigned) high - 1);
	set(0x9ae8, 0xe0b1 | (one ? 2u : 0));
	for (int n = 0; n < wide * high; n++) {
		int const at = toX + n % wide, line = toY + n / wide;
		put(at, line, true, 0, get(want, x + at % 8, y + line % 8));
	}
	same("a pattern");
}

// What the processor gives: a bit for each dot, or its colour
static void given(void) {
	int const x = (int) (rnd() % 200), y = (int) (rnd() % 150), wide = 1 + (int) (rnd() % 70), high = 1 + (int) (rnd() % 30);
	bool const one = rnd() & 1, swapped = one ? rnd() & 1 : true;
	unsigned const size = one ? rnd() % 3 : bytes == 1 ? rnd() % 3 : 1 + rnd() % 2, unit = 1u << size;
	setup(one ? 2 : 0, one ? 0x27 : 0x47, 0x07, false);
	set(0x86e8, (unsigned) x), set(0x82e8, (unsigned) y), set(0x96e8, (unsigned) wide - 1), set(0xbee8, (unsigned) high - 1);
	set(0x9ae8, 0x41b1 | (one ? 2u : 0) | size << 9 | (unsigned) swapped << 12);
	unsigned const row = one ? ((unsigned) wide + 8 * unit - 1) / (8 * unit) * unit : ((unsigned) wide * bytes + unit - 1) / unit * unit;
	uint8_t line[600];
	for (int n = 0; n < high; n++) {
		CHECK(in(0x9ae8) & 0x200);
		for (unsigned at = 0; at < row; at++) {
			line[at] = (uint8_t) rnd();
		}
		for (unsigned at = 0; at < row; at += unit) {
			// (Not swapped, each word's upper byte is the first)
			unsigned const turn = size && !swapped ? 1 : 0;
			uint32_t data = 0;
			for (unsigned byte = 0; byte < unit; byte++) {
				data |= (uint32_t) line[at + byte] << 8 * (byte ^ turn);
			}
			if (inMemory) {
				pcS3Write(pc, (at * 4) & 0x7ffc, unit, data);
			} else if (size == 0) {
				pcBoardOut(pc, 0xe2e8, (uint8_t) data);
			} else {
				out(0xe2e8, data & 0xffff);
				if (size == 2) {
					out(0xe2ea, data >> 16);
				}
			}
		}
		if (n == high / 2 && !(rnd() & 3)) {
			// (Kept in the middle of it)
			static uint8_t* state;
			state = state ? state : malloc(pcStateSize(pc));
			pcSaveState(pc, state);
			set(0x9ae8, 0);
			CHECK(pcLoadState(pc, state, pcStateSize(pc)));
		}
		for (int dot = 0; dot < wide; dot++) {
			uint32_t whole = 0;
			memcpy(&whole, line + (one ? 0 : (unsigned) dot * bytes), one ? 0 : bytes);
			put(x + dot, y + n, line[dot / 8] >> (7 - dot % 8) & 1, whole, 0);
		}
	}
	CHECK(!(in(0x9ae8) & 0x200));
	same(one ? "bits given" : "colours given");
}

static void lines(void) {
	int const x = 250, y = 200, toX = x + (int) (rnd() % 300) - 150, toY = y + (int) (rnd() % 300) - 150;
	int const across = abs(toX - x), down = abs(toY - y), most = across > down ? across : down, least = across > down ? down : across;
	bool const points = rnd() & 1, textured = !points && rnd() & 1, cut = rnd() & 1;
	setup(textured ? 2 : 0, 0x27, 0x07, true);
	set(0x86e8, (unsigned) x), set(0x82e8, (unsigned) y);
	uint32_t const texture = rnd32();
	if (points) {
		set(0x8ee8, (unsigned) toX), set(0x8ae8, (unsigned) toY);
		set(0x9ae8, 0x2811 | cut << 2);
	} else {
		set(0x96e8, (unsigned) most), set(0x8ae8, (unsigned) (2 * least) & 0x3fff), set(0x8ee8, (unsigned) (2 * (least - most)) & 0x3fff);
		set(0x92e8, (unsigned) (2 * least - most - (toX <= x)) & 0x3fff);
		set(0x9ae8, 0x2011 | cut << 2 | (toX > x ? 0x20u : 0) | (down > across ? 0x40u : 0) | (toY > y ? 0x80u : 0) | (textured ? 0x1502u : 0));
		for (int n = 0; textured && n <= most; n += 32) {
			if (inMemory) {
				pcS3Write(pc, 0, 4, texture);
			} else {
				out(0xe2e8, texture & 0xffff), out(0xe2ea, texture >> 16);
			}
		}
	}
	// Each dot the nearest to the line, and halfway to where it's going if that is to the right
	for (int n = 0; n <= most - cut; n++) {
		int const part = most ? (2 * n * least + most - (toX <= x)) / (2 * most) : 0, signX = toX > x ? 1 : -1, signY = toY > y ? 1 : -1;
		int const dx = across >= down ? n : part, dy = across >= down ? part : n;
		put(x + dx * signX, y + dy * signY, texture >> ((n & 24) + 7 - (n & 7)) & 1, 0, 0);
	}
	same(points ? "a line between points" : textured ? "a line of a texture" : "a line");
	CHECK(in(0x86e8) == (unsigned) toX && in(0x82e8) == (unsigned) toY);
}

static void strokes(void) {
	static int const ways[8][2] = { { 1, 0 }, { 1, -1 }, { 0, -1 }, { -1, -1 }, { -1, 0 }, { -1, 1 }, { 0, 1 }, { 1, 1 } };
	int x = 200, y = 200;
	setup(0, 0x27, 0, true);
	set(0x86e8, 200), set(0x82e8, 200);
	set(0x9ae8, 0x121f);
	unsigned const both = rnd() & 0xffff;
	set(0x9ee8, both);
	for (unsigned n = 0; n < 2; n++) {
		unsigned const one = both >> 8 * n & 0xff;
		for (unsigned at = 0; at < (one & 15); at++, x += ways[one >> 5][0], y += ways[one >> 5][1]) {
			if (one & 16) {
				put(x, y, true, 0, 0);
			}
		}
	}
	same("strokes");
	CHECK(in(0x86e8) == (unsigned) x);
}

// A trapezoid, of four points or by its edges' steps, and a polygon's pieces: the area between, without its right and lower edge
static void trapezoids(void) {
	int const y = (int) (rnd() % 60), high = 1 + (int) (rnd() % 100);
	int const a = 100 + (int) (rnd() % 50), b = a + (int) (rnd() % 80), toA = 80 + (int) (rnd() % 60), toB = toA + (int) (rnd() % 80);
	bool const pattern = rnd() & 1, polygon = rnd() & 1;
	setup(0, pattern ? 0x67 : 0x27, 0, false);
	set(0xeaea, 16), set(0xeae8, 304);
	set(0x86e8, (unsigned) a), set(0x82e8, (unsigned) y), set(0x86ea, (unsigned) b), set(0x82ea, (unsigned) y);
	set(0x8ee8, (unsigned) toA), set(0x8ae8, (unsigned) (y + high)), set(0x8eea, (unsigned) toB), set(0x8aea, (unsigned) (y + high));
	set(0x9ae8, (polygon ? 0x6011u : 0x8011u) | (unsigned) pattern << 11);
	for (int n = 0; n < high; n++) {
		int left = a * high + (toA - a) * n, right = b * high + (toB - b) * n;
		left = left / high, right = right / high;   // (both are above 0)
		for (int x = left; x < right; x++) {
			put(x, y + n, true, 0, get(want, 16 + x % 8, 304 + (y + n) % 8));
		}
	}
	same("a trapezoid");
}

static void pairs(void) {
	// (The registers in twos, and both commands at once)
	setup(0, 0x27, 0x07, true);
	pcS3Write(pc, 0x8100, 4, 40u | 50u << 16);
	pcS3Write(pc, 0x8104, 4, 40u | 90u << 16);
	pcS3Write(pc, 0x8148, 4, 9);
	pcS3Write(pc, 0x814a, 2, 9), pcS3Write(pc, 0x814c, 2, 9);
	pcS3Write(pc, 0x8108, 4, 20u | 0u << 16), pcS3Write(pc, 0x810c, 4, 20u | 0u << 16), pcS3Write(pc, 0x8110, 4, 10u | 10u << 16);
	pcS3Write(pc, 0x8118, 4, 0xa0f1u | 0xe0u << 16);
	for (int n = 0; n < 10; n++) {
		for (int x = 50 + n; x < 90 + n; x++) {
			put(x, 40 + n, true, 0, 0);
		}
	}
	same("edges by their steps");
	CHECK(pcS3Read(pc, 0x86e8) == 60 && pcS3Read(pc, 0x86ea) == 100);
}

int main(void) {
	if (!pcCreate(pc, 1 << 24)) {
		return 1;
	}
	pc->processor = PC_80486DX2;
	pc->card = PC_CARD_VGA;
	pcPower(pc);
	for (unsigned n = 0; n < 30; n++) {
		pcRunFrame(pc);          // (the BIOS starts)
	}
	// The locks
	CHECK(crtcIs(0x30) == 0xe1 && crtcIs(0x2d) == 0x88 && crtcIs(0x2e) == 0x11 && crtcIs(0x36) >> 5 == 4);
	crtc(0x38, 0);
	uint8_t const was = crtcIs(0x35);
	crtc(0x35, 5);
	CHECK(was == 0xff && crtcIs(0x30) == 0xff);
	crtc(0x38, 0x48);
	CHECK(crtcIs(0x35) == 0);
	crtc(0x35, 5);
	CHECK(crtcIs(0x35) == 5);
	crtc(0x35, 0);
	crtc(0x39, 0);
	crtc(0x6b, 0x5a);
	crtc(0x39, 0xa0);
	CHECK(crtcIs(0x6b) == 0);
	crtc(0x68, 0x12);
	CHECK(crtcIs(0x68) == 0xf0);
	crtc(0x39, 0xa5);
	crtc(0x68, 0x72);
	CHECK(crtcIs(0x68) == 0x72);
	crtc(0x35, 0x30);
	uint8_t const total = crtcIs(0), over = crtcIs(7);
	crtc(17, crtcIs(17) & 0x7f);
	crtc(0, 1), crtc(7, 0);
	CHECK(crtcIs(0) == total && crtcIs(7) == (over & 0xad));
	crtc(0x35, 0);
	// Mode 13h's memory by a window: 64 KB of the card's, a dword for four dots
	video(0x13, 0, 0, 0);
	crtc(0x31, 9);
	for (unsigned n = 0; n < 0x10000; n += 257) {
		pcWrite8(pc, 0xa0000 + n, (uint8_t) (n >> 3));
		CHECK(memory()[n] == (uint8_t) (n >> 3));
	}
	crtc(0x6a, 5);
	pcWrite8(pc, 0xa1234, 0x99);
	CHECK(memory()[0x51234] == 0x99);
	crtc(0x6a, 0), crtc(0x35, 7);
	pcWrite8(pc, 0xa1234, 0x98);
	CHECK(memory()[0x71234] == 0x98);
	video(3, 0, 0, 0);
	CHECK(crtcIs(0x35) == 0 && crtcIs(0x31) == 0);
	// The modes with planes
	for (unsigned n = 1; n <= PC_SVGA_MODES; n++) {
		if (pcSvgaModes[n].bits != 4) {
			continue;
		}
		struct PcSvgaMode const* const mode = &pcSvgaModes[n];
		video(0x4f02, mode->number, 0, 0);
		CHECK(AX == 0x4f && pcSvgaMode(pc) == n);
		pcBoardOut(pc, 0x3c4, 2);
		for (unsigned at = 0; at < mode->width / 8u * mode->height; at++) {
			if (!(at & 0x3fff)) {
				video(0x4f05, 0, 0, (uint16_t) (at >> 14));
				CHECK(AX == 0x4f);
			}
			for (unsigned plane = 0; plane < 4; plane++) {
				pcBoardOut(pc, 0x3c5, (uint8_t) (1 << plane));
				pcWrite8(pc, 0xa0000 + (at & 0x3fff), (uint8_t) ((at * 2654435761u) >> (4 + 7 * plane)));
			}
		}
		pcRunFrame(pc), pcRunFrame(pc), pcRunFrame(pc);
		CHECK(pc->width == mode->width && pc->height == mode->height);
		unsigned wrong = 0;
		for (unsigned dot = 0; dot < pc->width * pc->height; dot++) {
			unsigned value = 0;
			for (unsigned plane = 0; plane < 4; plane++) {
				value |= (((dot / 8) * 2654435761u) >> (4 + 7 * plane) >> (7 - dot % 8) & 1) << plane;
			}
			static uint32_t const colors[16] = { 0, 0xaa, 0xaa00, 0xaaaa, 0xaa0000, 0xaa00aa, 0xaa5500, 0xaaaaaa, 0x555555, 0x5555ff, 0x55ff55, 0x55ffff, 0xff5555, 0xff55ff, 0xffff55, 0xffffff };
			wrong += (pc->picture[dot] & 0xffffff) != colors[value];
		}
		if (wrong) {
			printf("mode %x: %u dots differ\n", mode->number, wrong);
			failed++;
		}
		unsigned const rate = (unsigned) (PC_CLOCK_RATE / pc->m.ega.period + 0.5);
		CHECK(rate == 60);
	}
	// The engine
	static uint16_t const modes[3] = { 0x101, 0x111, 0x112 };
	for (unsigned n = 0; n < 6; n++) {
		video(0x4f02, modes[n / 2], 0, 0);
		inMemory = n & 1;
		bytes = 1u << n / 2;
		width = 640;
		crtc(0x53, inMemory ? 0x10 : 0);
		for (unsigned at = 0; at < PC_VRAM_SIZE; at++) {
			memory()[at] = want[at] = (uint8_t) rnd();
		}
		for (unsigned turn = 0; turn < 40; turn++) {
			rectangles(), copies(), patterns(), given(), lines(), strokes(), trapezoids();
			if (inMemory) {
				pairs();
			}
		}
		crtc(0x53, 0);
	}
	// What is behind BEE8h, read in turn
	set(0xbee8, 0x1123), set(0xbee8, 0x2234), set(0xbee8, 0xf001);
	CHECK(in(0xbee8) == 0x123 && in(0xbee8) == 0x234);
	crtc(0x40, 0x30);
	CHECK(in(0x9ae8) == 0xffff);
	crtc(0x40, 0x31);
	// The cursor, in a corner with a part of it cut away
	video(0x4f02, 0x101, 0, 0);
	uint8_t* const shape = memory() + 0x100000;
	for (unsigned at = 0; at < 1024; at++) {
		shape[at] = (uint8_t) rnd();
	}
	(void) crtcIs(0x45);
	crtc(0x4a, 15), (void) crtcIs(0x45), crtc(0x4b, 4);
	crtc(0x4c, 4), crtc(0x4d, 0), crtc(0x46, 2), crtc(0x47, 0x58), crtc(0x49, 100), crtc(0x4e, 3), crtc(0x4f, 5), crtc(0x48, 0), crtc(0x45, 1);
	for (unsigned x11 = 0; x11 < 2; x11++) {
		crtc(0x55, (uint8_t) (x11 << 4));
		pcRunFrame(pc), pcRunFrame(pc);
		unsigned wrong = 0;
		for (unsigned y = 0; y < 480; y++) {
			for (unsigned x = 0; x < 640; x++) {
				uint32_t dot = 0;
				if (x >= 600 && x - 600 + 3 < 64 && y >= 100 && y - 100 + 5 < 64) {
					unsigned const column = x - 597, at = (y - 95) * 16 + column / 16 * 4 + column / 8 % 2, bit = 7 - column % 8;
					unsigned const two = (shape[at] >> bit & 1u) << 1 | (shape[at + 2] >> bit & 1);
					static uint32_t const shown[2][4] = { { 0xaa0000, 0xffffff, 0, 0xffffff }, { 0, 0, 0xaa0000, 0xffffff } };
					dot = shown[x11][two];
				}
				wrong += (pc->picture[y * 640 + x] & 0xffffff) != dot;
			}
		}
		CHECK(!wrong);
	}
	// The card's state, kept by the BIOS and given back: the picture is the same
	for (unsigned way = 0; way < 2; way++) {
		static uint32_t was[640 * 480];
		static uint8_t dots[640 * 480];
		video(0x4f02, 0x101, 0, 0);
		for (unsigned at = 0; at < 640 * 480; at++) {
			memory()[at] = dots[at] = (uint8_t) rnd();
		}
		for (unsigned n = 0; n < 256; n++) {
			pcBoardOut(pc, 0x3c8, (uint8_t) n);
			pcBoardOut(pc, 0x3c9, rnd() & 63), pcBoardOut(pc, 0x3c9, rnd() & 63), pcBoardOut(pc, 0x3c9, rnd() & 63);
		}
		video(0x4f05, 0, 0, 0xf107);
		pcRunFrame(pc), pcRunFrame(pc);
		memcpy(was, pc->picture, sizeof(was));
		pc->m.cpu.s[X86_ES] = 0x6000, pc->m.cpu.base[X86_ES] = 0x60000;
		way ? video(0x1c00, 0, 7, 0) : video(0x4f04, 0, 15, 0);
		CHECK(way ? AL == 0x1c : AX == 0x4f);
		CHECK(BX == 17);
		way ? video(0x1c01, 0x100, 7, 0) : video(0x4f04, 0x100, 15, 1);
		video(3, 0, 0, 0);
		pcRunFrame(pc);
		CHECK(!pcSvgaMode(pc));
		way ? video(0x1c02, 0x100, 7, 0) : video(0x4f04, 0x100, 15, 2);
		video(0x4f05, 0x100, 0, 0);
		CHECK(DX == 7 && crtcIs(0x31) & 1);
		pcRunFrame(pc), pcRunFrame(pc), pcRunFrame(pc);
		CHECK(pc->width == 640 && pc->height == 480);
		// (Mode 3 wrote its text and font over some of the memory, as on the card)
		memcpy(memory(), dots, sizeof(dots));
		memset(pc->touched + (pcVram(pc) >> PC_PAGE), 0xff, (sizeof(dots) >> PC_PAGE) + 1);
		pcRunFrame(pc), pcRunFrame(pc);
		CHECK(!memcmp(pc->picture, was, sizeof(was)));
	}
	// The sync's own flag, and its interrupt
	out(0x42e8, 0x000f);
	CHECK(!(in(0x42e8) & 1));
	pcRunFrame(pc), pcRunFrame(pc);
	CHECK(in(0x42e8) & 1);
	CHECK(!pcEgaLine(pc));
	crtc(0x32, 0x10);
	out(0x42e8, 0x0100);
	CHECK(pcEgaLine(pc));
	out(0x42e8, 0x0101);
	CHECK(!pcEgaLine(pc));
	video(3, 0, 0, 0);
	pcDestroy(pc);
	printf("s3test: %s\n", failed ? "failed" : "all right");
	return failed != 0;
}
