/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// The Gravis Ultrasound: how programs find it, its memory and DMA, the voices' pitch, loudness, places and ends, the ramps, the timers,
// the interrupts and their lines, MIDI sent back, and save states.

#include "pc/pc.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct Pc machine, *const pc = &machine;
static int failed;
#define CHECK(ok) do { if (!(ok)) { printf("%s:%d: %s\n", __FILE__, __LINE__, #ok); failed = 1; } } while (0)
enum { RATE = 48000, ROOM = RATE * 2, BUFFER = 0x20000 };
#define GUS (&pc->m.gus)

static int16_t heard[ROOM * 2];
static unsigned count;

static void out(uint16_t port, uint8_t data) { pcGusOut(pc, port, data, pc->m.clock); }
static uint8_t in(uint16_t port) {
	uint8_t data = 0;
	CHECK(pcGusIn(pc, port, pc->m.clock, &data));
	return data;
}
static void set8(uint8_t at, uint8_t data) { out(0x343, at), out(0x345, data); }
static void set16(uint8_t at, uint16_t data) { out(0x343, at), out(0x344, (uint8_t) data), out(0x345, (uint8_t) (data >> 8)); }
static uint8_t get8(uint8_t at) { out(0x343, at); return in(0x345); }
static uint16_t get16(uint8_t at) { out(0x343, at); uint8_t const low = in(0x344); return (uint16_t) (low | in(0x345) << 8); }
static void place(uint8_t high, uint32_t at) { set16(high, (uint16_t) (at >> 7)), set16(high + 1, (uint16_t) (at << 9)); }
static uint32_t where(void) { return (uint32_t) (get16(0x8a) & 0x1fff) << 7 | get16(0x8b) >> 9; }
static void poke(uint32_t at, uint8_t data) { set16(0x43, (uint16_t) at), set8(0x44, (uint8_t) (at >> 16)), out(0x347, data); }
static uint8_t peek(uint32_t at) { set16(0x43, (uint16_t) at), set8(0x44, (uint8_t) (at >> 16)); return in(0x347); }

static void run(unsigned frames) {
	for (count = 0; frames--;) {
		pcRunFrame(pc);
		for (unsigned n = 0; n < pc->soundCount && count < ROOM; n++, count++) {
			heard[count * 2] = pc->sound[n * 2];
			heard[count * 2 + 1] = pc->sound[n * 2 + 1];
		}
	}
}
static void start(uint8_t card) {
	pc->processor = PC_80386;
	pc->soundCard = card;
	pc->soundIrq = 7;
	pc->gus = true;
	pcPower(pc);
	run(20);
	pcBoardOut(pc, 0x21, 0xff);      // (nobody is there to answer)
	set8(0x4c, 0), set8(0x4c, 7);
}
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
// A voice from one place to another
static void voice(uint8_t n, uint32_t from, uint32_t to, uint16_t frequency, uint16_t volume, uint8_t control) {
	out(0x342, n);
	set8(0, 3), set8(0x0d, 3);
	place(0x02, from), place(0x04, to), place(0x0a, control & 0x40 ? to : from);
	set16(1, frequency), set16(9, volume), set8(0x0c, 7), set8(0, control);
}

static void found(void) {
	char says[64];
	uint8_t data;
	start(PC_SOUND_SB16);
	pcGusVariable(pc, says, sizeof(says));
	CHECK(!strcmp(says, "ULTRASND=240,3,3,5,5"));
	poke(0, 0xaa), poke(0x100, 0x55), poke(0xfffff, 0x12);
	CHECK(peek(0) == 0xaa && peek(0x100) == 0x55 && peek(0xfffff) == 0x12);
	CHECK(!pcGusIn(pc, 0x220, pc->m.clock, &data) && !pcGusIn(pc, 0x388, pc->m.clock, &data));
	// (Its environment is behind the other card's)
	char const* const environment = (const char*) pc->ram + 0x900;
	unsigned seen = 0;
	for (const char* at = environment; *at && at < environment + 500; at += strlen(at) + 1) {
		seen |= !strncmp(at, "BLASTER=", 8) ? 1 : !strcmp(at, says) ? 2 : !strcmp(at, "ULTRADIR=C:\\ULTRASND") ? 4 : 0;
	}
	CHECK(seen == 7);
	set8(0x0e, 0xc0 | 5);
	CHECK(get8(0x8e) == (0xc0 | 13));
	set8(0x0e, 0xc0 | 31);
	CHECK(get8(0x8e) == 0xdf && get8(0x8f) == 0xe0 && get8(0x4c) == 7);
	pc->gus = false;
	pcPower(pc);
	CHECK(!pcGusIn(pc, 0x346, pc->m.clock, &data) && !pcGusLines(pc));
	pcGusVariable(pc, says, sizeof(says));
	CHECK(!says[0]);
}

