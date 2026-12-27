/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The clocks of the Pentium's two pipes: the examples of Intel's optimization manual, and what its tables say of others

#include "x86.h"

#include <stdio.h>
#include <string.h>

static struct X86 cpu;
static uint8_t memory[1 << 20];
static uint64_t now, ending;
static uint32_t load(uint32_t at, unsigned n) {
	uint32_t data = 0;
	memcpy(&data, memory + (at & 0xfffff), n);
	return data;
}
static void store(uint32_t at, unsigned n, uint32_t data) { memcpy(memory + (at & 0xfffff), &data, n); }

#define x86 cpu
#define X86P_READ8(at) load(at, 1)
#define X86P_READ16(at) load(at, 2)
#define X86P_READ32(at) load(at, 4)
#define X86P_WRITE8(at, data) store(at, 1, data)
#define X86P_WRITE16(at, data) store(at, 2, data)
#define X86P_WRITE32(at, data) store(at, 4, data)
#define X86P_IN8(port) ((void) (port), 0xff)
#define X86P_IN16(port) ((void) (port), 0xffff)
#define X86P_IN32(port) ((void) (port), 0xffffffff)
#define X86P_OUT8(port, data) ((void) (port), (void) (data))
#define X86P_OUT16(port, data) ((void) (port), (void) (data))
#define X86P_OUT32(port, data) ((void) (port), (void) (data))
#define X86P_SPEND(n) (now += (n))
#define X86P_MORE (now < ending)
#define X86P_DOZE() (now = ending)
#define X86P_ERROR() 0x75
#define X86P_ACKNOWLEDGE() 0x20
#define X86P_TIME() now
#include "x86p.inc"
#include "x86e.inc"

