/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// The PC-98's mouse: a counter for each way it moves, read four bits at a time through an 8255, and an interrupt that comes at an
// even pace, whether it moves or not.
#include "pc98.h"

enum { HOLD = 0x80, DOWN = 0x40, UPPER = 0x20, SILENT = 0x10 };   // port 7FDDh's upper half

static unsigned pace(const struct Pc98Mouse* o) { return PC98_CLOCK_RATE / 120 << o->rate; }

void pc98MouseRun(struct Pc98* pc, uint64_t now) {
	struct Pc98Mouse* const o = &pc->m.mouse;
	if (now >= o->due) {
		o->due += (now - o->due) / pace(o) * pace(o) + pace(o);
		o->asking = 1;
	}
	if (i8255Output(&o->ppi, 2) & SILENT) {
		o->asking = 0;
	}
}
uint64_t pc98MouseNext(const struct Pc98* pc) {
	struct Pc98Mouse const* const o = &pc->m.mouse;
	return i8255Output(&o->ppi, 2) & SILENT ? UINT64_MAX : o->due;
}

bool pc98MouseIn(struct Pc98* pc, uint16_t port, uint8_t* data) {
	struct Pc98Mouse const* const o = &pc->m.mouse;
	if (port == 0xbfdb) {
		*data = o->rate;
		return true;
	}
	if ((port & ~6) != 0x7fd9) {
		return false;
	}
	unsigned const address = port >> 1 & 3;
	uint8_t const lines = i8255Output(&o->ppi, 2);
	uint8_t const count = (uint8_t) (lines & HOLD ? o->held : o->count)[lines & DOWN ? 1 : 0];
	uint8_t const buttons = (uint8_t) ((o->buttons & 1 ? 0 : 0x80) | (o->buttons & 2 ? 0 : 0x20) | 0x50);
	// (B and C have switches: the memory from 80000h on is there, and the processor isn't the V30)
	uint8_t const pins = address == 0 ? buttons | (lines & UPPER ? count >> 4 : count & 15) : address == 1 ? 0xff : 0xf8;
	*data = i8255Read(&o->ppi, address, pins);
	return true;
}

bool pc98MouseOut(struct Pc98* pc, uint16_t port, uint8_t data) {
	struct Pc98Mouse* const o = &pc->m.mouse;
	if (port == 0xbfdb) {
		o->rate = data & 3;
		o->due = 0;
		return true;
	}
	if ((port & ~6) != 0x7fd9) {
		return false;
	}
	bool const was = i8255Output(&o->ppi, 2) & HOLD;
	i8255Write(&o->ppi, port >> 1 & 3, data);
	if (!was && i8255Output(&o->ppi, 2) & HOLD) {
		for (unsigned n = 0; n < 2; n++) {
			o->held[n] = o->count[n];
			o->count[n] = 0;
		}
	}
	return true;
}

void pc98MousePower(struct Pc98* pc) { i8255Power(&pc->m.mouse.ppi); }

// (The counters have eight bits, and wouldn't tell a jump further than that from one back)
void pc98Mouse(struct Pc98* pc, int x, int y, uint8_t buttons) {
	struct Pc98Mouse* const o = &pc->m.mouse;
	int const by[2] = { x, y };
	for (unsigned n = 0; n < 2; n++) {
		int const sum = o->count[n] + (by[n] < -127 ? -127 : by[n] > 127 ? 127 : by[n]);
		o->count[n] = (int8_t) (sum < -127 ? -127 : sum > 127 ? 127 : sum);
	}
	o->buttons = buttons & 3;
}

void pc98MouseLoaded(struct Pc98* pc) {
	struct Pc98Mouse* const o = &pc->m.mouse;
	i8255Loaded(&o->ppi);
	o->rate &= 3;
	o->buttons &= 3;
	o->asking = o->asking != 0;
	o->due = o->due <= pc->m.clock + pace(o) ? o->due : 0;
}
