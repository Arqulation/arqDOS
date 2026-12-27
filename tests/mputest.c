/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// The MPU-401: its answers and interrupt, what goes down the cable and how fast in both modes, the tracks' timing, the clock for the PC,
// the conductor, and save states.

#include "pc/pc.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct Pc machine, *const pc = &machine;
static int failed;
#define CHECK(ok) do { if (!(ok)) { printf("%s:%d: %s\n", __FILE__, __LINE__, #ok); failed = 1; } } while (0)
#define MPU (&pc->m.mpu)
enum { SECOND = 14318180, BYTE = 4582 };

static uint64_t now;
static uint8_t sent[4096];
static uint64_t sentAt[4096];
static unsigned count;
static void byte(uint8_t data) { if (count < sizeof(sent)) { sentAt[count] = MPU->run, sent[count++] = data; } }

static void to(uint64_t clocks) { now += clocks, pcMpuTo(pc, now); }
static uint8_t in(unsigned which) { uint8_t data = 0; CHECK(pcMpuIn(pc, (uint16_t) (0x330 + which), now, &data)); return data; }
static bool there(void) { return !(in(1) & 0x80); }
// The next byte for the PC, or -1 with none in so long
static int get(uint64_t most) {
	for (uint64_t const end = now + most; !there();) {
		uint64_t const next = pcMpuNext(pc);
		if (next > end) { to(end - now); return there() ? in(0) : -1; }
		to(next - now);
	}
	return in(0);
}
static void data(uint8_t v) { for (unsigned n = 0; in(1) & 0x40 && n < 100000; n++) { to(100); } pcMpuOut(pc, 0x330, v, now); }
static void tell(uint8_t v) { for (unsigned n = 0; in(1) & 0x40 && n < 100000; n++) { to(100); } pcMpuOut(pc, 0x331, v, now); }
static void command(uint8_t v) { tell(v); CHECK(get(SECOND / 100) == 0xfe); }
static void start(void) {
	pc->processor = PC_80386, pc->midi = PC_MIDI_HOST, pc->midiSend = byte;
	pcPower(pc);
	now = pc->m.clock, count = 0;
}
static bool was(unsigned n, const uint8_t* bytes) { bool const same = count == n && !memcmp(sent, bytes, n); count = 0; return same; }
#define WAS(...) was(sizeof((uint8_t[]) { __VA_ARGS__ }), (uint8_t[]) { __VA_ARGS__ })

static uint8_t* file(const char* path, size_t* length) {
	FILE* const in = fopen(path, "rb");
	CHECK(in && !fseek(in, 0, SEEK_END));
	*length = (size_t) ftell(in);
	uint8_t* const bytes = malloc(*length);
	rewind(in);
	CHECK(fread(bytes, 1, *length, in) == *length);
	fclose(in);
	return bytes;
}