static struct { const char* what; const uint8_t* code; unsigned size, count, clocks[2]; bool loops; } const all[] = {
	{ "two together", (uint8_t const[]) { 0xb8, 0x01, 0x00, 0x00, 0x00, 0xbb, 0x02, 0x00, 0x00, 0x00 }, 10, 2, { 1, 1 }, false },
	{ "one reads what the other writes", (uint8_t const[]) { 0xb8, 0x08, 0x00, 0x00, 0x00, 0x89, 0x45, 0x00 }, 8, 2, { 2, 2 }, false },
	{ "one writes what the other reads", (uint8_t const[]) { 0x89, 0xd8, 0x8b, 0x5d, 0x00 }, 5, 2, { 1, 1 }, false },
	{ "both write a register's halves", (uint8_t const[]) { 0xb0, 0x01, 0xb4, 0x00 }, 4, 2, { 2, 2 }, false },
	{ "two pushes", (uint8_t const[]) { 0x50, 0x53 }, 2, 2, { 1, 1 }, false },
	{ "two pops", (uint8_t const[]) { 0x58, 0x5b }, 2, 2, { 1, 1 }, false },
	{ "a push and a read by ESP", (uint8_t const[]) { 0x57, 0x8b, 0x1c, 0x24 }, 4, 2, { 2, 2 }, false },
	{ "two that read memory", (uint8_t const[]) { 0x03, 0x06, 0x03, 0x1f }, 4, 2, { 2, 2 }, false },
	{ "two that change it", (uint8_t const[]) { 0x01, 0x06, 0x01, 0x1f }, 4, 2, { 5, 5 }, false },
	{ "an address just made", (uint8_t const[]) { 0x01, 0xc6, 0x8b, 0x06 }, 4, 2, { 3, 3 }, false },
	{ "a stack just moved, pushed to", (uint8_t const[]) { 0x83, 0xec, 0x18, 0x53 }, 4, 2, { 3, 3 }, false },
	{ "a stack just moved, popped", (uint8_t const[]) { 0x89, 0xec, 0x5d }, 3, 2, { 3, 3 }, false },
	{ "two with carries", (uint8_t const[]) { 0x11, 0xd8, 0x11, 0xd1 }, 4, 2, { 2, 2 }, false },
	{ "a shift second", (uint8_t const[]) { 0xb8, 0x01, 0x00, 0x00, 0x00, 0xc1, 0xe3, 0x02 }, 8, 2, { 2, 2 }, false },
	{ "a shift first", (uint8_t const[]) { 0xc1, 0xe3, 0x02, 0xb8, 0x01, 0x00, 0x00, 0x00 }, 8, 2, { 1, 1 }, false },
	{ "a comparison and its jump", (uint8_t const[]) { 0x39, 0xd8, 0x74, 0x04 }, 4, 2, { 1, 1 }, false },
	{ "a jump first", (uint8_t const[]) { 0xeb, 0x00, 0xb8, 0x01, 0x00, 0x00, 0x00 }, 7, 2, { 2, 2 }, false },
	{ "one too long", (uint8_t const[]) { 0xc7, 0x05, 0x00, 0x00, 0x02, 0x00, 0x2b, 0x02, 0x00, 0x00, 0x40 }, 11, 2, { 2, 1 }, false },
	{ "a prefix first", (uint8_t const[]) { 0x66, 0x43, 0x40 }, 3, 2, { 2, 2 }, false },
	{ "a prefix second", (uint8_t const[]) { 0x40, 0x66, 0x43 }, 3, 2, { 3, 2 }, false },
	{ "a multiplication", (uint8_t const[]) { 0x0f, 0xaf, 0xc3 }, 3, 1, { 11, 10 }, false },
	{ "a division", (uint8_t const[]) { 0xbb, 0x03, 0x00, 0x00, 0x00, 0x31, 0xd2, 0xf7, 0xf3 }, 9, 3, { 42, 42 }, false },
	{ "extended", (uint8_t const[]) { 0x0f, 0xb6, 0xc3 }, 3, 1, { 4, 3 }, false },
	{ "a loop that waits", (uint8_t const[]) { 0xd9, 0x04, 0x86, 0xd8, 0x04, 0x87, 0xd9, 0x1c, 0x86, 0x48, 0x75, 0xf4 }, 12, 5, { 9, 9 }, true },
	{ "the same without", (uint8_t const[]) { 0xd9, 0x5c, 0x86, 0x04, 0xd9, 0x04, 0x86, 0xd8, 0x04, 0x87, 0x48, 0x75, 0xf3 }, 13, 5, { 7, 7 }, true },
	{ "sums one after another", (uint8_t const[]) { 0xd9, 0x06, 0xd8, 0x07, 0xd8, 0x07, 0xd9, 0x1e }, 8, 4, { 10, 10 }, false },
	{ "a sum and an exchange", (uint8_t const[]) { 0xd9, 0xe8, 0xd9, 0xe8, 0xd8, 0x07, 0xd9, 0xc9, 0xb8, 0x01, 0x00, 0x00, 0x00, 0xbb, 0x01, 0x00, 0x00, 0x00 }, 18, 6, { 6, 6 }, false },
	{ "two products", (uint8_t const[]) { 0xd8, 0x0e, 0xd9, 0xc9, 0xd8, 0x0f }, 6, 3, { 3, 3 }, false },
	{ "a division with others meanwhile", (uint8_t const[]) { 0xde, 0xf9, 0x40, 0x43, 0x40, 0x43, 0x40, 0x43, 0x40, 0x43, 0x40, 0x43, 0x40, 0x43, 0x40, 0x43, 0x40, 0x43, 0x40, 0x43, 0x40, 0x43, 0x40, 0x43, 0x40, 0x43, 0x40, 0x43, 0x40, 0x43, 0x40, 0x43, 0x40, 0x43, 0x40, 0x43, 0x40, 0x43, 0x40, 0x43, 0xd9, 0x1e }, 42, 40, { 41, 41 }, false },
	{ "a comparison looked at", (uint8_t const[]) { 0xd8, 0x16, 0xdf, 0xe0 }, 4, 2, { 6, 6 }, false },
	{ "an address just made for a load", (uint8_t const[]) { 0x83, 0xc6, 0x04, 0xd9, 0x06 }, 5, 2, { 3, 3 }, false },
	{ "two MMX", (uint8_t const[]) { 0x0f, 0xfc, 0xc1, 0x0f, 0xf8, 0xd3 }, 6, 2, { 0, 1 }, false },
	{ "two MMX that shift", (uint8_t const[]) { 0x0f, 0xf1, 0xc1, 0x0f, 0x60, 0xd3 }, 6, 2, { 0, 2 }, false },
	{ "two MMX that multiply", (uint8_t const[]) { 0x0f, 0xd5, 0xc1, 0x0f, 0xe5, 0xd3 }, 6, 2, { 0, 2 }, false },
	{ "one MMX needs the other", (uint8_t const[]) { 0x0f, 0xfc, 0xc1, 0x0f, 0xf8, 0xd0 }, 6, 2, { 0, 2 }, false },
	{ "MMX with memory second", (uint8_t const[]) { 0x0f, 0xfc, 0xc1, 0x0f, 0x6f, 0x16 }, 6, 2, { 0, 2 }, false },
	{ "MMX with memory first", (uint8_t const[]) { 0x0f, 0x6f, 0x16, 0x0f, 0xfc, 0xc1 }, 6, 2, { 0, 1 }, false },
	{ "a product that is waited for", (uint8_t const[]) { 0x0f, 0xd5, 0xc1, 0x0f, 0xfd, 0xc2 }, 6, 2, { 0, 4 }, false },
	{ "a store of what was just made", (uint8_t const[]) { 0x0f, 0xfc, 0xc1, 0x0f, 0x7f, 0x06 }, 6, 2, { 0, 3 }, false },
	{ "an integer and MMX", (uint8_t const[]) { 0x40, 0x0f, 0xfc, 0xc1 }, 4, 2, { 0, 1 }, false },
	{ "MMX and an integer", (uint8_t const[]) { 0x0f, 0xfc, 0xc1, 0x40 }, 4, 2, { 0, 1 }, false },
	{ "MMX with memory and an integer", (uint8_t const[]) { 0x0f, 0x6f, 0x06, 0x40 }, 4, 2, { 0, 2 }, false },
	{ "EMMS", (uint8_t const[]) { 0x0f, 0x77, 0x40 }, 3, 2, { 0, 2 }, false },
	{ "many moved", (uint8_t const[]) { 0xb9, 0x64, 0x00, 0x00, 0x00, 0xf3, 0xa5 }, 7, 2, { 114, 114 }, false },
	{ "many stored", (uint8_t const[]) { 0xb9, 0x64, 0x00, 0x00, 0x00, 0xf3, 0xab }, 7, 2, { 110, 110 }, false },
};

