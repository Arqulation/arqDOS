/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// The memory past the first megabyte: the BIOS's calls for it, and an XMS 2.0 driver, by the interface Ralf Brown's Interrupt
// List describes. The driver takes the memory when a program first asks where it is; until then the BIOS says it's free.

#include "service.h"

#include <string.h>

enum {
	X_NONE = 0x80, X_NO_HIGH = 0x90, X_HIGH_USED = 0x91, X_HIGH_FREE = 0x93, X_LINE_ON = 0x94, X_FULL = 0xa0, X_HANDLES = 0xa1, X_HANDLE = 0xa2,
	X_FROM = 0xa3, X_FROM_AT = 0xa4, X_TO = 0xa5, X_TO_AT = 0xa6, X_LENGTH = 0xa7, X_UNLOCKED = 0xaa, X_LOCKED = 0xab, X_LOCKS = 0xac,
	X_LESS_UPPER = 0xb0, X_NO_UPPER = 0xb1, X_UPPER = 0xb2,
};

// In KB; 0 with an 8088, which can't reach it
static uint32_t extended(const struct Pc* pc) { return pc->m.processor == PC_8088 ? 0 : (pc->ramSize >> 10) - 1024; }

void pcXmsStart(struct Pc* pc) {
	memset(&pc->m.xms, 0, sizeof(pc->m.xms));
	pc->m.xms.noEms = pc->noEms;
	pc->m.gate.a20 = 0;
}

void pcXmsLoaded(struct Pc* pc) {
	struct PcXms* const x = &pc->m.xms;
	uint32_t const end = pc->ramSize >> 10;
	for (unsigned n = 0; n < PC_XMS_BLOCKS; n++) {
		struct PcXmsBlock* const b = &x->blocks[n];
		if (!b->used || b->base < PC_HIGH_AREA || b->base > end || b->size > end - b->base) {
			memset(b, 0, sizeof(*b));
		}
		b->used = b->used <= PC_BLOCK_EMS ? b->used : PC_BLOCK_XMS;
		if (b->used == PC_BLOCK_EMS) {
			b->base &= ~15u;
			b->size &= ~15u;
		}
	}
	uint32_t at = PC_UPPER >> 4;
	for (unsigned n = 0; n < PC_UPPER_BLOCKS; n++) {
		uint32_t const from = x->upper[n].segment, size = x->upper[n].size;
		if (!size || from < at || from + size > (PC_UPPER + PC_UPPER_SIZE) >> 4) {
			memset(&x->upper[n], 0, sizeof(x->upper[n]) * (PC_UPPER_BLOCKS - n));
			break;
		}
		at = from + size;
	}
	pcEmsLoaded(pc);
}

static struct PcXmsBlock* block(struct Pc* pc, uint16_t handle) {
	return handle && handle <= PC_XMS_BLOCKS && pc->m.xms.blocks[handle - 1].used == PC_BLOCK_XMS ? &pc->m.xms.blocks[handle - 1] : NULL;
}

// The free memory from a place on: where it starts, and its size, 0 past the last
static uint32_t gap(const struct Pc* pc, uint32_t* at) {
	uint32_t const end = pc->ramSize >> 10;
	for (;;) {
		uint32_t next = end;
		bool moved = false;
		for (unsigned n = 0; n < PC_XMS_BLOCKS; n++) {
			struct PcXmsBlock const* const b = &pc->m.xms.blocks[n];
			if (b->used && b->size && *at >= b->base && *at < b->base + b->size) {
				*at = b->base + b->size;
				moved = true;
			} else if (b->used && b->size && b->base > *at && b->base < next) {
				next = b->base;
			}
		}
		if (!moved) {
			return *at < end ? next - *at : 0;
		}
	}
}
static bool room(const struct Pc* pc, uint32_t size, uint32_t align, uint32_t* at) {
	uint32_t free;
	*at = PC_HIGH_AREA;
	if (!size) {
		return true;
	}
	while ((free = gap(pc, at)) != 0) {
		uint32_t const lost = -*at & (align - 1);
		if (free >= lost && free - lost >= size) {
			*at += lost;
			return true;
		}
		*at += free;
	}
	return false;
}

static void copy(struct Pc* pc, uint32_t from, uint32_t to, uint32_t size) {
	bool const down = from < to;
	for (uint32_t n = 0; n < size; n++) {
		uint32_t const at = down ? size - 1 - n : n;
		pcWrite8(pc, to + at, pcRead8(pc, from + at));
	}
}