// Sines of 64 samples, of 8 and 16 bits
static void waves(void) {
	for (unsigned n = 0; n < 65; n++) {
		int const v = (int) lrint(32000 * sin(2 * M_PI * n / 64));
		poke(0x1000 + n, (uint8_t) (v / 256));
		poke(0x40000 + 0x2000 + n * 2, (uint8_t) v), poke(0x40000 + 0x2000 + n * 2 + 1, (uint8_t) (v >> 8));
	}
}

static void tones(void) {
	start(PC_SOUND_NONE);
	waves();
	double const whole = 32000 * 65408. / 65536, middle = whole * M_SQRT1_2;
	// 44,100 steps a second with 14 voices, half a sample each: 344.5 Hz
	voice(0, 0x1000, 0x1040, 1 << 9, 0xfff0, 0x08);
	run(40);
	CHECK(near(loud(0, 44100 / 128.), middle, 0.02) && near(loud(1, 44100 / 128.), middle, 0.02));
	set8(0x0c, 0);
	run(40);
	CHECK(near(loud(0, 44100 / 128.), whole, 0.02) && loud(1, 44100 / 128.) < 5);
	set8(0x0c, 15);
	run(40);
	CHECK(loud(0, 44100 / 128.) < 5 && near(loud(1, 44100 / 128.), whole, 0.02));
	// 16 bits, half as loud (the upper four bits are its power), with 28 voices
	set8(0x0e, 0xc0 | 27);
	voice(0, 0x41000, 0x41040, 1 << 10, 0xeff0, 0x0c);
	run(40);
	CHECK(near(loud(0, 22050 / 64.), middle / 2, 0.02));
	// There and back: a wave's half that is its own mirror gives another's pitch, with none of the first's
	voice(0, 0x1000, 0x1020, 1 << 10, 0xeff0, 0x18);
	run(40);
	CHECK(near(loud(0, 22050 / 32.), loud(1, 22050 / 32.), 0.01) && loud(0, 22050 / 32.) > 2000 && loud(0, 22050 / 64.) < 50);
	// Two at once are both heard
	voice(0, 0x1000, 0x1040, 1 << 10, 0xeff0, 0x08), voice(1, 0x1000, 0x1040, 1 << 11, 0xeff0, 0x08);
	run(40);
	CHECK(near(loud(0, 22050 / 64.), middle / 2, 0.02) && near(loud(0, 22050 / 32.), middle / 2, 0.02));
	out(0x240, 0x0b);                // the output is off
	run(40);
	CHECK(loud(0, 22050 / 64.) < 1);
}

