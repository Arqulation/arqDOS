/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "pc.h"
#include "service.h"

#include <stdlib.h>
#include <stddef.h>
#include <string.h>

// What the states have: the memory, the disk's changes, the EGA's picture, the memory for the modes of more, the Gravis Ultrasound's and the Voodoo's
static uint32_t stored(const struct Pc* pc) { return pcVoodooMemory(pc) + pc->voodooSize; }

bool pcCreate(struct Pc* pc, uint32_t ramSize) {
	memset(pc, 0, sizeof(*pc));
	pcBoardEnd(pc);
	if (ramSize < PC_RAM_LEAST || ramSize > PC_RAM_MOST || ramSize & ((1u << PC_PAGE) - 1)) {
		return false;
	}
	pc->ramSize = ramSize;
	pc->ram = calloc(1, stored(pc));
	pc->touched = malloc(stored(pc) >> PC_PAGE);
	if (!pc->ram || !pc->touched) {
		pcDestroy(pc);
		return false;
	}
	pcServiceRom(pc->rom);
	pcCardRom(pc->cardRom);
	pcDiskLoaded(pc);
	pcPower(pc);
	return true;
}

void pcDestroy(struct Pc* pc) {
	pcVoodooSettle(pc);
	pcDiskForget(pc);
	pcBoardEnd(pc);
	free(pc->ram);
	free(pc->touched);
	free(pc->voodooPicture);
	pc->voodooPicture = NULL;
	pc->voodooSize = 0;
	pc->ram = pc->touched = NULL;
	pc->ramSize = 0;
}

void pcPower(struct Pc* pc) {
	pcVoodooSettle(pc);
	memset(&pc->m, 0, sizeof(pc->m));
	pcBoardForget(pc);
	memset(pc->ram, 0, pc->ramSize);
	memset(pc->ram + pcDrawn(pc), 0, PC_EGA_DRAWN_SIZE + pcVramSize(pc) + pcGusSize(pc));
	memset(pc->touched, 0xff, stored(pc) >> PC_PAGE);
	memset(pc->picture, 0, sizeof(pc->picture));
	pc->shownAs = 0;
	pc->soundCount = pc->cardHeard.count = pc->cardHeard.mixed = pc->gusHeard.count = pc->gusHeard.mixed = pc->midiHeard.count = pc->midiHeard.mixed = 0;
	pc->width = PC_WIDTH;
	pc->height = PC_HEIGHT;
	pc->m.processor = pc->processor < PC_PROCESSORS ? pc->processor : PC_8088;
	pc->m.card = pc->card < PC_CARDS ? pc->card : PC_CARD_CGA;
	pcModelRom(pc);
	pcCdPower(pc);
	pcFloppyPower(pc);
	pcBoardPower(pc);
}

void pcRunFrame(struct Pc* pc) {
	struct PcState* const m = &pc->m;
	// A frame ends a line after the card's vertical sync, while those come steadily, so that each has a whole picture
	uint32_t const shortest = pc->ownRate ? PC_FRAME_CLOCKS / 2 : PC_FRAME_CLOCKS * 3 / 4;
	uint64_t const least = m->frameEnd + shortest, most = m->frameEnd + PC_FRAME_CLOCKS * 5 / 4;
	// (The Hercules's 50 pictures a second never are, either)
	// (The Voodoo's are what is seen when it has the monitor)
	bool const voodoo = m->voodoo.there && sst1Shows(&m->voodoo.card);
	bool const ega = pcHasEga(pc), steady = voodoo ? pcVoodooPeriod(pc) > shortest && pcVoodooPeriod(pc) < PC_FRAME_CLOCKS * 5 / 4 : ega ? m->ega.steady : !pcHasHerc(pc) && m->cga.steady;
	uint32_t const period = voodoo ? pcVoodooPeriod(pc) : ega ? m->ega.period : PC_FRAME_CLOCKS;
	uint64_t end = (voodoo ? pcVoodooSynced(pc) : ega ? m->ega.synced : m->cga.synced) + 912;
	if (end < least) {
		end += (least - end + period - 1) / period * period;
	}
	// (After a change of mode the two may be out of step: longer frames until they aren't. The VGA's 70 pictures a second are
	// only steady when they are asked for: else frames of the usual length have the last whole one, as few displays could show them all)
	pc->frameClocks = steady ? period : PC_FRAME_CLOCKS;
	m->frameEnd = !steady ? m->frameEnd + PC_FRAME_CLOCKS : end <= most ? end : most;
	pc->soundCount = pc->cardHeard.count = pc->cardHeard.mixed = pc->gusHeard.count = pc->gusHeard.mixed = pc->midiHeard.count = pc->midiHeard.mixed = 0;
	pcBoardRun(pc, m->frameEnd);
	pcCdMix(pc);
	if (m->voodoo.there && sst1Shows(&m->voodoo.card)) {
		pcVoodooShow(pc);
	}
}

