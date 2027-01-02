/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// Our BIOS and DOS services: a batch file starts a program that tries them (dosprog.S), keys are typed, and the screen has to
// say that all went well. It is run again from a save state in the middle, and once more with the changes it left on the disk.

#include "pc/pc.h"
#include "dosprog.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;
#define CHECK(what) do { if (!(what)) { printf("%s:%d: %s\n", __FILE__, __LINE__, #what); failures++; } } while (0)

static struct Pc pc;
static uint8_t data[3000];
static char const batch[] = "@echo off\r\nset WHO=you\r\necho one>r.txt\r\nif %WHO%==you echo two >>r.txt\r\nif %WHO%==me echo three>>r.txt\r\n"
	"type r.txt > s.txt\r\ntype r.txt >>s.txt\r\necho unseen>nul\r\nsay>p.txt\r\nsay >>p.txt\r\nsay>nul\r\necho Hello %WHO% %0 %THEIRS%%LOST%\r\nif exist data.bin goto there\r\necho missing\r\n:there\r\n"
	"test\r\nif errorlevel 4 echo four\r\nif errorlevel 3 echo three\a\r\ncall \"\"\r\nchoice /c:xYz Which\r\nif errorlevel = 3 echo no\r\nif not errorlevel 3 if errorlevel 2 echo second\r\ncd sub\r\n";
// Says "nine" by AH=09h, "!" by 02h and "two" by 40h
static uint8_t const sayProgram[] = {
	0xba, 0x1b, 0x01, 0xb4, 0x09, 0xcd, 0x21, 0xb2, '!', 0xb4, 0x02, 0xcd, 0x21, 0xb4, 0x40, 0xbb, 0x01, 0x00, 0xb9, 0x03, 0x00, 0xba, 0x20, 0x01, 0xcd, 0x21, 0xc3,
	'n', 'i', 'n', 'e', '$', 't', 'w', 'o',
};
// (What it sets is taken, but for folders that aren't there)
static char const settings[] = "@echo off\r\nREM the game's\r\nset theirs=C:\\Sub\r\nSET LOST=C:\\NOWHERE\r\n";
static struct { const char* name; const void* bytes; uint32_t size; } const files[] = {
	{ "Go.bat", batch, sizeof(batch) - 1 }, { "test.com", dosProgram, sizeof(dosProgram) }, { "data.bin", data, sizeof(data) },
	{ "say.com", sayProgram, sizeof(sayProgram) }, { "autoexec.bat", settings, sizeof(settings) - 1 },
	{ "sub/", NULL, 0 }, { "sub/A long name.text", data, 5 }, { "sub/A long nose.text", data, 6 },
};
static const char* name(void* from, unsigned n) { return (void) from, files[n].name; }
static int64_t size(void* from, unsigned n) { return (void) from, files[n].size; }
static bool readFile(void* from, unsigned n, uint32_t at, void* to, uint32_t count) {
	memcpy(to, (const uint8_t*) files[n].bytes + at, count);
	return (void) from, true;
}

static const char* driven;            // the batch file beside the driver
static const char* driverName(void* from, unsigned n) { return (void) from, n ? "sbfmdrv.com" : "go.bat"; }
static int64_t driverSize(void* from, unsigned n) { return (void) from, n ? (int64_t) sizeof(sayProgram) : (int64_t) strlen(driven); }
static bool driverRead(void* from, unsigned n, uint32_t at, void* to, uint32_t count) {
	memcpy(to, (n ? sayProgram : (const uint8_t*) driven) + at, count);
	return (void) from, true;
}

