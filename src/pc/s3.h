/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQ_DOS_S3_H
#define ARQ_DOS_S3_H

#include <stdbool.h>
#include <stdint.h>

// What an S3 Trio64 has beyond a VGA: its registers behind the VGA's, all of the card's 2 MB in one piece or through a window, a
// cursor of its own, and an engine that draws lines, rectangles, copies, patterns and polygons.

enum {
	S3_VGA = 0x30, S3_REGS = 64,         // the CRTC's from 30h to 6Fh
	S3_CLOCKS = 8, S3_CLOCK_REGS = 24,   // the sequencer's from 8 to 1Fh
	S3_WORDS = 32,                       // the engine's words are 1024 ports apart, from 82E8h on
};

struct PcS3 {
	uint8_t crtc[S3_REGS], sequencer[S3_CLOCK_REGS];
	uint8_t dots, divider;               // what the clock was last given: M + 2, and N + 2 with R above it
	uint8_t stack[2][3], stacked;        // the cursor's colours, its own and what is behind it
	uint8_t readAt;                      // which of the engine's registers BEE8h reads next
	uint8_t events, wanted;              // what has asked for an interrupt, and what may
	// Where the memory shows, made from the registers: what is at A0000h, and all in one
	uint32_t window;                     // the first byte there
	uint32_t linear, linearSize, linearFirst;   // the size 0 if it doesn't
	uint8_t windowed;                    // A0000h has bytes in a row, not the VGA's planes
	uint8_t mapped;                      // or the engine's registers
	uint16_t advanced;                   // 4AE8h
	uint16_t words[S3_WORDS][2];         // the engine's registers, and what is 2 ports above each
	uint16_t more[16];                   // those behind BEE8h
	// A command, while it waits for the processor's data
	uint32_t data, first;                // which comes a byte at a time; and a dot's first half
	uint8_t given, waiting;
	uint8_t reserved2[2];
	int32_t x, y, error;
	uint32_t left, rows;                 // dots of this row, and rows with this one
};
_Static_assert(sizeof(struct PcS3) == 312, "struct PcS3 has no padding");

struct Pc;
void pcS3Power(struct Pc* pc);
void pcS3Loaded(struct Pc* pc);
// The registers behind the VGA's, by their numbers. (The locks hold for all but the two that open them)
uint8_t pcS3Crtc(struct Pc* pc, unsigned reg);
void pcS3SetCrtc(struct Pc* pc, unsigned reg, uint8_t data);
uint8_t pcS3Sequencer(const struct Pc* pc, unsigned reg);
void pcS3SetSequencer(struct Pc* pc, unsigned reg, uint8_t data);
void pcS3Clock(struct PcS3* s3);         // the one asked for is taken
// The engine's ports: whether it is one
static inline bool pcS3Port(unsigned port) { return (port & 0x3fc) == 0x2e8 && port >= 0x4000; }
uint8_t pcS3In(struct Pc* pc, unsigned port);
void pcS3Out(struct Pc* pc, unsigned port, uint8_t data);
// And where the memory was, from A0000h, while they are there
uint8_t pcS3Read(struct Pc* pc, unsigned at);
void pcS3Write(struct Pc* pc, unsigned at, unsigned size, uint32_t data);

#endif
