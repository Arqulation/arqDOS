/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// The sound cards: what a program finds of each, the transfers' lengths, times and channels, what is heard of them and of the
// FM chip, the mixers, and save states.

#include "pc/pc.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct Pc machine, *const pc = &machine;
static int failed;
#define CHECK(ok) do { if (!(ok)) { printf("%s:%d: %s\n", __FILE__, __LINE__, #ok); failed = 1; } } while (0)
enum { RATE = 48000, BUFFER = 0x20000, ROOM = RATE * 2 };

static int16_t heard[ROOM * 2];
static unsigned count, interrupts;

static void out(uint16_t port, uint8_t data) { pcSoundOut(pc, port, data, pc->m.clock); }
static uint8_t in(uint16_t port) {
	uint8_t data = 0;
	CHECK(pcSoundIn(pc, port, pc->m.clock, &data));
	return data;
}
static void dsp(uint8_t data) { out(0x22c, data); }
static void run(unsigned frames, bool acknowledge) {
	for (count = interrupts = 0; frames--;) {
		pcRunFrame(pc);
		for (unsigned n = 0; n < pc->soundCount && count < ROOM; n++, count++) {
			heard[count * 2] = pc->sound[n * 2];
			heard[count * 2 + 1] = pc->sound[n * 2 + 1];
		}
		interrupts += pc->m.sound.interrupts != 0;
		if (acknowledge && pc->m.sound.card >= PC_SOUND_SB2) {
			in(0x22e), in(0x22f);
		}
	}
}
static bool reset(void) {
	out(0x226, 1), out(0x226, 0);
	bool const early = in(0x22e) & 0x80;
	run(1, true);
	return !early && in(0x22e) & 0x80 && in(0x22a) == 0xaa && !(in(0x22e) & 0x80) && !(in(0x22c) & 0x80);
}
static void start(uint8_t processor, uint8_t card) {
	pc->processor = processor;
	pc->soundCard = card;
	pc->soundIrq = 7;
	pcPower(pc);
	run(20, false);
	pcBoardOut(pc, 0x21, 0xfc);      // (nobody is there to answer the card's interrupts)
}
static void store(uint32_t at, uint8_t data) { pcWrite8(pc, at, data); }
// A channel set up for a buffer, repeating
static void dma(unsigned channel, uint32_t at, unsigned length) {
	static uint8_t const pages[8] = { 0x87, 0x83, 0x81, 0x82, 0, 0x8b, 0x89, 0x8a };
	unsigned const base = channel > 3 ? 0xc0 : 0, by = channel > 3 ? 2 : 1, place = channel > 3 ? at >> 1 : at;
	length = (channel > 3 ? length / 2 : length) - 1;
	pcBoardOut(pc, (uint16_t) (base + 12 * by), 0);
	pcBoardOut(pc, (uint16_t) (base + 11 * by), (uint8_t) (0x58 | (channel & 3)));
	pcBoardOut(pc, (uint16_t) (base + (channel & 3) * 2 * by), (uint8_t) place);
	pcBoardOut(pc, (uint16_t) (base + (channel & 3) * 2 * by), (uint8_t) (place >> 8));
	pcBoardOut(pc, (uint16_t) (base + ((channel & 3) * 2 + 1) * by), (uint8_t) length);
	pcBoardOut(pc, (uint16_t) (base + ((channel & 3) * 2 + 1) * by), (uint8_t) (length >> 8));
	pcBoardOut(pc, pages[channel], (uint8_t) (at >> 16));
	pcBoardOut(pc, (uint16_t) (base + 10 * by), (uint8_t) (channel & 3));
}
// How loud a side is at a frequency, 32768 for a whole sine
static double loud(unsigned side, double frequency) {
	double re = 0, im = 0;
	unsigned const from = count / 4, all = count - from;
	for (unsigned n = 0; n < all; n++) {
		double const window = 1 - cos(2 * M_PI * n / all), at = 2 * M_PI * frequency * n / RATE;
		re += window * heard[(from + n) * 2 + side] * cos(at);
		im += window * heard[(from + n) * 2 + side] * sin(at);
	}
	return 2 * sqrt(re * re + im * im) / all;
}
static bool near(double value, double want, double part) { return fabs(value - want) <= want * part; }

