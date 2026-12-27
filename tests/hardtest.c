/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// A hard disk made here that starts the PC in DOS's place, and the BIOS's own memory accesses when pages are turned about.

#include "pc/pc.h"
#include "pc/service.h"

#include <stdio.h>
#include <string.h>

/*
org 7c00h
	xor ax,ax		; asks for the disk's shape, reads a sector on the second cylinder, writes it changed on the last
	mov ds,ax
	mov es,ax
	cmp dl,80h
	jne bad
	mov ah,8
	int 13h
	jc bad
	cmp dl,1
	jne bad
	cmp dh,3
	jne bad
	mov [last],cx
	mov ax,0201h
	mov cx,0102h
	mov dx,0180h
	mov bx,8000h
	int 13h
	jc bad
	mov si,8000h
	call say
	inc byte [8000h]
	mov ax,0301h
	mov cx,[last]
	mov dx,0380h
	mov bx,8000h
	int 13h
	jc bad
	mov ah,2		; one past the end
	mov cx,[last]
	add ch,1
	int 13h
	jnc bad
	mov si,good
	call say
halt:	hlt
	jmp halt
bad:	mov si,wrong
	call say
	jmp halt
say:	lodsb
	or al,al
	jz fine
	mov ah,0eh
	mov bx,7
	int 10h
	jmp say
fine:	ret
last:	dw 0
good:	db ' and no more.',0
wrong:	db ' WRONG',0
*/
static uint8_t const sector[] = {
	0x31, 0xc0, 0x8e, 0xd8, 0x8e, 0xc0, 0x80, 0xfa, 0x80, 0x75, 0x55, 0xb4, 0x08, 0xcd, 0x13, 0x72, 0x4f, 0x80, 0xfa, 0x01,
	0x75, 0x4a, 0x80, 0xfe, 0x03, 0x75, 0x45, 0x89, 0x0e, 0x77, 0x7c, 0xb8, 0x01, 0x02, 0xb9, 0x02, 0x01, 0xba, 0x80, 0x01,
	0xbb, 0x00, 0x80, 0xcd, 0x13, 0x72, 0x31, 0xbe, 0x00, 0x80, 0xe8, 0x33, 0x00, 0xfe, 0x06, 0x00, 0x80, 0xb8, 0x01, 0x03,
	0x8b, 0x0e, 0x77, 0x7c, 0xba, 0x80, 0x03, 0xbb, 0x00, 0x80, 0xcd, 0x13, 0x72, 0x16, 0xb4, 0x02, 0x8b, 0x0e, 0x77, 0x7c,
	0x80, 0xc5, 0x01, 0xcd, 0x13, 0x73, 0x09, 0xbe, 0x79, 0x7c, 0xe8, 0x0b, 0x00, 0xf4, 0xeb, 0xfd, 0xbe, 0x87, 0x7c, 0xe8,
	0x02, 0x00, 0xeb, 0xf5, 0xac, 0x08, 0xc0, 0x74, 0x09, 0xb4, 0x0e, 0xbb, 0x07, 0x00, 0xcd, 0x10, 0xeb, 0xf2, 0xc3, 0x00,
	0x00, 0x20, 0x61, 0x6e, 0x64, 0x20, 0x6e, 0x6f, 0x20, 0x6d, 0x6f, 0x72, 0x65, 0x2e, 0x00, 0x20, 0x57, 0x52, 0x4f, 0x4e,
	0x47, 0x00,
};
enum { HEADS = 4, SECTORS = 32, CYLINDERS = 60, SIZE = HEADS * SECTORS * CYLINDERS * 512 };
static uint8_t image[SIZE];
static char const batch[] = "@echo off\r\nimgmount c .\\zips\\game\\disk.img\r\nboot -l c\r\necho NOT STARTED\r\n";
static const char* const names[] = { "GAME/disk.img", "GAME/run.bat" };

static const char* name(void* from, unsigned n) { return (void) from, names[n]; }
static int64_t size(void* from, unsigned n) { return (void) from, n ? (int64_t) sizeof(batch) - 1 : SIZE; }
static bool readFile(void* from, unsigned n, uint32_t at, void* to, uint32_t count) {
	(void) from;
	memcpy(to, n ? (const uint8_t*) batch + at : image + at, count);
	return true;
}

