/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// A disk made here that starts the PC in DOS's place, by itself and by a batch file's BOOT: it reads and writes itself by the BIOS.

#include "pc/pc.h"
#include "pc/service.h"

#include <stdio.h>
#include <string.h>

/*
org 7c00h
	jmp start		; reads the second track, writes a sector with it changed, reads that again
start:	xor ax,ax
	mov ds,ax
	mov es,ax
	mov [drive],dl
	mov ax,0201h
	mov cx,0102h
	mov dh,1
	mov bx,8000h
	call disk
	mov si,8000h
	call say
	inc byte [8000h]
	mov ax,0301h
	mov cx,0103h
	mov dh,1
	mov bx,8000h
	call disk
	mov ax,0201h
	mov cx,0103h
	mov dh,1
	mov bx,8200h
	call disk
	mov si,8200h
	call say
	mov ax,0201h		; there is no tenth sector
	mov cx,010ah
	mov dh,1
	mov bx,8200h
	int 13h
	jnc bad
	cmp ah,4
	jne bad
	mov si,good
	call say
halt:	hlt
	jmp halt
disk:	mov dl,[drive]
	int 13h
	jnc fine
	pop ax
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
drive:	db 0
good:	db ' and no more.',0
wrong:	db ' WRONG',0
	times 510-($-$$) db 0
	dw 0aa55h
*/
static uint8_t const sector[] = {
	0xeb, 0x00, 0x31, 0xc0, 0x8e, 0xd8, 0x8e, 0xc0, 0x88, 0x16, 0x83, 0x7c, 0xb8, 0x01, 0x02, 0xb9, 0x02, 0x01, 0xb6, 0x01,
	0xbb, 0x00, 0x80, 0xe8, 0x49, 0x00, 0xbe, 0x00, 0x80, 0xe8, 0x54, 0x00, 0xfe, 0x06, 0x00, 0x80, 0xb8, 0x01, 0x03, 0xb9,
	0x03, 0x01, 0xb6, 0x01, 0xbb, 0x00, 0x80, 0xe8, 0x31, 0x00, 0xb8, 0x01, 0x02, 0xb9, 0x03, 0x01, 0xb6, 0x01, 0xbb, 0x00,
	0x82, 0xe8, 0x23, 0x00, 0xbe, 0x00, 0x82, 0xe8, 0x2e, 0x00, 0xb8, 0x01, 0x02, 0xb9, 0x0a, 0x01, 0xb6, 0x01, 0xbb, 0x00,
	0x82, 0xcd, 0x13, 0x73, 0x17, 0x80, 0xfc, 0x04, 0x75, 0x12, 0xbe, 0x84, 0x7c, 0xe8, 0x14, 0x00, 0xf4, 0xeb, 0xfd, 0x8a,
	0x16, 0x83, 0x7c, 0xcd, 0x13, 0x73, 0x17, 0x58, 0xbe, 0x92, 0x7c, 0xe8, 0x02, 0x00, 0xeb, 0xec, 0xac, 0x08, 0xc0, 0x74,
	0x09, 0xb4, 0x0e, 0xbb, 0x07, 0x00, 0xcd, 0x10, 0xeb, 0xf2, 0xc3, 0x00, 0x20, 0x61, 0x6e, 0x64, 0x20, 0x6e, 0x6f, 0x20,
	0x6d, 0x6f, 0x72, 0x65, 0x2e, 0x00, 0x20, 0x57, 0x52, 0x4f, 0x4e, 0x47, 0x00,
};
static char const batch[] = "@echo off\r\nboot disks\\start.img -l a\r\necho NOT STARTED\r\n";
static uint8_t image[2][360 << 10];
static const char* const names[] = { "GAME/disks/start.img", "GAME/disks/other.img", "GAME/run.bat" };

static const char* name(void* from, unsigned n) { return (void) from, names[n]; }
static int64_t size(void* from, unsigned n) { return (void) from, n < 2 ? (int64_t) sizeof(image[0]) : (int64_t) sizeof(batch) - 1; }
static bool readFile(void* from, unsigned n, uint32_t at, void* to, uint32_t count) {
	(void) from;
	memcpy(to, n < 2 ? image[n] + at : (const uint8_t*) batch + at, count);
	return true;
}

