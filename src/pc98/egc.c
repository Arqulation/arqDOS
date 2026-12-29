/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// NEC's EGC, which stands between the processor and the four planes: what is read goes through a shifter, to come out as many dots further on
// as the program wants, and is put together with what is there and with a pattern or a colour, by any of the 256 ways to do that with three.
//
// The shifter is taken as a row of dots for each plane: a read (or, from the processor, a write) puts its dots in at one end but for the
// first ones up to the source's place, and takes out as many as the next word of the destination wants. The notes on its ports don't say
// how it works inside. They have the mask's ones as the dots that stay when a colour is chosen, and the mask as 0 without one; but then
// programs write FFFFh for all of the dots to change, so its ones are those that do.
//
// Not here: what the graphics controller draws, which goes by the GRCG's rules still.
#include "pc98.h"
#include <string.h>

enum { PLANES, SOURCES, OPERATION, FRONT, MASK, BACK, SHIFT, LENGTH };           // ports 4A0h to 4AEh
enum { NOT_COMPARED = 0x2000, FROM_PROCESSOR = 0x400, LOAD_READ = 0x100, LOAD_WRITTEN = 0x200 };   // the operation's

static void restart(struct Pc98Egc* e) {
	e->count = 0;
	e->skip = e->regs[SHIFT] & 15;
	e->to = e->regs[SHIFT] >> 4 & 15;
	e->left = (uint16_t) ((e->regs[LENGTH] & 0xfff) + 1);
}

void pc98EgcPower(struct Pc98* pc) {
	struct Pc98Egc* const e = &pc->m.egc;
	e->regs[PLANES] = 0xfff0;
	e->regs[MASK] = 0xffff;
	e->regs[LENGTH] = 15;
	e->valid = 0xffff;
	restart(e);
}

void pc98EgcOut(struct Pc98* pc, uint16_t port, uint8_t data) {
	struct Pc98Egc* const e = &pc->m.egc;
	unsigned const n = port >> 1 & 7;
	e->regs[n] = port & 1 ? (uint16_t) ((e->regs[n] & 0xff) | data << 8) : (uint16_t) ((e->regs[n] & 0xff00) | data);
	if (n >= SHIFT) {
		restart(e);
	}
}

// A word's (or byte's) dots with the first of them in the top bit, and back
static uint16_t ordered(uint16_t data, unsigned width, bool down) {
	uint16_t is = width == 16 ? (uint16_t) (data << 8 | data >> 8) : (uint16_t) (data & 0xff);
	if (down) {
		uint16_t turned = 0;
		for (unsigned n = 0; n < width; n++) {
			turned = (uint16_t) (turned << 1 | (is >> n & 1));
		}
		is = turned;
	}
	return is;
}
static uint16_t unordered(uint16_t is, unsigned width, bool down) {
	uint16_t const turned = down ? ordered(width == 16 ? (uint16_t) (is << 8 | is >> 8) : is, width, true) : is;
	return width == 16 ? (uint16_t) (turned << 8 | turned >> 8) : turned;
}

// In with four planes' dots, and out with the next ones, to e->out and e->valid
static void shift(struct Pc98Egc* e, const uint16_t data[4], unsigned width) {
	bool const down = e->regs[SHIFT] & 0x1000;
	unsigned const lost = e->skip < width ? e->skip : width, more = width - lost;
	e->skip = (uint8_t) (e->skip - lost);
	if (e->count + more > 48) {
		e->count = 0;                // (more than the shifter could have; only a program gone wrong asks for it)
	}
	for (unsigned n = 0; n < 4; n++) {
		uint64_t const dots = ordered(data[n], width, down) & ((1u << more) - 1);
		e->dots[n] = e->dots[n] << more | dots;
	}
	e->count = (uint8_t) (e->count + more);
	e->valid = 0;
	if (e->to >= width) {
		e->to = (uint8_t) (e->to - width);
		return;
	}
	unsigned const room = width - e->to, takes = e->left < room ? e->left : room;
	if (e->count < takes) {
		return;
	}
	unsigned const up = room - takes;
	uint16_t const ones = (uint16_t) ((1u << takes) - 1);
	e->count = (uint8_t) (e->count - takes);
	for (unsigned n = 0; n < 4; n++) {
		e->out[n] = unordered((uint16_t) ((e->dots[n] >> e->count & ones) << up), width, down);
	}
	e->valid = unordered((uint16_t) (ones << up), width, down);
	e->to = 0;
	e->left = (uint16_t) (e->left - takes);
	if (!e->left) {
		restart(e);
	}
}

