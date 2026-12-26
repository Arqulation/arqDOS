/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// Expanded memory by LIM's interface, version 4.0, as Ralf Brown's Interrupt List describes it. Four pages of 16 KB at D000h show parts of the
// memory past the first megabyte, which XMS lends from too: the board looks them up in PcXms.frame, as a card's registers would have them.
// Not there: functions 55h and 56h, other sets of registers, and VCPI.

#include "service.h"

#include <string.h>

enum { PAGES = 4, PAGE_KB = 16, FRAME = PC_EMS_FRAME >> 4 };
enum {
	E_HANDLE = 0x83, E_FUNCTION = 0x84, E_HANDLES = 0x85, E_CONTEXT = 0x86, E_NEVER = 0x87, E_FULL = 0x88, E_NONE = 0x89, E_LOGICAL = 0x8a,
	E_PHYSICAL = 0x8b, E_SAVED = 0x8d, E_NOT_SAVED = 0x8e, E_WHICH = 0x8f, E_KIND = 0x90, E_CANNOT = 0x91, E_OVERWRITTEN = 0x92,
	E_LENGTH = 0x93, E_INSIDE = 0x95, E_LONG = 0x96, E_OVERLAP = 0x97, E_TYPE = 0x98, E_SETS = 0x9c, E_NO_NAME = 0xa0, E_NAMED = 0xa1, E_WRAPS = 0xa2, E_ARRAY = 0xa3,
};

// Handle 0 is the system's, with no pages
static struct PcXmsBlock* block(struct Pc* pc, uint16_t handle) {
	return handle && handle <= PC_XMS_BLOCKS && pc->m.xms.blocks[handle - 1].used == PC_BLOCK_EMS ? &pc->m.xms.blocks[handle - 1] : NULL;
}
static bool isPage(const struct Pc* pc, unsigned page) { return !page || (page >= PC_HIGH_AREA / PAGE_KB && page < pc->ramSize >> 14); }

void pcEmsLoaded(struct Pc* pc) {
	struct PcXms* const x = &pc->m.xms;
	for (unsigned n = 0; n < PAGES * (1 + PC_XMS_BLOCKS); n++) {
		uint16_t* const page = n < PAGES ? &x->frame[n] : &x->saved[n / PAGES - 1][n % PAGES];
		*page = isPage(pc, *page) ? *page : 0;
	}
}

static uint8_t map(struct Pc* pc, uint16_t handle, unsigned physical, uint16_t logical) {
	struct PcXmsBlock const* const b = block(pc, handle);
	if (!b && handle) {
		return E_HANDLE;
	}
	if (physical >= PAGES) {
		return E_PHYSICAL;
	}
	if (logical != 0xffff && (!b || logical >= b->size / PAGE_KB)) {
		return E_LOGICAL;
	}
	pc->m.xms.frame[physical] = logical == 0xffff ? 0 : (uint16_t) (b->base / PAGE_KB + logical);
	return 0;
}

static uint8_t take(struct Pc* pc, unsigned pages) {
	uint32_t all;
	pcBlocksFree(pc, PAGE_KB, &all);
	unsigned n;
	if (pages > all / PAGE_KB) {
		return pages > (pc->ramSize >> 14) - PC_HIGH_AREA / PAGE_KB ? E_NEVER : E_FULL;
	}
	int const got = pcBlockTake(pc, pages * PAGE_KB, PAGE_KB, PC_BLOCK_EMS);
	if (got <= 0) {
		return got < 0 ? E_HANDLES : E_FULL;
	}
	n = (unsigned) got - 1;
	memset(pc->m.xms.names[n], 0, sizeof(pc->m.xms.names[n]));
	memset(pc->m.xms.saved[n], 0, sizeof(pc->m.xms.saved[n]));
	pc->m.xms.isSaved[n] = 0;
	DX = (uint16_t) got;
	return 0;
}

