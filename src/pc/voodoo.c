/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The PCI bus, from its specification 2.1 (the first way to its configuration, ports 0CF8h and 0CFCh) and what the Interrupt List has of its
// BIOS's services, with a host bridge and 3Dfx's Voodoo Graphics (Arqulators' vdp/sst1). The other cards aren't on it.
#include "pc.h"
#include "over.h"
#include "service.h"

#include <stdlib.h>
#include <string.h>

enum { BRIDGE = 0, SLOT = 12, BASE = 0xd0 };   // the devices' numbers, and where the BIOS puts the card: D0000000h

// The card's clocks are 220 to 63 of the crystal's
static uint64_t cardTime(uint64_t now) { return arqScale(now, 220, 63); }
static uint64_t crystalTime(uint64_t at) { return arqScaleUp(at, 63, 220); }
static struct Sst1Memory memoryOf(struct Pc* pc) {
	uint32_t const at = pcVoodooMemory(pc);
	return (struct Sst1Memory) { pc->ram + at, pc->touched + (at >> PC_PAGE), pc->voodooPicture };
}

bool pcVoodoo(struct Pc* pc, bool wanted) {
	wanted = wanted && pcVramSize(pc);
	if (wanted == (pc->voodooSize != 0)) {
		return true;
	}
	pcVoodooSettle(pc);
	pcBoardEnd(pc);
	uint32_t const had = pcVoodooMemory(pc), size = had + (wanted ? SST1_MEMORY : 0);
	uint8_t* const ram = realloc(pc->ram, size);
	if (!ram) {
		return false;
	}
	pc->ram = ram;
	uint8_t* const touched = realloc(pc->touched, size >> PC_PAGE);
	if (!touched) {
		return false;
	}
	pc->touched = touched;
	memset(touched, 0xff, size >> PC_PAGE);
	memset(pc->places, 0, sizeof(pc->places));
	if (wanted) {
		memset(ram + had, 0, SST1_MEMORY);
	}
	free(pc->voodooPicture);
	pc->voodooPicture = wanted ? calloc(SST1_WIDTH * SST1_HEIGHT, sizeof(uint32_t)) : NULL;
	pc->voodooSize = wanted ? SST1_MEMORY : 0;
	return true;
}
void pcVoodooSettle(struct Pc* pc) { sst1Settle(&pc->m.voodoo.card); }
void pcVoodooThread(struct Pc* pc, bool wanted) {
	pcVoodooSettle(pc);
	sst1Thread(wanted);
}
void pcVoodooPower(struct Pc* pc) {
	struct PcVoodoo* const v = &pc->m.voodoo;
	memset(v, 0, sizeof(*v));
	v->there = pc->voodooSize && pc->m.processor >= PC_80486 && pcHasVga(pc);
	if (!pc->voodooSize) {
		return;
	}
	struct Sst1Memory const m = memoryOf(pc);
	sst1Power(&v->card, &m);
	sst1SetConfig(&v->card, 0x10, 4, (uint32_t) BASE << 24);
	sst1SetConfig(&v->card, 0x04, 1, 2);
}
void pcVoodooLoaded(struct Pc* pc) {
	struct PcVoodoo* const v = &pc->m.voodoo;
	v->there = v->there && pc->voodooSize;
	memset(v->reserved, 0, sizeof(v->reserved));
	if (v->there) {
		struct Sst1Memory const m = memoryOf(pc);
		sst1Loaded(&v->card, &m);
	}
}
void pcVoodooRun(struct Pc* pc, uint64_t now) {
	if (pc->m.voodoo.there) {
		struct Sst1Memory const m = memoryOf(pc);
		sst1Run(&pc->m.voodoo.card, &m, cardTime(now));
	}
}
uint32_t pcVoodooRead(struct Pc* pc, uint32_t at, unsigned bytes, uint64_t* now) {
	struct Sst1Memory const m = memoryOf(pc);
	uint64_t const from = cardTime(*now);
	uint64_t to = from;
	uint32_t const data = sst1Read(&pc->m.voodoo.card, &m, at, bytes, &to);
	*now = to > from ? crystalTime(to) : *now;
	return data;
}
void pcVoodooWrite(struct Pc* pc, uint32_t at, unsigned bytes, uint32_t data, uint64_t* now) {
	struct Sst1Memory const m = memoryOf(pc);
	uint64_t const from = cardTime(*now);
	uint64_t to = from;
	sst1Write(&pc->m.voodoo.card, &m, at, bytes, data, &to);
	*now = to > from ? crystalTime(to) : *now;
}
uint64_t pcVoodooSynced(const struct Pc* pc) { return crystalTime(pc->m.voodoo.card.synced); }
uint32_t pcVoodooPeriod(const struct Pc* pc) { return (uint32_t) crystalTime(pc->m.voodoo.card.period); }
void pcVoodooShow(struct Pc* pc) {
	unsigned const width = sst1Width(&pc->m.voodoo.card), height = sst1Height(&pc->m.voodoo.card);
	sst1Shown(&pc->m.voodoo.card);
	pc->width = width;
	pc->height = height;
	pc->shownAs = 0;
	for (unsigned y = 0; y < height; y++) {
		memcpy(pc->picture + (size_t) y * width, pc->voodooPicture + (size_t) y * SST1_WIDTH, width * sizeof(uint32_t));
	}
}