// --- Save states: a header, struct PcState and the memory

enum { STATE_MAGIC = 0x534f4441, STATE_VERSION = 33 };   // "ADOS"

struct Header {
	uint32_t magic, version, ramSize;   // (and in its lowest bit, whether there's a Voodoo's memory too)
	uint32_t mark;                   // which quick state it is, 0 for any other
};
static uint32_t sizeMark(const struct Pc* pc) { return pc->ramSize | (pc->voodooSize != 0); }
enum { MEMORY_AT = sizeof(struct Header) + sizeof(struct PcState) };

size_t pcStateSize(const struct Pc* pc) { return MEMORY_AT + stored(pc); }

static void saveRest(const struct Pc* pc, uint8_t* out, uint32_t mark) {
	struct Header const header = { STATE_MAGIC, STATE_VERSION, sizeMark(pc), mark };
	memcpy(out, &header, sizeof(header));
	memcpy(out + sizeof(header), &pc->m, sizeof(pc->m));
	// (The count of a sync that is over is 16 or, once loaded, 0, which is the same)
	uint8_t* const counts[2] = { out + sizeof(header) + offsetof(struct PcState, cga.crtc.vsyncCount), out + sizeof(header) + offsetof(struct PcState, herc.crtc.vsyncCount) };
	*counts[0] &= 15;
	*counts[1] &= 15;
}

// A frame may end without a whole picture of its own where the card gives fewer than there are frames, or none in step with them, and has the last
// one then. Which that was isn't in a state, so it is kept beside the last one made: with run-ahead it would be one from after it
static void keepPicture(struct Pc* pc) {
	struct PcState const* const m = &pc->m;
	bool const each = m->ega.vga || (!pcHasEga(pc) && !pcHasHerc(pc) && m->cga.steady);   // (the EGA seems so as it is switched on, too)
	pc->beforeAt = each ? 0 : m->clock;
	if (!each) {
		pc->beforeWidth = pc->width;
		pc->beforeHeight = pc->height;
		memcpy(pc->before, pc->picture, (size_t) pc->width * pc->height * sizeof(*pc->picture));
	}
}
static void takePicture(struct Pc* pc) {
	if (pc->beforeAt && pc->beforeAt == pc->m.clock) {
		pc->width = pc->beforeWidth;
		pc->height = pc->beforeHeight;
		pc->shownAs = 0;
		memcpy(pc->picture, pc->before, (size_t) pc->width * pc->height * sizeof(*pc->picture));
	}
}

void pcSaveState(struct Pc* pc, uint8_t* out) {
	pcVoodooSettle(pc);
	keepPicture(pc);
	saveRest(pc, out, 0);
	memcpy(out + MEMORY_AT, pc->ram, stored(pc));
}

// The place whose quick state is still at this address, or -1
static int placeOf(const struct Pc* pc, const uint8_t* at) {
	for (int i = 0; i < PC_PLACES; i++) {
		if (pc->places[i].at == at && pc->places[i].mark) {
			struct Header header;
			memcpy(&header, at, sizeof(header));
			return header.magic == STATE_MAGIC && header.version == STATE_VERSION && header.ramSize == sizeMark(pc) &&
				header.mark == pc->places[i].mark ? i : -1;
		}
	}
	return -1;
}

