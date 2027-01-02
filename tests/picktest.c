/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// Which of a set's programs starts.

#include "pc/pc.h"

#include <stdio.h>
#include <string.h>

static const char* const sets[][7] = {
	// (What starts, and then what there is, with its folder)
	{ "RUN.BAT", "GAME2/GAME2.EXE", "GAME2/RUN.BAT", "GAME2/SETUP.EXE" },
	{ "PLAY\\HERO6.EXE", "HERO6/CRACK/CGA.BAT", "HERO6/CRACK/GO6.EXE", "HERO6/PLAY/CGA.BAT", "HERO6/PLAY/HERO4.EXE", "HERO6/PLAY/HERO6.EXE" },
	{ "MAZEVGA.EXE", "mazer/MAZE.EXE", "mazer/MAZEVGA.EXE", "mazer/TASK.BAT" },
	{ "MANSE.EXE", "MM/DEMO.BAT", "MM/MANSE.EXE" },
	{ "BOAT.EXE", "SEA/REGISTER.EXE", "SEA/BOAT.EXE" },
	{ "HELPER.EXE", "helper/HELPER.EXE", "helper/HELP.BAT" },
	{ "START.EXE", "CATS/DOGS.EXE", "CATS/DOGS.DAT", "CATS/DOGS.CFG", "CATS/START.EXE", "CATS/HELP.BAT" },
	{ "CATS.EXE", "CATS/CATS.EXE", "CATS/START.BAT" },
	{ "RUN.BAT", "CATS/CATS.EXE", "CATS/START.EXE", "CATS/RUN.BAT" },
	{ "KNIGHT.BAT", "KK/EGA.BAT", "KK/KNIGHT.BAT", "KK/KN.EXE" },
	{ "NINE.EXE", "TheLast/C.EXE", "TheLast/NINE.EXE", "TheLast/T.EXE" },
	{ "GAME.COM", "SPEED/DISPLAY.COM", "SPEED/GAME.COM" },
	// (A batch file's text is its first line, GONE, and that isn't there; or it is)
	{ "CHASE.COM", "CHASE/A.BAT", "CHASE/CHASE.COM", "CHASE/CHASE.BAT" },
	{ "CHASE.BAT", "CHASE/A.BAT", "CHASE/GONE.COM", "CHASE/CHASE.BAT" },
	// (By the title, "The Yellow Lanterns (1990).zip", and a batch file that starts what is called so, or doesn't)
	{ "LANTERNS.COM", "YL/PART.EXE", "YL/LANTERNS.COM", "YL/START.EXE" },
	{ "YELLOW.EXE", "YL/GO.BAT", "YL/START.EXE", "YL/YELLOW.EXE" },
	{ "YL.COM", "GREEN/YL.COM", "GREEN/SPEECH.COM", "GREEN/DRUMS.COM" },
	{ "DRIVE.BAT", "LENS/YL.COM", "LENS/DRIVE.BAT", "LENS/SPEECH.COM" },
	// (Not what mends it, or shows the scores)
	{ "LAMP\\LAMP.EXE", "GREEN/LAMPFIX.COM", "GREEN/LAMP/LAMP.EXE" },
	{ "GAME.EXE", "GREEN/GAME.EXE", "GREEN/SCORE.EXE", "GREEN/SCORE.PIC", "GREEN/VIEWDOX.EXE" },
	{ "GO.BAT", "YELL/GO.BAT", "YELL/START.EXE", "YELL/YELLOW.EXE" },
	// (A batch file that only sets what programs look for, and the mouse's helper, aren't it)
	{ "BLUE.BAT", "SKY/AUTOEXEC.BAT", "SKY/BLUE.BAT", "SKY/ROCK/BLUE.EXE" },
	{ "FLY\\WING.EXE", "SKY/MRESET.COM", "SKY/FLY/WING.EXE" },
	// (Nor one of several parts, or what copies it)
	{ "PS.EXE", "WORDS/WORDS1.EXE", "WORDS/WORDS2.EXE", "WORDS/WORDS3.EXE", "WORDS/PS.EXE" },
	{ "RUGBY.EXE", "INROWS/IN.BAT", "INROWS/RUGBY.EXE" },
	{ "RUNME.BAT", "MOON/MOON.EXE", "MOON/RUNME.BAT" },
	{ "NM30.COM", "NIGHT/TITLE.EXE", "NIGHT/NM30.COM" },
	// (By the first letters of the title and its last word, whole or as much as there's room for)
	{ "YLANTERN.EXE", "SEA/DB.EXE", "SEA/GO.BAT", "SEA/YLANTERN.EXE", "SEA/TITLE.EXE" },
	{ "GO.BAT", "SEA/YLAMPS.EXE", "SEA/GO.BAT" },
	// (Its first letter and START: a few lines, not a menu of papers)
	{ "YSTART.BAT", "YELLOW/YELLOW.EXE", "YELLOW/YSTART.BAT" },
	{ "YELLOW.EXE", "YELLOW/YELLOW.EXE", "YELLOW/YSTART.BAT", "YELLOW/LONG.DOC" },
	// (A .COM that starts the .EXE after another, that isn't there; or is)
	{ "BLOB.EXE", "BALLS/BLOB.COM", "BALLS/BLOB.EXE" },
	{ "BLOB.COM", "BALLS/SONG.EXE", "BALLS/BLOB.COM", "BALLS/BLOB.EXE" },
	// (Somebody's, and what puts a game on the hard disk)
	{ "BOOTS.EXE", "FEET/GBINSTAL.EXE", "FEET/BOOTS.EXE" },
	// (A loader that wants the floppy, for the program beside it; or for one that isn't)
	{ "LAMPS.EXE", "LANTERN/LANTERNS.EXE", "LANTERN/LAMPS.EXE" },
	{ "LANTERNS.EXE", "LANTERN/LANTERNS.EXE", "LANTERN/LAMP.EXE" },
	{ "LANTERN.EXE", "LANTERN/LANTERN.EXE", "LANTERN/BASRUN.EXE" },
	// (The sound card's driver isn't the game)
	{ "DEEP\\OTHER.EXE", "TUNE/SBFMDRV.COM", "TUNE/DEEP/OTHER.EXE", "TUNE/SB/SBFMDRV.COM" },
	// (A loader has the game's name inside, and so has what changes it)
	{ "MAKER.COM", "WAR/END.EXE", "WAR/MAKER.COM", "WAR/OPEN.DAT" },
	{ "END.EXE", "WAR/END.EXE", "WAR/WARCRK.COM", "WAR/OPEN.DAT" },
	{ "END.EXE", "WAR/END.EXE", "WAR/OTHER.COM", "WAR/OPEN.DAT" },
};
// (An interpreter, what it is given, and what there is. The stories begin with their version, 3)
static const char* const stories[][7] = {
	{ "FROTZ.EXE", "CAVE.DAT", "CAVES/FROTZ.EXE", "CAVES/CAVE.DAT", "CAVES/CWSDPMI.EXE" },
	{ "FROTZ.EXE", "", "CAVES/FROTZ.EXE", "CAVES/SOUND.DAT" },
	{ "TADSR.EXE", "TALE.GAM", "TOLD/T3MAKE.EXE", "TOLD/TADSR.EXE", "TOLD/TALE.GAM" },
	{ "TR.EXE", "TALE.GAM", "TOLD/TRCOLOR.EXE", "TOLD/TR.EXE", "TOLD/TALE.GAM" },
	{ "BASICA.COM", "LANTERNS.BAS", "FLY/BASICA.COM", "FLY/A.BAS", "FLY/LANTERNS.BAS", "FLY/START.BAS" },
	{ "QBASIC.EXE", "/RUN MENU.BAS", "FLY/QBASIC.EXE", "FLY/A.BAS", "FLY/MENU.BAS" },
	{ "BASIC.EXE", "YL.BAS", "FLY/BASICA.COM", "FLY/BASIC.EXE", "FLY/PLAY.BAS", "FLY/YL.BAS" },
	// (One BASIC does for another)
	{ "CHASED.BAT", "", "FLY/CHASED.BAT", "FLY/GWBASIC.EXE", "FLY/GO.BAS" },
};
static const char* name(void* from, unsigned n) { return (*(const char* const(*)[7]) from)[n + 1]; }
static int64_t size(void* from, unsigned n) { return strcmp(name(from, n), "YELLOW/YSTART.BAT") || name(from, 2) ? 1000 : 40; }
static bool readFile(void* from, unsigned n, uint32_t at, void* to, uint32_t count) {
	(void) at;
	const char* const first = name(from, 0);
	const char* const text = !strncmp(first, "CHASE", 5) ? "@echo off\r\ngone x\r\n" : !strcmp(name(from, n), "YELL/GO.BAT") ? "sound\r\n@yellow /2\r\n" :
		!strcmp(name(from, n), "CAVES/CAVE.DAT") ? "\3" : !strcmp(name(from, n), "FLY/CHASED.BAT") ? "basica go\r\n" :
		!strcmp(name(from, n), "LENS/DRIVE.BAT") ? "sound\r\nYL\r\n" :
		!strcmp(name(from, n), "SKY/AUTOEXEC.BAT") ? "\r\nREM of the card\r\nset BLASTER=A220\r\n" : !strcmp(name(from, n), "SKY/BLUE.BAT") ? "blue\r\n" :
		!strcmp(name(from, n), "LANTERN/LANTERN.EXE") ? "MZ A:BASRUN.EXE" : !strcmp(name(from, n), "LANTERN/LANTERNS.EXE") ? "MZ a:lamps.exe" : !strcmp(name(from, n), "WAR/MAKER.COM") || !strcmp(name(from, n), "WAR/WARCRK.COM") ? "driver.com $end.exe" : !strcmp(name(from, n), "BALLS/BLOB.COM") ? "song.exe $blob.exe" : !strcmp(name(from, n), "WAR/OTHER.COM") ? "bend.exe end.exec" : "";
	memset(to, 0, count);
	memcpy(to, text, strlen(text) < count ? strlen(text) : count);
	return true;
}

