/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// COPY, as batch files use it to choose between settings: several files by a pattern, to here, a folder or another name

#include "pc/pc.h"

#include <stdio.h>
#include <string.h>

static struct Pc pc;
static int failed;
#define CHECK(ok) do { if (!(ok)) { printf("%s:%d: %s\n", __FILE__, __LINE__, #ok); failed = 1; } } while (0)

static const struct { const char* name, * text; } files[] = {
	{ "GO.BAT", "@echo off\r\ndel game.cfg\r\ncopy .\\sb16\\*.*\r\ncopy /y sb16\\game.cfg other\\new.ini > nul\r\ncopy *.cfg other\\*.bak\r\ncopy sb16 whole\r\n"
		"copy other\\a?.dat z?.*\r\ncopy more.cfg\r\ncopy *.xyz other\r\necho end\r\n" },
	{ "GAME.CFG", "old" }, { "MORE.CFG", "more" },
	{ "SB16/GAME.CFG", "blaster" }, { "SB16/B.TXT", "b" }, { "SB16/DEEP/C.TXT", "c" },
	{ "OTHER/AB.DAT", "ab" }, { "OTHER/AC.DAT", "ac" }, { "WHOLE/B.TXT", "a longer one" },
};
static const char* name(void* from, unsigned n) { return (void) from, files[n].name; }
static int64_t size(void* from, unsigned n) { return (void) from, (int64_t) strlen(files[n].text); }
static bool readFile(void* from, unsigned n, uint32_t at, void* to, uint32_t count) {
	memcpy(to, files[n].text + at, count);
	return (void) from, true;
}

static bool has(const char* path, const char* text) {
	char some[64] = "";
	int const file = pcDiskFind(&pc, path);
	struct PcInfo info;
	return file >= 0 && pcDiskInfo(&pc, file, &info) && info.size == strlen(text) && pcDiskRead(&pc, file, 0, some, sizeof(some) - 1) == info.size && !strcmp(some, text);
}

int main(void) {
	struct PcContent const content = { .count = sizeof(files) / sizeof(*files), .name = name, .size = size, .read = readFile, .program = "GO.BAT" };
	CHECK(pcCreate(&pc, 1 << 20) && pcDiskGive(&pc, &content));
	pcPower(&pc);
	for (unsigned n = 0; n < 300; n++) {
		pcRunFrame(&pc);
	}
	CHECK(has("GAME.CFG", "blaster") && has("B.TXT", "b") && pcDiskFind(&pc, "C.TXT") < 0);
	CHECK(has("OTHER\\NEW.INI", "blaster"));
	CHECK(has("OTHER\\GAME.BAK", "blaster") && has("OTHER\\MORE.BAK", "more"));
	CHECK(has("WHOLE\\GAME.CFG", "blaster") && has("WHOLE\\B.TXT", "b"));
	CHECK(has("ZB.DAT", "ab") && has("ZC.DAT", "ac"));
	CHECK(has("SB16\\GAME.CFG", "blaster") && has("MORE.CFG", "more"));
	char screen[25 * 81 + 1];
	for (unsigned n = 0; n < 25 * 81; n++) {
		screen[n] = n % 81 == 80 ? '\n' : (char) pcRead8(&pc, PC_CGA + (n / 81 * 80 + n % 81) * 2);
	}
	screen[25 * 81] = 0;
	CHECK(strstr(screen, "2 file(s) copied") && strstr(screen, "onto itself") && strstr(screen, "File not found - *.XYZ") && strstr(screen, "\nend"));
	if (failed) {
		puts(screen);
	}
	pcDestroy(&pc);
	puts(failed ? "FAILED" : "OK");
	return failed;
}