static uint8_t resize(struct Pc* pc, struct PcXmsBlock* b, unsigned pages) {
	uint32_t const was = b->base / PAGE_KB, had = b->size / PAGE_KB;
	bool const good = pcBlockResize(pc, b, pages * PAGE_KB, PAGE_KB);
	// (What shows of it goes where it went)
	for (unsigned n = 0; n < PAGES; n++) {
		uint16_t* const page = &pc->m.xms.frame[n];
		if (good && *page >= was && *page < was + had) {
			*page = *page - was < pages ? (uint16_t) (*page - was + b->base / PAGE_KB) : 0;
		}
	}
	BX = (uint16_t) (b->size / PAGE_KB);
	return good ? 0 : E_FULL;
}

static bool sameName(const struct Pc* pc, unsigned n, const uint8_t* name) { return !memcmp(pc->m.xms.names[n], name, 8); }
static uint8_t names(struct Pc* pc, bool directory) {
	struct PcXms* const x = &pc->m.xms;
	uint8_t given[8];
	static uint8_t const none[8];
	for (unsigned n = 0; n < 8 && AL == 1; n++) {
		given[n] = get8(pc, SEG(X86_DS), SI + n);
	}
	if (directory) {
		unsigned count = 1;
		for (unsigned n = 0; n < PC_XMS_BLOCKS; n++) {
			if (x->blocks[n].used != PC_BLOCK_EMS) {
				continue;
			}
			if (AL == 1 && sameName(pc, n, given)) {
				DX = (uint16_t) (n + 1);
				return memcmp(given, none, 8) ? 0 : E_NAMED;
			}
			for (unsigned i = 0; i < 10 && !AL; i++) {
				put8(pc, SEG(X86_ES), DI + count * 10 + i, i == 0 ? (uint8_t) (n + 1) : i == 1 ? 0 : x->names[n][i - 2]);
			}
			count++;
		}
		for (unsigned i = 0; i < 10 && !AL; i++) {
			put8(pc, SEG(X86_ES), DI + i, 0);
		}
		if (AL == 0) {
			AL = (uint8_t) count;
		} else if (AL == 2) {
			BX = PC_XMS_BLOCKS + 1;
		} else {
			return AL == 1 ? E_NO_NAME : E_WHICH;
		}
		return 0;
	}
	if (AL > 1) {
		return E_WHICH;
	}
	if (!block(pc, DX)) {
		return E_HANDLE;
	}
	for (unsigned n = 0; n < PC_XMS_BLOCKS && AL; n++) {
		if (x->blocks[n].used == PC_BLOCK_EMS && n + 1 != DX && memcmp(given, none, 8) && sameName(pc, n, given)) {
			return E_NAMED;
		}
	}
	for (unsigned n = 0; n < 8; n++) {
		if (AL) {
			x->names[DX - 1][n] = given[n];
		} else {
			put8(pc, SEG(X86_ES), DI + n, x->names[DX - 1][n]);
		}
	}
	return 0;
}

// One end of a move: where it starts
static uint8_t end(struct Pc* pc, unsigned at, uint32_t size, uint32_t* address) {
	uint8_t const type = get8(pc, SEG(X86_DS), SI + at);
	uint16_t const handle = get16(pc, SEG(X86_DS), SI + at + 1), offset = get16(pc, SEG(X86_DS), SI + at + 3), from = get16(pc, SEG(X86_DS), SI + at + 5);
	if (type > 1) {
		return E_TYPE;
	}
	if (!type) {
		*address = ((uint32_t) from << 4) + offset;
		return *address + size > 1 << 20 ? E_WRAPS : 0;
	}
	struct PcXmsBlock const* const b = block(pc, handle);
	if (!b) {
		return E_HANDLE;
	}
	if (offset >= PAGE_KB << 10) {
		return E_INSIDE;
	}
	if (from >= b->size / PAGE_KB) {
		return E_LOGICAL;
	}
	uint32_t const place = ((uint32_t) from << 14) + offset;
	*address = (b->base << 10) + place;
	return place + size > b->size << 10 ? E_LENGTH : 0;
}
static uint8_t move(struct Pc* pc) {
	uint32_t const size = get16(pc, SEG(X86_DS), SI) | (uint32_t) get16(pc, SEG(X86_DS), SI + 2u) << 16;
	uint32_t from, to;
	uint8_t error;
	if (AL > 1) {
		return E_WHICH;
	}
	if (size > 1 << 20) {
		return E_LONG;
	}
	if ((error = end(pc, 4, size, &from)) != 0 || (error = end(pc, 11, size, &to)) != 0) {
		return error;
	}
	bool const over = from < to + size && to < from + size && size;
	if (AL && over) {
		return E_OVERLAP;
	}
	for (uint32_t n = 0; n < size; n++) {
		uint32_t const at = !AL && from < to ? size - 1 - n : n;
		uint8_t const data = pcRead8(pc, from + at);
		if (AL) {
			pcWrite8(pc, from + at, pcRead8(pc, to + at));
		}
		pcWrite8(pc, to + at, data);
	}
	return over && from != to ? E_OVERWRITTEN : 0;
}