int main(void) {
	static struct Pc pc;
	unsigned wrong = 0, count = sizeof(sets) / sizeof(*sets);
	if (!pcCreate(&pc, 1 << 20)) {
		return 1;
	}
	pc.card = PC_CARD_VGA;
	for (unsigned n = 0; n < count; n++) {
		struct PcContent content = { .from = (void*) &sets[n], .name = name, .size = size, .read = readFile, .title = "/games/The Yellow Lanterns (1990).zip" };
		while (content.count < 6 && sets[n][content.count + 1]) {
			content.count++;
		}
		pc.program[0] = 0;
		if (!pcDiskGive(&pc, &content) || strcmp(pc.program, sets[n][0])) {
			printf("picktest: %s rather than %s\n", pc.program, sets[n][0]);
			wrong++;
		}
	}
	for (unsigned n = 0; n < sizeof(stories) / sizeof(*stories); n++, count++) {
		struct PcContent content = { .from = (void*) &stories[n][1], .name = name, .size = size, .read = readFile, .title = "/games/The Yellow Lanterns (1990).zip" };
		while (content.count < 5 && stories[n][content.count + 2]) {
			content.count++;
		}
		char story[PC_STORY] = "";
		pc.program[0] = 0;
		bool const good = pcDiskGive(&pc, &content) && (pcDiskStory(&pc, pc.program, story), true);
		if (!good || strcmp(pc.program, stories[n][0]) || strcmp(story, stories[n][1])) {
			printf("picktest: %s given '%s' rather than %s given '%s'\n", pc.program, story, stories[n][0], stories[n][1]);
			wrong++;
		}
	}
	// By the title: all its first letters, the small words' too, and not whose it is
	static const struct { const char *title, *files[7]; } titled[] = {
		{ "Lamp of the Night (1988).zip", { "LOTN.EXE", "LAMP/LEVELS.EXE", "LAMP/LOTN.EXE" } },
		{ "Lamp and Wick (1988).zip", { "L&W.COM", "LAMP/LEVELS.EXE", "LAMP/L&W.COM" } },
		{ "Somebody's Yellow Lanterns (1988).zip", { "YLANTERN.EXE", "LAMP/SOUNDS.EXE", "LAMP/YLANTERN.EXE" } },
	};
	for (unsigned n = 0; n < sizeof(titled) / sizeof(*titled); n++, count++) {
		struct PcContent content = { .from = (void*) &titled[n].files, .name = name, .size = size, .read = readFile, .title = titled[n].title, .count = 2 };
		pc.program[0] = 0;
		if (!pcDiskGive(&pc, &content) || strcmp(pc.program, titled[n].files[0])) {
			printf("picktest: %s rather than %s\n", pc.program, titled[n].files[0]);
			wrong++;
		}
	}
	// A batch file that starts nothing there is, until the CD is there. One that was asked for stays
	static const char* const disc[7] = { "CHASED", "CHASE/GO.BAT" };
	for (unsigned asked = 0; asked < 2; asked++, count++) {
		struct PcContent content = { .from = (void*) &disc, .name = name, .size = size, .read = readFile, .title = "Chase (1994).zip", .count = 1, .program = asked ? "CHASE/GO.BAT" : NULL };
		pc.program[0] = 0;
		bool const good = pcDiskGive(&pc, &content) && !strcmp(pc.program, "GO.BAT") && pcDiskGiveCd(&pc, "D:", "CHASE.EXE", pc.givenCount, (struct PcGiven) { .size = 1000 });
		pcDiskChoose(&pc);
		if (!good || strcmp(pc.program, asked ? "GO.BAT" : "D:\\CHASE.EXE")) {
			printf("picktest: with a CD %s\n", pc.program);
			wrong++;
		}
	}
	pcDestroy(&pc);
	printf("picktest: %u of %u right\n", count - wrong, count);
	return wrong != 0;
}
