/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The BIOS's switch to protected mode, INT 15h AH=89h; and a floppy that only says it can't start a PC, whose program starts instead.

#include "pc/pc.h"

#include <stdio.h>
#include <string.h>

// Makes the switch, checks registers, stack, selectors and the interrupt controller's mask, and leaves a P at the top of the screen,
// or an N if anything is wrong
static uint8_t const program[] = {
	0x8c, 0xc8, 0x31, 0xd2, 0xb9, 0x04, 0x00, 0xd1, 0xe0, 0xd1, 0xd2, 0xe2, 0xfa, 0x89, 0xc3, 0x81, 0xc3, 0x78, 0x01, 0x89,
	0x1e, 0x82, 0x01, 0xa3, 0xa2, 0x01, 0xa3, 0xaa, 0x01, 0x88, 0x16, 0xa4, 0x01, 0x88, 0x16, 0xac, 0x01, 0xba, 0x34, 0x12,
	0xb9, 0x78, 0x56, 0xbf, 0xbc, 0x9a, 0x57, 0xbe, 0x78, 0x01, 0x0e, 0x07, 0xbb, 0x58, 0x50, 0xb4, 0x89, 0xcd, 0x15, 0x72,
	0x2b, 0x08, 0xe4, 0x75, 0x27, 0x5d, 0x39, 0xfd, 0x75, 0x22, 0x81, 0xfa, 0x34, 0x12, 0x75, 0x1c, 0x8c, 0xc8, 0x83, 0xf8,
	0x30, 0x75, 0x15, 0x8c, 0xc0, 0x83, 0xf8, 0x20, 0x75, 0x0e, 0xe4, 0x21, 0x3c, 0xff, 0x75, 0x08, 0xc7, 0x06, 0x00, 0x00,
	0x50, 0x07, 0xeb, 0xfe, 0xb8, 0x00, 0xb8, 0x8e, 0xd8, 0xc7, 0x06, 0x00, 0x00, 0x4e, 0x07, 0xeb, 0xfe, 0x90, 0x90, 0x90,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x3f, 0x00, 0x00, 0x00, 0x00, 0x93, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x93, 0x00, 0x00, 0xff, 0xff, 0x00, 0x80, 0x0b, 0x93, 0x00, 0x00, 0xff, 0xff, 0x00, 0x80, 0x0b, 0x93, 0x00, 0x00,
	0xff, 0xff, 0x00, 0x00, 0x00, 0x93, 0x00, 0x00, 0xff, 0xff, 0x00, 0x00, 0x00, 0x9b, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00,
};
// The same letters in real mode: mov ax,0b800h; mov ds,ax; mov word [0],0750h; jmp $
static uint8_t const small[] = { 0xb8, 0x00, 0xb8, 0x8e, 0xd8, 0xc7, 0x06, 0x00, 0x00, 0x50, 0x07, 0xeb, 0xfe };

static uint8_t image[737280];
static bool floppy;
static const char* name(void* from, unsigned n) { return (void) from, (void) n, floppy ? "game/DISK.IMA" : "game/GAME.COM"; }
static int64_t size(void* from, unsigned n) { return (void) from, (void) n, floppy ? (int64_t) sizeof(image) : (int64_t) sizeof(program); }
static bool readFile(void* from, unsigned n, uint32_t at, void* to, uint32_t count) {
	(void) from, (void) n;
	memcpy(to, (floppy ? image : program) + at, count);
	return true;
}

static struct Pc pc;
static unsigned failures;
#define CHECK(what) do { if (!(what)) { failures++; printf("switchtest: line %d: %s\n", __LINE__, #what); } } while (0)

static uint8_t corner(uint8_t processor) {
	struct PcContent const content = { .count = 1, .name = name, .size = size, .read = readFile };
	CHECK(pcCreate(&pc, processor == PC_8088 ? 1 << 20 : 4 << 20) && pcDiskGive(&pc, &content));
	pc.processor = processor;
	pcPower(&pc);
	for (unsigned n = 0; n < 250; n++) {
		pcRunFrame(&pc);
	}
	uint8_t const seen = pcRead8(&pc, 0xb8000);
	pcDestroy(&pc);
	return seen;
}

// A disk of 720 KB with one program, whose first sector looks for DOS's; with DOS's first file on it or not
static void makeDisk(bool starts) {
	static uint8_t const head[] = { 0xeb, 0x3c, 0x90, 'A', ' ', 'D', 'I', 'S', 'K', ' ', ' ', 0, 2, 2, 1, 0, 2, 0x70, 0, 0xa0, 5, 0xf9, 3, 0, 9, 0, 2, 0 };
	memset(image, 0, sizeof(image));
	memcpy(image, head, sizeof(head));
	memcpy(image + 0x3e, small, sizeof(small));
	image[0x3e + 9] = 'B';              // (its first sector's letter)
	memcpy(image + 0x1e0, "IO      SYS", 11);
	image[510] = 0x55, image[511] = 0xaa;
	for (unsigned copy = 0; copy < 2; copy++) {
		memcpy(image + 512 * (1 + copy * 3), "\xf9\xff\xff\xff\xff\xff", 6);
	}
	uint8_t* const root = image + 512 * 7;
	memcpy(root, "GAME    COM\x20", 12);
	root[26] = 2, root[28] = sizeof(small);
	memcpy(image + 512 * 14, small, sizeof(small));
	if (starts) {
		memcpy(root + 32, "IO      SYS\x27", 12);
		root[32 + 26] = 3, root[32 + 28] = 1;
	}
}

int main(void) {
	static uint8_t const processors[] = { PC_80286, PC_80386, PC_80486, PC_PENTIUM_133 };
	for (unsigned n = 0; n < sizeof(processors); n++) {
		CHECK(corner(processors[n]) == 'P');
	}
	CHECK(corner(PC_8088) == 'N');
	floppy = true;
	makeDisk(false);
	CHECK(corner(PC_8088) == 'P');
	makeDisk(true);
	CHECK(corner(PC_8088) == 'B');
	printf("switchtest: %u failures\n", failures);
	return failures != 0;
}