// The four registers, as programs keep them
static uint8_t maps(struct Pc* pc) {
	uint16_t next[PAGES];
	unsigned const how = AL;
	if (how > 3) {
		return E_WHICH;
	}
	if (how == 3) {
		AL = sizeof(next);
		return 0;
	}
	for (unsigned n = 0; n < PAGES && how; n++) {
		next[n] = get16(pc, SEG(X86_DS), SI + 2 * n);
		if (!isPage(pc, next[n])) {
			return E_ARRAY;
		}
	}
	for (unsigned n = 0; n < PAGES && how != 1; n++) {
		put16(pc, SEG(X86_ES), DI + 2 * n, pc->m.xms.frame[n]);
	}
	if (how) {
		memcpy(pc->m.xms.frame, next, sizeof(next));
	}
	return 0;
}
// Some of them: a count and segments give a count, and for each a segment and what shows there
static uint8_t someMaps(struct Pc* pc) {
	if (AL > 2) {
		return E_WHICH;
	}
	if (AL == 2) {
		AL = (uint8_t) (2 + 4 * BX);
		return BX > PAGES ? E_PHYSICAL : 0;
	}
	unsigned const count = get16(pc, SEG(X86_DS), SI), each = AL ? 4 : 2;
	if (count > PAGES) {
		return E_ARRAY;
	}
	uint16_t segments[PAGES], pages[PAGES] = { 0 };
	for (unsigned n = 0; n < count; n++) {
		segments[n] = get16(pc, SEG(X86_DS), SI + 2 + each * n);
		pages[n] = AL ? get16(pc, SEG(X86_DS), SI + 4 + each * n) : 0;
		if ((segments[n] - FRAME) & 0x3ff || (unsigned) (segments[n] - FRAME) >> 10 >= PAGES) {
			return AL ? E_ARRAY : E_PHYSICAL;
		}
		if (!isPage(pc, pages[n])) {
			return E_ARRAY;
		}
	}
	if (!AL) {
		put16(pc, SEG(X86_ES), DI, (uint16_t) count);
	}
	for (unsigned n = 0; n < count; n++) {
		uint16_t* const page = &pc->m.xms.frame[(segments[n] - FRAME) >> 10];
		if (AL) {
			*page = pages[n];
		} else {
			put16(pc, SEG(X86_ES), DI + 2 + 4 * n, segments[n]);
			put16(pc, SEG(X86_ES), DI + 4 + 4 * n, *page);
		}
	}
	return 0;
}

static uint8_t mapMany(struct Pc* pc) {
	if (AL > 1) {
		return E_WHICH;
	}
	for (unsigned n = 0; n < CX; n++) {
		uint16_t const logical = get16(pc, SEG(X86_DS), SI + 4 * n), where = get16(pc, SEG(X86_DS), SI + 4 * n + 2);
		unsigned const physical = !AL ? where : (where - FRAME) & 0x3ff ? PAGES : (unsigned) (uint16_t) (where - FRAME) >> 10;
		uint8_t const error = map(pc, DX, physical, logical);
		if (error) {
			return error;
		}
	}
	return 0;
}

static uint8_t attributes(struct Pc* pc) {
	if (AL > 2) {
		return E_WHICH;
	}
	if (AL != 2 && DX && !block(pc, DX)) {
		return E_HANDLE;
	}
	if (AL == 1) {
		return BL > 1 ? E_KIND : BL ? E_CANNOT : 0;
	}
	AL = 0;                          // (none outlives a restart)
	return 0;
}

