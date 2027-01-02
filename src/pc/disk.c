/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "pc.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

enum { FREE, HERE, GONE };           // a slot; a file; one of the player's files that was deleted or renamed
enum { NO_BLOCK = 0xffff, DISK_MAGIC = 0x4b534944 };   // "DISK"

struct Slot {
	char path[PC_PATH];
	char from[PC_PATH];              // the player's file it was, for what of it hasn't changed; "" none
	uint32_t size;
	uint32_t kept;                   // how much of the player's file is still in it
	uint16_t date, time;
	uint16_t first;                  // its changed blocks, by their place in it
	uint8_t kind, attributes;
};
struct Block { uint32_t index; uint16_t next, used; };
struct Disk {
	uint32_t magic, version;
	struct Slot slots[PC_DISK_FILES];
	struct Block blocks[PC_DISK_BLOCKS];
	uint8_t data[PC_DISK_BLOCKS][PC_DISK_BLOCK];
};
_Static_assert(sizeof(struct Disk) <= PC_DISK_SIZE, "the disk's changes fit behind the memory");

static struct Disk* diskOf(const struct Pc* pc) { return (struct Disk*) (void*) (pc->ram + pc->ramSize); }

static void touch(struct Pc* pc, const void* at, size_t size) {
	uint32_t const from = (uint32_t) ((const uint8_t*) at - pc->ram);
	for (uint32_t page = from >> PC_PAGE; page <= (from + size - 1) >> PC_PAGE; page++) {
		pcTouch(pc, page << PC_PAGE);
	}
}

// --- The player's files, under names DOS can have

static char upper(char c) { return c >= 'a' && c <= 'z' ? (char) (c - 32) : c; }

static bool plain(char c) { return (unsigned char) c > ' ' && !strchr("\"*+,./:;<=>?[\\]|", c); }

static int givenFind(const struct Pc* pc, const char* path, unsigned length) {
	for (unsigned n = 0; n < pc->givenCount; n++) {
		if (!strncmp(pc->given[n].path, path, length) && !pc->given[n].path[length]) {
			return (int) n;
		}
	}
	return -1;
}

// One part of a zip's path as 8.3. A name that doesn't fit is cut, and numbered in its turn
static void shorten(const char* name, unsigned length, unsigned turn, char out[13]) {
	unsigned dot = length, n = 0;
	for (unsigned i = 1; i < length; i++) {
		dot = name[i] == '.' ? i : dot;
	}
	char base[9] = "";
	for (unsigned i = 0; i < dot && n < 8; i++) {
		if (name[i] != ' ' && name[i] != '.') {
			base[n++] = plain(name[i]) ? upper(name[i]) : '_';
		}
	}
	if (turn) {
		char tail[5] = "~";
		unsigned digits = 1;
		if (turn > 99) { tail[digits++] = (char) ('0' + turn / 100 % 10); }
		if (turn > 9) { tail[digits++] = (char) ('0' + turn / 10 % 10); }
		tail[digits++] = (char) ('0' + turn % 10);
		n = n < 8 - digits ? n : 8 - digits;
		memcpy(base + n, tail, digits);
		n += digits;
	}
	memcpy(out, base, n);
	if (dot + 1 < length) {
		out[n++] = '.';
		for (unsigned i = dot + 1, most = n + 3; i < length && n < most; i++) {
			out[n++] = plain(name[i]) ? upper(name[i]) : '_';
		}
	}
	out[n] = 0;
}

static bool fits(const char* name, unsigned length) {
	unsigned dot = length;
	for (unsigned i = 0; i < length; i++) {
		if (name[i] == '.' && dot == length && i) {
			dot = i;
		} else if (!plain(name[i])) {
			return false;
		}
	}
	return dot <= 8 && length - dot <= 4;
}

static struct PcGiven* givenAdd(struct Pc* pc) {
	if (pc->givenCount == pc->givenRoom) {
		unsigned const room = pc->givenRoom ? pc->givenRoom * 2 : 64;
		struct PcGiven* const more = room > 30000 ? NULL : realloc(pc->given, room * sizeof(*more));
		if (!more) {
			return NULL;
		}
		pc->given = more;
		pc->givenRoom = room;
	}
	struct PcGiven* const g = &pc->given[pc->givenCount++];
	memset(g, 0, sizeof(*g));
	return g;
}

// A file and the folders above it. (Two long folder names that are cut to the same one become one folder.)
static bool give(struct Pc* pc, const char* name, uint32_t file, uint32_t size) {
	char path[PC_PATH] = "";
	unsigned at = 0;
	while (*name) {
		unsigned length = (unsigned) strcspn(name, "/\\");
		bool const last = !name[length];
		if (!length || (length == 1 && *name == '.')) {
			name += length + !last;
			continue;
		}
		if (length == 2 && !memcmp(name, "..", 2)) {
			return true;             // (left out)
		}
		if (at + 14 > PC_PATH - 4) {
			return true;             // deeper than DOS's paths go
		}
		if (at) {
			path[at++] = '\\';
		}
		bool const whole = fits(name, length);
		for (unsigned turn = whole ? 0 : 1; ; turn++) {
			shorten(name, length, turn, path + at);
			int const there = givenFind(pc, path, (unsigned) strlen(path));
			if (there < 0) {
				struct PcGiven* const g = givenAdd(pc);
				if (!g) {
					return false;
				}
				memcpy(g->path, path, sizeof(path));
				g->attributes = last ? 0x20 : PC_DIRECTORY;
				g->date = PC_DISK_DATE;
				g->file = last ? file : 0;
				g->size = last ? size : 0;
				break;
			}
			if (!last && pc->given[there].attributes & PC_DIRECTORY) {
				break;
			}
			if (turn == 999) {
				return true;
			}
		}
		at = (unsigned) strlen(path);
		name += length + !last;
	}
	return true;
}

// What is likely a game's program: near the root, named like its folder or the files beside it, not a tool
// Whether a program is called as a word of the game's title, or as much of one as DOS has room for
// Or by its capitals and numbers, "3D Sea Battle" as 3DSB.EXE, without an article before or behind
// By the first letters of all its words, the small ones too: "Lamp and Wick" as LAW.EXE or L&W.EXE
static bool isEveryInitial(const char* title, const char* name, size_t length) {
	size_t same = 0, words = 0;
	title += !strncmp(title, "The ", 4) ? 4 : 0;
	while (isalnum((unsigned char) *title)) {
		char const first = (char) toupper((unsigned char) *title);
		if (same >= length || (name[same] != first && !(name[same] == '&' && !strncmp(title, "and ", 4)))) {
			return false;
		}
		same++, words++;
		while (isalnum((unsigned char) *title) || *title == '\'') {
			title++;
		}
		title += *title == ' ';
	}
	return words > 2 && same == length;
}
static bool isInitials(const char* title, const char* name, size_t length) {
	size_t same = 0;
	title += !strncmp(title, "The ", 4) ? 4 : 0;
	for (; *title && *title != '(' && *title != ','; title++) {
		if (isupper((unsigned char) *title) || isdigit((unsigned char) *title)) {
			if (same >= length || name[same++] != *title) {
				return false;
			}
		}
	}
	return length > 1 && same == length;
}