// With a real SoundFont, or an MT-32's ROMs: a state taken while notes sound goes on as it did, to the sample
static void plays(const char* path, const char* pcm) {
	static struct GmFont font;
	static struct Mt32Roms roms;
	static int16_t first[8][PC_SAMPLES_MOST * 2], samples[MT32_PCM_MOST / 2];
	size_t length, size = pcStateSize(pc);
	uint8_t* const bytes = file(path, &length), * const kept = malloc(size), * const one = malloc(size), * const two = malloc(size);
	start();
	if (pcm) {
		size_t most;
		uint8_t* const wave = file(pcm, &most);
		int const version = mt32Version(bytes, length);
		CHECK(mt32IsPcm(version, wave, most) && mt32Open(&roms, version, bytes, length, wave, samples));
		free(wave);
		pc->mt32 = &roms, pc->midi = PC_MIDI_MT32;
	} else {
		CHECK(gmOpen(&font, bytes, length));
		pc->font = &font, pc->midi = PC_MIDI_SYNTH;
	}
	pcPower(pc);
	pcRunFrame(pc);
	now = pc->m.clock;
	command(0x3f);
	static uint8_t const song[] = { 0xc1, 48, 0x91, 60, 100, 64, 100, 67, 100, 0x99, 38, 120, 0xe1, 0, 80 };
	for (unsigned n = 0; n < sizeof(song); n++) { data(song[n]); }
	for (unsigned n = 0; n < 5; n++) { pcRunFrame(pc); }
	pcSaveState(pc, kept);
	int most = 0;
	for (unsigned round = 0; round < 2; round++) {
		CHECK(!round || pcLoadState(pc, kept, size));
		for (unsigned n = 0; n < 8; n++) {
			pcRunFrame(pc);
			for (unsigned k = 0; k < pc->soundCount * 2; k++) { most = abs(pc->sound[k]) > most ? abs(pc->sound[k]) : most; }
			CHECK(pc->midiHeard.count == pc->soundCount && pc->midiHeard.mixed == pc->soundCount);
			CHECK(!round || !memcmp(first[n], pc->sound, pc->soundCount * 4));
			memcpy(first[n], pc->sound, pc->soundCount * 4);
		}
		pcSaveState(pc, round ? two : one);
	}
	CHECK(!memcmp(one, two, size) && most > 1000);
	printf("the %s plays, loudest %d\n", pcm ? "MT-32" : "font", most);
	pc->font = NULL, pc->mt32 = NULL;
	free(bytes), free(kept), free(one), free(two);
}

