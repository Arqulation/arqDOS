/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The BIOS's switch to protected mode, INT 15h AH=89h; and a floppy that only says it can't start a PC, whose program starts instead.

#include "pc/pc.h"

#include <stdio.h>
#include <stdlib.h>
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

// INT 15h AH=86h's wait of half a second, from a tick of the clock on: P if nine more went by and the registers are kept
static uint8_t const waits[] = {
	0x31, 0xc0, 0x8e, 0xc0, 0xfb, 0x26, 0x8b, 0x1e, 0x6c, 0x04, 0x26, 0x3b, 0x1e, 0x6c, 0x04, 0x74, 0xf9, 0x43, 0xb9, 0x07,
	0x00, 0xba, 0x20, 0xa1, 0xb4, 0x86, 0xcd, 0x15, 0xb0, 0x4e, 0x72, 0x19, 0x83, 0xf9, 0x07, 0x75, 0x14, 0x81, 0xfa, 0x20,
	0xa1, 0x75, 0x0e, 0x26, 0x2b, 0x1e, 0x6c, 0x04, 0xf7, 0xdb, 0x83, 0xfb, 0x09, 0x75, 0x02, 0xb0, 0x50, 0xbb, 0x00, 0xb8,
	0x8e, 0xdb, 0xb4, 0x07, 0xa3, 0x00, 0x00, 0xeb, 0xfe,
};

static uint8_t image[737280];
// Says which drive it is on and what it was given: mov ah,19h; int 21h; add al,'A'; then that and the line by INT 10h
static uint8_t const tells[] = {
	0xb4, 0x19, 0xcd, 0x21, 0x04, 'A', 0xbe, 0x81, 0x00, 0xb4, 0x0e, 0xcd, 0x10, 0xac, 0x3c, 0x0d, 0x75, 0xf7, 0xeb, 0xfe,
};
static bool floppy, waiting;
static const char* name(void* from, unsigned n) { return (void) from, (void) n, floppy ? "game/DISK.IMA" : "game/GAME.COM"; }
static int64_t size(void* from, unsigned n) { return (void) from, (void) n, floppy ? (int64_t) sizeof(image) : waiting ? (int64_t) sizeof(waits) : (int64_t) sizeof(program); }
static bool readFile(void* from, unsigned n, uint32_t at, void* to, uint32_t count) {
	(void) from, (void) n;
	memcpy(to, (floppy ? image : waiting ? waits : program) + at, count);
	return true;
}

// A BASIC, and the floppy with what it is for
static const char* pairName(void* from, unsigned n) { return (void) from, n ? "game/DISK.IMA" : "game/GWBASIC.EXE"; }
static int64_t pairSize(void* from, unsigned n) { return (void) from, n ? (int64_t) sizeof(image) : (int64_t) sizeof(tells); }
static bool pairRead(void* from, unsigned n, uint32_t at, void* to, uint32_t count) {
	(void) from;
	memcpy(to, (n ? image : tells) + at, count);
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

// A sound card's buffer can be above the first megabyte: a state keeps all of its page
static void page(uint8_t processor, uint8_t kept) {
	CHECK(pcCreate(&pc, 1 << 20));
	pc.processor = processor;
	pcPower(&pc);
	pc.m.pages[3] = 0x11;
	size_t const bytes = pcStateSize(&pc);
	uint8_t* const state = malloc(bytes);
	pcSaveState(&pc, state);
	CHECK(pcLoadState(&pc, state, bytes) && pc.m.pages[3] == kept);
	free(state);
	pcDestroy(&pc);
}

static void pair(void) {
	struct PcContent const content = { .count = 2, .name = pairName, .size = pairSize, .read = pairRead };
	makeDisk(false);
	uint8_t* const root = image + 512 * 7;
	memcpy(root + 32, "LARGE   BAS\x20", 12);
	root[32 + 26] = 3, root[32 + 29] = 2;
	memcpy(root + 64, "BOOT    BAS\x20", 12);
	root[64 + 26] = 4, root[64 + 28] = 9;
	CHECK(pcCreate(&pc, 1 << 20) && pcDiskGive(&pc, &content));
	pc.processor = PC_8088;
	pcPower(&pc);
	for (unsigned n = 0; n < 250; n++) {
		pcRunFrame(&pc);
	}
	char seen[11] = "";
	for (unsigned n = 0; n < 10; n++) {
		seen[n] = (char) pcRead8(&pc, 0xb8000 + n * 2);
	}
	CHECK(!strcmp(seen, "A BOOT.BAS"));
	pcDestroy(&pc);
}

int main(void) {
	pair();
	page(PC_8088, 0x01);
	page(PC_80386, 0x11);
	static uint8_t const processors[] = { PC_80286, PC_80386, PC_80486, PC_PENTIUM_133 };
	for (unsigned n = 0; n < sizeof(processors); n++) {
		CHECK(corner(processors[n]) == 'P');
	}
	CHECK(corner(PC_8088) == 'N');
	waiting = true;
	for (unsigned n = 0; n < sizeof(processors); n++) {
		CHECK(corner(processors[n]) == 'P');
	}
	CHECK(corner(PC_8088) == 'N');       // (the PC hasn't got it)
	waiting = false;
	floppy = true;
	makeDisk(false);
	CHECK(corner(PC_8088) == 'P');
	makeDisk(true);
	CHECK(corner(PC_8088) == 'B');
	printf("switchtest: %u failures\n", failures);
	return failures != 0;
}