int main(void) {
	unsigned wrong = 0;
	for (unsigned n = 0; n < sizeof(all) / sizeof(all[0]); n++) {
		for (unsigned mmx = 0; mmx < 2; mmx++) {
			if (!all[n].clocks[mmx]) {
				continue;                // (it isn't one the plain Pentium has)
			}
			memset(memory, 0, sizeof(memory));
			memcpy(memory + 0x10000, all[n].code, all[n].size);
			x86ePower(mmx ? X86_PENTIUM_MMX : X86_PENTIUM);
			for (unsigned s = 0; s < 6; s++) {
				x86.base[s] = 0;
				x86.limit[s] = 0xffffffff;
				x86.rights[s] |= X86_BIG;
			}
			static uint32_t const r[8] = { 100, 1, 0, 1, 0x38000, 0x30000, 0x20000, 0x28000 };
			memcpy(x86.r, r, sizeof(r));
			x86.ip = 0x10000;
			now = 0;
			ending = 1u << 30;
			if (all[n].loops) {
				x87Push_(x87Load_(x87OpenSingle_(0x3f800000)));
			}
			uint64_t before = 0;
			// (Of a loop, once round when it has gone round a few times)
			unsigned const count = all[n].loops ? 4 * all[n].count : all[n].count;
			for (unsigned i = 0; i < count; i++) {
				before = all[n].loops && i == count - all[n].count ? now : before;
				x86eStep_();
			}
			if (now - before != all[n].clocks[mmx]) {
				printf("pipestest: %s: %u clocks and not %u%s\n", all[n].what, (unsigned) (now - before), all[n].clocks[mmx], mmx ? ", with MMX" : "");
				wrong++;
			}
		}
	}
	printf("pipestest: %s\n", wrong ? "FAILED" : "the clocks are Intel's");
	return wrong != 0;
}
