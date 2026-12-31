/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef PC_GUS_H
#define PC_GUS_H

#include "level.h"
#include <stdbool.h>
#include <stdint.h>

// The Gravis Ultrasound at port 240h: 32 voices that play samples from a megabyte of its own memory

enum { PC_GUS_VOICES = 32 };

// Places are 20 bits of address and 9 of what is between two samples
struct PcGusVoice {
	uint32_t at, start, end;
	uint16_t frequency, volume;      // as their registers are
	uint8_t control, ramp;           // those too, without the interrupts' bits
	uint8_t rate, low, high;         // of the volume's ramp
	uint8_t pan;
	uint8_t reserved[2];
};

struct PcGus {
	struct PcLevel out;
	uint64_t next;                   // when the voices take their next step, 0 while the chip is held in reset
	uint64_t dma;                    // when more is transferred, 0 for nothing
	uint64_t timers[2];              // when each runs out, 0 while it stands
	uint64_t midi;                   // when the byte being sent is out, 0 with none
	struct PcGusVoice voices[PC_GUS_VOICES];
	uint32_t waves, ramps;           // the voices with an interrupt from their sample's end and their ramp's
	uint32_t steps;                  // counted, for the slower ramps
	uint32_t dmaAt, peekAt;          // places in its memory
	uint16_t part;                   // of a clock, in 539ths
	uint8_t timerPart[2];            // in 11ths
	uint16_t dmaStart;               // register 42h
	uint8_t there;
	uint8_t page, select;            // the voice and the register that the data ports are
	uint8_t active;                  // voices
	uint8_t reset;                   // register 4Ch
	uint8_t dmaControl, dmaDone;     // 41h, and its interrupt
	uint8_t timerControl, counts[2]; // 45h to 47h
	uint8_t timerIrqs, timerFlags;   // as the status ports have them
	uint8_t sampling, samplingRate;  // 49h and 48h
	uint8_t command, running;        // ports 248h and 249h
	uint8_t mix;                     // port 240h
	uint8_t armed;                   // the next write may be to port 24Bh
	uint8_t irqs, dmas;              // what that one has set
	uint8_t midiControl, midiData, midiFull, midiSent, midiIrq;
	uint8_t last;                    // the voice whose interrupt was reported
	uint8_t wrote;                   // the last byte to the register select or the data ports
	uint8_t reserved[3];
};

struct Pc;
void pcGusPower(struct Pc* pc);
void pcGusLoaded(struct Pc* pc);
void pcGusTo(struct Pc* pc, uint64_t now);         // everything but the sound up to now
void pcGusEnd(struct Pc* pc, uint64_t now);        // and that too, added to the speaker's
uint64_t pcGusNext(const struct Pc* pc);           // when it may have something for the PC next, UINT64_MAX never
bool pcGusIn(struct Pc* pc, uint16_t port, uint64_t now, uint8_t* data);   // false: not one of its ports
void pcGusOut(struct Pc* pc, uint16_t port, uint8_t data, uint64_t now);
unsigned pcGusLines(const struct Pc* pc);          // the interrupt lines it has up, a bit each
// What the environment says of it, "" without one
void pcGusVariable(const struct Pc* pc, char* to, unsigned size);

#endif
