/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// A CD made here, of a data track and one of music, in drive D: a program asks MSCDEX for it, reads its files by DOS, sees that they can't be
// changed, plays the music and calls the driver itself.

#include "pc/pc.h"

#include <disc.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/*
org 100h
	push cs
	pop es
	mov ax,1500h
	xor bx,bx
	int 2fh
	cmp bx,1
	jne near bad
	cmp cx,3
	jne near bad
	mov byte [step],'2'
	mov ah,0eh		; go to D:
	mov dl,3
	int 21h
	mov ah,19h
	int 21h
	cmp al,3
	jne near bad
	mov ah,3bh
	mov dx,dir
	int 21h
	jc near bad
	mov byte [step],'3'
	mov ax,3d02h		; by the current directory
	mov dx,file
	int 21h
	jc near bad
	mov bx,ax
	mov ah,3fh
	mov cx,100
	mov dx,buf
	int 21h
	jc near bad
	cmp ax,26
	jne near bad
	mov ax,4400h
	int 21h
	test dh,80h
	jz near bad
	mov ah,40h		; can't be written
	mov cx,1
	mov dx,buf
	int 21h
	jnc near bad
	mov byte [step],'4'
	mov ah,3ch
	xor cx,cx
	mov dx,newf
	int 21h
	jnc near bad
	mov ah,4eh		; found on D:
	mov cx,16h
	mov dx,all
	int 21h
	jc near bad
	cmp word [9eh],'SU'
	jne near bad
	mov ah,4fh
	int 21h
	jc near bad
	mov ah,4fh
	int 21h
	jnc near bad
	mov byte [step],'5'
	mov ax,1510h		; the tracks
	mov cx,3
	mov bx,rq
	mov word [rq+14],io
	mov [rq+16],cs
	int 2fh
	jc near bad
	test byte [rq+4],80h
	jnz near bad
	cmp word [io+1],0201h
	jne near bad
	mov byte [io],11
	mov byte [io+1],2
	mov ax,1510h
	mov bx,rq
	int 2fh
	cmp byte [io+6],0
	jne near bad
	mov eax,[io+2]
	mov [play+14],eax
	mov byte [step],'6'
	mov ax,1510h		; play
	mov bx,play
	int 2fh
	test byte [play+4],80h
	jnz near bad
	mov byte [io],6
	mov ax,1510h
	mov bx,rq
	int 2fh
	test byte [io+2],4
	jz near bad
	mov byte [step],'7'	; the driver called as DOS does
	mov ax,1501h
	mov bx,hdr
	int 2fh
	les di,[hdr+1]
	mov ax,[es:di+6]
	mov [far1],ax
	mov ax,[es:di+8]
	mov [far2],ax
	mov [far1+2],es
	mov [far2+2],es
	push cs
	pop es
	mov byte [io],7
	mov byte [io+1],0
	mov bx,rq
	call far [far1]
	call far [far2]
	cmp word [io+2],2048
	jne near bad
	mov dx,buf
	mov ah,9
	int 21h
	mov ah,0
	int 16h
	mov ax,4c00h
	int 21h
bad:	mov dx,no
	mov ah,9
	int 21h
	mov ax,4c01h
	int 21h
dir:	db 'd:\sub',0
file:	db 'hellolong.txt',0
newf:	db 'd:\new',0
all:	db 'd:\*.*',0
no:	db 'failed at '
step:	db '1$'
rq:	db 26,0,3,0,0,0,0,0,0,0,0,0,0,0
	dd 0
	dw 11
	times 8 db 0
play:	db 22,0,84h,0,0,0,0,0,0,0,0,0,0,1
	dd 0
	dd 150
io:	db 10
	times 12 db 0
