/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQ_DOS_SOUND_H
#define ARQ_DOS_SOUND_H

#include <stdbool.h>
#include <stdint.h>

#include "ymf262.h"

// The sound card: an AdLib, or a Sound Blaster at 220h. What comes out of it is added up in the speaker's slots.

enum PcSoundCard { PC_SOUND_NONE, PC_SOUND_ADLIB, PC_SOUND_SB2, PC_SOUND_SBPRO, PC_SOUND_SB16, PC_SOUNDS };

struct PcSound {
	uint64_t run;                    // the crystal's clock it has been run to
	uint64_t base;                   // the FM chip's times count from here
	uint64_t fmNext;                 // when it makes its next sample
	uint64_t due;                    // when the DSP takes its next one, 0 while it takes none
	uint64_t busy, ready;            // when it takes another byte, and when its reset is done (0: it is)
	struct Ymf262 fm;
	int32_t area[2];                 // the running slot's level times its clocks so far, left and right
	int32_t rest[2];                 // the level it rests at, in 1024ths
	int32_t level[2];                // what comes out now
	int32_t length, left;            // of the transfer: its samples, and those still to come
	uint32_t steps, per, part;       // a sample is steps / per clocks, and part what is past the clock
	int16_t slots[2][32];            // the last ones
	int16_t fmLevel[2], dac[2];
	uint16_t block;                  // command 48h's
	uint8_t at;                      // the next slot's place
	uint8_t card;                    // enum PcSoundCard
	uint8_t fmUsed;
	// The DSP
	uint8_t kind;                    // enum Kind (sound.c): what it transfers
	uint8_t input, again, stereo, isSigned, fast, ending, paused, right;
	uint8_t speaker, resetting, uart, tested, constant;
	uint8_t command, argCount, args[3];
	uint8_t outCount, outs[48], last;   // (the longest answer is E3h's)
	uint8_t bits, codes, codesLeft, step, reference, value;   // ADPCM
	uint8_t interrupts;              // bit 0 the 8-bit one, bit 1 the 16-bit one
	uint8_t mixerAt, mixer[256];
	uint8_t reserved[7];
};

struct Pc;
void pcSoundPower(struct Pc* pc);
void pcSoundLoaded(struct Pc* pc);
void pcSoundTo(struct Pc* pc, uint64_t now);       // the DSP's transfers up to now
void pcSoundEnd(struct Pc* pc, uint64_t now);      // everything up to now, and added to the speaker's samples
bool pcSoundIn(struct Pc* pc, uint16_t port, uint64_t now, uint8_t* data);   // false: not one of its ports
void pcSoundOut(struct Pc* pc, uint16_t port, uint8_t data, uint64_t now);
unsigned pcSoundIrq(const struct Pc* pc);          // the line it is on, 0 for one the PC hasn't
// What the environment says of it, "" for a card that isn't a Sound Blaster
void pcSoundVariable(const struct Pc* pc, char* to, unsigned size);

#endif