// Or by the first letters of its words and the last word whole, "Sea Battle" as SBATTLE.EXE
static bool isShortened(const char* title, const char* name, size_t length) {
	size_t same = 0;
	title += !strncmp(title, "The ", 4) ? 4 : 0;
	const char* const whose = strstr(title, "'s ");   // ("Somebody's Sea Battle")
	title = whose && !memchr(title, ' ', (size_t) (whose - title)) ? whose + 3 : title;
	while (isalnum((unsigned char) *title)) {
		size_t word = 0;
		while (isalnum((unsigned char) title[word])) {
			word++;
		}
		bool const last = title[word] != ' ' || !isalnum((unsigned char) title[word + 1]);
		if (last) {
			size_t at = 0;
			while (at < word && same + at < length && toupper((unsigned char) title[at]) == name[same + at]) {
				at++;
			}
			return same && word > 2 && same + at == length && (at == word || length == 8);
		}
		if (same >= length || toupper((unsigned char) *title) != name[same++]) {
			return false;
		}
		title += word + 1;
	}
	return false;
}

static bool inTitle(const char* title, const char* name, size_t length) {
	while (length > 3 && *title) {
		size_t word = 0, same = 0;
		while (isalnum((unsigned char) title[word])) {
			word++;
		}
		while (same < length && same < word && toupper((unsigned char) title[same]) == name[same]) {
			same++;
		}
		if (same == length && (word == length || length == 8)) {
			return true;
		}
		title += word ? word : 1;
	}
	return false;
}

// Whether a batch file starts a program beside it that is called so: it has what that is to be told, or what goes before it
static bool startsTitle(const struct Pc* pc, const char* path, bool (*called)(const char* title, const char* name, size_t length)) {
	char text[2049], beside[PC_PATH];
	int const file = pcOnCd(path) ? -1 : givenFind(pc, path, (unsigned) strlen(path));
	uint32_t const size = file < 0 ? 0 : pc->given[file].size < sizeof(text) - 1 ? pc->given[file].size : (uint32_t) sizeof(text) - 1;
	if (!pc->title[0] || !size || !pc->content.read(pc->content.from, pc->given[file].file, 0, text, size)) {
		return false;
	}
	text[size] = 0;
	const char* const slash = strrchr(path, '\\');
	size_t const folder = slash ? (size_t) (slash + 1 - path) : 0;
	for (const char* line = text; *line; line += strcspn(line, "\r\n"), line += strspn(line, "\r\n")) {
		line += strspn(line, " \t@");
		line += !strncasecmp(line, "call ", 5) ? 5 : !strncasecmp(line, "loadfix ", 8) ? 8 : 0;
		size_t length = 0;
		char name[9];
		for (; isalnum((unsigned char) line[length]) && length < 8; length++) {
			name[length] = (char) toupper((unsigned char) line[length]);
		}
		if (!called(pc->title, name, length) || folder + length + 4 >= sizeof(beside)) {
			continue;
		}
		for (unsigned n = 0; n < 2; n++) {
			snprintf(beside, sizeof(beside), "%.*s%.*s.%s", (int) folder, path, (int) length, name, n ? "COM" : "EXE");
			if (givenFind(pc, beside, (unsigned) strlen(beside)) >= 0) {
				return true;
			}
		}
	}
	return false;
}

// Whether a little .COM has an .EXE of its own name beside it, and starts that after another that isn't there
static bool startsMissing(const struct Pc* pc, const char* path, int file) {
	char text[1025], beside[PC_PATH];
	size_t const length = strlen(path), folder = strrchr(path, '\\') ? (size_t) (strrchr(path, '\\') + 1 - path) : 0;
	uint32_t const size = pc->given[file].size < sizeof(text) ? pc->given[file].size : (uint32_t) sizeof(text) - 1;
	snprintf(beside, sizeof(beside), "%.*sEXE", (int) length - 3, path);
	if (givenFind(pc, beside, (unsigned) length) < 0 || !pc->content.read(pc->content.from, pc->given[file].file, 0, text, size)) {
		return false;
	}
	bool missing = false, its = false;
	for (uint32_t at = 1; at + 4 <= size; at++) {
		uint32_t from = at;
		while (from && at - from < 8 && isalnum((unsigned char) text[from - 1])) {
			from--;
		}
		if (strncasecmp(text + at, ".EXE", 4) || from == at || folder + (at - from) + 5 > sizeof(beside)) {
			continue;
		}
		unsigned const all = (unsigned) snprintf(beside, sizeof(beside), "%.*s%.*s.EXE", (int) folder, path, (int) (at - from), text + from);
		for (char* c = beside; *c; c++) {
			*c = (char) toupper((unsigned char) *c);
		}
		bool const there = givenFind(pc, beside, all) >= 0;
		missing |= !there;
		its |= all == length && !strncmp(beside, path, length - 3);
	}
	return missing && its;
}

// Whether a loader of a few sectors starts a program of the floppy's, A:GAME.EXE, that lies beside it here
static bool startsFloppys(const struct Pc* pc, const char* path, int file) {
	char text[2049], beside[PC_PATH];
	size_t const folder = strrchr(path, '\\') ? (size_t) (strrchr(path, '\\') + 1 - path) : 0;
	uint32_t const size = pc->given[file].size;
	if (size >= sizeof(text) || !pc->content.read(pc->content.from, pc->given[file].file, 0, text, size)) {
		return false;
	}
	for (uint32_t at = 0; at + 7 <= size; at++) {
		uint32_t to = at + 2;
		while (to < size && to - at < 10 && isalnum((unsigned char) text[to])) {
			to++;
		}
		if (strncasecmp(text + at, "A:", 2) || to == at + 2 || to + 4 > size || strncasecmp(text + to, ".EXE", 4) || folder + (to - at) + 3 > sizeof(beside)) {
			continue;
		}
		unsigned const all = (unsigned) snprintf(beside, sizeof(beside), "%.*s%.*s.EXE", (int) folder, path, (int) (to - at - 2), text + at + 2);
		for (char* c = beside; *c; c++) {
			*c = (char) toupper((unsigned char) *c);
		}
		// (Not what a BASIC program runs on)
		if (strcmp(beside, path) && strncmp(beside + folder, "BASRUN", 6) && strncmp(beside + folder, "BRUN", 4) && givenFind(pc, beside, all) >= 0) {
			return true;
		}
	}
	return false;
}