hdr:	times 5 db 0
far1:	dd 0
far2:	dd 0
buf:
*/
static uint8_t const program[] = {
	0x0e, 0x07, 0xb8, 0x00, 0x15, 0x31, 0xdb, 0xcd, 0x2f, 0x83, 0xfb, 0x01, 0x0f, 0x85, 0x75, 0x01, 0x83, 0xf9, 0x03, 0x0f,
	0x85, 0x6e, 0x01, 0xc6, 0x06, 0xbe, 0x02, 0x32, 0xb4, 0x0e, 0xb2, 0x03, 0xcd, 0x21, 0xb4, 0x19, 0xcd, 0x21, 0x3c, 0x03,
	0x0f, 0x85, 0x59, 0x01, 0xb4, 0x3b, 0xba, 0x91, 0x02, 0xcd, 0x21, 0x0f, 0x82, 0x4e, 0x01, 0xc6, 0x06, 0xbe, 0x02, 0x33,
	0xb8, 0x02, 0x3d, 0xba, 0x98, 0x02, 0xcd, 0x21, 0x0f, 0x82, 0x3d, 0x01, 0x89, 0xc3, 0xb4, 0x3f, 0xb9, 0x64, 0x00, 0xba,
	0x0c, 0x03, 0xcd, 0x21, 0x0f, 0x82, 0x2d, 0x01, 0x83, 0xf8, 0x1a, 0x0f, 0x85, 0x26, 0x01, 0xb8, 0x00, 0x44, 0xcd, 0x21,
	0xf6, 0xc6, 0x80, 0x0f, 0x84, 0x1a, 0x01, 0xb4, 0x40, 0xb9, 0x01, 0x00, 0xba, 0x0c, 0x03, 0xcd, 0x21, 0x0f, 0x83, 0x0c,
	0x01, 0xc6, 0x06, 0xbe, 0x02, 0x34, 0xb4, 0x3c, 0x31, 0xc9, 0xba, 0xa6, 0x02, 0xcd, 0x21, 0x0f, 0x83, 0xfa, 0x00, 0xb4,
	0x4e, 0xb9, 0x16, 0x00, 0xba, 0xad, 0x02, 0xcd, 0x21, 0x0f, 0x82, 0xec, 0x00, 0x81, 0x3e, 0x9e, 0x00, 0x53, 0x55, 0x0f,
	0x85, 0xe2, 0x00, 0xb4, 0x4f, 0xcd, 0x21, 0x0f, 0x82, 0xda, 0x00, 0xb4, 0x4f, 0xcd, 0x21, 0x0f, 0x83, 0xd2, 0x00, 0xc6,
	0x06, 0xbe, 0x02, 0x35, 0xb8, 0x10, 0x15, 0xb9, 0x03, 0x00, 0xbb, 0xc0, 0x02, 0xc7, 0x06, 0xce, 0x02, 0xf2, 0x02, 0x8c,
	0x0e, 0xd0, 0x02, 0xcd, 0x2f, 0x0f, 0x82, 0xb4, 0x00, 0xf6, 0x06, 0xc4, 0x02, 0x80, 0x0f, 0x85, 0xab, 0x00, 0x81, 0x3e,
	0xf3, 0x02, 0x01, 0x02, 0x0f, 0x85, 0xa1, 0x00, 0xc6, 0x06, 0xf2, 0x02, 0x0b, 0xc6, 0x06, 0xf3, 0x02, 0x02, 0xb8, 0x10,
	0x15, 0xbb, 0xc0, 0x02, 0xcd, 0x2f, 0x80, 0x3e, 0xf8, 0x02, 0x00, 0x0f, 0x85, 0x86, 0x00, 0x66, 0xa1, 0xf4, 0x02, 0x66,
	0xa3, 0xea, 0x02, 0xc6, 0x06, 0xbe, 0x02, 0x36, 0xb8, 0x10, 0x15, 0xbb, 0xdc, 0x02, 0xcd, 0x2f, 0xf6, 0x06, 0xe0, 0x02,
	0x80, 0x75, 0x6a, 0xc6, 0x06, 0xf2, 0x02, 0x06, 0xb8, 0x10, 0x15, 0xbb, 0xc0, 0x02, 0xcd, 0x2f, 0xf6, 0x06, 0xf4, 0x02,
	0x04, 0x74, 0x56, 0xc6, 0x06, 0xbe, 0x02, 0x37, 0xb8, 0x01, 0x15, 0xbb, 0xff, 0x02, 0xcd, 0x2f, 0xc4, 0x3e, 0x00, 0x03,
	0x26, 0x8b, 0x45, 0x06, 0xa3, 0x04, 0x03, 0x26, 0x8b, 0x45, 0x08, 0xa3, 0x08, 0x03, 0x8c, 0x06, 0x06, 0x03, 0x8c, 0x06,
	0x0a, 0x03, 0x0e, 0x07, 0xc6, 0x06, 0xf2, 0x02, 0x07, 0xc6, 0x06, 0xf3, 0x02, 0x00, 0xbb, 0xc0, 0x02, 0xff, 0x1e, 0x04,
	0x03, 0xff, 0x1e, 0x08, 0x03, 0x81, 0x3e, 0xf4, 0x02, 0x00, 0x08, 0x75, 0x10, 0xba, 0x0c, 0x03, 0xb4, 0x09, 0xcd, 0x21,
	0xb4, 0x00, 0xcd, 0x16, 0xb8, 0x00, 0x4c, 0xcd, 0x21, 0xba, 0xb4, 0x02, 0xb4, 0x09, 0xcd, 0x21, 0xb8, 0x01, 0x4c, 0xcd,
	0x21, 0x64, 0x3a, 0x5c, 0x73, 0x75, 0x62, 0x00, 0x68, 0x65, 0x6c, 0x6c, 0x6f, 0x6c, 0x6f, 0x6e, 0x67, 0x2e, 0x74, 0x78,
	0x74, 0x00, 0x64, 0x3a, 0x5c, 0x6e, 0x65, 0x77, 0x00, 0x64, 0x3a, 0x5c, 0x2a, 0x2e, 0x2a, 0x00, 0x66, 0x61, 0x69, 0x6c,
	0x65, 0x64, 0x20, 0x61, 0x74, 0x20, 0x31, 0x24, 0x1a, 0x00, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0b, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x16, 0x00, 0x84, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x96, 0x00, 0x00, 0x00, 0x0a, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00,
};
static const char* name(void* from, unsigned n) { return (void) from, (void) n, "CDTEST.COM"; }
static int64_t size(void* from, unsigned n) { return (void) from, (void) n, (int64_t) sizeof(program); }
static bool readFile(void* from, unsigned n, uint32_t at, void* to, uint32_t count) {
	(void) from, (void) n;
	memcpy(to, program + at, count);
	return true;
}