// One end of a move: a block and a place in it, or with no handle a segment and offset
static uint8_t end(struct Pc* pc, unsigned at, uint32_t size, uint8_t badHandle, uint32_t* address) {
	uint16_t const handle = get16(pc, SEG(X86_DS), SI + at);
	uint16_t const low = get16(pc, SEG(X86_DS), SI + at + 2), high = get16(pc, SEG(X86_DS), SI + at + 4);
	if (!handle) {
		*address = ((uint32_t) high << 4) + low;
		return *address + (uint64_t) size > 0x10fff0 ? (uint8_t) (badHandle + 1) : 0;
	}
	struct PcXmsBlock const* const b = block(pc, handle);
	uint32_t const offset = low | (uint32_t) high << 16;
	if (!b) {
		return badHandle;
	}
	if ((uint64_t) offset + size > (uint64_t) b->size << 10) {
		return badHandle + 1;
	}
	*address = (b->base << 10) + offset;
	return 0;
}
static uint8_t move(struct Pc* pc) {
	uint32_t const size = get16(pc, SEG(X86_DS), SI) | (uint32_t) get16(pc, SEG(X86_DS), SI + 2u) << 16;
	uint32_t from, to;
	uint8_t error;
	if (size & 1) {
		return X_LENGTH;
	}
	if ((error = end(pc, 4, size, X_FROM, &from)) != 0 || (error = end(pc, 10, size, X_TO, &to)) != 0) {
		return error;
	}
	copy(pc, from, to, size);
	return 0;
}

// What is free, in one piece and in all, counted in whole units of so many KB
uint32_t pcBlocksFree(const struct Pc* pc, uint32_t unit, uint32_t* all) {
	uint32_t at = PC_HIGH_AREA, most = 0, free;
	*all = 0;
	while ((free = gap(pc, &at)) != 0) {
		uint32_t const lost = -at & (unit - 1), whole = free > lost ? (free - lost) & ~(unit - 1) : 0;
		most = whole > most ? whole : most;
		*all += whole;
		at += free;
	}
	return most;
}
// A new block's handle; 0 without the room, -1 without a handle
int pcBlockTake(struct Pc* pc, uint32_t size, uint32_t align, uint8_t use) {
	struct PcXms* const x = &pc->m.xms;
	uint32_t at;
	for (unsigned n = 0; n < PC_XMS_BLOCKS; n++) {
		if (!x->blocks[n].used) {
			if (!room(pc, size, align, &at)) {
				return 0;
			}
			x->blocks[n] = (struct PcXmsBlock) { .base = at, .size = size, .used = use };
			return (int) n + 1;
		}
	}
	return -1;
}
bool pcBlockResize(struct Pc* pc, struct PcXmsBlock* b, uint32_t size, uint32_t align) {
	uint32_t const was = b->size;
	uint32_t at = b->base + was;
	if (size > was && (!was || at == pc->ramSize >> 10 || gap(pc, &at) < size - was || at != b->base + was)) {
		uint8_t const use = b->used;
		b->used = 0;                 // (its own memory may be part of the new place)
		bool const found = room(pc, size, align, &at);
		b->used = use;
		if (!found) {
			return false;
		}
		copy(pc, b->base << 10, at << 10, was << 10);
		b->base = at;
	}
	b->size = size;
	return true;
}

// Upper memory: as many paragraphs as DX says, and none less
static uint8_t takeUpper(struct Pc* pc) {
	struct PcXms* const x = &pc->m.xms;
	uint32_t at = PC_UPPER >> 4, most = 0;
	unsigned n = 0;
	for (;; n++) {
		bool const last = n == PC_UPPER_BLOCKS || !x->upper[n].size;
		uint32_t const free = (last ? (PC_UPPER + PC_UPPER_SIZE) >> 4 : x->upper[n].segment) - at;
		most = free > most ? free : most;
		if (DX && free >= DX && !x->upper[PC_UPPER_BLOCKS - 1].size) {
			memmove(&x->upper[n + 1], &x->upper[n], sizeof(x->upper[0]) * (PC_UPPER_BLOCKS - 1 - n));
			x->upper[n].segment = BX = (uint16_t) at;
			x->upper[n].size = DX;
			return 0;
		}
		if (last) {
			break;
		}
		at = x->upper[n].segment + x->upper[n].size;
	}
	DX = (uint16_t) most;
	return most ? X_LESS_UPPER : X_NO_UPPER;
}
static uint8_t freeUpper(struct Pc* pc) {
	struct PcXms* const x = &pc->m.xms;
	for (unsigned n = 0; n < PC_UPPER_BLOCKS; n++) {
		if (x->upper[n].size && x->upper[n].segment == DX) {
			memmove(&x->upper[n], &x->upper[n + 1], sizeof(x->upper[0]) * (PC_UPPER_BLOCKS - 1 - n));
			memset(&x->upper[PC_UPPER_BLOCKS - 1], 0, sizeof(x->upper[0]));
			return 0;
		}
	}
	return X_UPPER;
}

static uint8_t line(struct Pc* pc) {
	pc->m.gate.a20 = pc->m.xms.global || pc->m.xms.local;
	return pc->m.gate.a20 ? X_LINE_ON : 0;
}