static int rank(const struct Pc* pc, const char* path) {
	static const char* const tools[] = { "SETUP", "INSTALL", "CONFIG", "SETSOUND", "SOUND", "README", "UNINST", "CATALOG", "ORDER", "SCORE",
		"HELPME", "VIEW", "DOS4GW", "CWSDPMI", "LOADFIX", "UNIVBE", "PKUNZIP", "INST",
		"BASIC", "GWBASIC", "QBASIC", "BASRUN", "BRUN", "MONO", "HERC", "MANUAL" };
	// (Drive C has its folder's name here)
	char whole[PC_PATH + 14];
	snprintf(whole, sizeof(whole), "%s%s%s", pcOnCd(path) ? "" : pc->top, pc->top[0] && !pcOnCd(path) ? "\\" : "", path);
	const char* const own = path;
	path = whole;
	const char* const slash = strrchr(path, '\\');
	const char* const name = slash ? slash + 1 : path;
	const char* const dot = strrchr(name, '.');
	int value = !dot ? 0 : !strcmp(dot, ".BAT") ? 11 : !strcmp(dot, ".EXE") || !strcmp(dot, ".COM") ? 2 : 0;
	if (!value) {
		return 0;
	}
	value += 1000 + (!strcmp(name, "RUN.BAT") || !strcmp(name, "RUNME.BAT") ? 80 : !strncmp(name, "START.", 6) ? 21 - value : 0);
	// (START is likelier than any but one named like the game's folder)
	for (const char* p = path; *p; p++) {
		value -= *p == '\\' ? 100 : 0;
	}
	for (unsigned n = 0; n < sizeof(tools) / sizeof(*tools); n++) {
		value -= !strncmp(name + (*name == '_'), tools[n], strlen(tools[n])) ? 50 : 0;
	}
	value -= *name == '_' ? 30 : 0;             // (put aside)
	value += !strcmp(name, "SIERRA.COM") ? 10 : 0;
	value -= strstr(name + 1, "INSTAL") ? 50 : 0;
	value -= strstr(name, "EDIT") ? 50 : 0;   // (a game's editor)
	value -= !strcmp(name, "MRESET.COM") || !strcmp(name, "TRCOLOR.EXE") || !strncmp(name, "MOUSE.", 6) ? 130 : 0;   // (the mouse's own, and an interpreter's colours)
	value -= dot - name > 3 && (!strncmp(dot - 3, "FIX", 3) || !strncmp(dot - 3, "CRK", 3)) ? 130 : 0;   // (run once, and even beside the folder of the game)
	if (!strcmp(name, "BASICA.COM")) {
		// (Where BASIC.EXE is as well it only starts that, and some want it on a floppy)
		char basic[PC_PATH];
		snprintf(basic, sizeof(basic), "%.*sBASIC.EXE", (int) (strlen(own) - strlen(name)), own);
		value -= givenFind(pc, basic, (unsigned) strlen(basic)) >= 0 ? 40 : 0;
	}
	if (slash) {
		const char* folder = slash;
		while (folder > path && folder[-1] != '\\') {
			folder--;
		}
		unsigned const length = (unsigned) (dot - name);
		value += length <= (unsigned) (slash - folder) && !strncmp(folder, name, length < 4 ? length : 4) ? (length > 1 ? 20 : 0) : *folder == *name ? 3 : 0;
		value -= length == 1 ? 5 : 0;   // (one of several for a card each, that another starts)
	}
	size_t const stem = strlen(own) - strlen(dot) + 1;
	int beside = -1;
	for (unsigned n = 0; n < pc->givenCount; n++) {
		beside += !strncmp(pc->given[n].path, own, stem);
	}
	value += beside > 3 ? 15 : beside * 5;
	// One of three or more with numbers, that another starts
	if (dot - name > 2 && dot[-1] >= '1' && dot[-1] <= '9' && !(dot[-2] >= '0' && dot[-2] <= '9')) {
		char other[PC_PATH];
		unsigned numbers = 0;
		snprintf(other, sizeof(other), "%s", own);
		for (char c = '1'; c <= '9'; c++) {
			other[stem - 2] = c;
			numbers += givenFind(pc, other, (unsigned) strlen(other)) >= 0;
		}
		value -= numbers > 2 ? 30 : 0;
	}
	// Folders of what isn't the game itself, or is another time
	static const char* const others[] = { "CRACK", "BACKUP", "OLD", "SAVE", "SAVES", "UTIL", "UTILS", "TOOLS", "PATCH", "PATCHES", "DRIVERS", "TEMP" };
	for (const char* p = own; strchr(p, '\\'); p = strchr(p, '\\') + 1) {
		for (unsigned n = 0; n < sizeof(others) / sizeof(*others); n++) {
			size_t const length = strlen(others[n]);
			value -= !strncmp(p, others[n], length) && p[length] == '\\' ? 60 : 0;
		}
	}
	// Papers and helpers, by their whole names: each may be the start of a game's
	unsigned const letters = (unsigned) (dot - name);
	static const char* const papers[] = { "HELP", "READ", "PRINT", "PRINTME", "PRINTMAN", "PRINTDOC", "REGISTER", "VERS", "FIX", "FIXIT", "MAKEBOOT", "DEMO", "INTRO", "COMMAND", "PROTECT",
		"DISPLAY", "VALIDATE", "SETMODE", "ADLIB", "ADLIBG", "SBLASTER", "IBMSND", "IBMBAK", "TANDY", "PAUDIO", "SOURCE", "LANTSND", "CVXSND", "SMSND", "ECHOII", "MKCHRTAB", "IN", "INS", "TITLE", "OPTIONS", "T3MAKE", "T3RES" };
	for (unsigned n = 0; n < sizeof(papers) / sizeof(*papers); n++) {
		value -= letters == strlen(papers[n]) && !strncmp(name, papers[n], letters) ? 30 : 0;
	}
	// (A sound card's driver is never the game, however deep that lies)
	value -= !strncmp(name, "SBFMDRV.", 8) || !strncmp(name, "SBSIM.", 6) ? 130 : 0;
	value += letters == 4 && !strncmp(name, "GAME", 4) ? 8 : isInitials(pc->title, name, letters) || isEveryInitial(pc->title, name, letters) || (!strcmp(dot, ".BAT") && startsTitle(pc, own, isInitials)) ? 8 : 0;
	value += isShortened(pc->title, name, letters) ? 15 : 0;
	int const file = pcOnCd(own) ? -1 : givenFind(pc, own, (unsigned) strlen(own));
	uint32_t const size = file < 0 ? 0 : pc->given[file].size;
	// The game's first letter and START, as a batch file of a few lines (a long one has a menu of papers to read)
	value += letters == 6 && !strcmp(name + 1, "START.BAT") && *name == toupper((unsigned char) pc->title[!strncmp(pc->title, "The ", 4) ? 4 : 0]) && size < 128 ? 40 : 0;
	value -= size && size <= 1024 && !strcmp(dot, ".COM") && startsMissing(pc, own, file) ? 10 : 0;
	value -= size && size <= 2048 && !strcmp(dot, ".EXE") && startsFloppys(pc, own, file) ? 60 : 0;
	bool const forCard = letters > 3 && (!strncmp(dot - 3, "CGA", 3) || !strncmp(dot - 3, "EGA", 3));
	value += inTitle(pc->title, name, letters) || (!strcmp(dot, ".BAT") && !forCard && startsTitle(pc, own, inTitle)) ? 20 : 0;
	// A batch file for another card than this one's
	static const char* const cards[] = { "CGA", "EGA", "TANDY", "PCJR", "HERCULES" };
	for (unsigned n = 0; n < sizeof(cards) / sizeof(*cards); n++) {
		value -= letters == strlen(cards[n]) && !strncmp(name, cards[n], letters) ? 30 : 0;
	}
	// One for the VGA beside the same without: GAMEVGA.EXE is as likely as GAME.EXE, and a little more
	if (pc->card == PC_CARD_VGA && letters > 3 && !strncmp(dot - 3, "VGA", 3)) {
		char plain[PC_PATH];
		size_t const before = strlen(own) - strlen(dot) - 3;
		memcpy(plain, own, before);
		snprintf(plain + before, sizeof(plain) - before, "%s", dot);
		int const there = givenFind(pc, plain, (unsigned) strlen(plain));
		int const as = there >= 0 ? rank(pc, plain) + 1 : 0;
		value = as > value ? as : value;
	}
	// A game's number: GAME6.EXE rather than GAME4.EXE in a folder that ends in 6
	size_t const top = strlen(pc->top);
	char const number = top ? pc->top[top - 1] : 0, its = dot > name ? dot[-1] : 0;
	value += number >= '0' && number <= '9' && its == number && !strchr(name, '~') && (top < 2 || pc->top[top - 2] != '~') ? 5 : 0;
	return value;
}