static void found(void) {
	static const struct { uint8_t card, major, minor; const char* says; } cards[] = {
		{ PC_SOUND_SB2, 2, 1, "BLASTER=A220 I7 D1 T3" }, { PC_SOUND_SBPRO, 3, 2, "BLASTER=A220 I7 D1 T4" }, { PC_SOUND_SB16, 4, 5, "BLASTER=A220 I7 D1 H1 T6" },
	};
	uint8_t data;
	char says[40];
	// (Its answer to a reset takes a while, and is there before the 100 us that a program is to wait for it)
	start(PC_80486, PC_SOUND_SB16);
	out(0x226, 1), out(0x226, 0);
	CHECK(pcSoundIn(pc, 0x22e, pc->m.clock + 430, &data) && !(data & 0x80));
	CHECK(pcSoundIn(pc, 0x22e, pc->m.clock + 1150, &data) && data & 0x80);
	start(PC_8088, PC_SOUND_NONE);
	CHECK(!pcSoundIn(pc, 0x22a, pc->m.clock, &data) && !pcSoundIn(pc, 0x388, pc->m.clock, &data));
	for (unsigned n = 0; n < 3; n++) {
		start(PC_8088, cards[n].card);
		pcSoundVariable(pc, says, sizeof(says));
		CHECK(!strcmp(says, cards[n].says));
		CHECK(reset());
		dsp(0xe1);
		CHECK(in(0x22c) & 0x80);
		CHECK(in(0x22a) == cards[n].major && in(0x22a) == cards[n].minor);
		dsp(0xe0), dsp(0x35);
		CHECK(in(0x22a) == 0xca);
		dsp(0xe4), dsp(0x77), dsp(0xe8);
		CHECK(in(0x22a) == 0x77);
		// (Creative's drivers: two bytes, and what the card makes of them goes over them by DMA)
		for (unsigned again = 0; again < 2; again++) {
			store(0x30091, 0x06), store(0x30092, 0x6b);
			pcBoardOut(pc, 0x0a, 5), pcBoardOut(pc, 0x0c, 0), pcBoardOut(pc, 0x0b, 0x45);
			pcBoardOut(pc, 2, 0x91), pcBoardOut(pc, 2, 0), pcBoardOut(pc, 3, 1), pcBoardOut(pc, 3, 0);
			pcBoardOut(pc, 0x83, 3), pcBoardOut(pc, 0x0a, 1);
			dsp(0xe2), dsp(0x06), dsp(0xe2), dsp(0x6b);
			CHECK(pcRead8(pc, 0x30091) == 0x3a && pcRead8(pc, 0x30092) == 0x08);
			CHECK(reset());
		}
		dsp(0xd8);
		CHECK(in(0x22a) == 0);
		dsp(0xd1), dsp(0xd8);
		CHECK(in(0x22a) == 0xff);
		dsp(0xf2);
		CHECK(pc->m.sound.interrupts == 1);
		in(0x22e);
		CHECK(!pc->m.sound.interrupts);
	}
	start(PC_80386, PC_SOUND_SB16);
	pcSoundVariable(pc, says, sizeof(says));
	CHECK(!strcmp(says, "BLASTER=A220 I7 D1 H5 T6"));
	// The FM chip's timers, as programs look for an AdLib: 80 us
	for (uint8_t card = PC_SOUND_ADLIB; card < PC_SOUNDS; card++) {
		start(PC_8088, card);
		out(0x388, 4), out(0x389, 0x60), out(0x388, 4), out(0x389, 0x80);
		CHECK((in(0x388) & 0xe0) == 0);
		out(0x388, 2), out(0x389, 0xff), out(0x388, 4), out(0x389, 0x21);
		CHECK((in(0x388) & 0xe0) == 0);
		run(1, false);
		CHECK((in(0x388) & 0xe0) == 0xc0);
		CHECK((in(0x388) & 6) == (card < PC_SOUND_SBPRO ? 6 : 0));
	}
}

