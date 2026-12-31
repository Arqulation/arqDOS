/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// Writes to the VGA's memory in the PC: a program (vgawrites.asm) does them all over it, and with the recompiler all is as without it, frame by frame.

#include "pc/pc.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint8_t const program[] = {
	0xb8, 0x13, 0x00, 0xcd, 0x10, 0x68, 0x00, 0xa0, 0x07, 0x66, 0xbb, 0x78, 0x56, 0x34, 0x12, 0x31, 0xed, 0xe8, 0x97, 0x00,
	0x89, 0xd6, 0xba, 0xc4, 0x03, 0xb8, 0x04, 0x0e, 0xb9, 0x02, 0x0f, 0xf7, 0xc6, 0x03, 0x00, 0x74, 0x21, 0xb8, 0x04, 0x06,
	0xb5, 0x01, 0x97, 0x89, 0xf0, 0xc1, 0xe8, 0x04, 0x88, 0xc1, 0x80, 0xe1, 0x03, 0xd2, 0xe5, 0xa9, 0x04, 0x00, 0x74, 0x07,
	0xc1, 0xe8, 0x03, 0x24, 0x0f, 0x88, 0xc5, 0xb1, 0x02, 0x97, 0xef, 0x89, 0xc8, 0xef, 0xb9, 0x3c, 0x00, 0xe8, 0x5b, 0x00,
	0x89, 0xd7, 0x26, 0x88, 0x1d, 0xe8, 0x53, 0x00, 0x89, 0xd7, 0x83, 0xe7, 0xfc, 0x26, 0x89, 0x1d, 0xe8, 0x48, 0x00, 0x89,
	0xd7, 0x83, 0xe7, 0xfc, 0x26, 0x66, 0x89, 0x1d, 0xe8, 0x3c, 0x00, 0x89, 0xd7, 0x83, 0xff, 0xf0, 0x77, 0x05, 0x26, 0x66,
	0x89, 0x5d, 0x01, 0xe8, 0x2d, 0x00, 0x88, 0xf0, 0xb4, 0x50, 0xf6, 0xe4, 0x48, 0x89, 0xc7, 0x83, 0xff, 0xf0, 0x77, 0x03,
	0x26, 0x89, 0x1d, 0x49, 0x75, 0xbb, 0x06, 0x68, 0x01, 0xa0, 0x07, 0x26, 0x89, 0x1e, 0xef, 0xff, 0x26, 0x66, 0x89, 0x1e,
	0xed, 0xff, 0x07, 0x45, 0x89, 0x2e, 0xc8, 0x01, 0xe9, 0x66, 0xff, 0x66, 0x69, 0xdb, 0x0d, 0x66, 0x19, 0x00, 0x66, 0x81,
	0xc3, 0x5f, 0xf3, 0x6e, 0x3c, 0x66, 0x89, 0xda, 0x66, 0xc1, 0xea, 0x09, 0xc3, 0x90, 0x52, 0x4f, 0x55, 0x4e, 0x44, 0x53,
	0x00, 0x00,
};
static const char* name(void* from, unsigned n) { return (void) from, (void) n, "WRITES.COM"; }
static int64_t size(void* from, unsigned n) { return (void) from, (void) n, (int64_t) sizeof(program); }
static bool readFile(void* from, unsigned n, uint32_t at, void* to, uint32_t count) {
	(void) from, (void) n;
	memcpy(to, program + at, count);
	return true;
}

