/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// A program's own keyboard interrupt that only reads port 60h: that is all an AT needs to send the next code. In the PC the first one stays
// until port 61h clears it, so no other comes.

#include "pc/pc.h"

#include <stdio.h>
#include <string.h>

/*
org 100h
	mov ax, 2509h
	mov dx, key
	int 21h
more:	cmp byte [count], 4
	jne more
	mov dx, yes
	mov ah, 9
	int 21h
	mov ax, 4c00h
	int 21h
key:	push ax
	in al, 60h
	inc byte [cs:count]
	mov al, 20h
	out 20h, al
	pop ax
	iret
count:	db 0
yes:	db 'four codes$'
*/
static uint8_t const program[] = {
	0xb8, 0x09, 0x25, 0xba, 0x1b, 0x01, 0xcd, 0x21, 0x80, 0x3e, 0x29, 0x01, 0x04, 0x75, 0xf9, 0xba, 0x2a, 0x01, 0xb4, 0x09,
	0xcd, 0x21, 0xb8, 0x00, 0x4c, 0xcd, 0x21, 0x50, 0xe4, 0x60, 0x2e, 0xfe, 0x06, 0x29, 0x01, 0xb0, 0x20, 0xe6, 0x20, 0x58,
	0xcf, 0x00, 0x66, 0x6f, 0x75, 0x72, 0x20, 0x63, 0x6f, 0x64, 0x65, 0x73, 0x24,
};
static const char* name(void* from, unsigned n) { return (void) from, (void) n, "KEYS.COM"; }
static int64_t size(void* from, unsigned n) { return (void) from, (void) n, (int64_t) sizeof(program); }
static bool readFile(void* from, unsigned n, uint32_t at, void* to, uint32_t count) {
	(void) from, (void) n;
	memcpy(to, program + at, count);
	return true;
}

static bool says(uint8_t processor, const char* what) {
	static struct Pc pc;
	struct PcContent const content = { .count = 1, .name = name, .size = size, .read = readFile };
	if (!pcCreate(&pc, 1 << 24) || !pcDiskGive(&pc, &content)) {
		return false;
	}
	pc.processor = processor;
	pc.card = PC_CARD_CGA;
	pcPower(&pc);
	bool yes = false;
	for (unsigned n = 0; n < 120 && !yes; n++) {
		pcKey(&pc, 0x1e, n >= 60 && n < 66);
		pcKey(&pc, 0x30, n >= 70 && n < 76);
		pcRunFrame(&pc);
		for (unsigned at = 0; at < 1900 && !yes; at++) {
			unsigned same = 0;
			while (what[same] && pcRead8(&pc, PC_CGA + 2 * (at + same)) == (uint8_t) what[same]) {
				same++;
			}
			yes = !what[same];
		}
	}
	pcDestroy(&pc);
	return yes;
}

int main(void) {
	bool const at = says(PC_80286, "four codes") && says(PC_80386, "four codes") && says(PC_80486, "four codes"), pc = !says(PC_8088, "four codes");
	printf("keystest: the AT's keyboard %s, the PC's %s\n", at ? "works" : "FAILED", pc ? "waits" : "FAILED");
	return !at || !pc;
}
