/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// The Hercules and the Tandy 1000: their pictures dot by dot from made-up memory, what programs know them by, the services in the
// Tandy's modes, its sound chip's pitch and loudness, and save states.

#include "../src/pc/service.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct Pc machine, *const pc = &machine;
static int failed;
#define CHECK(ok) do { if (!(ok)) { printf("%s:%d: %s\n", __FILE__, __LINE__, #ok); failed = 1; } } while (0)

static void out(uint16_t port, uint8_t data) { pcBoardOut(pc, port, data); }
static void video(uint16_t ax, uint16_t bx, uint16_t cx, uint16_t dx) {
	AX = ax, BX = bx, CX = cx, DX = dx;
	pcVideo(pc);
}
static void frames(unsigned n) {
	while (n--) {
		pcRunFrame(pc);
	}
}
static void power(uint8_t card, uint8_t processor) {
	pc->card = card;
	pc->processor = processor;
	pcPower(pc);
	frames(30);
}
static uint8_t made(uint32_t n) { return (uint8_t) (n * 2654435761u >> 21); }

static void states(void) {
	size_t const size = pcStateSize(pc);
	uint8_t* const a = malloc(size), * const b = malloc(size);
	pcSaveState(pc, a);
	frames(7);
	pcSaveState(pc, b);
	CHECK(pcLoadState(pc, a, size));
	frames(7);
	pcSaveState(pc, a);
	CHECK(!memcmp(a, b, size));
	free(a);
	free(b);
}

static void hercules(void) {
	power(PC_CARD_HERC, PC_8088);
	CHECK(bda8(pc, 0x49) == 7 && (bda16(pc, 0x10) & 0x30) == 0x30 && bda16(pc, 0x63) == 0x3b4);
	CHECK(pc->width == 720 && pc->height == 350);
	// Text: each attribute's letter, at rest
	for (unsigned n = 0; n < 80 * 25; n++) {
		pcWrite8(pc, PC_HERC + n * 2, (uint8_t) n);
		pcWrite8(pc, PC_HERC + n * 2 + 1, n % 3 == 0 ? 0x07 : n % 3 == 1 ? 0x0f : 0x70);
	}
	video(0x0100, 0, 0x2000, 0);
	frames(6);
	unsigned wrong = 0;
	for (unsigned y = 0; y < 350; y++) {
		for (unsigned x = 0; x < 720; x++) {
			unsigned const n = y / 14 * 80 + x / 9;
			uint8_t const letter = (uint8_t) n, bits = pcFontTall[letter][y % 14];
			bool const dot = x % 9 < 8 ? bits >> (7 - x % 9) & 1 : letter >= 0xc0 && letter < 0xe0 && bits & 1;
			uint32_t const color = n % 3 == 2 ? (dot ? 0 : 0x00b428) : !dot ? 0 : n % 3 ? 0x32ff64 : 0x00b428;
			wrong += pc->picture[y * 720 + x] != color;
		}
	}
	CHECK(!wrong);
	// Its upper half isn't there until it's let, nor graphics
	pcWrite8(pc, 0xb8000, 0x12);
	CHECK(pcRead8(pc, 0xb8000) == 0xff);
	out(0x3b8, 0x8a);
	CHECK(pc->m.herc.mode == 0x08);
	out(0x3bf, 3);
	static uint8_t const timing[12] = { 0x35, 0x2d, 0x2e, 0x07, 0x5b, 0x02, 0x57, 0x57, 0x02, 0x03, 0, 0 };
	for (uint8_t n = 0; n < 12; n++) {
		out(0x3b4, n);
		out(0x3b5, timing[n]);
	}
	for (uint32_t n = 0; n < 0x10000; n++) {
		pcWrite8(pc, PC_HERC + n, made(n));
	}
	for (unsigned page = 0; page < 2; page++) {
		out(0x3b8, (uint8_t) (0x0a | page << 7));
		frames(6);
		wrong = 0;
		for (unsigned y = 0; y < 348; y++) {
			for (unsigned x = 0; x < 720; x++) {
				uint8_t const data = made(page * 0x8000 + y % 4 * 0x2000 + y / 4 * 90 + x / 8);
				wrong += pc->picture[(y + 1) * 720 + x] != (data >> (7 - x % 8) & 1 ? 0x00b428u : 0u);
			}
		}
		CHECK(!wrong);
	}
	// 50.85 pictures a second in graphics, by the bit of the status that says which card it is
	unsigned syncs = 0;
	uint8_t was = 0x80;
	uint64_t const from = pc->m.clock;
	for (unsigned n = 0; n < 140000; n++) {
		pcHercRun(pc, from + n * 100);
		uint8_t const now = pcHercIn(pc, 0x3ba) & 0x80;
		syncs += was && !now;
		was = now;
	}
	pc->m.herc.run = pc->m.clock;
	CHECK(syncs == 49 || syncs == 50);
	states();
	// The picture that was there comes back with a state, also in a frame that finishes none
	size_t const size = pcStateSize(pc), shown = 720 * 350 * sizeof(*pc->picture);
	uint8_t* const state = malloc(size), * const before = malloc(shown);
	wrong = 0;
	for (unsigned n = 0; n < 12; n++) {
		pcWrite8(pc, PC_HERC + n * 90, (uint8_t) ~pcRead8(pc, PC_HERC + n * 90));
		frames(1);
		pcSaveState(pc, state);
		memcpy(before, pc->picture, shown);
		frames(9);
		memset(pc->picture, 0x55, shown);
		wrong += !pcLoadState(pc, state, size) || memcmp(pc->picture, before, shown);
	}
	CHECK(!wrong);
	free(state);
	free(before);
}