static void ends(void) {
	start(PC_SOUND_NONE);
	voice(3, 0x1000, 0x1800, 1 << 10, 0, 0x20);
	CHECK(pcGusLines(pc) == 0);
	run(1);
	CHECK(where() > 0x1200 && where() < 0x1400);
	run(3);
	CHECK(where() == 0x1800 && get8(0x80) == 0xa1 && in(0x246) == 0x20 && pcGusLines(pc) == 1 << 5);
	CHECK(get8(0x8f) == (0x60 | 3) && in(0x246) == 0 && !pcGusLines(pc) && get8(0x8f) == 0xe0 && get8(0x80) == 0x21);
	// Two at once are reported one after the other, and without the master's leave the PC hears nothing
	voice(3, 0x1000, 0x1010, 1 << 10, 0, 0x20), voice(9, 0x1000, 0x1010, 1 << 10, 0, 0x20);
	set8(0x4c, 3);
	run(1);
	CHECK(!pcGusLines(pc));
	set8(0x4c, 7);
	CHECK(pcGusLines(pc) == 1 << 5);
	uint8_t const one = get8(0x8f), two = get8(0x8f);
	CHECK((one & 31) + (two & 31) == 12 && one != two && get8(0x8f) == 0xe0);
	// Rolling over: an interrupt, and it goes on
	voice(3, 0x1000, 0x1100, 1 << 10, 0, 0x20);
	set8(0x0d, 0x07);
	run(1);
	CHECK(where() > 0x1200 && !(get8(0x80) & 1) && in(0x246) & 0x20);
	CHECK(get8(0x00) == get8(0x80) && get16(0x04) == get16(0x84));   // (by the number they are written to)
	// Backwards to its start
	voice(3, 0x1000, 0x1100, 1 << 10, 0, 0x40);
	run(1);
	CHECK(where() == 0x1000 && get8(0x80) == 0x41);
	// A ramp from the bottom to the top: 4095 / 63 steps of 14 voices are 1.5 ms, and 64 times that with the rate's 2
	voice(3, 0x1000, 0x1100, 0, 0, 3);
	set8(6, 0xbf), set8(7, 0x00), set8(8, 0xff), set8(0x0d, 0x20);
	run(3);
	CHECK(near(get16(0x89) >> 4, 4095 * 50.1 / 94.3, 0.05) && !(in(0x246) & 0x40));
	run(4);
	CHECK(get16(0x89) == 0xff00 && get8(0x8d) == 0xa1 && in(0x246) & 0x40 && get8(0x8f) == (0xa0 | 3));
	set8(0x0d, 0x40), set8(6, 0x3f);
	run(1);
	CHECK(get16(0x89) == 0);
}

static void timers(void) {
	start(PC_SOUND_NONE);
	uint8_t data;
	set8(0x46, 256 - 100), set8(0x47, 256 - 100), set8(0x45, 0x0c);   // 8 and 32 ms
	out(0x248, 4), out(0x249, 0x03);
	CHECK(in(0x248) == 0);
	run(1);
	CHECK(in(0x248) == 0xc0 && in(0x246) == 0x04 && pcGusLines(pc) == 1 << 5);
	CHECK(pcGusIn(pc, 0x388, pc->m.clock, &data) && data == 0xc0);
	run(1);
	CHECK(in(0x248) == 0xe0 && in(0x246) == 0x0c);
	out(0x249, 0x80);
	CHECK(in(0x248) == 0);
	set8(0x45, 0);
	CHECK(in(0x246) == 0 && !pcGusLines(pc));
	// The lines are as they are set, by the write right behind the first
	out(0x240, 0x49), out(0x24b, 0x44), out(0x240, 0x49), out(0x248, 4), out(0x24b, 0x43);
	set8(0x45, 4);
	run(1);
	CHECK(pcGusLines(pc) == 1 << 7);
	out(0x240, 0x41);
	CHECK(!pcGusLines(pc));
}

static void midi(void) {
	start(PC_SOUND_NONE);
	out(0x240, 0x29);
	out(0x340, 3), out(0x340, 0x80);
	CHECK(in(0x340) == 2);
	out(0x341, 0x90);
	CHECK(!(in(0x340) & 3));
	run(1);
	CHECK(in(0x340) == 0x83 && pcGusLines(pc) == 1 << 5 && in(0x246) == 2);
	CHECK(in(0x341) == 0x90 && in(0x340) == 2 && !pcGusLines(pc));
}