static uint8_t call(struct Pc* pc) {
	struct PcXms* const x = &pc->m.xms;
	struct PcXmsBlock* const b = block(pc, DX);
	bool const known = b || !DX;
	unsigned const n = DX - 1u;
	switch (AH) {
	case 0x40: return 0;
	case 0x41: BX = FRAME; return 0;
	case 0x42: {
		uint32_t all;
		pcBlocksFree(pc, PAGE_KB, &all);
		BX = (uint16_t) (all / PAGE_KB);
		DX = (uint16_t) ((pc->ramSize >> 14) - PC_HIGH_AREA / PAGE_KB);
		return 0;
	}
	case 0x43: return BX ? take(pc, BX) : E_NONE;
	case 0x44: return map(pc, DX, AL, BX);
	case 0x45:
		if (!known) {
			return E_HANDLE;
		}
		if (b && x->isSaved[n]) {
			return E_CONTEXT;
		}
		for (unsigned i = 0; i < PAGES && b; i++) {
			uint32_t const page = x->frame[i];
			x->frame[i] = page >= b->base / PAGE_KB && page < (b->base + b->size) / PAGE_KB ? 0 : (uint16_t) page;
		}
		if (b) {
			b->used = 0;
		}
		return 0;
	case 0x46: AL = 0x40; return 0;
	case 0x47:
		if (!b || x->isSaved[n]) {
			return b ? E_SAVED : E_HANDLE;
		}
		memcpy(x->saved[n], x->frame, sizeof(x->frame));
		x->isSaved[n] = 1;
		return 0;
	case 0x48:
		if (!b || !x->isSaved[n]) {
			return b ? E_NOT_SAVED : E_HANDLE;
		}
		memcpy(x->frame, x->saved[n], sizeof(x->frame));
		x->isSaved[n] = 0;
		return 0;
	case 0x4b: case 0x4d: {
		unsigned count = 1;
		for (unsigned i = 0; i < PC_XMS_BLOCKS; i++) {
			if (x->blocks[i].used == PC_BLOCK_EMS) {
				if (AH == 0x4d) {
					put16(pc, SEG(X86_ES), DI + 4 * count, (uint16_t) (i + 1));
					put16(pc, SEG(X86_ES), DI + 4 * count + 2, (uint16_t) (x->blocks[i].size / PAGE_KB));
				}
				count++;
			}
		}
		if (AH == 0x4d) {
			put16(pc, SEG(X86_ES), DI, 0);
			put16(pc, SEG(X86_ES), DI + 2u, 0);
		}
		BX = (uint16_t) count;
		return 0;
	}
	case 0x4c: BX = b ? (uint16_t) (b->size / PAGE_KB) : 0; return known ? 0 : E_HANDLE;
	case 0x4e: return maps(pc);
	case 0x4f: return someMaps(pc);
	case 0x50: return mapMany(pc);
	case 0x51: return b ? resize(pc, b, BX) : E_HANDLE;
	case 0x52: return attributes(pc);
	case 0x53: return names(pc, false);
	case 0x54: return names(pc, true);
	case 0x57: return move(pc);
	case 0x58:
		for (unsigned i = 0; i < PAGES && !AL; i++) {
			put16(pc, SEG(X86_ES), DI + 4 * i, (uint16_t) (FRAME + (i << 10)));
			put16(pc, SEG(X86_ES), DI + 4 * i + 2, (uint16_t) i);
		}
		CX = AL > 1 ? CX : PAGES;
		return AL > 1 ? E_WHICH : 0;
	case 0x59:
		if (AL == 0) {
			static uint16_t const about[5] = { PAGE_KB << 6, 0, PAGES * 2, 0, 0 };
			for (unsigned i = 0; i < 5; i++) {
				put16(pc, SEG(X86_ES), DI + 2 * i, about[i]);
			}
			return 0;
		}
		if (AL > 1) {
			return E_WHICH;
		}
		AH = 0x42;
		return call(pc);
	case 0x5a: return AL > 1 ? E_WHICH : take(pc, BX);
	case 0x5b: return E_SETS;
	case 0x5c: return 0;
	default: return E_FUNCTION;
	}
}

void pcEms(struct Pc* pc) {
	pc->m.xms.asked = 1;
	AH = call(pc);
}