static uint32_t tandyColor(unsigned mode, unsigned x, unsigned y, const uint8_t* palette) {
	unsigned value;
	if (mode == 8) {
		uint8_t const data = made((y & 1) * 0x2000 + y / 2 * 80 + x / 8);
		value = x / 4 & 1 ? data & 15 : data >> 4;
	} else if (mode == 9) {
		uint8_t const data = made((y & 3) * 0x2000 + y / 4 * 160 + x / 4);
		value = x / 2 & 1 ? data & 15 : data >> 4;
	} else {
		uint32_t const at = (y & 3) * 0x2000 + y / 4 * 160 + x / 8 * 2;
		value = (made(at) >> (7 - x % 8) & 1) | (made(at + 1) >> (7 - x % 8) & 1) << 1;
	}
	return pcColors[palette[value]];
}

static void tandy(void) {
	power(PC_CARD_TANDY, PC_8088);
	CHECK(pcRead8(pc, 0xfc000) == 0x21 && pcRead8(pc, 0xffffe) == 0xff && bda16(pc, 0x13) == 624);
	for (unsigned mode = 8; mode <= 10; mode++) {
		video((uint16_t) mode, 0, 0, 0);
		CHECK(bda8(pc, 0x49) == mode);
		uint8_t palette[16];
		for (uint8_t n = 0; n < 16; n++) {
			palette[n] = (uint8_t) (n * 7 + mode) & 15;
			video(0x1000, (uint16_t) (palette[n] << 8 | n), 0, 0);
		}
		uint32_t const size = mode == 8 ? 0x4000 : 0x8000;
		for (uint32_t n = 0; n < size; n++) {
			pcWrite8(pc, PC_CGA + n, made(n));
		}
		CHECK(pc->ram[mode == 8 ? 0x9c123 : 0x98123] == made(0x123));
		frames(4);
		unsigned wrong = 0;
		for (unsigned n = 0; n < 640 * 200; n++) {
			wrong += pc->picture[n] != tandyColor(mode, n % 640, n / 640, palette);
		}
		CHECK(!wrong);
		// The services' dots and letters
		unsigned const across = mode == 8 ? 160 : mode == 9 ? 320 : 640, colors = mode == 10 ? 4 : 16;
		for (unsigned n = 0; n < 400; n++) {
			unsigned const x = n * 37 % across, y = n * 53 % 200;
			video((uint16_t) (0x0c00 | n % colors), 0, (uint16_t) x, (uint16_t) y);
			video(0x0d00, 0, (uint16_t) x, (uint16_t) y);
			CHECK(AL == n % colors);
		}
		video(0x0200, 0, 0, 0x0503);
		video(0x0941, 3, 1, 0);
		video(0x0800, 0, 0, 0);
		CHECK(AL == 'A');
		video(0x0601, 0, 0, 0x1813);
		video(0x0200, 0, 0, 0x0403);
		video(0x0800, 0, 0, 0);
		CHECK(AL == 'A');
	}
	// Another page written than is shown
	video(0x0009, 0, 0, 0);
	video(0x0581, 0x0004, 0, 0);
	pcWrite8(pc, PC_CGA + 0x4005, 0x5a);
	CHECK(pc->ram[0x94005] == 0x5a);
	video(0x0580, 0, 0, 0);
	CHECK(BH == 6 && BL == 4);
	// The CGA's own way to its modes is the same picture, with nothing of the Tandy's touched
	static uint32_t cga[640 * 200];
	for (unsigned card = 0; card < 2; card++) {
		power(card ? PC_CARD_TANDY : PC_CARD_CGA, PC_8088);
		unsigned wrong = 0;
		for (unsigned mode = 0; mode < 7; mode++) {
			static uint32_t kept[7][640 * 200];
			video((uint16_t) mode, 0, 0, 0);
			for (uint32_t n = 0; n < 0x4000; n++) {
				pcWrite8(pc, PC_CGA + n, made(n) & (mode < 4 && n & 1 ? 0x7f : 0xff));
			}
			video(0x0100, 0, 0x2000, 0);
			frames(4);
			memcpy(cga, pc->picture, sizeof(cga));
			if (!card) {
				memcpy(kept[mode], cga, sizeof(cga));
			}
			wrong += memcmp(kept[mode], cga, sizeof(cga)) != 0;
		}
		CHECK(!wrong);
	}
}

