/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQ_DOS_SPEAKER_H
#define ARQ_DOS_SPEAKER_H

#include <stdint.h>

// The speaker: the timer's third output, let through by port B's bit 1. How long it was high is added up exactly, in slots of
// a 192,000th of a second, and filtered down to the 48,000 samples, in whole numbers.

struct PcSpeaker {
	uint64_t run;                    // the crystal's clock it has been run to
	uint32_t area;                   // the clocks it was high in the running slot
	int32_t rest;                    // the level it rests at, in 1024ths: what a loudspeaker doesn't give
	uint16_t slots[32];              // the last ones, 32768 for high throughout
	uint8_t at;                      // the next slot's place there
	uint8_t high;
	uint8_t beep;                    // the BIOS's beep: the timer's ticks still to come
	uint8_t reserved[5];
};

struct Pc;
void pcSpeakerRun(struct Pc* pc, uint64_t to);
void pcSpeakerLoaded(struct Pc* pc);

#endif
