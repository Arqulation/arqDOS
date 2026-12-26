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
	// More than a VGA, with a memory of its own behind its picture
	uint8_t svga;                    // the mode of pcSvgaModes it is in, 0 none
	uint8_t linear;                  // its memory shows at PC_LINEAR
	uint8_t fine;                    // colours have 8 bits each, not 6
	uint8_t bank;                    // the 64 KB at A0000h
	uint8_t startHigh, reserved[3];
	uint32_t start;                  // the picture's first byte
	uint16_t pitch;                  // from a line to the next
	uint16_t reserved2;
};
_Static_assert(sizeof(struct PcEga) == 928, "struct PcEga has no padding");

// The modes of 256 colours and more, with their timing: a dot's clocks as a fraction of the crystal's, then in dots and lines
struct PcSvgaMode { uint16_t number, width, height; uint8_t bits, twice; uint32_t dots, clocks; uint16_t across, down, sync; };
enum { PC_SVGA_MODES = 17 };
extern struct PcSvgaMode const pcSvgaModes[PC_SVGA_MODES + 1];

struct Pc;
void pcEgaSvga(struct Pc* pc, unsigned mode, bool linear);
void pcEgaColorBits(struct Pc* pc, bool fine);
// Where the processor finds that memory, if all of that is there: the index in the PC's memory array
bool pcSvgaAt(const struct Pc* pc, uint32_t address, unsigned size, uint32_t* at);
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