enum { SECTORS = 24, MUSIC = 225 };
static uint8_t image[SECTORS * 2048], music[MUSIC * 2352];

static void both(uint8_t* at, uint32_t value) {
	for (unsigned n = 0; n < 4; n++) {
		at[n] = at[7 - n] = (uint8_t) (value >> n * 8);
	}
}
static uint8_t* entry(uint8_t* at, const char* what, unsigned length, uint32_t sector, uint32_t bytes, uint8_t flags) {
	at[0] = (uint8_t) ((33 + length + 1) & ~1u);
	both(at + 2, sector);
	both(at + 10, bytes);
	memcpy(at + 18, (uint8_t const[]) { 95, 6, 15, 12, 30, 0, 0 }, 7);
	at[25] = flags;
	at[28] = at[31] = 1;
	at[32] = (uint8_t) length;
	memcpy(at + 33, what, length);
	return at + at[0];
}

static bool makeDisc(const char* folder, char cue[512]) {
	static char const text[] = "the CD's file was read OK$";
	uint8_t* const v = image + 16 * 2048, * at = image + 18 * 2048;
	memcpy(v, "\1CD001\1", 7);
	memset(v + 40, ' ', 32);
	memcpy(v + 40, "TESTDISC95", 10);
	entry(v + 156, "", 1, 18, 2048, 2);
	memcpy(v + 2048, "\377CD001\1", 7);
	at = entry(at, "", 1, 18, 2048, 2);
	at = entry(at, "\1", 1, 18, 2048, 2);
	at = entry(at, "SUB", 3, 19, 2048, 2);
	entry(at, "ZERO.DAT;1", 10, 21, 3000, 0);
	at = image + 19 * 2048;
	at = entry(at, "", 1, 19, 2048, 2);
	at = entry(at, "\1", 1, 18, 2048, 2);
	entry(at, "HELLOLONG.TXT;1", 15, 20, sizeof(text) - 1, 0);
	memcpy(image + 20 * 2048, text, sizeof(text));
	for (unsigned n = 0; n < sizeof(music) / 4; n++) {
		int16_t const wave = (int16_t) (16000 * sin(n * 6.283185307179586 * 1000 / 44100));
		music[n * 4] = (uint8_t) wave;
		music[n * 4 + 1] = (uint8_t) (wave >> 8);
	}
	char file[512];
	snprintf(file, sizeof(file), "%s/data.iso", folder);
	FILE* f = fopen(file, "wb");
	bool good = f && fwrite(image, 1, sizeof(image), f) == sizeof(image) && !fclose(f);
	snprintf(file, sizeof(file), "%s/music.bin", folder);
	f = fopen(file, "wb");
	good = good && f && fwrite(music, 1, sizeof(music), f) == sizeof(music) && !fclose(f);
	snprintf(cue, 512, "%s/disc.cue", folder);
	f = fopen(cue, "w");
	return good && f && fputs("FILE \"data.iso\" BINARY\n TRACK 01 MODE1/2048\n  INDEX 01 00:00:00\n"
		"FILE \"music.bin\" BINARY\n TRACK 02 AUDIO\n  INDEX 01 00:00:00\n", f) >= 0 && !fclose(f);
}

