/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The screen's control codes: what a program prints by DOS with ANSI.SYS's codes in it, and where it comes, in what colors.

#include "pc/pc.h"

#include <stdio.h>
#include <string.h>

// mov ah,9; mov dx,109h; int 21h; jmp $; and the text
static uint8_t const start[] = { 0xb4, 0x09, 0xba, 0x09, 0x01, 0xcd, 0x21, 0xeb, 0xfe };
static const char text[] = "gone\x1b[2J" "a\x1b[1;33;44mb\x1b[5;10Hc\x1b[s\x1b[2A\x1b[3Dd\x1b[u" "e\x1b[0m\x1b[7mf\x1b[0m" "\x1b[10;1Hlong\x1b[10;3H\x1b[K"
	"\x1b[3;99Hg\x1b[=3h\x1b[6;1Hh\x1b" "i\x1b[12;80Hj\x1b[8;5fk$";
static const char* name(void* from, unsigned n) { return (void) from, (void) n, "game/GAME.COM"; }
static int64_t size(void* from, unsigned n) { return (void) from, (void) n, (int64_t) (sizeof(start) + sizeof(text)); }
static bool readFile(void* from, unsigned n, uint32_t at, void* to, uint32_t count) {
	uint8_t whole[sizeof(start) + sizeof(text)];
	(void) from, (void) n;
	memcpy(whole, start, sizeof(start));
	memcpy(whole + sizeof(start), text, sizeof(text));
	memcpy(to, whole + at, count);
	return true;
}

static struct Pc pc;
static unsigned failures;
static void at(unsigned row, unsigned column, char character, uint8_t color) {
	uint32_t const cell = 0xb8000 + (row - 1) * 160 + (column - 1) * 2;
	uint8_t const c = pcRead8(&pc, cell), its = pcRead8(&pc, cell + 1);
	if (c != (uint8_t) character || its != color) {
		failures++;
		printf("ansitest: %u,%u: %02x in %02x rather than %02x in %02x\n", row, column, c, its, (uint8_t) character, color);
	}
}

int main(void) {
	struct PcContent const content = { .count = 1, .name = name, .size = size, .read = readFile };
	if (!pcCreate(&pc, 1 << 20) || !pcDiskGive(&pc, &content)) {
		return 1;
	}
	pcPower(&pc);
	for (unsigned n = 0; n < 250; n++) {
		pcRunFrame(&pc);
	}
	at(1, 1, 'a', 0x07);
	at(1, 2, 'b', 0x1e);
	at(1, 3, ' ', 0x07);
	at(5, 10, 'c', 0x1e);
	at(3, 8, 'd', 0x1e);
	at(5, 11, 'e', 0x1e);
	at(5, 12, 'f', 0x70);
	at(10, 2, 'o', 0x07);
	at(10, 3, ' ', 0x07);
	at(10, 4, ' ', 0x07);
	at(3, 80, 'g', 0x07);            // (past the edge is the last place)
	at(6, 1, 'h', 0x07);
	at(6, 2, 27, 0x07);              // (not a code: an arrow)
	at(6, 3, 'i', 0x07);
	at(12, 80, 'j', 0x07);
	at(8, 5, 'k', 0x07);
	pcDestroy(&pc);
	printf("ansitest: %u failures\n", failures);
	return failures != 0;
}