int main(int given, char** paths) {
	CHECK(pcCreate(pc, 16u << 20));
	// Without it there is nothing at its ports
	pcPower(pc);
	pcMpuOut(pc, 0x331, 0xff, 0);
	CHECK(!MPU->there && !pcMpuLine(pc) && !MPU->outCount && !MPU->cableCount);
	start();
	// Found by its reset, with an interrupt while the answer waits; the simple mode and the way out of it, which has no answer
	CHECK(!there() && !pcMpuLine(pc));
	tell(0xff), to(1000);
	CHECK(pcMpuLine(pc) && in(0) == 0xfe && !pcMpuLine(pc));
	command(0x3f);
	data(0x90), data(60), data(100), tell(0xac);
	CHECK(get(SECOND / 100) == -1 && WAS(0x90, 60, 100));
	CHECK(sentAt[1] - sentAt[0] == BYTE && sentAt[2] - sentAt[1] == BYTE);   // 31,250 bits a second
	tell(0xff);
	CHECK(get(SECOND / 100) == -1);
	command(0xff);
	for (unsigned n = 0; n < 20 && !there(); n++) { pcMpuOut(pc, 0x331, 0xff, now), to(100); }
	CHECK(there() && in(0) == 0xfe && get(10000) == -1);
	command(0xac); CHECK(get(10000) == 0x15);
	command(0xaf); CHECK(get(10000) == 100);
	command(0xe0), data(150);
	command(0xaf); CHECK(get(10000) == 150);
	// Messages sent at once, with the running status, and an exclusive one
	command(0xd0), data(0xc3), data(7);
	command(0xd0), data(8);
	command(0xdf), data(0xf0), data(0x41), data(1), data(0xf7);
	command(0xd1), data(0x93), data(64), data(90);
	to(SECOND / 50);
	CHECK(WAS(0xc3, 7, 0xc3, 8, 0xf0, 0x41, 1, 0xf7, 0x93, 64, 90));
	command(0xb9), to(SECOND / 50);
	CHECK(WAS(0xb3, 0x7b, 0));
	// Two tracks: 120 ticks a beat at 120 beats a minute, 240 a second
	command(0xff), command(0xe0), data(120), command(0xec), data(3), command(0xb8), command(0x0a);
	CHECK(get(10000) == 0xf0); data(0), data(0x90), data(60), data(100);
	CHECK(get(10000) == 0xf0); data(24), data(60), data(0);
	CHECK(get(10000) == 0xf1); data(48), data(0x91), data(70), data(80);
	uint64_t const began = now;
	CHECK(get(SECOND) == 0xf0 && llabs((long long) (now - began) - SECOND / 10) < SECOND / 240 + 2000);
	data(0xf8);
	CHECK(get(SECOND) == 0xf1 && llabs((long long) (now - began) - SECOND / 5) < SECOND / 240 + 2000);
	data(12), data(0xfc);
	CHECK(get(SECOND * 2ull) == 0xf0 && llabs((long long) (now - began) - SECOND * 11ll / 10) < SECOND / 240 * 3);
	data(0), data(0xfc);
	CHECK(get(10000) == 0xfc && get(SECOND) == -1);
	CHECK(WAS(0xfa, 0x90, 60, 100, 0x90, 60, 0, 0x91, 70, 80));
	command(0x05), to(SECOND / 50);
	CHECK(WAS(0xfc, 0xb1, 0x7b, 0));
	// The clock for the PC: twice a beat
	command(0xff), command(0xe0), data(120), command(0x95);
	unsigned ticks = 0;
	for (uint64_t const end = now + SECOND * 2ull; now < end;) { ticks += get(end - now) == 0xfd; }
	CHECK(ticks == 8);
	command(0x94);
	// The conductor sets the tempo, whose value it asks for when it is time
	command(0xff), command(0xe0), data(120), command(0x8f), command(0xec), data(0), command(0xb8), command(0x0a);
	CHECK(get(10000) == 0xf9); data(24), data(0xe0);
	CHECK(get(SECOND) == 0xf9); data(200), data(10), data(0xf8);
	CHECK(MPU->tempo == 200 && get(SECOND) == 0xf9);
	// Recording is nothing but time
	command(0xff), command(0xe0), data(120), command(0x22);
	CHECK(get(SECOND * 2ull) == 0xf8);
	to(SECOND / 10), tell(0x11);
	int const answers[3] = { get(10000), get(10000), get(10000) };
	CHECK(answers[0] == 0xfe && answers[1] >= 22 && answers[1] <= 26 && answers[2] == 0xfc);

	// The whole machine, with a state in the middle of it
	size_t const size = pcStateSize(pc);
	uint8_t* const kept = malloc(size), * const one = malloc(size), * const two = malloc(size);
	start();
	pcRunFrame(pc);
	now = pc->m.clock;
	command(0xec), data(1), command(0xb8), command(0x95), command(0x0a);
	pcRunFrame(pc);
	pcSaveState(pc, kept);
	for (unsigned n = 0; n < 30; n++) { pcRunFrame(pc); }
	pcSaveState(pc, one);
	CHECK(pcLoadState(pc, kept, size));
	for (unsigned n = 0; n < 30; n++) { pcRunFrame(pc); }
	pcSaveState(pc, two);
	CHECK(!memcmp(one, two, size));
	// Any numbers in a state are brought into range, and it runs on
	uint32_t seed = 1;
	for (unsigned round = 0; round < 200; round++) {
		CHECK(pcLoadState(pc, kept, size));
		uint8_t* const p = (uint8_t*) MPU;
		for (size_t n = 0; n < sizeof(*MPU); n++) { seed = seed * 1664525 + 1013904223; if (round & 1 || seed >> 28 == 0) { p[n] = (uint8_t) (seed >> 16); } }
		MPU->there = PC_MIDI_HOST;
		pcMpuLoaded(pc);
		now = pc->m.clock;
		for (unsigned n = 0; n < 300; n++) {
			seed = seed * 1664525 + 1013904223;
			pcMpuOut(pc, (uint16_t) (0x330 + (seed >> 20 & 1)), (uint8_t) (seed >> 8), now), to(seed >> 16);
			in(0);
			CHECK(pcMpuNext(pc) > now);
		}
	}
	free(kept), free(one), free(two);
	if (given > 1) {
		plays(paths[1], given > 2 ? paths[2] : NULL);
	}
	pcDestroy(pc);
	puts(failed ? "FAILED" : "all right");
	return failed;
}