static void readGiven(struct Pc* pc, const struct PcGiven* g, uint32_t at, uint8_t* to, uint32_t size) {
	uint32_t const there = at >= g->size ? 0 : g->size - at < size ? g->size - at : size;
	memset(to + there, 0, size - there);
	if (there && pcOnCd(g->path)) {
		pcCdRead(pc, g->file, at, to, there);
	} else if (there && !pc->content.read(pc->content.from, g->file, at, to, there)) {
		memset(to, 0, there);
	}
}

// A Windows program, whose DOS part only says that it is one
static bool isForWindows(struct Pc* pc, const struct PcGiven* g) {
	uint8_t start[512];
	const char* const dot = strrchr(g->path, '.');
	if (!dot || strcmp(dot, ".EXE") || g->size < sizeof(start)) {
		return false;
	}
	readGiven(pc, g, 0, start, sizeof(start));
	if (memcmp(start, "MZ", 2)) {
		return false;
	}
	for (unsigned n = 0; n + 8 < sizeof(start); n++) {
		if (!memcmp(start + n, "DOS mode", 8) || !memcmp(start + n, "Windows", 7)) {
			return true;
		}
	}
	return false;
}

// How much of every name is the same folder's: a game's zip has the game in one, and what it was set up with has mostly that
// folder's own ones in the root of drive C
static size_t topOf(const struct PcContent* content) {
	const char* const first = content->count ? content->name(content->from, 0) : NULL;
	size_t const length = first ? strcspn(first, "/\\") : 0;
	if (!length || !first[length] || *first == '.') {
		return 0;
	}
	for (unsigned n = 1; n < content->count; n++) {
		const char* const name = content->name(content->from, n);
		if (!name || strncmp(name, first, length) || strcspn(name, "/\\") != length || !name[length]) {
			return 0;
		}
	}
	return length;
}

bool pcDiskGive(struct Pc* pc, const struct PcContent* content) {
	const char* title = content->title ? content->title : "";
	for (const char* p = title; *p; p++) {
		title = *p == '/' || *p == '\\' ? p + 1 : title;
	}
	snprintf(pc->title, sizeof(pc->title), "%s", title);
	pcDiskForget(pc);
	pc->content = *content;
	pc->programAsked = false;
	size_t const top = topOf(content);
	if (top) {
		const char* const first = content->name(content->from, 0);
		shorten(first, (unsigned) top, fits(first, (unsigned) top) ? 0 : 1, pc->top);
	}
	for (unsigned n = 0; n < content->count; n++) {
		const char* const name = content->name(content->from, n);
		size_t const length = name ? strlen(name) : 0;
		if (!length) {
			continue;
		}
		// (A folder of its own: some programs want one that is empty)
		bool const folder = name[length - 1] == '/' || name[length - 1] == '\\';
		int64_t const size = folder ? 0 : content->size(content->from, n);
		unsigned const before = pc->givenCount;
		if (size < 0 || size > INT32_MAX) {
			continue;
		}
		if (!give(pc, name + top, n, (uint32_t) size)) {
			pcDiskForget(pc);
			return false;
		}
		struct PcGiven const* const g = pc->givenCount > before ? &pc->given[pc->givenCount - 1] : NULL;
		if (!g || g->attributes & PC_DIRECTORY) {
			continue;
		}
		if (content->program && !strcmp(content->program, name)) {
			memcpy(pc->program, g->path, sizeof(pc->program));
			pc->programAsked = true;
		}
	}
	pc->content.program = pc->content.title = NULL;   // (they needn't live on)
	pc->givenOwn = pc->givenCount;
	pcDiskChoose(pc);
	return true;
}

bool pcDiskGiveCd(struct Pc* pc, const char* directory, const char* name, unsigned first, struct PcGiven what) {
	size_t const above = strlen(directory);
	unsigned const length = (unsigned) strlen(name), dot = length && name[length - 1] == '.' ? 1 : 0;
	if (above + 14 > PC_PATH) {
		return true;                 // deeper than DOS's paths go
	}
	memset(what.path, 0, sizeof(what.path));
	memcpy(what.path, directory, above);
	what.path[above] = '\\';
	// (A name that is too long is cut, as programs that ask for it have theirs cut; a second one like it is numbered)
	for (unsigned turn = 0; turn < 1000; turn++) {
		shorten(name, length - dot, turn, what.path + above + 1);
		unsigned n = first;
		while (n < pc->givenCount && strcmp(pc->given[n].path, what.path)) {
			n++;
		}
		if (n == pc->givenCount) {
			struct PcGiven* const g = givenAdd(pc);
			if (g) {
				*g = what;
			}
			return g != NULL;
		}
	}
	return true;
}

