/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// mousetest [286]: the mouse and its driver, as a DOS program uses them (mouseprog.S), with each card, and with a save state
// put back at every frame

#include "pc/pc.h"
#include "mouseprog.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct Pc pc;
static int failures;
#define CHECK(what) do { if (!(what)) { printf("%s:%d: %s\n", __FILE__, __LINE__, #what); failures++; } } while (0)

static const char* name(void* from, unsigned n) { return (void) from, (void) n, "MOUSE.COM"; }
static int64_t size(void* from, unsigned n) { return (void) from, (void) n, (int64_t) sizeof(mouseProgram); }
static bool readFile(void* from, unsigned n, uint32_t at, void* to, uint32_t count) {
	memcpy(to, mouseProgram + at, count);
	return (void) from, (void) n, true;
}

static uint32_t text(void) { return pcHasHerc(&pc) ? PC_HERC : PC_CGA; }
static const char* look(void) {
	static char screen[25 * 81 + 1];
	for (unsigned n = 0; n < 25 * 81; n++) {
		screen[n] = n % 81 == 80 ? '\n' : (char) pcRead8(&pc, text() + (n / 81 * 80 + n % 81) * 2);
	}
	return screen;
}
static uint8_t attribute(unsigned row, unsigned column) { return pcRead8(&pc, text() + (row * 80 + column) * 2 + 1); }

static uint8_t* state;
static void frames(unsigned count, bool replaced) {
	while (count--) {
		pcRunFrame(&pc);
		if (replaced) {
			pcSaveState(&pc, state);
			memset(&pc.m, 0x55, sizeof(pc.m));
			CHECK(pcLoadState(&pc, state, pcStateSize(&pc)));
		}
	}
}

static void run(bool replaced) {
	pcPower(&pc);
	frames(60, replaced);
	CHECK(attribute(12, 40) == 0x70);    // the pointer, in the middle
	for (unsigned n = 0; n < 8; n++) {
		pcMouse(&pc, 10, 8, 0);
		frames(1, replaced);
	}
	CHECK(attribute(12, 40) == 0x07 && attribute(16, 50) == 0x70);
	pcMouse(&pc, 0, 0, 1);
	frames(2, replaced);
	CHECK(pc.m.mouse.buttons == 1);
	pcMouse(&pc, 0, 0, 0);
	frames(700, replaced);
	const char* const screen = look();
	const char* const done = strstr(screen, "                    mouse done");
	if (!done) {
		puts(screen);
		failures++;
	}
}

int main(int argc, char** argv) {
	(void) argv;
	struct PcContent const content = { .count = 1, .name = name, .size = size, .read = readFile };
	if (!pcCreate(&pc, 1 << 20) || !pcDiskGive(&pc, &content)) {
		return 1;
	}
	state = malloc(pcStateSize(&pc));
	pc.processor = argc > 1 ? (!strcmp(argv[1], "486") ? PC_80486 : !strcmp(argv[1], "386") ? PC_80386 : PC_80286) : PC_8088;
	for (unsigned card = 0; card < PC_CARDS; card++) {
		pc.card = (uint8_t) card;
		run(false);
		run(true);
	}
	free(state);
	pcDestroy(&pc);
	puts(failures ? "mousetest failed" : "OK");
	return failures != 0;
}
