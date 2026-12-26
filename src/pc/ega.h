/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQ_DOS_EGA_H
#define ARQ_DOS_EGA_H

#include <stdbool.h>
#include <stdint.h>

// IBM's Enhanced Graphics Adapter with its 256 KB and an Enhanced Color Display. The memory is in the PC's memory array where no
// RAM shows, the four planes' bytes of an address next to each other. The VGA is the same with more registers, and a table of colours.

struct PcEga {
	uint64_t run;                    // the crystal's clock it has been run to
	uint64_t synced;                 // when the last vertical sync began
	uint32_t part;                   // and how far into that clock, for the card's own 16.257 MHz
	uint32_t period;                 // between the last two syncs
	uint8_t crtc[32], sequencer[8], graphics[16], attribute[32];
	uint8_t crtcAt, sequencerAt, graphicsAt, attributeAt;
	uint8_t attributeData;           // the next write to 3C0h is a register's, not the address
	uint8_t misc, feature;
	uint8_t scan;                    // the line in the character's row
	uint16_t column, line;           // the beam, from the picture's first character
	uint16_t row, next;              // the address the row starts from, and the next picture
	uint8_t frames;                  // counted for the blinking
	uint8_t steady;                  // the last two syncs were about a frame apart
	uint8_t vsync, pending;          // in the sync, and it has asked for an interrupt
	uint8_t shown;                   // the last dot's colour, some of which the status has
	uint8_t vga;                     // it is one
	uint8_t twice;                   // the line is a doubled one's second
	uint8_t below;                   // past the split
	uint8_t dac[256][3];             // red, green and blue, 6 bits each
	uint8_t dacMask, dacAt, dacPart;
	uint8_t dacReading;              // the address was set for that
	uint8_t dacGiven[2];             // of a colour being written
	uint16_t changes;                // to the colours while the picture is drawn
};
_Static_assert(sizeof(struct PcEga) == 912, "struct PcEga has no padding");

struct Pc;
void pcEgaPower(struct Pc* pc);
void pcEgaRun(struct Pc* pc, uint64_t to);
uint8_t pcEgaIn(struct Pc* pc, unsigned port);
void pcEgaOut(struct Pc* pc, unsigned port, uint8_t data);
void pcEgaLoaded(struct Pc* pc);
// The processor's side of the memory, A0000h to BFFFFh. (A read fills the latches, which are in the memory array too)
uint8_t pcEgaRead(const struct Pc* pc, uint32_t address);
void pcEgaWrite(struct Pc* pc, uint32_t address, uint8_t data);
// Whether the vertical sync interrupts, the line it does that with, and when it next may
bool pcEgaInterrupts(const struct Pc* pc);
bool pcEgaLine(const struct Pc* pc);
uint64_t pcEgaNext(const struct Pc* pc);

// A bit for each plane made a byte for each
static inline uint32_t pcPlanes(unsigned bits) { return ((bits & 15) * 0x204081u & 0x01010101u) * 0xffu; }

#endif