int pcDiskRank(const struct Pc* pc, const char* path) { return rank(pc, path); }
bool pcDiskSetsUp(const char* path) {
	static const char* const names[] = { "SETUP", "INST", "CONFIG", "SETSOUND", "SOUND", "UNINST" };
	const char* const slash = strrchr(path, '\\');
	bool is = false;
	for (unsigned n = 0; n < sizeof(names) / sizeof(*names); n++) {
		is |= !strncmp(slash ? slash + 1 : path, names[n], strlen(names[n]));
	}
	return is;
}
// A batch file that starts nothing there is: what it was made for, a menu or another card's driver, has been left out, or it only
// sets what programs look for
static bool startsNothing(struct Pc* pc, const struct PcGiven* g) {
	const char* const dot = strrchr(g->path, '.');
	if (!dot || strcmp(dot, ".BAT") || !g->size) {
		return false;
	}
	char text[1025] = "";
	readGiven(pc, g, 0, (uint8_t*) text, g->size < 1024 ? g->size : 1024);
	unsigned missing = 0, sets = 0, others = 0;
	for (char* line = strtok(text, "\r\n\x1a"); line; line = strtok(NULL, "\r\n\x1a")) {
		line += strspn(line, " \t@");
		size_t const length = strcspn(line, " \t/,;=<>|");
		// (Only plain names: the shell's own commands, and what has a folder, a drive or a variable, say nothing)
		static const char* const own[] = { "REM", "ECHO", "ECHO.", "CLS", "CD", "CD..", "CD\\", "CHDIR", "SET", "PATH", "PAUSE", "IF", "GOTO", "CALL", "FOR", "SHIFT", "EXIT",
			"PROMPT", "VER", "DEL", "ERASE", "COPY", "REN", "TYPE", "MD", "RD", "LH", "LOADHIGH", "CHOICE", "BREAK", "MODE", "SUBST", "MOUNT", "IMGMOUNT", "BOOT", "CONFIG",
			"DIR", "DATE", "TIME", "VERIFY", "CTTY", "RENAME", "MKDIR", "RMDIR" };
		bool known = !length || length > 12 || *line == ':' || memchr(line, ':', length) || memchr(line, '\\', length) || memchr(line, '%', length);
		for (unsigned n = 0; n < sizeof(own) / sizeof(*own) && !known; n++) {
			known = strlen(own[n]) == length && !strncasecmp(line, own[n], length);
		}
		if (known) {
			static const char* const quiet[] = { "REM", "ECHO", "ECHO.", "CLS", "SET", "PATH", "PROMPT", "PAUSE", "VER" };
			bool is = !length || *line == ':';
			for (unsigned n = 0; n < sizeof(quiet) / sizeof(*quiet) && !is; n++) {
				is = strlen(quiet[n]) == length && !strncasecmp(line, quiet[n], length);
			}
			sets += length == 3 && !strncasecmp(line, "SET", 3);
			others += !is;
			continue;
		}
		// (In any folder: it may go to another first)
		bool there = false;
		char asked[13];
		snprintf(asked, sizeof(asked), "%.*s", (int) length, line);
		bool const basic = pcDiskBasic(asked, 0) != NULL;
		for (unsigned n = 0; n < pc->givenCount && !there; n++) {
			const char* const slash = strrchr(pc->given[n].path, '\\');
			const char* const its = slash ? slash + 1 : pc->given[n].path;
			there = !strncasecmp(its, line, length) && (!its[length] || (its[length] == '.' && !memchr(line, '.', length)));
			const char* const ends = strrchr(its, '.');
			there |= basic && ends && (!strcmp(ends, ".COM") || !strcmp(ends, ".EXE")) && pcDiskBasic(its, 0);
		}
		if (there) {
			return false;
		}
		missing++;
	}
	return missing != 0 || (sets && !others);
}
// What a program that plays others' files is to be given: the story beside an interpreter, the listing beside a BASIC. The one
// with the game's name or its folder's, or one named as the first of several would be, or the largest
bool pcDiskStory(struct Pc* pc, const char* path, char out[PC_STORY]) {
	static const struct { const char* name; const char* before; const char* kinds; } players[] = {
		{ "FROTZ", "", ".Z1.Z2.Z3.Z4.Z5.Z6.Z7.Z8.DAT." }, { "JZIP", "", ".Z1.Z2.Z3.Z4.Z5.Z6.Z7.Z8.DAT." }, { "TR", "", ".GAM." }, { "TRX", "", ".GAM." }, { "TADSR", "", ".GAM." },
		{ "BASIC", "", ".BAS." }, { "BASICA", "", ".BAS." }, { "GWBASIC", "", ".BAS." }, { "QBASIC", "/RUN ", ".BAS." } };
	const char* const slash = strrchr(path, '\\');
	const char* const name = slash ? slash + 1 : path;
	size_t const folder = (size_t) (name - path), letters = strcspn(name, ".");
	unsigned player = 0;
	while (player < sizeof(players) / sizeof(*players) && (strlen(players[player].name) != letters || strncmp(players[player].name, name, letters))) {
		player++;
	}
	if (player == sizeof(players) / sizeof(*players) || !strcmp(name + letters, ".BAT") || pcOnCd(path)) {
		return false;
	}
	// (Its own folder's name, or drive C's)
	const char* in = slash ? slash : pc->top + strlen(pc->top);
	const char* const from = slash ? path : pc->top;
	size_t const ends = (size_t) (in - from);
	while (in > from && in[-1] != '\\') {
		in--;
	}
	size_t const wide = ends - (size_t) (in - from);
	const struct PcGiven* best = NULL;
	int most = 0;
	for (unsigned n = 0; n < pc->givenCount; n++) {
		const struct PcGiven* const g = &pc->given[n];
		const char* const own = g->path + folder;
		const char* const dot = g->attributes & PC_DIRECTORY || strncmp(g->path, path, folder) || strchr(own, '\\') ? NULL : strrchr(own, '.');
		char kind[6];
		if (!dot || !dot[1] || !g->size) {
			continue;
		}
		snprintf(kind, sizeof(kind), "%.4s.", dot);
		uint8_t version = 0;
		if (!strstr(players[player].kinds, kind)) {
			continue;
		}
		readGiven(pc, g, 0, &version, 1);
		if (strstr(players[player].kinds, ".Z3.") && (!version || version > 8)) {
			continue;                // (every story starts with its version)
		}
		static const char* const first[] = { "MENU", "START", "MAIN", "GAME", "AUTO", "AUTOEXEC", "BOOT" };
		size_t const length = (size_t) (dot - own);
		int value = 1 + (length > 1 && length <= wide && !strncmp(in, own, length < 4 ? length : 4) ? 2 : 0) + (inTitle(pc->title, own, length) ? 4 : isInitials(pc->title, own, length) ? 3 : 0);
		for (unsigned i = 0; i < sizeof(first) / sizeof(*first); i++) {
			value += strlen(first[i]) == length && !strncmp(first[i], own, length);
		}
		if (value > most || (value == most && g->size > best->size)) {
			most = value;
			best = g;
		}
	}
	if (best) {
		snprintf(out, PC_STORY, "%s%.12s", players[player].before, best->path + folder);
	}
	return best != NULL;
}
// One BASIC does for another: the next to try, NULL at the end or if it isn't one
const char* pcDiskBasic(const char* name, unsigned turn) {
	static const char* const all[] = { "BASIC", "BASICA", "GWBASIC" };
	size_t const length = strcspn(name, ".");
	bool is = false;
	for (unsigned n = 0; n < 3; n++) {
		is |= strlen(all[n]) == length && !strncasecmp(name, all[n], length);
	}
	return is && turn < 3 ? all[turn] : NULL;
}
// A BASIC without a listing beside it is for the one on the floppy in A: what starts the others there, or the largest
bool pcDiskFloppyStory(struct Pc* pc, const char* path, char out[PC_STORY]) {
	static const char* const first[] = { "BOOT", "AUTOEXEC", "MENU", "START" };
	const char* const slash = strrchr(path, '\\');
	const char* const name = slash ? slash + 1 : path;
	struct PcFat const* const f = pcDriveOf(path) >= 2 && pcDiskBasic(name, 0) && !strstr(name, ".BAT") && pc->m.floppies.disks[0][0] ? pcFat(pc, 0) : NULL;
	uint32_t most = 0;
	for (unsigned n = 0; f && n < f->count; n++) {
		const char* const own = f->files[n].path + 3;
		const char* const dot = strrchr(own, '.');
		if (!dot || strcmp(dot, ".BAS") || strchr(own, '\\')) {
			continue;
		}
		uint32_t value = (f->files[n].size & 0xffffff) + 1;
		for (unsigned i = 0; i < sizeof(first) / sizeof(*first); i++) {
			value += strlen(first[i]) == (size_t) (dot - own) && !strncmp(first[i], own, (size_t) (dot - own)) ? 1 << 24 : 0;
		}
		if (value > most) {
			most = value;
			snprintf(out, PC_STORY, "%.12s", own);
		}
	}
	return most != 0;
}
// Neither can be what is wanted
static bool isNone(struct Pc* pc, const struct PcGiven* g) { return isForWindows(pc, g) || startsNothing(pc, g); }

