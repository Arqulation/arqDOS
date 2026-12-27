/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef PC_LEVEL_H
#define PC_LEVEL_H

#include <stdint.h>

// A sound card's output: two levels that change at any of the crystal's clocks. How much of each there was is added up exactly in slots
// of a 192,000th of a second, and filtered down to the 48,000 samples, in whole numbers.

struct PcLevel {
	uint64_t run;                    // the crystal's clock it has been run to
	int32_t area[2];                 // the running slot's level times its clocks so far, left and right
	int32_t rest[2];                 // the level it rests at, in 1024ths
	int32_t level[2];                // what comes out now
	int16_t slots[2][32];            // the last ones
	uint8_t at;                      // the next slot's place
	uint8_t reserved[7];
};

struct Pc;
struct PcHeard;
// The level as it is, up to a clock
void pcLevelHold(struct PcLevel* l, struct PcHeard* heard, uint64_t to);
// A card's samples added to the speaker's, as far as there are both
void pcHeardMix(struct Pc* pc, struct PcHeard* heard);
void pcLevelLoaded(struct PcLevel* l, uint64_t clock);

#endif
