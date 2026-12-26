/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The 80486's floating-point unit in the PC: a program finds it, divides by zero with that exception on, gets the interrupt a PC AT makes of
// it through the BIOS's as INT 2 when the next instruction waits, goes on after it, and reckons with pi. An 80386's hasn't one.

#include "pc/pc.h"

#include <stdio.h>
#include <string.h>

/*
org 100h
	mov ax, 2502h
	mov dx, trouble
	int 21h
	int 11h
	test al, 2
	jz no
	fninit
	fldcw [control]
	fld1
	fldz
	fdivp st1, st0
	mov byte [now], 1	; the error waits for the next one
	fwait
	mov byte [now], 2
	fnclex
	fninit
	fldpi
	fimul word [ten]
	fistp dword [result]
	cmp dword [result], 31416
	jne no
	cmp byte [seen], 1
	jne no
	mov dx, yes
	jmp say
no:	mov dx, bad
say:	mov ah, 9
	int 21h
	mov ax, 4c00h
	int 21h
trouble: push ax
	fnstsw ax
	test al, 4
	jz .out
	cmp byte [cs:now], 1
	jne .out
	inc byte [cs:seen]
.out:	pop ax
	iret
control: dw 37bh
ten:	dw 10000
result:	dd 0
now:	db 0
seen:	db 0
yes:	db 'maths work$'
bad:	db 'no maths$'
*/
static uint8_t const program[] = {
	0xb8, 0x02, 0x25, 0xba, 0x56, 0x01, 0xcd, 0x21, 0xcd, 0x11, 0xa8, 0x02, 0x74, 0x3c, 0xdb, 0xe3, 0xd9, 0x2e, 0x6c, 0x01,
	0xd9, 0xe8, 0xd9, 0xee, 0xde, 0xf9, 0xc6, 0x06, 0x74, 0x01, 0x01, 0x9b, 0xc6, 0x06, 0x74, 0x01, 0x02, 0xdb, 0xe2, 0xdb,
	0xe3, 0xd9, 0xeb, 0xde, 0x0e, 0x6e, 0x01, 0xdb, 0x1e, 0x70, 0x01, 0x66, 0x81, 0x3e, 0x70, 0x01, 0xb8, 0x7a, 0x00, 0x00,
	0x75, 0x0c, 0x80, 0x3e, 0x75, 0x01, 0x01, 0x75, 0x05, 0xba, 0x76, 0x01, 0xeb, 0x03, 0xba, 0x81, 0x01, 0xb4, 0x09, 0xcd,
	0x21, 0xb8, 0x00, 0x4c, 0xcd, 0x21, 0x50, 0xdf, 0xe0, 0xa8, 0x04, 0x74, 0x0d, 0x2e, 0x80, 0x3e, 0x74, 0x01, 0x01, 0x75,
	0x05, 0x2e, 0xfe, 0x06, 0x75, 0x01, 0x58, 0xcf, 0x7b, 0x03, 0x10, 0x27, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x6d, 0x61,
	0x74, 0x68, 0x73, 0x20, 0x77, 0x6f, 0x72, 0x6b, 0x24, 0x6e, 0x6f, 0x20, 0x6d, 0x61, 0x74, 0x68, 0x73, 0x24,
};
static const char* name(void* from, unsigned n) { return (void) from, (void) n, "MATHS.COM"; }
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
	bool const has = says(PC_80486, "maths work") && says(PC_80486DX2, "maths work") && says(PC_80486DX4, "maths work"), hasNot = says(PC_80386, "no maths");
	printf("mathstest: the 80486 %s, the 80386 %s\n", has ? "works" : "FAILED", hasNot ? "has none" : "FAILED");
	return !has || !hasNot;
}