static unsigned beeps;                // the sound's waves so far
static void frames(unsigned count) {
	static int was;
	while (count--) {
		pcRunFrame(&pc);
		for (unsigned n = 0; n < pc.soundCount; n++) {
			beeps += pc.sound[n * 2] > 1000 && was <= 1000;
			was = pc.sound[n * 2];
		}
	}
}
static char screen[25 * 81 + 1];
static const char* look(void) {
	char* to = screen;
	for (unsigned row = 0; row < 25; row++) {
		char* end = to;
		for (unsigned column = 0; column < 80; column++) {
			char const c = (char) pcRead8(&pc, PC_CGA + (row * 80 + column) * 2);
			to[column] = c;
			end = c != ' ' ? to + column + 1 : end;
		}
		to = end;
		*to++ = '\n';
	}
	*to = 0;
	return screen;
}
static void key(uint8_t code) {
	pcKey(&pc, code, true);
	frames(3);
	pcKey(&pc, code, false);
	frames(3);
}
static void keys(void) {
	static uint8_t const typed[] = { 0x1e, 0x48, 0x1e, 0x0e, 0x30, 0x2e, 0x1c, 0x1e, 0x15 };   // a, up, a, backspace, B (with shift), c, return; a, y
	for (unsigned n = 0; n < sizeof(typed); n++) {
		if (typed[n] == 0x30) {
			pcKey(&pc, 0x2a, true);
		}
		key(typed[n]);
		pcKey(&pc, 0x2a, false);
	}
	frames(60);
}

