/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// Where programs start: low in memory on a PC that can have DOS high, but past the first 64 KB when EXEPACK packed them, and always there on
// an 8088. The program prints which it finds itself in.

#include "pc/pc.h"

#include <stdio.h>
#include <string.h>

static uint8_t program[] = {
	'M', 'Z', 0x44, 0, 1, 0, 0, 0, 2, 0, 0x20, 0, 0xff, 0xff, 0, 0, 0, 2, 0, 0, 2, 0, 0, 0, 0x1c, 0, 0, 0, 0, 0, 0, 0,
	'R', 'B',
	0x8c, 0xc8, 0x8e, 0xd8, 0xba, 0x1a, 0x00, 0x3d, 0x00, 0x10,          // mov ax,cs; mov ds,ax; mov dx,1ah; cmp ax,1000h
	0x73, 0x03, 0xba, 0x20, 0x00,                                        // jae 1; mov dx,20h
	0xb4, 0x09, 0xcd, 0x21, 0xb8, 0x00, 0x4c, 0xcd, 0x21,                // 1: mov ah,9; int 21h; mov ax,4c00h; int 21h
	'h', 'i', 'g', 'h', '$', 0, 'l', 'o', 'w', '$',
};
static const char* name(void* from, unsigned n) { return (void) from, (void) n, "WHERE.EXE"; }
static int64_t size(void* from, unsigned n) { return (void) from, (void) n, (int64_t) sizeof(program); }
static bool readFile(void* from, unsigned n, uint32_t at, void* to, uint32_t count) {
	memcpy(to, program + at, count);
	return (void) from, (void) n, true;
}

static bool says(uint8_t processor, bool packed, const char* what) {
	static struct Pc pc;
	struct PcContent const content = { .count = 1, .name = name, .size = size, .read = readFile };
	program[32] = packed ? 'R' : 'r';
	if (!pcCreate(&pc, processor == PC_8088 ? 1 << 20 : 4 << 20) || !pcDiskGive(&pc, &content)) {
		return false;
	}
	pc.processor = processor;
	pcPower(&pc);
	for (unsigned n = 0; n < 60; n++) {
		pcRunFrame(&pc);
	}
	bool yes = false;
	for (unsigned at = 0; at < 1900 && !yes; at++) {
		unsigned same = 0;
		while (what[same] && pcRead8(&pc, PC_CGA + 2 * (at + same)) == (uint8_t) what[same]) {
			same++;
		}
		yes = !what[same];
	}
	printf("%u %s: %s\n", processor, packed ? "packed" : "plain", yes ? what : "WRONG");
	pcDestroy(&pc);
	return yes;
}

int main(void) {
	bool good = says(PC_80286, false, "low");
	good = says(PC_80286, true, "high") && good;
	good = says(PC_80486, true, "high") && good;
	good = says(PC_8088, false, "high") && good;
	puts(good ? "OK" : "FAILED");
	return !good;
}
