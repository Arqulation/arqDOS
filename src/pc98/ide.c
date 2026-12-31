/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The IDE connector inside, by the notes on ports 430h to 74Eh: the PC/AT's registers at even addresses, and in the place of a master and a slave
// two whole connectors, which port 432h chooses between. The first has the hard disk and the second the CD-ROM drive, as in the machines that had
// one inside, if they are there.

#include "pc98.h"

static bool isThere(const struct Pc98* pc) { return pc->hard && !pc->m.ide; }
static bool isCd(const struct Pc98* pc) { return pc->cd && pc->m.ide; }

void pc98IdePower(struct Pc98* pc) {
	pc->m.hard.due = INT64_MAX;
	if (pc->hard) {
		ataPower(pc->hard, &pc->m.hard);
	}
	pc->m.cd.due = INT64_MAX;
	if (pc->cd) {
		pc->cd->second = PC98_CLOCK_RATE;
		pc->cd->speed = 8;
		pc->cd->heard = -1;
		pc->cd->bcd = 1;
		pc->cd->name = "NEC     CD-ROM DRIVE    1.0 ";   // (NEC's driver takes no other)
		atapiPower(pc->cd, &pc->m.cd);
	}
}
void pc98GiveCd(struct Pc98* pc, struct Disc* disc) {
	if (pc->cd) {
		atapiInsert(pc->cd, &pc->m.cd, disc);
	}
}
void pc98IdeLoaded(struct Pc98* pc) {
	pc->m.ide &= 1;
	if (pc->hard) {
		ataLoaded(pc->hard, &pc->m.hard);
	} else {
		pc->m.hard.due = INT64_MAX;
	}
	if (pc->cd) {
		atapiLoaded(pc->cd, &pc->m.cd, pc->cd->disc);
	} else {
		pc->m.cd.due = INT64_MAX;
		pc->m.cd.audio = 0;
	}
}
void pc98IdeRun(struct Pc98* pc, uint64_t to) {
	while (pc->hard && pc->m.hard.due <= (int64_t) to) {
		ataHappen(pc->hard, &pc->m.hard, NULL, (int64_t) to);
	}
	while (pc->cd && pc->m.cd.due <= (int64_t) to) {
		atapiHappen(pc->cd, &pc->m.cd, pc->m.cd.due);
	}
}
uint64_t pc98IdeNext(const struct Pc98* pc) {
	uint64_t const hard = pc->hard ? (uint64_t) pc->m.hard.due : UINT64_MAX, cd = pc->cd ? (uint64_t) pc->m.cd.due : UINT64_MAX;
	return hard < cd ? hard : cd;
}
bool pc98IdeInterrupt(const struct Pc98* pc) { return (pc->hard && ataIrq(&pc->m.hard)) || (pc->cd && atapiIrq(&pc->m.cd)); }

// (With nothing there nothing holds the lines up, and the last has a resistor to ground, so none is busy)
bool pc98IdeIn(struct Pc98* pc, uint16_t port, unsigned n, uint64_t now, uint16_t* data) {
	struct Ata* const a = &pc->m.hard;
	struct Atapi* const cd = &pc->m.cd;
	bool const two = port == 0x640 && n == 2;
	switch (port) {
	case 0x430: case 0x432: *data = pc->m.ide; return true;
	case 0x640: case 0x642: case 0x644: case 0x646: case 0x648: case 0x64a: case 0x64c: case 0x64e:
		*data = isThere(pc) ? ataRead(pc->hard, a, NULL, (port - 0x640) >> 1, (int64_t) now)
			: isCd(pc) ? atapiRead(pc->cd, cd, (port - 0x640) >> 1, (int64_t) now) : two ? 0x7f7f : 0x7f;
		return true;
	case 0x74c: *data = isThere(pc) ? ataState(pc->hard, a, (int64_t) now) : isCd(pc) ? atapiState(cd) : 0x7f; return true;
	case 0x74e: {
		uint8_t const head = isCd(pc) ? cd->drive : a->head;
		*data = isThere(pc) || isCd(pc) ? (uint16_t) (0x40 | (~head & 15) << 2 | (head & 16 ? 1 : 2)) : 0x7f;
		return true;
	}
	default: return false;
	}
}
bool pc98IdeOut(struct Pc98* pc, uint16_t port, uint64_t now, uint16_t data) {
	switch (port) {
	case 0x430: return true;
	case 0x432:
		if (!(data & 0xfe)) {        // (80h only comes before a look, and 11h and 21h, from the self-test, choose neither: it looks for the hard disk next)
			pc->m.ide = data & 1;
		}
		return true;
	case 0x640: case 0x642: case 0x644: case 0x646: case 0x648: case 0x64a: case 0x64c: case 0x64e:
		if (isThere(pc)) {
			ataWrite(pc->hard, &pc->m.hard, NULL, (port - 0x640) >> 1, data, (int64_t) now);
		} else if (isCd(pc)) {
			if (port == 0x640) {         // (a packet, which can be about the music)
				pc98SoundRun(pc, now);
			}
			atapiWrite(pc->cd, &pc->m.cd, (port - 0x640) >> 1, data, (int64_t) now);
		}
		return true;
	case 0x74c:
		if (isThere(pc)) {
			ataControl(pc->hard, &pc->m.hard, (uint8_t) data, (int64_t) now);
		} else if (isCd(pc)) {
			atapiControl(pc->cd, &pc->m.cd, (uint8_t) data, (int64_t) now);
		}
		return true;
	default: return false;
	}
}
