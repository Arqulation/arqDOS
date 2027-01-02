/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// The processor picked for a game: by the year in its name, and by a DOS extender in its programs

#include "era.h"
#include "pc/pc.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct File { const char* name; uint32_t size; const char* mark; uint32_t at; };
static const struct File* files;
static const char* name(void* from, unsigned n) { return (void) from, files[n].name; }
static int64_t size(void* from, unsigned n) { return (void) from, files[n].size; }
static bool readFile(void* from, unsigned n, uint32_t at, void* to, uint32_t length) {
	(void) from;
	memset(to, 'D', length);      // (the first letter of a mark, all over)
	for (size_t k = 0; files[n].mark && k < strlen(files[n].mark); k++) {
		uint64_t const place = files[n].at + k;
		if (place >= at && place < (uint64_t) at + length) {
			((char*) to)[place - at] = files[n].mark[k];
		}
	}
	return true;
}
static int wrong;
static void is(const char* path, const struct File* of, unsigned count, uint8_t want) {
	files = of;
	struct PcContent const content = { .count = count, .name = name, .size = size, .read = readFile };
	uint8_t const got = eraProcessor(path, &content);
	if (got != want) {
		printf("%s: processor %u, not %u\n", path ? path : "(no path)", got, want);
		wrong++;
	}
}

int main(void) {
	static const struct File plain[] = { { "GAME/GAME.EXE", 50000, NULL, 0 }, { "GAME/SETUP.COM", 900, NULL, 0 }, { "GAME/NOTES.TXT", 90, "DOS/4G", 3 } };
	static const struct File inside[] = { { "a.exe", 10, NULL, 0 }, { "b.exe", 70000, NULL, 0 }, { "c.exe", 300000, NULL, 0 }, { "GAME.EXE", 200000, "DOS/4G", 199994 } };
	static const struct File beside[] = { { "GAME.BAT", 20, NULL, 0 }, { "GAME/dos4gw.exe", 260000, NULL, 0 } };
	static const struct File fourth[] = { { "a.exe", 400, "PMODE/W", 9 }, { "b.exe", 500, NULL, 0 }, { "c.exe", 600, NULL, 0 }, { "d.exe", 700, NULL, 0 } };
	static const struct { const char* path; uint8_t want; } years[] = {
		{ "/games/Name (1981).zip", PC_8088 }, { "/games/Name (1986).zip", PC_8088 }, { "/games/Name (1987).zip", PC_80286 }, { "/games/Name (1988)(Maker).zip", PC_80286 },
		{ "/games/Name (1989).zip", PC_80386 }, { "/games/Name (1991).zip", PC_80386 }, { "/games/Name (1992).zip", PC_80486DX2 }, { "/games/Name (1995-10).zip", PC_80486DX2 },
		{ "/games/Name (1996).7z", PC_80486DX4 }, { "/games/Name (2014).zip", PC_80486DX4 }, { "Name (Europe) (1985).zip", PC_8088 }, { "C:\\games\\Name (1985)\\run.exe", PC_8088 },
		// Not years, or none
		{ "/games/Name.zip", PC_80386 }, { "/games/Name 1985.zip", PC_80386 }, { "/games/Name (19855).zip", PC_80386 }, { "/games/Name (1066).zip", PC_80386 }, { "/games/Name (198", PC_80386 },
		{ "/games (1985)/all/Name.zip", PC_80386 }, { "", PC_80386 }, { NULL, PC_80386 },
	};
	for (unsigned n = 0; n < sizeof(years) / sizeof(*years); n++) {
		is(years[n].path, plain, 3, years[n].want);
	}
	is("Name.zip", inside, 4, PC_80486DX2);
	is("Name.zip", beside, 2, PC_80486DX2);
	is("Name.zip", fourth, 4, PC_80386);            // (only the three largest are read)
	is("Name (1985).zip", beside, 2, PC_80386);     // a later version of an early game
	is("Name (1994).zip", beside, 2, PC_80486DX2);
	// (int 21h; jc to a place in the program, past its end, and in a larger one)
	static const struct File loader[] = { { "GAME.DAT", 360000, NULL, 0 }, { "game.com", 0x244 + 200, "\xcd\x21\x0f\x82\x10\x01", 40 } };
	static const struct File outside[] = { { "GAME.COM", 300, "\xcd\x21\x0f\x82\x10\x01", 40 } };
	static const struct File large[] = { { "GAME.COM", 3000, "\xcd\x21\x0f\x82\x10\x01", 40 } };
	is("Name (1985).zip", loader, 2, PC_80386);
	is("Name (1987).zip", loader, 2, PC_80386);
	is("Name (1985).zip", outside, 1, PC_8088);
	is("Name (1985).zip", large, 1, PC_8088);
	is("Name.zip", NULL, 0, PC_80386);
	// (The Tandy's BASIC, and another)
	static const struct File basics[] = { { "GAME.BAS", 300, "TANDY 1000 GWBASIC", 9 }, { "GAME/Basic.exe", 70000, "TANDY 1000 GWBASIC", 69982 }, { "GAME/GWBASIC.EXE", 80000, "GW-BASIC", 9 } };
	struct PcContent content = { .count = 2, .name = name, .size = size, .read = readFile };
	files = basics;
	bool const tandy = eraTandy(&content);
	files = basics + 2, content.count = 1;
	if (!tandy || eraTandy(&content)) {
		printf("the Tandy's BASIC isn't told from another\n");
		wrong++;
	}
	printf(wrong ? "%d wrong\n" : "the processor is the one meant, all %d times\n", wrong ? wrong : (int) (sizeof(years) / sizeof(*years)) + 6);
	return wrong != 0;
}
