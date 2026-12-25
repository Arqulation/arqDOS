/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQ_DOS_PC_H
#define ARQ_DOS_PC_H

// The PC: its memory, its clock and what is on its buses. Everything runs from one clock, the PC's own
// 14.318 MHz crystal, and nothing is taken from the host's, so the same inputs always give the same frames.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
	// A frame until there is a video card to say: the CGA's 262 lines of 912 clocks, 59.92 a second
	PC_FRAME_CLOCKS = 912 * 262,
	PC_WIDTH = 640, PC_HEIGHT = 200,
	PC_SOUND_RATE = 48000,
	PC_SAMPLES_MOST = 1024,          // more than a frame has
	PC_PAGE = 12,                    // what is kept of the memory's changes: pages of 4 KB
	PC_PLACES = 8,                   // the states kept track of, for running ahead
	PC_RAM_LEAST = 64 << 10, PC_RAM_MOST = 64 << 20,
};
// The crystal is 315/22 MHz exactly
#define PC_CLOCK_RATE (315000000.0 / 22)

// What a save state has besides the memory: flat, with nothing in it that points outside
struct PcState {
	uint64_t clock;                  // since power-on
	uint64_t frameEnd;               // the clock the running frame ends at
	uint64_t samples;                // sound samples given since power-on
};

struct Pc {
	struct PcState m;
	uint8_t* ram;
	uint32_t ramSize;
	// The host's side, in no state
	uint8_t* touched;                // for each page a bit for each place: written since that state was made or loaded
	struct { const void* at; uint32_t mark; } places[PC_PLACES];
	uint32_t marks;
	uint32_t picture[PC_WIDTH * PC_HEIGHT];
	int16_t sound[PC_SAMPLES_MOST * 2];
	unsigned soundCount;             // the last frame's
};

// The memory allocated, a whole number of pages between the least and the most; false without room for it
bool pcCreate(struct Pc* pc, uint32_t ramSize);
void pcDestroy(struct Pc* pc);
void pcPower(struct Pc* pc);
void pcRunFrame(struct Pc* pc);

// Memory by its physical address; outside the RAM reads are ones, as on an empty bus. Every write to the RAM goes
// through pcTouch, or a state for running ahead would miss it.
static inline void pcTouch(struct Pc* pc, uint32_t address) { pc->touched[address >> PC_PAGE] = 0xff; }
static inline uint8_t pcRead8(const struct Pc* pc, uint32_t address) { return address < pc->ramSize ? pc->ram[address] : 0xff; }
static inline void pcWrite8(struct Pc* pc, uint32_t address, uint8_t data) {
	if (address < pc->ramSize) {
		pc->ram[address] = data;
		pcTouch(pc, address);
	}
}

size_t pcStateSize(const struct Pc* pc);
void pcSaveState(struct Pc* pc, uint8_t* out);
// The same, for running ahead: into a place that has one of these before, only the pages written since are copied, and
// only what was written after it is put back when it's loaded. The state is a whole one, but for a number in it that others
// have as 0.
void pcSaveQuick(struct Pc* pc, uint8_t* out);
// False, and nothing changed, for a state that isn't this machine's
bool pcLoadState(struct Pc* pc, const uint8_t* in, size_t size);

#ifdef __cplusplus
}
#endif

#endif
