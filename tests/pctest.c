/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// The machine without a frontend: its memory, its clock and its save states, the quick ones for running ahead
// against whole ones after random writes, and a program of its own on the board's chips. Needs no files.

#include "pc/pc.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;
#define CHECK(what) do { if (!(what)) { printf("%s:%d: %s\n", __FILE__, __LINE__, #what); failures++; } } while (0)

static uint32_t seed = 1;
static uint32_t rnd(void) {
	seed ^= seed << 13;
	seed ^= seed >> 17;
	seed ^= seed << 5;
	return seed;
}

static struct Pc pc;

static void scribble(void) {
	for (unsigned n = rnd() % 200; n; n--) {
		pcWrite8(&pc, rnd() % (pc.ramSize + 0x1000), (uint8_t) rnd());
	}
	pcRunFrame(&pc);
}

// Sets up the chips, then counts in [700h]; the timer's interrupts in [702h], the keyboard's in [706h] with the code in [704h]
static uint8_t const program[] = {
	0xfa, 0x31, 0xc0, 0x8e, 0xd8, 0x8e, 0xd0, 0xbc, 0x00, 0x06,         // cli; xor ax,ax; mov ds,ax; mov ss,ax; mov sp,600h
	0xc7, 0x06, 0x20, 0x00, 0x00, 0x01, 0xc7, 0x06, 0x22, 0x00, 0x00, 0xf0,   // mov word [20h],100h; mov word [22h],f000h
	0xc7, 0x06, 0x24, 0x00, 0x20, 0x01, 0xc7, 0x06, 0x26, 0x00, 0x00, 0xf0,   // mov word [24h],120h; mov word [26h],f000h
	0xb0, 0x99, 0xe6, 0x63, 0xb0, 0xc8, 0xe6, 0x61, 0xb0, 0x48, 0xe6, 0x61,   // the 8255, and the keyboard's latch cleared
	0xb0, 0x13, 0xe6, 0x20, 0xb0, 0x08, 0xe6, 0x21, 0xb0, 0x01, 0xe6, 0x21, 0xb0, 0xfc, 0xe6, 0x21,   // the 8259
	0xb0, 0x36, 0xe6, 0x43, 0xb0, 0x00, 0xe6, 0x40, 0xb0, 0x10, 0xe6, 0x40,   // counter 0: mode 3, 1000h
	0xb0, 0xff, 0xe6, 0x01, 0xe6, 0x01, 0xb0, 0x58, 0xe6, 0x0b, 0xb0, 0x00, 0xe6, 0x0a,   // DMA channel 0
	0xb0, 0x54, 0xe6, 0x43, 0xb0, 0x12, 0xe6, 0x41,                     // counter 1: mode 2, 18
	0xfb, 0xff, 0x06, 0x00, 0x07, 0xa1, 0x00, 0x05, 0xa1, 0x00, 0x05, 0xa1, 0x00, 0x05, 0xeb, 0xf1,   // sti; again: inc word [700h]; mov ax,[500h] 3 times; jmp again
};
static uint8_t const onTick[] = { 0x50, 0xff, 0x06, 0x02, 0x07, 0xb0, 0x20, 0xe6, 0x20, 0x58, 0xcf };
static uint8_t const onKey[] = {
	0x50, 0xe4, 0x60, 0xa2, 0x04, 0x07, 0xe4, 0x61, 0x0c, 0x80, 0xe6, 0x61, 0x24, 0x7f, 0xe6, 0x61,
	0xff, 0x06, 0x06, 0x07, 0xb0, 0x20, 0xe6, 0x20, 0x58, 0xcf,
};
static unsigned word(uint32_t at) { return pcRead8(&pc, at) | (unsigned) pcRead8(&pc, at + 1) << 8; }
static void frames(unsigned count) {
	while (count--) {
		pcRunFrame(&pc);
	}
}