// dostest [286]: on an 80286
int main(int argc, char** argv) {
	(void) argv;
	for (unsigned n = 0; n < sizeof(data); n++) {
		data[n] = (uint8_t) n;
	}
	struct PcContent const content = { .count = sizeof(files) / sizeof(*files), .name = name, .size = size, .read = readFile };
	CHECK(pcCreate(&pc, 1 << 20) && pcDiskGive(&pc, &content));
	CHECK(!strcmp(pc.program, "GO.BAT"));
	pc.processor = argc > 1 ? (!strcmp(argv[1], "486") ? PC_80486 : !strcmp(argv[1], "386") ? PC_80386 : PC_80286) : PC_8088;
	pcPower(&pc);
	frames(220);
	CHECK(strstr(look(), "Hello you GO.BAT C:\\Sub\nchild") && strstr(screen, " key?\n"));
	if (failures) {
		puts(screen);
	}
	uint8_t* const state = malloc(pcStateSize(&pc));
	pcSaveState(&pc, state);
	beeps = 0;
	keys();
	CHECK(beeps >= 140 && beeps <= 200);   // 896 Hz for three to four of the timer's ticks
	static char first[sizeof(screen)];
	strcpy(first, look());
	CHECK(strstr(first, "\nchild key?Bc\n done") && strstr(first, "three\n") && strstr(first, "Which[x,Y,z]?y\nsecond\n") && !strstr(first, "no\n") && !strstr(first, "four") && strstr(first, "C:\\SUB>"));
	if (failures) {
		puts(first);
	}
	CHECK(pcLoadState(&pc, state, pcStateSize(&pc)));
	keys();
	CHECK(!strcmp(first, look()));

	// The prompt: a folder with long names, and a program that isn't there
	static uint8_t const dir[] = { 0x20, 0x17, 0x13, 0x1c, 0x2d, 0x1c };
	for (unsigned n = 0; n < sizeof(dir); n++) {
		key(dir[n]);
	}
	CHECK(strstr(look(), "ALONGN~1.TEX") && strstr(screen, "ALONGN~2.TEX") && strstr(screen, "2 file(s)") && strstr(screen, "Bad command"));

	// The changes outlive the machine: DATA.BIN as the program left it
	int const file = pcDiskFind(&pc, "DATA.BIN");
	uint8_t some[4];
	CHECK(file >= 0 && file < PC_DISK_FILES && pcDiskRead(&pc, file, 1499, some, 4) == 4 && !memcmp(some, "\xdb" "01\xde", 4));
	// What went to files by > and >>
	char said[40] = "";
	CHECK(pcDiskRead(&pc, pcDiskFind(&pc, "R.TXT"), 0, said, 39) == 11 && !strcmp(said, "one\r\ntwo \r\n"));
	CHECK(pcDiskRead(&pc, pcDiskFind(&pc, "S.TXT"), 0, said, 39) == 22 && !strcmp(said, "one\r\ntwo \r\none\r\ntwo \r\n") && !strstr(first, "unseen"));
	memset(said, 0, sizeof(said));
	CHECK(pcDiskRead(&pc, pcDiskFind(&pc, "P.TXT"), 0, said, 39) == 16 && !strcmp(said, "nine!twonine!two") && !strstr(first, "nine"));
	CHECK(pcDiskFind(&pc, "NEW.TXT") < 0 && pcDiskFind(&pc, "SUB\\NEWER.TXT") < 0);
	pcPower(&pc);
	frames(220);
	keys();
	CHECK(!strcmp(first, look()));

	// One of the player's deleted, made again, cut short and grown
	int again = pcDiskFind(&pc, "GO.BAT");
	CHECK(pcDiskRemove(&pc, again) && pcDiskFind(&pc, "GO.BAT") < 0);
	again = pcDiskMake(&pc, "GO.BAT", 0x20, 0, 0);
	CHECK(again >= 0 && pcDiskFind(&pc, "GO.BAT") == again && !pcDiskRead(&pc, again, 0, some, 4));
	CHECK(pcDiskResize(&pc, file, 1501) && pcDiskWrite(&pc, file, 1503, "x", 1) == 1);
	CHECK(pcDiskRead(&pc, file, 1500, some, 4) == 4 && !memcmp(some, "0\0\0x", 4));
	uint32_t const left = pcDiskFree(&pc);
	CHECK(pcDiskWrite(&pc, again, 0, pc.rom, 5000) == 5000 && pcDiskFree(&pc) == left - 5 * PC_DISK_BLOCK);
	CHECK(pcDiskRemove(&pc, again) && pcDiskFree(&pc) == left && pcDiskFind(&pc, "GO.BAT") < 0);

	// Anything at all in the save file mustn't matter
	uint32_t seed = 1;
	for (unsigned round = 0; round < 20; round++) {
		for (unsigned n = 0; n < 3000; n++) {
			seed = seed * 1103515245 + 12345;
			pc.ram[pc.ramSize + 8 + (seed >> 8) % (round & 1 ? 60000 : PC_DISK_SIZE - 8)] = (uint8_t) (seed >> 24);
		}
		pcPower(&pc);
		frames(10);
		struct PcInfo info;
		for (int n = 0; n < pcDiskCount(&pc); n++) {
			if (pcDiskInfo(&pc, n, &info)) {
				static uint8_t all[4096];
				pcDiskRead(&pc, n, info.size / 2, all, sizeof(all));
			}
		}
	}
	free(state);
	pcDestroy(&pc);

	// Creative's FM driver (here what says "nine") beside the game: started first, once, unless the batch file does it or there's no such card
	static const struct { const char* text; unsigned card, times; } drivers[] = {
		{ "echo game\r\n", PC_SOUND_SB2, 1 }, { "sbfmdrv\r\necho game\r\n", PC_SOUND_SB2, 1 }, { "echo game\r\n", PC_SOUND_ADLIB, 0 },
	};
	for (unsigned n = 0; n < sizeof(drivers) / sizeof(*drivers); n++) {
		driven = drivers[n].text;
		struct PcContent const two = { .count = 2, .name = driverName, .size = driverSize, .read = driverRead };
		CHECK(pcCreate(&pc, 1 << 20) && pcDiskGive(&pc, &two) && !strcmp(pc.program, "GO.BAT"));
		pc.soundCard = (uint8_t) drivers[n].card;
		pcPower(&pc);
		frames(220);
		unsigned times = 0;
		for (const char* c = look(); (c = strstr(c, "nine!two")); c++) {
			times++;
		}
		CHECK(times == drivers[n].times && strstr(screen, "game"));
		pcDestroy(&pc);
	}
	puts(failures ? "FAILED" : "OK");
	return failures != 0;
}
