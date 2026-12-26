/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "pc.h"

#include <string.h>

// Half of a symmetrical low-pass filter to 19 kHz, adding up to 16384
static int16_t const filter[16] = { 0, 2, 16, 41, 60, 34, -84, -302, -543, -627, -318, 564, 2015, 3778, 5391, 6357 };
enum { LOUD = 12000 };               // from low to high

// The slots begun by a clock: 192000 to 315000000 / 22 are 176 to 13125
static uint64_t slotsBy(uint64_t clock) { return clock / 13125 * 176 + clock % 13125 * 176 / 13125; }
// The first clock of a slot
static uint64_t slotStart(uint64_t slot) { return slot / 176 * 13125 + (slot % 176 * 13125 + 175) / 176; }

static void sample(struct Pc* pc) {
	struct PcSpeaker* const s = &pc->m.speaker;
	int64_t sum = 0;
	for (unsigned n = 0; n < 16; n++) {
		sum += filter[n] * (int32_t) (s->slots[(s->at + n) & 31] + s->slots[(s->at + 31 - n) & 31]);
	}
	int32_t const level = (int32_t) (sum * LOUD / (32768 * 32768LL));
	int32_t const out = level - s->rest / 1024;
	s->rest += out;
	if (pc->soundCount < PC_SAMPLES_MOST) {
		pc->sound[pc->soundCount * 2] = pc->sound[pc->soundCount * 2 + 1] = (int16_t) out;
		pc->soundCount++;
	}
}

void pcSpeakerRun(struct Pc* pc, uint64_t to) {
	struct PcSpeaker* const s = &pc->m.speaker;
	uint64_t slot = slotsBy(s->run), start = slotStart(slot);
	while (s->run < to) {
		uint64_t const end = slotStart(slot + 1), until = end < to ? end : to;
		s->area += s->high ? (uint32_t) (until - s->run) : 0;
		s->run = until;
		if (until == end) {
			s->slots[s->at] = (uint16_t) (s->area * 32768 / (uint32_t) (end - start));
			s->at = (s->at + 1) & 31;
			s->area = 0;
			start = end;
			if (++slot % 4 == 0) {
				sample(pc);
			}
		}
	}
}

void pcSpeakerLoaded(struct Pc* pc) {
	struct PcSpeaker* const s = &pc->m.speaker;
	if (s->run != pc->m.clock) {
		s->run = pc->m.clock;
		s->area = 0;
	}
	uint64_t const into = s->run - slotStart(slotsBy(s->run));
	s->area = s->area <= into ? s->area : (uint32_t) into;
	s->rest = s->rest >= -LOUD * 1024 && s->rest <= LOUD * 1024 ? s->rest : 0;
	for (unsigned n = 0; n < 32; n++) {
		s->slots[n] = s->slots[n] <= 32768 ? s->slots[n] : 32768;
	}
	s->at &= 31;
	s->high = s->high != 0;
	memset(s->reserved, 0, sizeof(s->reserved));
}
