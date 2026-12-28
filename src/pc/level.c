/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "pc.h"

#include <string.h>

// Half of a symmetrical low-pass filter to 19 kHz, adding up to 16384 (the speaker's)
static int16_t const filter[16] = { 0, 2, 16, 41, 60, 34, -84, -302, -543, -627, -318, 564, 2015, 3778, 5391, 6357 };
static uint64_t slotsBy(uint64_t clock) { return clock / 13125 * 176 + clock % 13125 * 176 / 13125; }
static uint64_t slotStart(uint64_t slot) { return slot / 176 * 13125 + (slot % 176 * 13125 + 175) / 176; }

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
	while (l->run < to) {
		uint64_t const end = slotStart(slot + 1), until = end < to ? end : to;
		int32_t const clocks = (int32_t) (until - l->run);
		l->area[0] += l->level[0] * clocks;
		l->area[1] += l->level[1] * clocks;
		l->run = until;
		if (until == end) {
			int32_t const all = (int32_t) (end - start);
			l->slots[0][l->at] = (int16_t) (l->area[0] / all);
			l->slots[1][l->at] = (int16_t) (l->area[1] / all);
			l->at = (l->at + 1) & 31;
			l->area[0] = l->area[1] = 0;
			start = end;
			if (++slot % 4 == 0) {
				sample(l, heard);
			}
		}
	}
}

void pcHeardMix(struct Pc* pc, struct PcHeard* heard) {
	for (; heard->mixed < heard->count && heard->mixed < pc->soundCount; heard->mixed++) {
		for (unsigned n = heard->mixed * 2; n < heard->mixed * 2 + 2; n++) {
			int32_t const all = pc->sound[n] + heard->samples[n];
			pc->sound[n] = (int16_t) (all > 32767 ? 32767 : all < -32768 ? -32768 : all);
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