// A small program beside the likeliest that has its name inside starts it, mostly after a sound driver or what else the game
// wants to find in memory: that one rather, unless it is there to change the game or to set it up
static const struct PcGiven* loaderOf(struct Pc* pc, const char* path) {
	enum { MOST = 4096 };
	static const char* const others[] = { "CRACK", "CRK", "FIX", "PATCH", "CHEAT", "TRAIN", "CONFIG", "SETUP", "INST", "HELP", "READ", "WIPE", "BOOT", "BASIC", "-", "~" };
	const char* const slash = strrchr(path, '\\');
	const char* const name = slash ? slash + 1 : path;
	const char* const dot = strrchr(name, '.');
	size_t const folder = (size_t) (name - path), length = strlen(name);
	for (unsigned n = 0; dot && strcmp(dot, ".BAT") && n < pc->givenCount; n++) {
		const struct PcGiven* const g = &pc->given[n];
		const char* const own = g->path + folder;
		const char* const end = strncmp(g->path, path, folder) || strchr(own, '\\') ? NULL : strrchr(own, '.');
		if (!end || strcmp(end, ".COM") || end - own < 2 || g->size > MOST || !strcmp(own, name) || (dot - name > 2 && !strncmp(own, name, 3))) {
			continue;
		}
		bool other = false;
		for (unsigned i = 0; i < sizeof(others) / sizeof(*others); i++) {
			other |= strstr(own, others[i]) != NULL;
		}
		uint8_t text[MOST];
		if (other || g->size < length) {
			continue;
		}
		readGiven(pc, g, 0, text, g->size);
		for (size_t at = 0; at + length <= g->size; at++) {
			if (!strncasecmp((const char*) text + at, name, length) && (!at || !isalnum(text[at - 1])) && (at + length == g->size || !isalnum(text[at + length]))) {
				return g;
			}
		}
	}
	return NULL;
}

void pcDiskChoose(struct Pc* pc) {
	// (For want of another before the CD's were there)
	int const before = pc->program[0] && !pc->programAsked && !pcOnCd(pc->program) ? givenFind(pc, pc->program, (unsigned) strlen(pc->program)) : -1;
	if (before >= 0 && isNone(pc, &pc->given[before])) {
		pc->program[0] = 0;
	}
	bool const asked = pc->program[0];
	// The likeliest, or the next that can be it
	int most = INT32_MAX;
	unsigned last = 0;
	for (unsigned tries = 0; tries < 16 && (tries || !pc->program[0]); tries++) {
		struct PcGiven const* best = NULL;
		int chosen = 0;
		for (unsigned n = 0; n < pc->givenCount; n++) {
			struct PcGiven const* const g = &pc->given[n];
			int const value = g->attributes & PC_DIRECTORY ? 0 : rank(pc, g->path);
			if (value > chosen && (value < most || (value == most && n > last))) {
				chosen = value;
				best = g;
			}
		}
		if (best && (!tries || !isNone(pc, best))) {
			memcpy(pc->program, best->path, sizeof(pc->program));
		}
		if (!best || !isNone(pc, best)) {
			break;
		}
		most = chosen;
		last = (unsigned) (best - pc->given);
	}
	const struct PcGiven* const loader = asked || !pc->program[0] ? NULL : loaderOf(pc, pc->program);
	if (loader) {
		memcpy(pc->program, loader->path, sizeof(pc->program));
	}
}


struct Ranked { int value; uint32_t n; };
static int byRank(const void* a, const void* b) {
	struct Ranked const *const x = a, *const y = b;
	return x->value != y->value ? (x->value < y->value ? 1 : -1) : x->n > y->n ? 1 : -1;
}
unsigned pcDiskPrograms(struct Pc* pc) {
	if (pc->programs && pc->programsOf == pc->givenCount) {
		return pc->programCount;
	}
	enum { MOST = 400 };
	struct Ranked* const all = malloc((pc->givenCount + 1) * sizeof(*all));
	free(pc->programs);
	pc->programs = malloc(MOST * sizeof(*pc->programs));
	pc->programCount = 0;
	pc->programsOf = pc->givenCount;
	unsigned count = 0;
	for (unsigned n = 0; all && n < pc->givenCount; n++) {
		int const value = pc->given[n].attributes & PC_DIRECTORY ? 0 : rank(pc, pc->given[n].path);
		if (value > 0) {
			all[count++] = (struct Ranked) { value, n };
		}
	}
	if (count) {
		qsort(all, count, sizeof(*all), byRank);
	}
	for (unsigned n = 0; pc->programs && n < count && pc->programCount < MOST; n++) {
		if (!isForWindows(pc, &pc->given[all[n].n])) {
			pc->programs[pc->programCount++] = all[n].n;
		}
	}
	free(all);
	return pc->programCount;
}
const char* pcDiskProgram(struct Pc* pc, unsigned n) { return n < pcDiskPrograms(pc) ? pc->given[pc->programs[n]].path : ""; }