static bool starts(unsigned count, uint8_t processor) {
	static struct Pc pc;
	static char const what[] = "0 the disk1 the disk and no more.";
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
	unsigned n = 0, at = 0;
	for (; at < 2000 && what[n]; at++) {
		n = pc.ram[0xb8000 + at * 2] == (uint8_t) what[n] ? n + 1 : 0;
	}
	bool const good = !what[n];
	// What it wrote is among the changes, in the image's second track, and not in the player's file
	struct PcInfo info;
	char kept[12] = "";
	int const file = pcDiskFind(&pc, "DISKS\\START.IMG");
	pcDiskRead(&pc, file, (9 + 9 + 9 + 2) * 512, kept, 10);
	bool const wrote = pcDiskInfo(&pc, file, &info) && file < PC_DISK_FILES && !strcmp(kept, "1 the disk") && !image[0][(27 + 2) * 512];
	if (!good || !wrote) {
		for (unsigned i = 0; i < 400; i++) {
			putchar(pc.ram[0xb8000 + i * 2] >= ' ' ? pc.ram[0xb8000 + i * 2] : ' ');
			if (i % 80 == 79) { putchar('\n'); }
		}
	}
	printf("%s on an %s: %s, %s\n", count == 3 ? "BOOT" : "a disk alone", processor == PC_8088 ? "8088" : "80486", good ? "started" : "NOT STARTED",
		wrote ? "written" : "NOT WRITTEN");
	pcDestroy(&pc);
	return good && wrote;
}

// Files on a disk of DOS's: a batch file copies some about on it, then more is done by the calls DOS makes. With a name, the image
// it all leaves is written there
static char const commands[] = "@echo off\r\na:\r\nmd one\r\ncopy c:\\run.bat one\\first.bat\r\ncd one\r\ncopy first.bat a:\\second.bat\r\n"
	"if exist a:\\second.bat echo THERE\r\nren a:\\second.bat *.txt\r\nif exist a:\\second.txt echo RENAMED\r\nc:\r\nsubst b: disks\r\nif exist b:\\other.img echo STANDS\r\n";
static int64_t sizes(void* from, unsigned n) { return (void) from, n < 2 ? (int64_t) sizeof(image[0]) : (int64_t) sizeof(commands) - 1; }
static bool readFiles(void* from, unsigned n, uint32_t at, void* to, uint32_t count) {
	(void) from;
	memcpy(to, n < 2 ? image[1] + at : (const uint8_t*) commands + at, count);
	return true;
}

static bool onScreen(const struct Pc* pc, const char* what) {
	unsigned n = 0;
	for (unsigned at = 0; at < 2000 && what[n]; at++) {
		n = pc->ram[0xb8000 + at * 2] == (uint8_t) what[n] ? n + 1 : 0;
	}
	return !what[n];
}

static const char* gameName(void* from, unsigned n) { return (void) from, (void) n, "GAME/PART.DAT"; }
static int64_t gameSize(void* from, unsigned n) { return (void) from, (void) n, 9; }
static bool gameRead(void* from, unsigned n, uint32_t at, void* to, uint32_t length) { return (void) from, (void) n, (void) at, memset(to, 0, length), true; }