static void voices(void) {
	// 8 bits, one channel, 10,000 Hz: 40 samples a period are 250 Hz, and a block of 2000 has 5 interrupts a second
	for (uint8_t card = PC_SOUND_SB2; card < PC_SOUNDS; card++) {
		start(PC_8088, card);
		reset();
		for (unsigned n = 0; n < 4000; n++) {
			store(BUFFER + n, (uint8_t) lrint(128 + 100 * sin(2 * M_PI * n / 40)));
		}
		dma(1, BUFFER, 4000);
		dsp(0xd1), dsp(0x40), dsp(256 - 100), dsp(0x48), dsp(0xcf), dsp(0x07), dsp(0x1c);
		run(100, true);
		double const whole = 100 * 256 * 5 / 8. * (card == PC_SOUND_SBPRO ? 1 : 1);
		CHECK(near(loud(0, 250), whole, 0.03) && near(loud(1, 250), whole, 0.03));
		CHECK(loud(0, 310) < whole / 200);
		CHECK(interrupts == 8);
		dsp(0xd0);
		run(20, true);
		CHECK(interrupts == 0);
		dsp(0xd4), dsp(0xda);
		run(40, true);
		CHECK(interrupts == 1 && !pc->m.sound.kind);
		// Masked, the channel gives nothing, and nothing ends
		dsp(0x14), dsp(99), dsp(0);
		pcBoardOut(pc, 10, 5);
		run(10, true);
		CHECK(interrupts == 0 && pc->m.sound.left == 100);
		pcBoardOut(pc, 10, 1);
		run(3, true);
		CHECK(interrupts == 1 && !pc->m.sound.due);
		dsp(0x80), dsp(0xe7), dsp(3);    // 1000 samples of silence: 0.1 s
		run(5, true);
		CHECK(interrupts == 0);
		run(3, true);
		CHECK(interrupts == 1);
	}
	// 16 bits, two channels, 22,050 Hz, through the second controller and through the first
	for (unsigned way = 0; way < 2; way++) {
		start(way ? PC_8088 : PC_80386, PC_SOUND_SB16);
		reset();
		for (unsigned n = 0; n < 4410; n++) {
			int const left = (int) lrint(20000 * sin(2 * M_PI * n / 49)), right = (int) lrint(10000 * sin(2 * M_PI * n / 21));
			store(BUFFER + n * 4, (uint8_t) left), store(BUFFER + n * 4 + 1, (uint8_t) (left >> 8));
			store(BUFFER + n * 4 + 2, (uint8_t) right), store(BUFFER + n * 4 + 3, (uint8_t) (right >> 8));
		}
		dma(way ? 1 : 5, BUFFER, 4410 * 4);
		dsp(0x41), dsp(22050 >> 8), dsp(22050 & 255), dsp(0xb6), dsp(0x30), dsp(4409 & 255), dsp(4409 >> 8);
		run(100, true);
		CHECK(near(loud(0, 450), 12500, 0.03) && near(loud(1, 1050), 6250, 0.03));
		CHECK(loud(0, 1050) < 60 && loud(1, 450) < 60);
		CHECK(interrupts == 16);
		out(0x224, 0x82);
		dsp(0xf3);
		CHECK(in(0x225) == 2);
		in(0x22e);
		CHECK(in(0x225) == 2);
		in(0x22f);
		CHECK(in(0x225) == 0);
	}
	// The same without a sign, its time by a constant: 100 us for the two channels together make 5,000 Hz
	start(PC_80386, PC_SOUND_SB16);
	reset();
	for (unsigned n = 0; n < 4000; n++) {
		unsigned const left = (unsigned) lrint(32768 + 20000 * sin(2 * M_PI * n / 20)), right = (unsigned) lrint(32768 + 10000 * sin(2 * M_PI * n / 50));
		store(BUFFER + n * 4, (uint8_t) left), store(BUFFER + n * 4 + 1, (uint8_t) (left >> 8));
		store(BUFFER + n * 4 + 2, (uint8_t) right), store(BUFFER + n * 4 + 3, (uint8_t) (right >> 8));
	}
	dma(5, BUFFER, 16000);
	dsp(0x40), dsp(156), dsp(0xb6), dsp(0x20), dsp(3999 & 255), dsp(3999 >> 8);
	run(100, true);
	CHECK(near(loud(0, 250), 12500, 0.03) && near(loud(1, 100), 6250, 0.03));
	// The Pro's two channels, a byte each in turn: 22,050 Hz are a time constant for 44,100
	start(PC_8088, PC_SOUND_SBPRO);
	reset();
	for (unsigned n = 0; n < 4000; n++) {
		store(BUFFER + n, (uint8_t) lrint(128 + (n & 1 ? 50 * sin(2 * M_PI * (n / 2) / 20) : 100 * sin(2 * M_PI * (n / 2) / 50))));
	}
	dma(1, BUFFER, 4000);
	out(0x224, 0x0e), out(0x225, 2);
	dsp(0xd1), dsp(0x40), dsp(233), dsp(0x48), dsp(0x9f), dsp(0x0f), dsp(0x90);
	CHECK(in(0x22c) & 0x80);
	run(100, true);
	double const rate = 1e6 / 23 / 2;
	CHECK(near(loud(0, rate / 50), 16000, 0.03) && near(loud(1, rate / 20), 8000, 0.03));
	CHECK(loud(1, rate / 50) < 100 && loud(0, rate / 20) < 100);
	CHECK(reset());                  // (the only way out)
	// ADPCM: the first byte as it is, then up by 1 and a half times the step, which doubles, and down again
	start(PC_8088, PC_SOUND_SB2);
	reset();
	static uint8_t const codes[3] = { 100, 0x57, 0xd0 };
	for (unsigned n = 0; n < 3; n++) {
		store(BUFFER + n, codes[n]);
	}
	dma(1, BUFFER, 3);
	dsp(0xd1), dsp(0x40), dsp(0), dsp(0x75), dsp(2), dsp(0);
	run(2, true);
	// 100, +5 (step 2), +7*2+1 (step 4), -(5*4+2) (step 8), +4 (step 4)
	CHECK(pc->m.sound.value == 100 + 5 + 15 - 22 + 4 && pc->m.sound.step == 4 && !pc->m.sound.kind);
}

