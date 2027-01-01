/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The list of a game's programs: it comes first, or when the one that was started has ended, and what is chosen is
// marked or starts by itself from then on, but for a setup.

#include "pc/pc.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// One that ends at once; and one that says so and stays: mov ah, 9; mov dx, 109h; int 21h; jmp $
static uint8_t const ends[] = { 0xcd, 0x20 }, stays[] = { 0xb4, 0x09, 0xba, 0x09, 0x01, 0xcd, 0x21, 0xeb, 0xfe, 'P', 'L', 'A', 'Y', 'S', '$' };
static const char* const names[] = { "game/GAME.COM", "game/SUB/OTHER.COM", "game/THIRD.COM", "game/READ.ME", "game/EMPTY/", "game/SUB/", "game/SETUP.COM" };
static const char* name(void* from, unsigned n) { return (void) from, names[n]; }
static int64_t size(void* from, unsigned n) { return (void) from, n == 1 || n == 6 ? (int64_t) sizeof(stays) : (int64_t) sizeof(ends); }
static bool readFile(void* from, unsigned n, uint32_t at, void* to, uint32_t count) {
	(void) from;
	memcpy(to, (n == 1 || n == 6 ? stays : ends) + at, count);
	return true;
}

static struct Pc pc;
static unsigned failures;
#define CHECK(what) do { if (!(what)) { failures++; printf("menutest: line %d: %s\n", __LINE__, #what); } } while (0)

static void frames(unsigned count) {
	while (count--) {
		pcRunFrame(&pc);
	}
}
static void key(uint8_t code) {
	pcKey(&pc, code, true);
	frames(4);
	pcKey(&pc, code, false);
	frames(8);
}
static bool shows(const char* text) {
	static char screen[25 * 80 + 1];
	for (unsigned n = 0; n < 25 * 80; n++) {
		uint8_t const c = pcRead8(&pc, 0xb8000 + n * 2);
		screen[n] = c ? (char) c : ' ';
	}
	return strstr(screen, text) != NULL;
}
static void power(uint8_t menu) {
	pc.menu = menu;
	pcPower(&pc);
	frames(250);
}

int main(void) {
	enum { UP = 0x48, DOWN = 0x50, ENTER = 0x1c, ESCAPE = 1 };
	struct PcContent const content = { .count = 7, .name = name, .size = size, .read = readFile };
	for (unsigned card = 0; card < 2; card++) {
		CHECK(pcCreate(&pc, 1 << 20) && pcDiskGive(&pc, &content));
		pc.card = card ? PC_CARD_VGA : PC_CARD_CGA;
		CHECK(!strcmp(pc.program, "GAME.COM") && pcDiskPrograms(&pc) == 4);
		struct PcInfo info;
		CHECK(pcDiskInfo(&pc, pcDiskFind(&pc, "EMPTY"), &info) && info.attributes & PC_DIRECTORY);

		// Without the list, the prompt
		power(PC_MENU_NEVER);
		CHECK(shows("C:\\>") && !shows("Press any key"));
		// The likeliest ends: the list, and from it the prompt
		power(PC_MENU_AFTER);
		CHECK(shows("Press any key for the list") && !shows("Enter or A: start"));
		key(DOWN);
		CHECK(shows("\x10" " GAME.COM") && shows("  THIRD.COM") && shows("SUB\\"));
		key(UP);          // (past the folder's name, from the first to the last)
		CHECK(shows("  GAME.COM") && shows("\x10   OTHER.COM"));
		key(ESCAPE);
		CHECK(shows("C:\\>") && !shows("Enter or A: start"));

		// Another one is chosen, also from a state of the list
		power(PC_MENU_AFTER);
		key(DOWN);
		key(UP);
		uint8_t* const state = calloc(1, pcStateSize(&pc));
		pcSaveState(&pc, state);
		key(ENTER);
		CHECK(shows("PLAYS") && !shows("Enter or A: start"));
		key(DOWN);
		CHECK(pcLoadState(&pc, state, pcStateSize(&pc)) && shows("\x10   OTHER.COM"));
		frames(1);
		key(ENTER);
		CHECK(shows("PLAYS"));
		free(state);
		// And starts by itself from then on, or is the one that is marked
		power(PC_MENU_AFTER);
		CHECK(shows("PLAYS") && !shows("Press any key"));
		power(PC_MENU_FIRST);
		CHECK(shows("\x10   OTHER.COM") && !shows("PLAYS"));
		// A setup is run once, and the mark stays with the game
		unsigned tries = 0;
		while (!shows("\x10" " SETUP.COM") && tries++ < 4) {
			key(DOWN);
		}
		CHECK(pcMenuShown(&pc));
		key(ENTER);
		CHECK(shows("PLAYS") && !pcMenuShown(&pc));
		power(PC_MENU_FIRST);
		CHECK(shows("\x10   OTHER.COM") && shows("  SETUP.COM"));
		// All in one list
		pc.menuFlat = true;
		power(PC_MENU_FIRST);
		CHECK(shows("\x10 OTHER.COM      in SUB") && !shows("SUB\\"));
		key(UP);
		CHECK(shows("  OTHER.COM      in SUB"));
		pc.menuFlat = false;
		power(PC_MENU_NEVER);
		CHECK(shows("C:\\>"));
		pcDestroy(&pc);
	}
	printf("menutest: %u failures\n", failures);
	return failures != 0;
}
