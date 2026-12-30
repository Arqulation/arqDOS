/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "pc98.h"

#include <stdlib.h>
#include <string.h>

bool pc98Create(struct Pc98* pc, uint32_t ramSize, const struct Pc98Roms* roms) {
	*pc = (struct Pc98) { .ramSize = ramSize, .roms = roms };
	pc->ram = calloc(1, ramSize);
	pc98FloppyCreate(pc);
	return pc->ram;
}

void pc98Destroy(struct Pc98* pc) {
	pc98BoardEnd(pc);
	free(pc->ram);
	pc->ram = NULL;
}

// (The memory switches have a battery, and so have the characters that a program can make: the self-test keeps a mark of its own there)
void pc98Power(struct Pc98* pc) {
	uint8_t switches[PC98_TEXT_SIZE - PC98_SWITCHES];
	memcpy(switches, pc->text + PC98_SWITCHES, sizeof(switches));
	memset(pc->ram, 0, pc->ramSize);
	pc98BoardForget(pc);
	memset(pc->text, 0, sizeof(pc->text));
	memset(pc->planes, 0, sizeof(pc->planes));
	memset(pc->deep, 0, sizeof(pc->deep));
	memcpy(pc->text + PC98_SWITCHES, switches, sizeof(switches));
	// (The switches have a battery too, once the self-test has set them: the second one's bit 4 makes the number of its ones odd. Later
	// self-tests also keep them in what would be a character of a program's own, 5601h, and take them back from there each time)
	uint8_t* const second[2] = { &pc->switches[0][1], &pc->ownFont[1][32 + 16 + 1] };
	for (unsigned n = 0; n < 2; n++) {
		if (__builtin_popcount(*second[n]) & 1) {
			uint8_t const is = (uint8_t) ((*second[n] & 0x6f) | (pc->fast ? 0 : 0x80));
			*second[n] = (uint8_t) (is | (__builtin_popcount(is) & 1 ? 0 : 0x10));
		}
	}
	pc->m = (struct Pc98State) { .processor = pc->processor, .frameEnd = PC98_FRAME_CLOCKS };
	pc98FloppyPower(pc);
	pc98EgcPower(pc);
	pc98SoundPower(pc);
	pc98BoardPower(pc);
	pc98VideoPower(pc);
	pc98IdePower(pc);
}

void pc98RunFrame(struct Pc98* pc) {
	pc->heard.count = 0;
	pc98BoardRun(pc, pc->m.frameEnd);
	pc->m.frameEnd += PC98_FRAME_CLOCKS;
	unsigned const height = pc->m.video.text.across && pc98Lines(&pc->m.video) > PC98_HEIGHT ? PC98_TALLEST : PC98_HEIGHT;
	if (height != pc->height) {
		memset(pc->picture + PC98_WIDTH * PC98_HEIGHT, 0, sizeof(*pc->picture) * PC98_WIDTH * (PC98_TALLEST - PC98_HEIGHT));
		for (unsigned y = PC98_HEIGHT; y < PC98_TALLEST; y++) {
			pc->drawn[y].known = false;
		}
		pc->height = height;
	}
}

void pc98Key(struct Pc98* pc, uint8_t code, bool down) {
	struct Pc98Keyboard* const k = &pc->m.keyboard;
	code &= 0x7f;
	uint8_t const bit = (uint8_t) (1u << (code & 7));
	if (!(k->down[code >> 3] & bit) == !down || k->count == sizeof(k->codes)) {
		return;
	}
	k->down[code >> 3] ^= bit;
	k->codes[k->count++] = (uint8_t) (code | (down ? 0 : 0x80));
}

// --- Save states: a header, the machine and its memories as they are

enum { STATE_MAGIC = 0x38395141, STATE_VERSION = 6 };
struct Header { uint32_t magic, version, ramSize, size; };
_Static_assert(offsetof(struct Pc98, switches) - offsetof(struct Pc98, text) - PC98_SWITCHES + 24 == PC98_BATTERY, "what has a battery is in one piece");
enum { MEMORIES = offsetof(struct Pc98, switches) + 24 - offsetof(struct Pc98, planes) };   // from the planes to the switches

size_t pc98StateSize(const struct Pc98* pc) { return sizeof(struct Header) + sizeof(pc->m) + MEMORIES + pc->ramSize; }

void pc98SaveState(const struct Pc98* pc, uint8_t* out) {
	struct Header const header = { STATE_MAGIC, STATE_VERSION, pc->ramSize, (uint32_t) pc98StateSize(pc) };
	memcpy(out, &header, sizeof(header));
	out += sizeof(header);
	memcpy(out, &pc->m, sizeof(pc->m));
	out += sizeof(pc->m);
	memcpy(out, pc->planes, MEMORIES);
	memcpy(out + MEMORIES, pc->ram, pc->ramSize);
}

bool pc98LoadState(struct Pc98* pc, const uint8_t* in, size_t size) {
	struct Header header;
	if (size < pc98StateSize(pc)) {
		return false;
	}
	memcpy(&header, in, sizeof(header));
	if (header.magic != STATE_MAGIC || header.version != STATE_VERSION || header.ramSize != pc->ramSize || header.size != pc98StateSize(pc)) {
		return false;
	}
	in += sizeof(header);
	memcpy(&pc->m, in, sizeof(pc->m));
	in += sizeof(pc->m);
	memcpy(pc->planes, in, MEMORIES);
	in += MEMORIES;
	// (What is compiled stays where the memory is the same)
	for (uint32_t at = 0; at < pc->ramSize && pc->code; at += 4096) {
		if (pc->code[at >> 12] && memcmp(pc->ram + at, in + at, 4096)) {
			pc98BoardWrote(pc, at, 4096);
		}
	}
	memcpy(pc->ram, in, pc->ramSize);
	pc98BoardLoaded(pc);
	pc98VideoLoaded(pc);
	pc98FloppyLoaded(pc);
	pc98SoundLoaded(pc);
	pc98MouseLoaded(pc);
	pc98IdeLoaded(pc);
	pc98EgcLoaded(pc);
	return true;
}
