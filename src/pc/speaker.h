/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQ_DOS_SPEAKER_H
#define ARQ_DOS_SPEAKER_H

#include "sn76489.h"

#include <stdint.h>

// The speaker: the timer's third output, let through by port B's bit 1. How long it was high is added up exactly, in slots of
// a 192,000th of a second, and filtered down to the 48,000 samples, in whole numbers.
// The Tandy 1000's three tones and noise, a Texas Instruments SN76496 at 3.58 MHz, go the same way.

struct PcSpeaker {
	uint64_t run;                    // the crystal's clock it has been run to
	uint32_t area;                   // its level in the running slot, added up over the clocks: high is LEVEL
	int32_t rest;                    // the level it rests at, in 1024ths: what a loudspeaker doesn't give
	uint16_t slots[32];              // the last ones' levels
	uint8_t at;                      // the next slot's place there
	uint8_t high;
	uint8_t beep;                    // the BIOS's beep: the timer's ticks still to come
	uint8_t reserved[1];
	uint16_t psgLevel;               // what its chip's channels add up to, until its next step
	uint8_t reserved2[2];
	struct Sn76489 psg;
	uint8_t reserved3[6];
};

struct Pc;
_Static_assert(sizeof(struct PcSpeaker) == 88 + sizeof(struct Sn76489) + 6, "struct PcSpeaker has no padding");
void pcSpeakerRun(struct Pc* pc, uint64_t to);
void pcSpeakerPower(struct Pc* pc);
void pcSpeakerLoaded(struct Pc* pc);
// A byte for the Tandy's chip
void pcSpeakerOut(struct Pc* pc, uint8_t data);

#endif