static bool files(const char* out) {
	static struct Pc pc;
	static uint8_t some[5000], back[5000];
	struct PcContent const content = { .count = 3, .name = name, .size = sizes, .read = readFiles };
	static uint8_t const boot[] = { 0xeb, 0x3c, 0x90, 'T', 'E', 'S', 'T', ' ', ' ', ' ', ' ', 0, 2, 2, 1, 0, 2, 112, 0, 0xd0, 2, 0xfd, 2, 0, 9, 0, 2 };
	memcpy(image[1], boot, sizeof(boot));
	image[1][512] = image[1][3 * 512] = 0xfd;
	image[1][513] = image[1][514] = image[1][3 * 512 + 1] = image[1][3 * 512 + 2] = 0xff;
	if (!pcCreate(&pc, 1 << 20) || !pcDiskGive(&pc, &content)) {
		return false;
	}
	pc.card = PC_CARD_CGA;
	pcPower(&pc);
	for (unsigned n = 0; n < 90; n++) {
		pcRunFrame(&pc);
	}
	bool good = onScreen(&pc, "THERE") && onScreen(&pc, "RENAMED") && onScreen(&pc, "STANDS");
	struct PcInfo info;
	int file = pcDiskFind(&pc, "A:\\ONE\\FIRST.BAT");
	good &= pcDiskInfo(&pc, file, &info) && info.size == sizeof(commands) - 1 && pcDiskRead(&pc, file, 0, back, sizeof(back)) == info.size &&
		!memcmp(back, commands, info.size);
	for (unsigned n = 0; n < sizeof(some); n++) {
		some[n] = (uint8_t) (n * 7 + n / 256);
	}
	// Written in pieces, made longer and shorter, moved to another directory, and filled up until there is no more room
	file = pcDiskMake(&pc, "A:\\PIECES.DAT", 0x20, PC_DISK_DATE, 0);
	for (unsigned n = 0; n < sizeof(some); n += 700) {
		good &= pcDiskWrite(&pc, file, n, some + n, sizeof(some) - n < 700 ? sizeof(some) - n : 700) > 0;
	}
	good &= pcDiskResize(&pc, file, 9000) && pcDiskResize(&pc, file, 4100) && pcDiskWrite(&pc, file, 4100, some + 4100, 900) == 900;
	file = pcDiskRename(&pc, file, "A:\\ONE\\MOVED.DAT");
	good &= pcDiskFind(&pc, "A:\\PIECES.DAT") < 0 && file == pcDiskFind(&pc, "A:\\ONE\\MOVED.DAT") &&
		pcDiskRead(&pc, file, 0, back, sizeof(back)) == sizeof(back) && !memcmp(back, some, sizeof(some));
	for (unsigned n = 0; n < 40; n++) {
		char path[PC_PATH];
		snprintf(path, sizeof(path), "A:\\ONE\\F%u", n);
		good &= pcDiskMake(&pc, path, 0x20, PC_DISK_DATE, 0) >= 0;
	}
	good &= pcDiskRemove(&pc, pcDiskFind(&pc, "A:\\ONE\\F7")) && pcDiskFind(&pc, "A:\\ONE\\F7") < 0 && pcDiskFind(&pc, "A:\\ONE\\F39") >= 0;
	uint32_t filled = 0;
	file = pcDiskMake(&pc, "A:\\FULL", 0x20, PC_DISK_DATE, 0);
	for (uint32_t did; (did = pcDiskWrite(&pc, file, filled, some, sizeof(some))); filled += did) {}
	good &= filled > 300000 && filled < 354 * 1024 && filled % 1024 == 0;
	FILE* const to = out ? fopen(out, "wb") : NULL;
	if (to) {
		static uint8_t whole[360 << 10];
		pcDiskRead(&pc, pcDiskFind(&pc, "DISKS\\OTHER.IMG"), 0, whole, sizeof(whole));
		fwrite(whole, 1, sizeof(whole), to);
		fclose(to);
	}
	printf("files on a disk %s, %u bytes filled it\n", good ? "good" : "WRONG", (unsigned) filled);
	if (!good) {
		for (unsigned i = 0; i < 1200; i++) {
			putchar(pc.ram[0xb8000 + i * 2] >= ' ' ? pc.ram[0xb8000 + i * 2] : ' ');
			if (i % 80 == 79) { putchar('\n'); }
		}
	}
	pcDestroy(&pc);
	return good;
}

// Without a floppy drive A has the game's files, by path and by where one is; with one it has its own
static bool without(void) {
	static struct Pc pc;
	struct PcContent const content = { .count = 1, .name = gameName, .size = gameSize, .read = gameRead };
	if (!pcCreate(&pc, 1 << 20) || !pcDiskGive(&pc, &content)) {
		return false;
	}
	pcPower(&pc);
	for (unsigned n = 0; n < 30; n++) {
		pcRunFrame(&pc);
	}
	char out[PC_PATH];
	bool good = !pcWhole(&pc, "a:part.dat", out) && pcDiskFind(&pc, out) >= 0;
	good &= !pcWhole(&pc, "A:\\PART.DAT", out) && pcDiskFind(&pc, out) >= 0 && pcWhole(&pc, "E:PART.DAT", out);
	pcDestroy(&pc);
	printf("without a floppy drive A is %s\n", good ? "good" : "WRONG");
	return good;
}

int main(int count, char** arguments) {
	memcpy(image[0], sector, sizeof(sector));
	image[0][510] = 0x55;
	image[0][511] = 0xaa;
	memcpy(image[0] + (27 + 1) * 512, "0 the disk", 11);
	bool const all = starts(1, PC_8088) & starts(3, PC_8088) & starts(3, PC_80486);
	return !(all & without() & files(count > 1 ? arguments[1] : NULL));
}
