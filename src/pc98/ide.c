/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The IDE connector inside, by the notes on ports 430h to 74Eh: the PC/AT's registers at even addresses, and in the place of a master and a slave
// two whole connectors, which port 432h chooses between. The first has the hard disk, if there is one, and nothing is on the second.

#include "pc98.h"

static bool isThere(const struct Pc98* pc) { return pc->hard && !pc->m.ide; }

void pc98IdePower(struct Pc98* pc) {
	pc->m.hard.due = INT64_MAX;
	if (pc->hard) {
		ataPower(pc->hard, &pc->m.hard);
	}
}
void pc98IdeLoaded(struct Pc98* pc) {
	pc->m.ide &= 1;
	if (pc->hard) {
		ataLoaded(pc->hard, &pc->m.hard);
	} else {
		pc->m.hard.due = INT64_MAX;
	}
}
void pc98IdeRun(struct Pc98* pc, uint64_t to) {
	while (pc->hard && pc->m.hard.due <= (int64_t) to) {
		ataHappen(pc->hard, &pc->m.hard, NULL, (int64_t) to);
	}
}
uint64_t pc98IdeNext(const struct Pc98* pc) { return pc->hard ? (uint64_t) pc->m.hard.due : UINT64_MAX; }
bool pc98IdeInterrupt(const struct Pc98* pc) { return pc->hard && ataIrq(&pc->m.hard); }

// (With nothing there nothing holds the lines up, and the last has a resistor to ground, so none is busy)
bool pc98IdeIn(struct Pc98* pc, uint16_t port, unsigned n, uint64_t now, uint16_t* data) {
	struct Ata* const a = &pc->m.hard;
	bool const two = port == 0x640 && n == 2;
	switch (port) {
	case 0x430: case 0x432: *data = pc->m.ide; return true;
	case 0x640: case 0x642: case 0x644: case 0x646: case 0x648: case 0x64a: case 0x64c: case 0x64e:
		*data = isThere(pc) ? ataRead(pc->hard, a, NULL, (port - 0x640) >> 1, (int64_t) now) : two ? 0x7f7f : 0x7f;
		return true;
	case 0x74c: *data = isThere(pc) ? ataState(pc->hard, a, (int64_t) now) : 0x7f; return true;
	case 0x74e: *data = isThere(pc) ? (uint16_t) (0x40 | (~a->head & 15) << 2 | (a->head & 16 ? 1 : 2)) : 0x7f; return true;
	default: return false;
	}
}
bool pc98IdeOut(struct Pc98* pc, uint16_t port, uint64_t now, uint16_t data) {
	switch (port) {
	case 0x430: return true;
	case 0x432:
		if (!(data & 0x80)) {        // (80h only comes before a look)
			pc->m.ide = data & 1;
		}
		return true;
	case 0x640: case 0x642: case 0x644: case 0x646: case 0x648: case 0x64a: case 0x64c: case 0x64e:
		if (isThere(pc)) {
			ataWrite(pc->hard, &pc->m.hard, NULL, (port - 0x640) >> 1, data, (int64_t) now);
		}
		return true;
	case 0x74c:
		if (isThere(pc)) {
			ataControl(pc->hard, &pc->m.hard, (uint8_t) data, (int64_t) now);
		}
		return true;
	default: return false;
	}
}