void pcDiskForget(struct Pc* pc) {
	free(pc->programs);
	pc->programs = NULL;
	free(pc->given);
	pc->given = NULL;
	pc->givenCount = pc->givenRoom = pc->givenOwn = 0;
	pc->program[0] = pc->top[0] = 0;
	memset(&pc->content, 0, sizeof(pc->content));
}

// --- The changes

void pcDiskLoaded(struct Pc* pc) {
	struct Disk* const d = diskOf(pc);
	if (d->magic != DISK_MAGIC || d->version != 3) {
		memset(d, 0, PC_DISK_SIZE);
		d->magic = DISK_MAGIC;
		d->version = 3;
		touch(pc, d, PC_DISK_SIZE);
		return;
	}
	static uint8_t seen[PC_DISK_BLOCKS];
	memset(seen, 0, sizeof(seen));
	for (unsigned n = 0; n < PC_DISK_FILES; n++) {
		struct Slot* const s = &d->slots[n];
		if (s->kind > GONE || (s->kind && (!memchr(s->path, 0, PC_PATH) || !memchr(s->from, 0, PC_PATH) || !s->path[0]))) {
			memset(s, 0, sizeof(*s));
			touch(pc, s, sizeof(*s));
		}
		if (s->kind != HERE) {
			continue;
		}
		if (s->size > INT32_MAX || s->kept > s->size) {
			s->size = s->size > INT32_MAX ? 0 : s->size;
			s->kept = s->kept > s->size ? s->size : s->kept;
			touch(pc, s, sizeof(*s));
		}
		uint32_t least = 0;
		for (uint16_t* at = &s->first; *at != NO_BLOCK; at = &d->blocks[*at].next) {
			if (*at >= PC_DISK_BLOCKS || seen[*at] || d->blocks[*at].index < least) {
				*at = NO_BLOCK;
				touch(pc, at, sizeof(*at));
				break;
			}
			seen[*at] = 1;
			least = d->blocks[*at].index + 1;
		}
	}
	for (unsigned n = 0; n < PC_DISK_BLOCKS; n++) {
		if (d->blocks[n].used != seen[n]) {
			d->blocks[n].used = seen[n];
			touch(pc, &d->blocks[n], sizeof(struct Block));
		}
	}
}

int pcDiskCount(const struct Pc* pc) { return PC_DISK_FILES + (int) pc->givenCount; }
int pcDiskFirst(const char* path) { return pcDriveOf(path) < 2 ? PC_FAT_FILES + (int) pcDriveOf(path) * PC_FAT_DRIVE : 0; }
int pcDiskEnd(const struct Pc* pc, const char* path) { return pcDriveOf(path) < 2 ? pcDiskFirst(path) + PC_FAT_PLACES : pcDiskCount(pc); }

static bool hidden(const struct Pc* pc, const char* path) {
	struct Disk const* const d = diskOf(pc);
	for (unsigned n = 0; n < PC_DISK_FILES; n++) {
		if (d->slots[n].kind == GONE && !strcmp(d->slots[n].path, path)) {
			return true;
		}
		if (d->slots[n].kind == HERE && !strcmp(d->slots[n].path, path)) {
			return true;
		}
	}
	return false;
}

bool pcDiskInfo(const struct Pc* pc, int file, struct PcInfo* info) {
	if (pcIsFat(file)) {
		return pcFatInfo((struct Pc*) (uintptr_t) pc, file, info);   // (it can have to look at the disk first)
	}
	if (file < 0 || file >= pcDiskCount(pc)) {
		return false;
	}
	if (file < PC_DISK_FILES) {
		struct Slot const* const s = &diskOf(pc)->slots[file];
		*info = (struct PcInfo) { s->path, s->size, s->date, s->time, s->attributes };
		return s->kind == HERE;
	}
	struct PcGiven const* const g = &pc->given[file - PC_DISK_FILES];
	*info = (struct PcInfo) { g->path, g->size, g->date, g->time, g->attributes };
	return pcOnCd(g->path) || !hidden(pc, g->path);
}

int pcDiskFind(const struct Pc* pc, const char* path) {
	if (pcDriveOf(path) < 2) {
		return pcFatFind((struct Pc*) (uintptr_t) pc, path);
	}
	struct Disk const* const d = diskOf(pc);
	bool gone = false;
	for (int n = 0; n < PC_DISK_FILES; n++) {
		if (d->slots[n].kind && !strcmp(d->slots[n].path, path)) {
			if (d->slots[n].kind == HERE) {
				return n;
			}
			gone = true;
		}
	}
	int const given = gone ? -1 : givenFind(pc, path, (unsigned) strlen(path));
	return given < 0 ? -1 : given + PC_DISK_FILES;
}

static uint16_t blockOf(const struct Disk* d, const struct Slot* s, uint32_t index) {
	for (uint16_t n = s->first; n != NO_BLOCK && d->blocks[n].index <= index; n = d->blocks[n].next) {
		if (d->blocks[n].index == index) {
			return n;
		}
	}
	return NO_BLOCK;
}

// What a slot has of the player's file it was
static void readKept(struct Pc* pc, const struct Slot* s, uint32_t at, uint8_t* to, uint32_t size) {
	int const from = s->from[0] && at < s->kept ? givenFind(pc, s->from, (unsigned) strlen(s->from)) : -1;
	uint32_t const there = from < 0 ? 0 : s->kept - at < size ? s->kept - at : size;
	memset(to + there, 0, size - there);
	if (there) {
		readGiven(pc, &pc->given[from], at, to, there);
	}
}

uint32_t pcDiskRead(struct Pc* pc, int file, uint32_t at, void* to, uint32_t size) {
	if (pcIsFat(file)) {
		return pcFatRead(pc, file, at, to, size);
	}
	struct PcInfo info;
	if (!pcDiskInfo(pc, file, &info) || at >= info.size) {
		return 0;
	}
	size = info.size - at < size ? info.size - at : size;
	if (file >= PC_DISK_FILES) {
		readGiven(pc, &pc->given[file - PC_DISK_FILES], at, to, size);
		return size;
	}
	struct Disk const* const d = diskOf(pc);
	struct Slot const* const s = &d->slots[file];
	for (uint32_t done = 0, some; done < size; done += some) {
		uint32_t const index = (at + done) / PC_DISK_BLOCK, offset = (at + done) % PC_DISK_BLOCK;
		some = PC_DISK_BLOCK - offset < size - done ? PC_DISK_BLOCK - offset : size - done;
		uint16_t const block = blockOf(d, s, index);
		if (block != NO_BLOCK) {
			memcpy((uint8_t*) to + done, d->data[block] + offset, some);
		} else {
			readKept(pc, s, at + done, (uint8_t*) to + done, some);
		}
	}
	return size;
}

static int slotFree(struct Pc* pc) {
	struct Disk* const d = diskOf(pc);
	for (int n = 0; n < PC_DISK_FILES; n++) {
		if (d->slots[n].kind == FREE) {
			memset(&d->slots[n], 0, sizeof(d->slots[n]));
			d->slots[n].first = NO_BLOCK;
			touch(pc, &d->slots[n], sizeof(d->slots[n]));
			return n;
		}
	}
	return -1;
}

