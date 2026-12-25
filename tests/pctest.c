/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// The machine without a frontend: its memory, its clock and its save states, the quick ones for running ahead
// against whole ones after random writes. Needs no files.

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

int main(void) {
	CHECK(!pcCreate(&pc, 0));
	CHECK(!pcCreate(&pc, PC_RAM_LEAST + 1));
	if (!pcCreate(&pc, 1 << 20)) {
		printf("no memory\n");
		return 1;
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
	CHECK(samples == pc.m.samples && samples == pc.m.clock * 44 / 13125);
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