// --- The configuration

static uint32_t config(struct Pc* pc, unsigned device, unsigned at, uint64_t now) {
	if (device == SLOT) {
		return sst1Config(&pc->m.voodoo.card, cardTime(now), at);
	}
	if (device != BRIDGE) {
		return 0xffffffff;
	}
	switch (at & 0xfc) {
	case 0x00: return 0x122d8086;    // Intel's of the first Pentium boards with this bus
	case 0x04: return 0x02000006;
	case 0x08: return 0x06000001;
	default: return 0;
	}
}
static void setConfig(struct Pc* pc, unsigned device, unsigned at, unsigned bytes, uint32_t data) {
	if (device == SLOT) {
		sst1SetConfig(&pc->m.voodoo.card, at, bytes, data);
	}
}
// The device the address is of, or one that isn't there
static unsigned deviceOf(uint32_t address) { return address >> 31 && !(address & 0x7fff0700) ? address >> 11 & 31 : 31; }
uint8_t pcPciIn(struct Pc* pc, unsigned port, uint64_t now) {
	uint32_t const address = pc->m.voodoo.address;
	uint32_t const all = port & 4 ? config(pc, deviceOf(address), address & 0xfc, now) : address;
	return (uint8_t) (all >> (port & 3) * 8);
}
void pcPciOut(struct Pc* pc, unsigned port, uint8_t data) {
	uint32_t* const address = &pc->m.voodoo.address;
	unsigned const up = (port & 3) * 8;
	if (port & 4) {
		setConfig(pc, deviceOf(*address), (*address & 0xfc) | (port & 3), 1, data);
	} else {
		*address = ((*address & ~(0xffu << up)) | (uint32_t) data << up) & 0x80fffffc;
	}
}

void pcPciService(struct Pc* pc) {
	uint32_t* const r = pc->m.cpu.r;
	unsigned const device = BH || BL & 7 ? 31 : BL >> 3, at = DI & 0xff;
	static uint8_t const devices[2] = { BRIDGE, SLOT };
	uint8_t failed = 0;
	switch (AL) {
	case 0x01:
		r[X86_DX] = 0x20494350;      // "PCI "
		AL = 1;
		BX = 0x0210;
		CL = 0;
		break;
	case 0x02: case 0x03: {
		unsigned left = SI;
		failed = 0x86;
		for (unsigned n = 0; n < 2 && failed; n++) {
			bool const it = AL == 2 ? config(pc, devices[n], 0, pc->m.clock) == ((uint32_t) CX << 16 | DX) : config(pc, devices[n], 8, pc->m.clock) >> 8 == (r[X86_CX] & 0xffffff);
			if (it && !left--) {
				BX = (uint16_t) (devices[n] << 3);
				failed = 0;
			}
		}
		break;
	}
	case 0x08: case 0x09: case 0x0a: {
		unsigned const n = 1u << (AL - 8);
		if (at & (n - 1)) {
			failed = 0x87;
			break;
		}
		uint32_t const data = config(pc, device, at, pc->m.clock) >> (at & 3) * 8;
		if (n == 1) {
			CL = (uint8_t) data;
		} else if (n == 2) {
			CX = (uint16_t) data;
		} else {
			r[X86_CX] = data;
		}
		break;
	}
	case 0x0b: case 0x0c: case 0x0d: {
		unsigned const n = 1u << (AL - 11);
		if (at & (n - 1)) {
			failed = 0x87;
			break;
		}
		setConfig(pc, device, at, n, n == 1 ? CL : n == 2 ? CX : r[X86_CX]);
		break;
	}
	default: failed = 0x81; break;
	}
	AH = failed;
	setFlag(pc, X86_CF, failed != 0);
}