int pcDiskMake(struct Pc* pc, const char* path, uint8_t attributes, uint16_t date, uint16_t time) {
	if (pcDriveOf(path) < 2) {
		return pcFatMake(pc, path, attributes, date, time);
	}
	struct Disk* const d = diskOf(pc);
	int const n = pcOnCd(path) ? -1 : slotFree(pc);
	if (n >= 0) {
		struct Slot* const s = &d->slots[n];
		// (One of the player's files of this name that was deleted stays hidden: this one is found first)
		strncpy(s->path, path, PC_PATH - 1);
		s->kind = HERE;
		s->attributes = attributes;
		s->date = date;
		s->time = time;
	}
	return n;
}

int pcDiskChange(struct Pc* pc, int file) {
	struct PcInfo info;
	if (pcDiskIsOurs(file) || !pcDiskInfo(pc, file, &info)) {
		return file;
	}
	int const n = pcDiskMake(pc, info.path, info.attributes, info.date, info.time);
	if (n >= 0) {
		struct Slot* const s = &diskOf(pc)->slots[n];
		memcpy(s->from, s->path, PC_PATH);
		s->size = s->kept = info.size;
	}
	return n;
}

// The name stays taken, for as long as the player's file of that name is there to be hidden
static bool hide(struct Pc* pc, const char* path) {
	struct Disk* const d = diskOf(pc);
	if (givenFind(pc, path, (unsigned) strlen(path)) < 0) {
		return true;
	}
	for (int n = 0; n < PC_DISK_FILES; n++) {
		if (d->slots[n].kind == GONE && !strcmp(d->slots[n].path, path)) {
			return true;
		}
	}
	int const n = slotFree(pc);
	if (n >= 0) {
		strncpy(d->slots[n].path, path, PC_PATH - 1);
		d->slots[n].kind = GONE;
	}
	return n >= 0;
}

int pcDiskRename(struct Pc* pc, int file, const char* path) {
	if (pcIsFat(file) || pcDriveOf(path) < 2) {
		return pcIsFat(file) ? pcFatRename(pc, file, path) : -1;
	}
	int const n = pcOnCd(path) ? -1 : pcDiskChange(pc, file);
	if (n < 0 || !hide(pc, diskOf(pc)->slots[n].path)) {
		return -1;
	}
	struct Slot* const s = &diskOf(pc)->slots[n];
	memset(s->path, 0, PC_PATH);
	strncpy(s->path, path, PC_PATH - 1);
	touch(pc, s, sizeof(*s));
	return n;
}

uint32_t pcDiskWrite(struct Pc* pc, int file, uint32_t at, const void* from, uint32_t size) {
	if (pcIsFat(file)) {
		return pcFatWrite(pc, file, at, from, size);
	}
	struct Disk* const d = diskOf(pc);
	struct Slot* const s = &d->slots[file];
	uint32_t done = 0;
	for (uint32_t some; done < size; done += some) {
		uint32_t const index = (at + done) / PC_DISK_BLOCK, offset = (at + done) % PC_DISK_BLOCK;
		some = PC_DISK_BLOCK - offset < size - done ? PC_DISK_BLOCK - offset : size - done;
		uint16_t n = blockOf(d, s, index);
		if (n == NO_BLOCK) {
			for (n = 0; n < PC_DISK_BLOCKS && d->blocks[n].used; n++) {}
			if (n == PC_DISK_BLOCKS) {
				break;
			}
			uint16_t* link = &s->first;
			while (*link != NO_BLOCK && d->blocks[*link].index < index) {
				link = &d->blocks[*link].next;
			}
			readKept(pc, s, index * PC_DISK_BLOCK, d->data[n], PC_DISK_BLOCK);
			d->blocks[n] = (struct Block) { index, *link, 1 };
			*link = n;
			touch(pc, link, sizeof(*link));
			touch(pc, &d->blocks[n], sizeof(struct Block));
		}
		memcpy(d->data[n] + offset, (const uint8_t*) from + done, some);
		touch(pc, d->data[n], PC_DISK_BLOCK);
	}
	if (done && at + done > s->size) {
		s->size = at + done;
	}
	touch(pc, s, sizeof(*s));
	return done;
}

bool pcDiskResize(struct Pc* pc, int file, uint32_t size) {
	if (pcIsFat(file)) {
		return pcFatResize(pc, file, size);
	}
	struct Disk* const d = diskOf(pc);
	struct Slot* const s = &d->slots[file];
	if (size > INT32_MAX) {
		return false;
	}
	uint16_t* link = &s->first;
	while (*link != NO_BLOCK) {
		struct Block* const b = &d->blocks[*link];
		if (b->index * PC_DISK_BLOCK >= size) {
			b->used = 0;
			*link = b->next;
			touch(pc, link, sizeof(*link));
			touch(pc, b, sizeof(*b));
			continue;
		}
		if (size - b->index * PC_DISK_BLOCK < PC_DISK_BLOCK) {
			uint32_t const left = size - b->index * PC_DISK_BLOCK;
			memset(d->data[*link] + left, 0, PC_DISK_BLOCK - left);
			touch(pc, d->data[*link], PC_DISK_BLOCK);
		}
		link = &b->next;
	}
	s->size = size;
	s->kept = s->kept < size ? s->kept : size;
	touch(pc, s, sizeof(*s));
	return true;
}

void pcDiskStamp(struct Pc* pc, int file, uint16_t date, uint16_t time, uint8_t attributes) {
	if (pcIsFat(file)) {
		pcFatStamp(pc, file, date, time, attributes);
		return;
	}
	struct Slot* const s = &diskOf(pc)->slots[file];
	s->date = date;
	s->time = time;
	s->attributes = attributes;
	touch(pc, s, sizeof(*s));
}

bool pcDiskRemove(struct Pc* pc, int file) {
	if (pcIsFat(file)) {
		return pcFatRemove(pc, file);
	}
	struct PcInfo info;
	if (!pcDiskInfo(pc, file, &info) || pcOnCd(info.path)) {
		return false;
	}
	if (file >= PC_DISK_FILES) {
		return hide(pc, info.path);
	}
	pcDiskResize(pc, file, 0);
	struct Slot* const s = &diskOf(pc)->slots[file];
	char path[PC_PATH];
	memcpy(path, s->path, sizeof(path));
	s->kind = FREE;                  // (its slot is there for the hiding, if that needs one)
	return hide(pc, path);
}

uint32_t pcDiskFree(const struct Pc* pc) {
	struct Disk const* const d = diskOf(pc);
	uint32_t left = 0;
	for (unsigned n = 0; n < PC_DISK_BLOCKS; n++) {
		left += !d->blocks[n].used;
	}
	return left * PC_DISK_BLOCK;
}