static void dma(void) {
	start(PC_SOUND_SB16);
	for (unsigned n = 0; n < 0x1000; n++) {
		pcWrite8(pc, BUFFER + n, (uint8_t) (n * 7 + (n >> 8)));
	}
	for (unsigned round = 0; round < 4; round++) {
		bool const wide = round & 1, sixteen = round & 2;
		unsigned const channel = wide ? 5 : 3, base = wide ? 0xc0 : 0, by = wide ? 2 : 1, length = wide ? 0x7ff : 0xfff;
		out(0x240, 0x09), out(0x24b, wide ? 0x43 : 0x42);
		for (unsigned back = 0; back < 2; back++) {
			unsigned const at = (back ? BUFFER + 0x10000 : BUFFER) >> (wide ? 1 : 0);
			pcBoardOut(pc, (uint16_t) (base + 12 * by), 0);
			pcBoardOut(pc, (uint16_t) (base + 11 * by), (uint8_t) ((back ? 0x44 : 0x48) | (channel & 3)));
			pcBoardOut(pc, (uint16_t) (base + (channel & 3) * 2 * by), (uint8_t) at);
			pcBoardOut(pc, (uint16_t) (base + (channel & 3) * 2 * by), (uint8_t) (at >> 8));
			pcBoardOut(pc, (uint16_t) (base + ((channel & 3) * 2 + 1) * by), (uint8_t) length);
			pcBoardOut(pc, (uint16_t) (base + ((channel & 3) * 2 + 1) * by), (uint8_t) (length >> 8));
			pcBoardOut(pc, wide ? 0x8b : 0x82, (uint8_t) ((back ? BUFFER + 0x10000 : BUFFER) >> 16));
			pcBoardOut(pc, (uint16_t) (base + 10 * by), (uint8_t) (channel & 3));
			// (The place is counted in words for the wide channel)
			set16(0x42, wide ? (0x40000 | 0x4000) >> 4 : 0x48000 >> 4);
			set8(0x41, (uint8_t) (0x21 | (wide ? 4 : 0) | (back ? 2 : 0) | (sixteen ? 0x40 : 0) | (back ? 0 : 0x80)));
			CHECK(!(in(0x246) & 0x80));
			run(1);
			CHECK(in(0x246) == 0x80 && pcGusLines(pc) == 1 << 5);
			CHECK(get8(0x41) & 0x40 && !(in(0x246) & 0x80) && !(get8(0x41) & 0x41));
		}
		bool same = true;
		for (unsigned n = 0; n < 0x1000; n++) {
			uint8_t const want = (uint8_t) (pcRead8(pc, BUFFER + n) ^ (sixteen && !(n & 1) ? 0 : 0x80));
			same &= peek(0x48000 + n) == want && pcRead8(pc, BUFFER + 0x10000 + n) == want;
		}
		CHECK(same);
	}
}

static uint32_t seed = 1;
static uint32_t rnd(void) { return seed = seed * 1664525 + 1013904223, seed >> 8; }

static void states(void) {
	size_t const size = pcStateSize(pc);
	uint8_t* const one = malloc(size), * const two = malloc(size);
	CHECK(one && two);
	start(PC_SOUND_SB16);
	waves();
	for (unsigned n = 0; n < 32; n++) {
		voice((uint8_t) n, 0x1000 + n, 0x1040, (uint16_t) (300 + n * 77), 0xb000, n & 1 ? 0x38 : 0x28);
		set8(6, (uint8_t) (n * 9 + 1)), set8(7, 0x40), set8(8, 0xc0), set8(0x0d, 0x38);
	}
	set8(0x46, 77), set8(0x45, 4), out(0x248, 4), out(0x249, 1);
	run(3);
	pcSaveState(pc, one);
	run(10);
	pcSaveState(pc, two);
	static int16_t was[ROOM * 2];
	memcpy(was, heard, sizeof(was));
	unsigned const all = count;
	CHECK(pcLoadState(pc, one, size));
	run(10);
	pcSaveState(pc, one);
	CHECK(all == count && !memcmp(was, heard, count * 4));
	CHECK(!memcmp(one, two, size));
	// Any bytes at all: nothing breaks, and what is saved comes back the same
	for (unsigned round = 0; round < 40; round++) {
		memcpy(two, one, size);
		uint8_t* const gus = two + 16 + offsetof(struct PcState, gus);
		for (size_t n = 0; n < sizeof(struct PcGus); n++) {
			gus[n] = (uint8_t) rnd();
		}
		gus[offsetof(struct PcGus, there)] = 1;
		CHECK(pcLoadState(pc, two, size));
		struct PcGus const kept = pc->m.gus;
		pcSaveState(pc, two);
		CHECK(pcLoadState(pc, two, size) && !memcmp(&kept, &pc->m.gus, sizeof(kept)));
		run(2);
	}
	free(one), free(two);
}

// The register select port gives the last byte that went to it or to the data
static void lastByte(void) {
	set8(0x0e, 0xce);
	CHECK(in(0x343) == 0xce);
	out(0x343, 0x4c);
	CHECK(in(0x343) == 0x4c);
}

int main(void) {
	if (!pcCreate(pc, 16 << 20)) {
		return 1;
	}
	found();
	tones();
	lastByte();
	ends();
	timers();
	midi();
	dma();
	states();
	pcDestroy(pc);
	puts(failed ? "FAILED" : "all right");
	return failed;
}
