/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "pc.h"
#include "over.h"

#include <string.h>

// Half of a symmetrical low-pass filter to 19 kHz, adding up to 16384
static int16_t const filter[16] = { 0, 2, 16, 41, 60, 34, -84, -302, -543, -627, -318, 564, 2015, 3778, 5391, 6357 };
enum { LOUD = 12000, LEVEL = 32768 };   // from low to high, in the samples and in the slots

#define SN76489_NAME(x) psg##x
#define SN76489_TI 1
#include "sn76489.inc"
enum { PSG_STEP = 64 };              // the crystal's clocks to 16 of the chip's
// A channel's level by its attenuation, 2 dB to each step: at its loudest a quarter of the speaker's
static uint16_t const psgLevels[16] = { 8192, 6507, 5169, 4106, 3261, 2591, 2058, 1635, 1298, 1031, 819, 651, 517, 411, 326, 0 };

static void psgStep(struct PcSpeaker* s) {
	uint8_t out[4];
	psgClock(&s->psg, out);
	s->psgLevel = (uint16_t) (psgLevels[out[0]] + psgLevels[out[1]] + psgLevels[out[2]] + psgLevels[out[3]]);
}

// The slots begun by a clock: 192000 to 315000000 / 22 are 176 to 13125
static uint64_t slotsBy(uint64_t clock) { return arqScale(clock, 176, 13125); }
// The first clock of a slot
static uint64_t slotStart(uint64_t slot) { return arqScaleUp(slot, 13125, 176); }

static void sample(struct Pc* pc) {
	struct PcSpeaker* const s = &pc->m.speaker;
	uint16_t twice[64];              // (in a row, the oldest first)
	memcpy(twice, s->slots, 64);
	memcpy(twice + 32, s->slots, 64);
	uint16_t const* const row = twice + s->at;
	int64_t sum = 0;
	for (unsigned n = 0; n < 16; n++) {
		sum += filter[n] * (int32_t) (row[n] + row[31 - n]);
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
	bool const tandy = pcHasTandy(pc);
	uint64_t slot = slotsBy(s->run), start = slotStart(slot);
	while (s->run < to) {
		uint64_t const end = slotStart(slot + 1);
		uint64_t until = end < to ? end : to;
		if (tandy) {
			uint64_t const step = (arqOver(s->run, PSG_STEP) + 1) * PSG_STEP;
			until = step < until ? step : until;
		}
		s->area += ((s->high ? LEVEL : 0) + s->psgLevel) * (uint32_t) (until - s->run);
		s->run = until;
		if (tandy && until == arqOver(until, PSG_STEP) * PSG_STEP) {
			psgStep(s);
		}
		if (until == end) {
			s->slots[s->at] = (uint16_t) (s->area / (uint32_t) (end - start));
			s->at = (s->at + 1) & 31;
			s->area = 0;
			start = end;
			if (++slot % 4 == 0) {
				sample(pc);
			}
		}
	}
}

void pcSpeakerPower(struct Pc* pc) { psgPower(&pc->m.speaker.psg); }

void pcSpeakerOut(struct Pc* pc, uint8_t data) { psgWrite(&pc->m.speaker.psg, data); }

void pcSpeakerLoaded(struct Pc* pc) {
	struct PcSpeaker* const s = &pc->m.speaker;
	if (s->run != pc->m.clock) {
		s->run = pc->m.clock;
		s->area = 0;
	}
	uint64_t const into = s->run - slotStart(slotsBy(s->run));
	s->psgLevel = !pcHasTandy(pc) ? 0 : s->psgLevel <= 4 * psgLevels[0] ? s->psgLevel : 0;
	psgLoaded(&s->psg);
	s->area = s->area / (2 * LEVEL) <= into ? s->area : 0;
	s->rest = s->rest >= -2 * LOUD * 1024 && s->rest <= 2 * LOUD * 1024 ? s->rest : 0;
	s->at &= 31;
	s->high = s->high != 0;
	memset(s->reserved, 0, sizeof(s->reserved));
	memset(s->reserved2, 0, sizeof(s->reserved2));
	memset(s->reserved3, 0, sizeof(s->reserved3));
}
