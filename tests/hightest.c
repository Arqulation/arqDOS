/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// The memory past the first megabyte and the 80286's protected mode, as a DOS program uses them (highprog.S)

#include "pc/pc.h"
#include "highprog.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct Pc pc;
static const char* name(void* from, unsigned n) { return (void) from, (void) n, "HIGH.COM"; }
static int64_t size(void* from, unsigned n) { return (void) from, (void) n, (int64_t) sizeof(highProgram); }
static bool readFile(void* from, unsigned n, uint32_t at, void* to, uint32_t count) {
	memcpy(to, highProgram + at, count);
	return (void) from, (void) n, true;
}

static const char* look(void) {
	static char screen[25 * 81 + 1];
	for (unsigned n = 0; n < 25 * 81; n++) {
		screen[n] = n % 81 == 80 ? '\n' : (char) pcRead8(&pc, PC_CGA + (n / 81 * 80 + n % 81) * 2);
	}
	return screen;
}

int main(int argc, char** argv) {
	struct PcContent const content = { .count = 1, .name = name, .size = size, .read = readFile };
	if (!pcCreate(&pc, 4 << 20) || !pcDiskGive(&pc, &content)) {
		return 1;
	}
	int failures = 0;
	pc.processor = argc > 1 && !strcmp(argv[1], "486") ? PC_80486 : argc > 1 && !strcmp(argv[1], "386") ? PC_80386 : PC_80286;
	uint8_t* const state = malloc(pcStateSize(&pc));
	for (unsigned round = 0; round < 3; round++) {
		pcPower(&pc);
		for (unsigned n = 0; n < 200; n++) {
			pcRunFrame(&pc);
			if (round && state) {        // (the same with a state saved and loaded at each frame)
				pcSaveState(&pc, state);
				memset(&pc.m, 0x55, sizeof(pc.m));
				failures += !pcLoadState(&pc, state, pcStateSize(&pc));
			}
		}
		const char* const screen = look();
		// (Its letters would be on the line above)
		const char* const done = strstr(screen, " high done");
		if (!done || done - screen < 81 || done[-81] != ' ') {
			puts(screen);
			failures++;
		}
	}
	// An 8088 has no such memory, and the program can only say so
	pc.processor = PC_8088;
	pcPower(&pc);
	pcRunFrame(&pc);
	failures += pc.m.gate.a20 != 0;
	free(state);
	pcDestroy(&pc);
	puts(failures ? "hightest failed" : "OK");
	return failures != 0;
}