static void board(void) {
	static uint8_t const start[] = { 0xea, 0x00, 0x00, 0x00, 0xf0 };
	uint8_t kept[2] = { pc.rom[0xfff0], pc.rom[0xfff1] };
	memcpy(pc.rom + 0xfff0, start, sizeof(start));
	memcpy(pc.rom, program, sizeof(program));
	memcpy(pc.rom + 0x100, onTick, sizeof(onTick));
	memcpy(pc.rom + 0x120, onKey, sizeof(onKey));
	pcPower(&pc);
	frames(60);
	unsigned const expected = (unsigned) (pc.m.frameEnd / 12 / 0x1000), ticks = word(0x702);
	CHECK(ticks == expected || ticks == expected + 1);   // (one more: setting mode 3 raises the output)
	CHECK(!word(0x706));

	// How often it goes round, with the memory refreshed and without
	unsigned const from = word(0x700);
	frames(6);
	unsigned const with = (word(0x700) - from) & 0xffff;
	pc.m.dma.mask |= 1;
	unsigned const again = word(0x700);
	frames(6);
	unsigned const without = (word(0x700) - again) & 0xffff;
	printf("the loop's rounds in 6 frames: %u, %u without refresh\n", with, without);
	CHECK(with < without && with > without - without * 7 / 100 && with < without - without * 3 / 100);
	pc.m.dma.mask &= 0xfe;

	// A key goes down, up, and is held
	pcKey(&pc, 0x1e, true);
	frames(1);
	CHECK(word(0x706) == 1 && pcRead8(&pc, 0x704) == 0x1e);
	pcKey(&pc, 0x1e, false);
	frames(1);
	CHECK(word(0x706) == 2 && pcRead8(&pc, 0x704) == 0x9e);
	pcKey(&pc, 0x1c, true);
	frames(29);
	CHECK(word(0x706) == 3);
	frames(60);
	CHECK(word(0x706) == 3 + 11);
	pcKey(&pc, 0x1c, false);
	frames(1);
	CHECK(pcRead8(&pc, 0x704) == 0x9c);

	// A state in the middle of all this goes on the same way
	size_t const size = pcStateSize(&pc);
	uint8_t* const a = malloc(size);
	uint8_t* const b = malloc(size);
	uint8_t* const c = malloc(size);
	for (int i = 0; i < 20; i++) {
		pcKey(&pc, (uint8_t) (0x10 + i), i & 1);
		pcSaveState(&pc, a);
		frames(3);
		pcSaveState(&pc, b);
		CHECK(pcLoadState(&pc, a, size));
		pcSaveState(&pc, c);
		CHECK(!memcmp(a, c, size));
		frames(3);
		pcSaveState(&pc, c);
		CHECK(!memcmp(b, c, size));
	}
	free(a);
	free(b);
	free(c);
	memcpy(pc.rom + 0xfff0, kept, 2);
	pcPower(&pc);
}

int main(int argc, char** argv) {
	CHECK(!pcCreate(&pc, 0));
	CHECK(!pcCreate(&pc, PC_RAM_LEAST + 1));
	if (!pcCreate(&pc, 1 << 20)) {
		printf("no memory\n");
		return 1;
	}
	board();
	// pctest <frames>: only so many frames of that program, to time
	if (argc > 1) {
		memcpy(pc.rom, program, sizeof(program));
		static uint8_t const start[] = { 0xea, 0x00, 0x00, 0x00, 0xf0 };
		memcpy(pc.rom + 0xfff0, start, sizeof(start));
		pcPower(&pc);
		frames((unsigned) atoi(argv[1]));
		return failures != 0;
	}
	// The memory, and the empty bus past it
	pcWrite8(&pc, 0x12345, 0x5a);
	pcWrite8(&pc, pc.ramSize, 0x5a);
	CHECK(pcRead8(&pc, 0x12345) == 0x5a);
	CHECK(pcRead8(&pc, pc.ramSize) == 0xff);

	// An hour's sound comes to its clock's worth, and no frame has more than there's room for
	uint64_t samples = 0;
	unsigned most = 0;
	for (int i = 0; i < 60 * 60 * 60; i++) {
		pcRunFrame(&pc);
		samples += pc.soundCount;
		most = pc.soundCount > most ? pc.soundCount : most;
	}
	CHECK(samples == pc.m.samples && samples == pc.m.frameEnd * 44 / 13125);
	CHECK(most <= PC_SAMPLES_MOST);

	// Quick states in more places than are kept track of, saved and loaded in any order: each gives back what a whole
	// state made at the same time has
	enum { PLACES = PC_PLACES + 3 };
	size_t const size = pcStateSize(&pc);
	uint8_t* quick[PLACES];
	uint8_t* whole[PLACES];
	uint8_t* const now = malloc(size);
	bool made[PLACES] = { false };
	for (int i = 0; i < PLACES; i++) {
		quick[i] = calloc(1, size);
		whole[i] = malloc(size);
	}
	for (int i = 0; i < 3000 && !failures; i++) {
		int const p = (int) (rnd() % PLACES);
		scribble();
		if (rnd() & 1) {
			pcSaveState(&pc, whole[p]);
			pcSaveQuick(&pc, quick[p]);
			made[p] = true;
		} else if (made[p]) {
			CHECK(pcLoadState(&pc, quick[p], size));
			pcSaveState(&pc, now);
			CHECK(!memcmp(now, whole[p], size));
		}
	}

	// Another machine's state is refused, and a made-up one is brought into range
	CHECK(!pcLoadState(&pc, now, size - 1));
	pcSaveState(&pc, now);
	now[8] ^= 1;
	CHECK(!pcLoadState(&pc, now, size));
	now[8] ^= 1;
	memset(now + 16, 0xff, sizeof(struct PcState));
	CHECK(pcLoadState(&pc, now, size));
	pcRunFrame(&pc);
	CHECK(pc.soundCount <= PC_SAMPLES_MOST);

	for (int i = 0; i < PLACES; i++) {
		free(quick[i]);
		free(whole[i]);
	}
	free(now);
	pcDestroy(&pc);
	printf(failures ? "FAILED\n" : "OK\n");
	return failures != 0;
}