// How often the sound crosses the middle upwards, and how loud it is
static void hear(unsigned count, double* pitch, int* loud) {
	static int16_t heard[PC_SOUND_RATE * 2];
	unsigned samples = 0;
	for (unsigned n = 0; n < count; n++) {
		pcRunFrame(pc);
		for (unsigned s = 0; s < pc->soundCount && samples < PC_SOUND_RATE * 2; s++) {
			heard[samples++] = pc->sound[s * 2];
		}
	}
	int low = 0, high = 0;
	for (unsigned n = 0; n < samples; n++) {
		low = heard[n] < low ? heard[n] : low;
		high = heard[n] > high ? heard[n] : high;
	}
	unsigned ups = 0;
	bool up = false;
	for (unsigned n = 0; n < samples; n++) {
		ups += !up && heard[n] > high / 2;
		up = heard[n] > high / 2 || (up && heard[n] > low / 2);
	}
	*pitch = ups * (double) PC_SOUND_RATE / samples;
	*loud = high - low;
}

static void sound(uint8_t processor) {
	power(PC_CARD_TANDY, processor);
	pc->soundCard = PC_SOUND_NONE;
	double pitch;
	int loud, less;
	frames(30);
	hear(20, &pitch, &loud);
	CHECK(loud < 20);
	// 254 steps of 32 of its clocks: 440.4 Hz
	out(0xc0, 0x8e);
	out(0xc0, 0x0f);
	out(0xc0, 0x90);
	frames(60);
	hear(60, &pitch, &loud);
	CHECK(fabs(pitch - 440.4) < 3);
	out(0xc0, 0x93);                 // 6 dB less
	frames(30);
	hear(60, &pitch, &less);
	CHECK(abs(less * 2 - loud) < loud / 20);
	out(0xc0, 0x9f);
	out(0xc0, 0xe4);                 // noise
	out(0xc0, 0xf0);
	frames(30);
	hear(60, &pitch, &loud);
	CHECK(loud > 1500 && pitch > 1000);
	states();
}

int main(void) {
	if (!pcCreate(pc, 1 << 20)) {
		return 1;
	}
	pc->soundCard = PC_SOUND_NONE;
	hercules();
	tandy();
	sound(PC_8088);
	sound(PC_80286);
	pcDestroy(pc);
	printf(failed ? "FAILED\n" : "all right\n");
	return failed;
}