int main(void) {
	static struct Pc pcs[2];
	struct PcContent const content = { .count = 1, .name = name, .size = size, .read = readFile };
	for (unsigned n = 0; n < 2; n++) {
		if (!pcCreate(&pcs[n], 1 << 24) || !pcDiskGive(&pcs[n], &content)) {
			return 1;
		}
		pcs[n].processor = PC_80486DX2;
		pcs[n].interpreted = n;
		pcs[n].card = PC_CARD_VGA;
		pcPower(&pcs[n]);
	}
	unsigned differ = 0, lit = 0;
	for (unsigned frame = 0; frame < 150; frame++) {
		for (unsigned n = 0; n < 2; n++) {
			pcRunFrame(&pcs[n]);
		}
		struct Pc const *const a = &pcs[0], *const b = &pcs[1];
		differ += a->m.clock != b->m.clock || a->m.cpu.ip != b->m.cpu.ip || memcmp(a->m.cpu.r, b->m.cpu.r, sizeof(a->m.cpu.r)) || memcmp(a->ram, b->ram, a->ramSize) ||
			memcmp(a->ram + pcPlanesAt(a), b->ram + pcPlanesAt(b), (1 << 18) + 16) || memcmp(a->picture, b->picture, sizeof(a->picture));
	}
	for (unsigned n = 0; n < 1 << 18; n++) {
		lit += pcs[0].ram[pcPlanesAt(&pcs[0]) + n] != 0;
	}
	unsigned rounds = 0;
	for (uint32_t at = 0; at < 0xa0000; at++) {
		if (!memcmp(pcs[0].ram + at, "ROUNDS", 6)) {
			unsigned const now = pcs[0].ram[at + 6] | pcs[0].ram[at + 7] << 8;
			rounds = now > rounds ? now : rounds;
		}
	}
	// Many at once, copied or of one value, are as each of their bytes by itself
	unsigned others = 0, many = 0, dice = 1;
#define DICE(n) ((dice = dice * 1664525u + 1013904223u) >> 8) % (n)
	memcpy(pcs[1].ram + pcPlanesAt(&pcs[1]), pcs[0].ram + pcPlanesAt(&pcs[0]), (1 << 18) + 16);
	for (unsigned round = 0; round < 20000; round++) {
		static uint8_t from[4096];
		bool const chained = DICE(2);
		uint8_t const mask = chained ? 15 : (uint8_t) (1 + DICE(15));
		for (unsigned n = 0; n < 2; n++) {
			pcEgaOut(&pcs[n], 0x3c4, 4);
			pcEgaOut(&pcs[n], 0x3c5, chained ? 0x0e : 0x06);
			pcEgaOut(&pcs[n], 0x3c4, 2);
			pcEgaOut(&pcs[n], 0x3c5, mask);
		}
		unsigned const each = 1u << DICE(3), bytes = each * (1 + DICE(round % 8 ? 20 : 1000));
		uint32_t const at = 0xa0000 + DICE(0x10000 - bytes), data = DICE(0xffffff) * 0x01000193u;
		bool const copies = DICE(2);
		for (unsigned n = 0; n < bytes; n++) {
			from[n] = (uint8_t) DICE(256);
		}
		pcs[0].quietFrom = pcs[0].quietSize = 0;
		bool const done = pcEgaWriteMany(&pcs[0], at, copies ? from : NULL, data, each, bytes);
		many += done;
		for (unsigned n = 0; n < bytes; n++) {
			uint8_t const byte = copies ? from[n] : (uint8_t) (data >> 8 * (n % each));
			pcEgaWrite(&pcs[1], at + n, byte);
			if (!done) {
				pcEgaWrite(&pcs[0], at + n, byte);
			}
		}
		uint32_t const low = (at - 0xa0000) * 4 & ~15u, size = bytes * 4 + 16;
		if (round % 64 ? memcmp(pcs[0].ram + pcPlanesAt(&pcs[0]) + low, pcs[1].ram + pcPlanesAt(&pcs[1]) + low, size) :
				memcmp(pcs[0].ram + pcPlanesAt(&pcs[0]), pcs[1].ram + pcPlanesAt(&pcs[1]), 1 << 18)) {
			others++;
			memcpy(pcs[0].ram + pcPlanesAt(&pcs[0]), pcs[1].ram + pcPlanesAt(&pcs[1]), 1 << 18);
		}
	}
	printf("vgawritestest: %u of 20000 done at once, %u differ\n", many, others);
	printf("vgawritestest: %u rounds, %u bytes written to, %u frames of 150 differ\n", rounds, lit, differ);
	for (unsigned n = 0; n < 2; n++) {
		pcDestroy(&pcs[n]);
	}
	return differ || others || many < 19000 || rounds < 500 || lit < 200000;
}