void pcXms(struct Pc* pc) {
	struct PcXms* const x = &pc->m.xms;
	struct PcXmsBlock* const b = block(pc, DX);
	uint8_t error = 0;
	bool const answers = AH == 0x0c || AH == 0x0e || AH == 0x10;   // in BX
	switch (AH) {
	case 0x00:
		AX = 0x0200;
		BX = 0x0100;
		DX = 1;
		return;
	case 0x01:
		error = x->high ? X_HIGH_USED : 0;
		x->high = 1;
		break;
	case 0x02:
		error = x->high ? 0 : X_HIGH_FREE;
		x->high = 0;
		break;
	case 0x03: x->global = 1; line(pc); break;
	case 0x04: x->global = 0; error = line(pc); break;
	case 0x05: x->local += x->local < 0xffff; line(pc); break;
	case 0x06: x->local -= x->local > 0; error = line(pc); break;
	case 0x07:
		AX = pc->m.gate.a20;
		BL = 0;
		return;
	case 0x08: {
		uint32_t all;
		AX = (uint16_t) pcBlocksFree(pc, 1, &all);
		DX = (uint16_t) all;
		BL = all ? 0 : X_FULL;
		return;
	}
	case 0x09: {
		int const n = pcBlockTake(pc, DX, 1, PC_BLOCK_XMS);
		error = n < 0 ? X_HANDLES : n ? 0 : X_FULL;
		DX = n > 0 ? (uint16_t) n : DX;
		break;
	}
	case 0x0a:
		error = !b ? X_HANDLE : b->locks ? X_LOCKED : 0;
		if (!error) {
			b->used = 0;
		}
		break;
	case 0x0b: error = move(pc); break;
	case 0x0c:
		error = !b ? X_HANDLE : b->locks == 0xff ? X_LOCKS : 0;
		if (!error) {
			b->locks++;
			BX = (uint16_t) (b->base << 10);
			DX = (uint16_t) (b->base >> 6);
		}
		break;
	case 0x0d:
		error = !b ? X_HANDLE : !b->locks ? X_UNLOCKED : 0;
		if (!error) {
			b->locks--;
		}
		break;
	case 0x0e:
		error = b ? 0 : X_HANDLE;
		if (b) {
			unsigned left = 0;
			for (unsigned n = 0; n < PC_XMS_BLOCKS; n++) {
				left += !x->blocks[n].used;
			}
			BX = (uint16_t) (b->locks << 8 | left);
			DX = (uint16_t) b->size;
		}
		break;
	case 0x0f: error = !b ? X_HANDLE : b->locks ? X_LOCKED : pcBlockResize(pc, b, BX, 1) ? 0 : X_FULL; break;
	case 0x10: error = takeUpper(pc); break;
	case 0x11: error = freeUpper(pc); break;
	default: error = X_NONE; break;
	}
	AX = !error;
	if (error || !answers) {
		BL = error;                  // (some programs look at it alone, so that it's 0 without one)
	}
}

void pcMultiplex(struct Pc* pc) {
	if (!pcHasDrivers(pc) || AH != 0x43) {
		return;                      // (nobody answers)
	}
	if (AL == 0x00) {
		AL = 0x80;
	} else if (AL == 0x10) {
		pc->m.xms.asked = 1;
		setSegment(pc, X86_ES, PC_ROM >> 4);
		BX = PC_SERVICES + PC_XMS * PC_SERVICE_SIZE;
	}
}

// INT 15h's: true if it was one of these
bool pcExtendedMemory(struct Pc* pc) {
	if (pc->m.processor == PC_8088 || (AH != 0x87 && AH != 0x88)) {
		return false;
	}
	if (AH == 0x88) {
		AX = pc->m.xms.asked ? 0 : (uint16_t) extended(pc);
		setFlag(pc, X86_CF, false);
		return true;
	}
	// The source's descriptor and the destination's are the third and fourth of the caller's table
	uint32_t const size = CX * 2u;
	uint32_t at[2];
	bool good = CX <= 0x8000;
	for (unsigned n = 0; n < 2; n++) {
		uint32_t const d = SI + 0x10u + 8 * n;
		good = good && (!size || get16(pc, SEG(X86_ES), d) >= size - 1);
		at[n] = get16(pc, SEG(X86_ES), d + 2) | (uint32_t) get8(pc, SEG(X86_ES), d + 4) << 16;
	}
	if (good) {
		for (uint32_t n = 0; n < size; n++) {
			pcWrite8(pc, (at[1] + n) & 0xffffff, pcRead8(pc, (at[0] + n) & 0xffffff));
		}
	}
	AH = good ? 0 : 2;
	setFlag(pc, X86_CF, !good);
	setFlag(pc, X86_ZF, good);
	return true;
}
