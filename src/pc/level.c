/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "level.h"
#include "over.h"

#include <string.h>

// Half of a symmetrical low-pass filter to 19 kHz, adding up to 16384 (the speaker's)
static int16_t const filter[16] = { 0, 2, 16, 41, 60, 34, -84, -302, -543, -627, -318, 564, 2015, 3778, 5391, 6357 };
static uint64_t slotsBy(uint64_t clock) { return arqScale(clock, 176, 13125); }
static uint64_t slotStart(uint64_t slot) { return arqScaleUp(slot, 13125, 176); }

static void sample(struct PcLevel* l, struct PcHeard* heard) {
	int32_t out[2];
	for (unsigned side = 0; side < 2; side++) {
		// (In a row, the oldest first. The filter's numbers come to less than 21000, so that the sum fits)
		int16_t twice[64];
		memcpy(twice, l->slots[side], 64);
		memcpy(twice + 32, l->slots[side], 64);
		int16_t const* const row = twice + l->at;
		int32_t sum = 0;
		for (unsigned n = 0; n < 16; n++) {
			sum += filter[n] * (row[n] + row[31 - n]);
		}
		out[side] = (int32_t) (sum / 32768) - l->rest[side] / 1024;
		l->rest[side] += out[side];
	}
	if (heard->count < PC_SAMPLES_MOST) {
		heard->samples[heard->count * 2] = out[0];
		heard->samples[heard->count++ * 2 + 1] = out[1];
	}
}

void pcLevelHold(struct PcLevel* l, struct PcHeard* heard, uint64_t to) {
	if (l->run >= to) {
		return;
	}
	uint64_t slot = slotsBy(l->run), start = slotStart(slot);
	// A slot is 74 or 75 clocks: past is how far its start, which is rounded up, is after where it would be, in 176ths of one
	int32_t past = (int32_t) (start * 176 - slot * 13125);
	while (l->run < to) {
		int32_t const all = 74 + (past < 13125 - 74 * 176);
		uint64_t const end = start + (uint64_t) all;
		if (end > to) {
			int32_t const clocks = (int32_t) (to - l->run);
			l->area[0] += l->level[0] * clocks;
			l->area[1] += l->level[1] * clocks;
			l->run = to;
			break;
		}
		if (l->run == start) {
			l->slots[0][l->at] = (int16_t) l->level[0];      // (the same all the way, as most are)
			l->slots[1][l->at] = (int16_t) l->level[1];
		} else {
			int32_t const clocks = (int32_t) (end - l->run);
			l->slots[0][l->at] = (int16_t) ((l->area[0] + l->level[0] * clocks) / all);
			l->slots[1][l->at] = (int16_t) ((l->area[1] + l->level[1] * clocks) / all);
		}
		l->run = end;
		l->at = (l->at + 1) & 31;
		l->area[0] = l->area[1] = 0;
		start = end;
		past += all * 176 - 13125;
		if (++slot % 4 == 0) {
			sample(l, heard);
		}
	}
}

void pcLevelLoaded(struct PcLevel* l, uint64_t clock) {
	if (l->run != clock) {
		l->run = clock;
		l->area[0] = l->area[1] = 0;
	}
	int32_t const into = (int32_t) (clock - slotStart(slotsBy(clock)));
	for (unsigned n = 0; n < 2; n++) {
		l->area[n] = l->area[n] >= -32768 * into && l->area[n] <= 32768 * into ? l->area[n] : 0;
		l->rest[n] = l->rest[n] >= -(1 << 26) && l->rest[n] <= 1 << 26 ? l->rest[n] : 0;
		l->level[n] = l->level[n] >= -32768 && l->level[n] <= 32767 ? l->level[n] : 0;
	}
	l->at &= 31;
	memset(l->reserved, 0, sizeof(l->reserved));
}