static uint16_t get(const uint8_t* p, unsigned width) { return width == 16 ? (uint16_t) (p[0] | p[1] << 8) : p[0]; }

uint16_t pc98EgcRead(struct Pc98* pc, uint32_t address, unsigned width) {
	struct Pc98Egc* const e = &pc->m.egc;
	unsigned const at = address & (PC98_PLANE - 1);
	uint16_t const how = e->regs[OPERATION];
	uint16_t is[4], differ = 0;
	for (unsigned n = 0; n < 4; n++) {
		is[n] = get(pc->planes[pc->m.video.drawn][n] + at, width);
		differ |= (uint16_t) (is[n] ^ (e->regs[FRONT] >> n & 1 ? 0xffff : 0));
	}
	if ((how & 0x300) == LOAD_READ) {
		memcpy(e->pattern, is, sizeof(is));
	}
	if (!(how & FROM_PROCESSOR)) {
		shift(e, is, width);
	}
	return how & NOT_COMPARED ? is[e->regs[SOURCES] >> 8 & 3] : (uint16_t) ~differ;
}

static uint16_t together(uint8_t code, uint16_t s, uint16_t d, uint16_t p) {
	uint16_t is = 0;
	for (unsigned n = 0; n < 8; n++) {
		if (code >> n & 1) {
			is |= (uint16_t) ((n & 4 ? s : ~s) & (n & 2 ? d : ~d) & (n & 1 ? p : ~p));
		}
	}
	return is;
}

void pc98EgcWrite(struct Pc98* pc, uint32_t address, uint16_t data, unsigned width) {
	struct Pc98Egc* const e = &pc->m.egc;
	unsigned const at = address & (PC98_PLANE - 1);
	uint16_t const how = e->regs[OPERATION];
	if (how & FROM_PROCESSOR) {
		shift(e, (uint16_t[4]) { data, data, data, data }, width);
	}
	uint16_t const mask = (uint16_t) ((e->regs[SOURCES] & 0x6000 ? ~e->regs[MASK] : e->regs[MASK]) & e->valid);
	for (unsigned n = 0; n < 4; n++) {
		uint8_t* const p = pc->planes[pc->m.video.drawn][n] + at;
		uint16_t const was = get(p, width);
		uint16_t const color = e->regs[SOURCES] & 0x4000 ? e->regs[FRONT] : e->regs[BACK];
		if ((how & 0x300) == LOAD_WRITTEN) {
			e->pattern[n] = was;
		}
		uint16_t const pattern = e->regs[SOURCES] & 0x6000 ? (color >> n & 1 ? 0xffff : 0) : e->pattern[n];
		uint16_t is = data;
		if (how & 0x1000) {
			is = pattern;
		} else if (how & 0x800) {
			is = together((uint8_t) how, e->out[n], was, pattern);
		}
		if (!(e->regs[PLANES] >> n & 1)) {
			is = (uint16_t) ((was & ~mask) | (is & mask));
			p[0] = (uint8_t) is;
			if (width == 16) {
				p[1] = (uint8_t) (is >> 8);
			}
		}
	}
}

void pc98EgcLoaded(struct Pc98* pc) {
	struct Pc98Egc* const e = &pc->m.egc;
	e->count = e->count <= 48 ? e->count : 0;
	e->skip &= 15;
	e->to &= 15;
	e->left = e->left && e->left <= 4096 ? e->left : 1;
}