void pcSaveQuick(struct Pc* pc, uint8_t* out) {
	pcVoodooSettle(pc);
	keepPicture(pc);
	int place = placeOf(pc, out);
	bool const known = place >= 0;
	if (!known) {
		place = (int) (pc->marks % PC_PLACES);
		for (int i = 0; i < PC_PLACES; i++) {
			if (pc->places[i].at == out) {
				place = i;
			}
		}
	}
	uint8_t const bit = (uint8_t) (1u << place);
	for (uint32_t n = 0; n < stored(pc) >> PC_PAGE; n++) {
		if (!known || (pc->touched[n] & bit)) {
			memcpy(out + MEMORY_AT + ((size_t) n << PC_PAGE), pc->ram + ((size_t) n << PC_PAGE), 1u << PC_PAGE);
			pc->touched[n] &= (uint8_t) ~bit;
		}
	}
	pc->marks = pc->marks + 1 ? pc->marks + 1 : 1;
	pc->places[place].at = out;
	pc->places[place].mark = pc->marks;
	saveRest(pc, out, pc->marks);
	pcBoardMark(pc);
}

// A made-up state's numbers brought into the range the machine gives them; one it saved itself is unchanged
static void loaded(struct Pc* pc) {
	struct PcState* const m = &pc->m;
	m->frameEnd &= UINT64_MAX >> 8;
	// (The longest instruction is a repeated one's 65,535 words, less than this)
	if (m->clock < m->frameEnd || m->clock - m->frameEnd > 1u << 23) {
		m->clock = m->frameEnd;
	}
	m->card = m->card < PC_CARDS ? m->card : PC_CARD_CGA;
	m->processor = m->processor < PC_PROCESSORS ? m->processor : PC_8088;
	pcModelRom(pc);
	m->fraction %= PC_FRACTIONS;
	m->delay = m->delay < m->clock + (UINT64_C(315) << 32) / 22 ? m->delay : 0;
	m->reserved = 0;
	m->slave.how &= PC_SLAVE_STEP | PC_SLAVE_FOURTH | PC_SLAVE_ISR | PC_SLAVE_TAKEN;
	pcBoardLoaded(pc);
	pcDosLoaded(pc);
	pcXmsLoaded(pc);
	pcMouseLoaded(pc);
	pcCdLoaded(pc);
	pcFloppyLoaded(pc);
}

bool pcLoadState(struct Pc* pc, const uint8_t* in, size_t size) {
	struct Header header;
	if (size < pcStateSize(pc)) {
		return false;
	}
	memcpy(&header, in, sizeof(header));
	if (header.magic != STATE_MAGIC || header.version != STATE_VERSION || header.ramSize != sizeMark(pc)) {
		return false;
	}
	pcVoodooSettle(pc);
	memcpy(&pc->m, in + sizeof(header), sizeof(pc->m));
	loaded(pc);
	takePicture(pc);
	int const place = placeOf(pc, in);
	if (place < 0) {
		memcpy(pc->ram, in + MEMORY_AT, stored(pc));
		pcBoardForget(pc);
		memset(pc->touched, 0xff, stored(pc) >> PC_PAGE);
		pcDiskLoaded(pc);
		if (pcHasHerc(pc)) {
			pcHercPicture(pc);
		}
		return true;
	}
	uint8_t const bit = (uint8_t) (1u << place);
	for (uint32_t n = 0; n < stored(pc) >> PC_PAGE; n++) {
		if (pc->touched[n] & bit) {
			uint8_t* const to = pc->ram + ((size_t) n << PC_PAGE);
			uint8_t const* const from = in + MEMORY_AT + ((size_t) n << PC_PAGE);
			if (n < pc->ramSize >> PC_PAGE && pc->code && pc->code[n] && memcmp(to, from, 1u << PC_PAGE)) {
				pcBoardPage(pc, n);
			}
			memcpy(to, from, 1u << PC_PAGE);
			pc->touched[n] = (uint8_t) ~bit;   // (changed for every other place)
		}
	}
	pcBoardMark(pc);
	return true;
}

void pcHeardMix(struct Pc* pc, struct PcHeard* heard) {
	for (; heard->mixed < heard->count && heard->mixed < pc->soundCount; heard->mixed++) {
		for (unsigned n = heard->mixed * 2; n < heard->mixed * 2 + 2; n++) {
			int32_t const all = pc->sound[n] + heard->samples[n];
			pc->sound[n] = (int16_t) (all > 32767 ? 32767 : all < -32768 ? -32768 : all);
		}
	}
}