// The picture's text, by the CGA's memory
static bool shows(const struct Pc* pc, const char* what) {
	size_t const length = strlen(what);
	for (unsigned at = 0; at + length <= 2000; at++) {
		unsigned n = 0;
		while (n < length && pc->ram[0xb8000 + (at + n) * 2] == (uint8_t) what[n]) {
			n++;
		}
		if (n == length) {
			return true;
		}
	}
	return false;
}

int main(void) {
	static struct Pc pc, other;
	char folder[] = "/tmp/arqdos-cd-XXXXXX", cue[512], file[512];
	bool good = mkdtemp(folder) && makeDisc(folder, cue);
	struct Disc* const disc = good ? discOpen(cue) : NULL;
	struct Disc* const discs[] = { disc };
	struct PcContent const content = { .count = 1, .name = name, .size = size, .read = readFile };
	good = disc && pcCreate(&pc, 1 << 24) && pcDiskGive(&pc, &content) && pcCdGive(&pc, discs, 1);
	if (!good) {
		printf("no disc\n");
		return 1;
	}
	pc.processor = PC_80386;
	pc.card = PC_CARD_CGA;
	pcPower(&pc);
	unsigned frames = 0;
	while (frames++ < 300 && !shows(&pc, "was read OK") && !shows(&pc, "failed at")) {
		pcRunFrame(&pc);
	}
	bool const read = shows(&pc, "the CD's file was read OK");
	if (!read) {
		for (unsigned n = 0; n < 2000; n++) {
			putchar(pc.ram[0xb8000 + n * 2] >= ' ' ? pc.ram[0xb8000 + n * 2] : ' ');
			if (n % 80 == 79) { putchar('\n'); }
		}
	}
	// Two seconds of a 1000 Hz tone on the left alone: how strong it is, and what else there is
	double sine = 0, cosine = 0, all = 0, right = 0;
	unsigned count = 0, silent = 0;
	size_t const bytes = pcStateSize(&pc);
	uint8_t* const state = malloc(bytes);
	pcRunFrame(&pc);
	for (unsigned n = 0; n < 60; n++) {
		if (n == 30) {
			// The state goes on in another PC with the same disc
			good = state && pcCreate(&other, 1 << 24) && pcDiskGive(&other, &content) && pcCdGive(&other, discs, 1);
			other.processor = PC_80386;
			pcSaveState(&pc, state);
			good = good && pcLoadState(&other, state, bytes);
		}
		pcRunFrame(&pc);
		if (n >= 30 && good) {
			pcRunFrame(&other);
			good = other.soundCount == pc.soundCount && !memcmp(other.sound, pc.sound, pc.soundCount * 4);
		}
		for (unsigned i = 0; i < pc.soundCount && count < 960 * 48; i++, count++) {   // (whole waves)
			double const x = pc.sound[i * 2], turn = count * 6.283185307179586 * 1000 / 48000;
			sine += x * sin(turn);
			cosine += x * cos(turn);
			all += x * x;
			right += abs(pc.sound[i * 2 + 1]);
		}
	}
	double const loud = 2 * hypot(sine, cosine) / count, rest = sqrt(fabs(all / count - loud * loud / 2));
	for (unsigned n = 0; n < 120; n++) {
		pcRunFrame(&pc);
		for (unsigned i = 0; i < pc.soundCount && n > 100; i++) {
			silent |= (unsigned) abs(pc.sound[i * 2]);
		}
	}
	bool const music1 = loud > 11900 && loud < 12100 && rest < 20 && right / count < 1;
	printf("files %s, music %.0f with %.1f besides and %.2f on the right, %s after it, a state %s\n", read ? "read" : "NOT READ", loud, rest,
		right / count, silent ? "NOT SILENT" : "silent", good ? "the same" : "NOT THE SAME");
	pcDestroy(&pc);
	pcDestroy(&other);
	free(state);
	discClose(disc);
	static char const* const files[] = { "data.iso", "music.bin", "disc.cue" };
	for (unsigned n = 0; n < 3; n++) {
		snprintf(file, sizeof(file), "%s/%s", folder, files[n]);
		remove(file);
	}
	rmdir(folder);
	return !(read && music1 && !silent && good);
}