static void make(void) {
	memcpy(image, sector, sizeof(sector));
	uint8_t const partition[16] = { 0x80, 1, 1, 0, 1, HEADS - 1, SECTORS, CYLINDERS - 1, SECTORS, 0, 0, 0, 0, (SIZE / 512 - SECTORS) >> 8, 0, 0 };
	memcpy(image + 446, partition, 16);
	image[510] = 0x55;
	image[511] = 0xaa;
	// (What tells of a DOS: its first file)
	uint8_t* const start = image + SECTORS * 512;
	start[12] = 2;
	start[13] = 4;
	start[14] = 1;
	start[16] = 2;
	start[17] = 0x40;
	start[22] = 6;
	start[24] = SECTORS;
	start[26] = HEADS;
	memcpy(start + 13 * 512, "IO      SYS", 11);
	strcpy((char*) image + ((HEADS + 1) * SECTORS + 1) * 512, "0 the disk");
}

static bool onScreen(const struct Pc* pc, const char* what) {
	unsigned n = 0;
	for (unsigned at = 0; at < 2000 && what[n]; at++) {
		n = pc->ram[0xb8000 + at * 2] == (uint8_t) what[n] ? n + 1 : 0;
	}
	return !what[n];
}

static bool starts(unsigned count, uint8_t processor) {
	static struct Pc pc;
	struct PcContent const content = { .count = count, .name = name, .size = size, .read = readFile };
	if (!pcCreate(&pc, processor == PC_8088 ? 1 << 20 : 1 << 24) || !pcDiskGive(&pc, &content)) {
		return false;
	}
	pc.processor = processor;
	pc.card = PC_CARD_CGA;
	pcPower(&pc);
	for (unsigned n = 0; n < 60; n++) {
		pcRunFrame(&pc);
	}
	char kept[12] = "";
	pcDiskRead(&pc, pcDiskFind(&pc, "DISK.IMG"), SIZE - 512, kept, 10);
	bool const good = onScreen(&pc, "0 the disk and no more."), wrote = !strcmp(kept, "1 the disk") && !image[SIZE - 512];
	printf("%s on an %s: %s, %s\n", count == 2 ? "BOOT" : "a hard disk alone", processor == PC_8088 ? "8088" : "80486", good ? "started" : "NOT STARTED",
		wrote ? "written" : "NOT WRITTEN");
	pcDestroy(&pc);
	return good && wrote;
}

// Upper memory that a memory manager took from above the first megabyte
static bool pages(void) {
	static struct Pc pc;
	struct PcContent const content = { .count = 1, .name = name, .size = size, .read = readFile };
	if (!pcCreate(&pc, 1 << 24) || !pcDiskGive(&pc, &content)) {
		return false;
	}
	pc.processor = PC_80486;
	pcPower(&pc);
	uint32_t const directory = 0x201007;
	memcpy(pc.ram + 0x200000, &directory, 4);
	for (uint32_t n = 0; n < 1024; n++) {
		uint32_t const entry = n == 0xc5 ? 0 : (n == 0xc4 ? 0x124000 : n << 12) | 7;
		memcpy(pc.ram + 0x201000 + 4 * n, &entry, 4);
	}
	pc.m.gate.a20 = 1;
	pc.m.cpu.cr3 = 0x200000;
	pc.m.cpu.cr0 |= 0x80000001;
	put16(&pc, 0xc45e, 0x10, 0x1234);
	put16(&pc, 0xc500, 0, 0x5678);       // (there's nothing)
	put16(&pc, 0x3000, 0, 0x9abc);
	bool const good = pc.ram[0x1245f0] == 0x34 && pc.ram[0x1245f1] == 0x12 && get16(&pc, 0xc45e, 0x10) == 0x1234 && get16(&pc, 0xc500, 0) == 0xffff &&
		pc.ram[0x30000] == 0xbc;
	printf("the BIOS through pages: %s\n", good ? "good" : "WRONG");
	pcDestroy(&pc);
	return good;
}

int main(void) {
	make();
	bool good = pages();
	for (unsigned count = 1; count < 3; count++) {
		good &= starts(count, PC_8088);
		good &= starts(count, PC_80486);
	}
	return !good;
}