static void fm(uint8_t reg, uint8_t data) { out(0x388, reg), out(0x389, data); }
static void music(void) {
	for (uint8_t card = PC_SOUND_ADLIB; card < PC_SOUNDS; card++) {
		start(PC_80286, card);
		// The carrier alone at 440 Hz: the F-number is 440 * 2^20 / 49716 / 2^block
		unsigned const number = 580, block = 4;
		fm(0x20, 0x21), fm(0x23, 0x21), fm(0x40, 0x3f), fm(0x43, 0), fm(0x60, 0xf0), fm(0x63, 0xf0), fm(0x80, 0), fm(0x83, 0);
		fm(0xa0, number & 255), fm(0xb0, (uint8_t) (0x20 | block << 2 | number >> 8));
		run(60, false);
		double const frequency = number * 14318181.8 / 288 * (1 << block) / (1 << 20);
		CHECK(near(loud(0, frequency), 8191 * 5 / 8., 0.03) && near(loud(1, frequency), 8191 * 5 / 8., 0.03));
		fm(0xb0, (uint8_t) (block << 2 | number >> 8)), fm(0x83, 0x0f), fm(0xb0, (uint8_t) (0x20 | block << 2 | number >> 8)), fm(0xb0, 0);
		run(30, false);
		run(30, false);
		CHECK(loud(0, frequency) < 20);
	}
}

static void mixers(void) {
	start(PC_8088, PC_SOUND_SB16);
	out(0x224, 0x22), out(0x225, 0x84);
	out(0x224, 0x30);
	CHECK(in(0x225) >> 4 == 8);
	out(0x224, 0x31);
	CHECK(in(0x225) >> 4 == 4);
	out(0x225, 0xf8), out(0x224, 0x22);
	CHECK(in(0x225) == 0x8f);
	out(0x224, 0), out(0x225, 0), out(0x224, 0x30);
	CHECK(in(0x225) >> 3 == 31);
	out(0x224, 0x80);
	CHECK(in(0x225) == 4);
	// 12 dB less of the left
	reset();
	for (unsigned n = 0; n < 4000; n++) {
		store(BUFFER + n, (uint8_t) lrint(128 + 100 * sin(2 * M_PI * n / 40)));
	}
	dma(1, BUFFER, 4000);
	out(0x224, 0x32), out(0x225, 25 << 3);
	dsp(0x40), dsp(156), dsp(0xc6), dsp(0), dsp(0x9f), dsp(0x0f);
	run(60, true);
	CHECK(near(loud(0, 250), 16000 * 0.2512, 0.03) && near(loud(1, 250), 16000, 0.03));
}

static void states(void) {
	uint8_t* const state = malloc(pcStateSize(pc));
	static int16_t first[ROOM * 2];
	uint32_t seed = 1;
	for (uint8_t card = PC_SOUND_ADLIB; card < PC_SOUNDS && state; card++) {
		start(PC_80386, card);
		if (card >= PC_SOUND_SB2) {
			reset();
			dma(1, 0x1000, 3000);
			dsp(0xd1), dsp(0x40), dsp(166), dsp(0x48), dsp(0x33), dsp(3), dsp(card == PC_SOUND_SBPRO ? 0x7d : 0x1c);
		}
		for (unsigned n = 0x20; n < 0xf6; n++) {
			fm((uint8_t) n, (uint8_t) (n * 37));
		}
		run(7, true);
		// (A timer that ends after the state is made, and still does when it's loaded)
		fm(4, 0x80), fm(3, 0), fm(4, 0x42);
		run(3, true);
		CHECK(!(in(0x388) & 0xe0));
		pcSaveState(pc, state);
		run(20, true);
		unsigned const all = count;
		memcpy(first, heard, all * 4);
		memset(&pc->m.sound, 0x55, sizeof(pc->m.sound));
		CHECK(pcLoadState(pc, state, pcStateSize(pc)));
		run(20, true);
		CHECK(count == all && !memcmp(first, heard, all * 4));
		CHECK((in(0x388) & 0xe0) == 0xa0);
		CHECK(pcLoadState(pc, state, pcStateSize(pc)));
		run(1, true);
		CHECK(!(in(0x388) & 0xe0));
		// Made-up ones do no harm
		for (unsigned round = 0; round < 60; round++) {
			CHECK(pcLoadState(pc, state, pcStateSize(pc)));
			uint8_t* const p = (uint8_t*) &pc->m.sound;
			for (unsigned n = 0; n < sizeof(pc->m.sound); n++) {
				seed = seed * 1103515245 + 12345;
				p[n] = (uint8_t) (seed >> 16);
			}
			pcSoundLoaded(pc);
			run(2, true);
			CHECK(pc->soundCount > 700);
		}
	}
	free(state);
}

// A tone of a quarter of 10,000 Hz, and the one the steps between its samples leave at three quarters: what the filter lets of each
static void filters(void) {
	double plain[2] = { 0 };
	for (unsigned which = 0; which < 3; which++) {
		start(PC_8088, which == 2 ? PC_SOUND_SB16 : PC_SOUND_SBPRO);
		reset();
		for (unsigned n = 0; n < 4000; n++) {
			store(BUFFER + n, (uint8_t) lrint(128 + 100 * sin(2 * M_PI * n / 4 + 0.5)));
		}
		dma(1, BUFFER, 4000);
		if (!which) {
			out(0x224, 0x0e), out(0x225, 0x20);
		}
		dsp(0xd1), dsp(0x40), dsp(256 - 100), dsp(0x48), dsp(0xcf), dsp(0x07), dsp(0x1c);
		run(60, true);
		for (unsigned tone = 0; tone < 2; tone++) {
			double const f = tone ? 7500 : 2500, edge = which == 2 ? 4500 : 3200, now = loud(0, f);
			if (!which) {
				plain[tone] = now;
			} else {
				CHECK(near(now, plain[tone] / sqrt(1 + pow(f / edge, 4)), 0.08));
			}
		}
	}
}

int main(void) {
	if (!pcCreate(pc, 4 << 20)) {
		return 1;
	}
	found();
	voices();
	music();
	mixers();
	filters();
	states();
	pcDestroy(pc);
	puts(failed ? "FAILED" : "OK");
	return failed;
}
