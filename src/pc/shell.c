/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// The command line: starts the player's program, runs batch files, and has a prompt when nothing is left to run. It is
// the parent of the programs it starts, and is called again when one ends.

#include "service.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

enum Did { STARTED, DONE, UNKNOWN };

static bool is(const char* word, const char* name) { return !strcasecmp(word, name); }
static const char* skip(const char* at) {
	while (*at == ' ' || *at == '\t' || *at == ',' || *at == ';' || *at == '=') {
		at++;
	}
	return at;
}
// The next word, and what is behind it
static const char* word(const char* at, char out[PC_LINE]) {
	unsigned n = 0;
	for (at = skip(at); *at && !strchr(" \t,;=", *at) && n < PC_LINE - 1; at++) {
		out[n++] = *at;
	}
	out[n] = 0;
	return at;
}

// --- What a command says, which goes to the screen, or by > and >> to a file or nowhere. (A program that is started gets it as its handle 1.)

enum Where { SCREEN, NOWHERE, INTO };
static struct { enum Where where; int file; uint32_t at; } output;      // only while one command is carried out

static void sayOne(struct Pc* pc, char c) {
	if (output.where == SCREEN) {
		pcConsole(pc, (uint8_t) c);
	} else if (output.where == INTO) {
		output.at += pcDiskWrite(pc, output.file, output.at, &c, 1);
	}
}
static void say(struct Pc* pc, const char* text) {
	for (; *text; text++) {
		if (*text == '\n') {
			sayOne(pc, '\r');
		}
		sayOne(pc, *text);
	}
}

// Takes the redirections out of a line, and sets where its output goes. False when that can't be
static bool redirect(struct Pc* pc, char text[PC_LINE]) {
	char kept[PC_LINE], name[PC_LINE], path[PC_PATH];
	unsigned n = 0;
	for (const char* at = text; *at;) {
		if (*at == '|') {
			// (What another command would be given: MORE shows it, and the rest here have no use for it)
			output.where = strncasecmp(skip(at + 1), "MORE", 4) ? NOWHERE : output.where;
			break;
		}
		if (*at != '>' && *at != '<') {
			kept[n++] = *at++;
			continue;
		}
		bool const into = *at++ == '>', more = into && *at == '>';
		at = word(at + more, name);
		name[strcspn(name, "<>|")] = 0;
		if (!into) {
			continue;
		}
		name[strcspn(name, ":")] = name[1] == ':' ? ':' : 0;
		static const char* const devices[] = { "NUL", "PRN", "AUX", "LPT1", "LPT2", "LPT3", "COM1", "COM2" };
		output.where = is(name, "CON") ? SCREEN : INTO;
		for (unsigned d = 0; d < sizeof(devices) / sizeof(*devices); d++) {
			output.where = is(name, devices[d]) ? NOWHERE : output.where;
		}
		if (output.where != INTO) {
			continue;
		}
		output.where = NOWHERE;
		struct PcInfo info;
		if (!*name || pcWhole(pc, name, path)) {
			return false;
		}
		int file = pcDiskFind(pc, path);
		output.at = 0;
		if (pcDiskInfo(pc, file, &info)) {
			if (info.attributes & (PC_DIRECTORY | 1)) {
				return false;
			}
			file = pcDiskChange(pc, file);
			output.at = more ? info.size : 0;
			if (file >= 0 && !more) {
				pcDiskResize(pc, file, 0);
			}
		} else {
			file = pcDiskMake(pc, path, 0x20, PC_DISK_DATE, 0);
		}
		if (file < 0) {
			return false;
		}
		output.file = file;
		output.where = INTO;
	}
	kept[n] = 0;
	memcpy(text, kept, n + 1);
	return true;
}

// --- Variables, in the environment that programs get a copy of

static bool variable(const struct Pc* pc, const char* name, unsigned length, char out[PC_LINE]) {
	for (unsigned at = 0; at < PC_MASTER_ENV_SIZE && get8(pc, PC_MASTER_ENV, at); at++) {
		char line[PC_LINE * 2];
		unsigned n = 0;
		while (n < sizeof(line) - 1 && (line[n] = (char) get8(pc, PC_MASTER_ENV, at + n))) {
			n++;
		}
		line[n] = 0;
		at += n;
		if (n > length && line[length] == '=' && !strncasecmp(line, name, length)) {
			snprintf(out, PC_LINE, "%.*s", PC_LINE - 1, line + length + 1);
			return true;
		}
	}
	out[0] = 0;
	return false;
}

static void setVariable(struct Pc* pc, const char* text) {
	char old[PC_MASTER_ENV_SIZE], fresh[PC_MASTER_ENV_SIZE] = "";
	unsigned at = 0, to = 0;
	for (unsigned n = 0; n < sizeof(old); n++) {
		old[n] = (char) get8(pc, PC_MASTER_ENV, n);
	}
	old[sizeof(old) - 1] = old[sizeof(old) - 2] = 0;
	const char* const equals = strchr(text, '=');
	if (!equals) {
		for (; at < sizeof(old) && old[at]; at += (unsigned) strlen(old + at) + 1) {
			say(pc, old + at);
			say(pc, "\n");
		}
		return;
	}
	unsigned const length = (unsigned) (equals - text);
	for (; at < sizeof(old) && old[at]; at += (unsigned) strlen(old + at) + 1) {
		if (strncasecmp(old + at, text, length + 1)) {
			memcpy(fresh + to, old + at, strlen(old + at) + 1);
			to += (unsigned) strlen(old + at) + 1;
		}
	}
	if (equals[1]) {
		if (to + strlen(text) + 2 > sizeof(fresh)) {
			say(pc, "Out of environment space\n");
			return;
		}
		memcpy(fresh + to, text, strlen(text) + 1);
		for (unsigned n = 0; n < length; n++) {
			fresh[to + n] = (char) (text[n] >= 'a' && text[n] <= 'z' ? text[n] - 32 : text[n]);
		}
	}
	for (unsigned n = 0; n < sizeof(fresh); n++) {
		put8(pc, PC_MASTER_ENV, n, (uint8_t) fresh[n]);
	}
}

// --- Batch files

static struct PcBatch* running(struct Pc* pc) { return pc->m.dos.batch ? &pc->m.dos.batches[pc->m.dos.batch - 1] : NULL; }

static bool batchLine(struct Pc* pc, struct PcBatch* b, char out[PC_LINE]) {
	char some[PC_LINE + 1];
	unsigned n = 0;
	bool any = false;
	for (;;) {
		uint32_t const count = pcDiskRead(pc, b->file, b->at, some, PC_LINE);
		if (!count) {
			break;
		}
		for (uint32_t i = 0; i < count; i++) {
			if (some[i] == 0x1a) {
				out[n] = 0;
				return any;
			}
			any = true;
			b->at++;
			if (some[i] == '\n') {
				out[n] = 0;
				return true;
			}
			if (some[i] != '\r' && n < PC_LINE - 1) {
				out[n++] = some[i];
			}
		}
	}
	out[n] = 0;
	return any;
}

static const char* argument(const struct PcBatch* b, unsigned number) {
	const char* at = b->arguments;
	while (number-- && *at) {
		at += strlen(at) + 1;
	}
	return at;
}

static void batchStart(struct Pc* pc, int file, const char* name, const char* tail, bool called) {
	struct PcDos* const d = &pc->m.dos;
	if (!d->batch || (called && d->batch < PC_BATCHES)) {
		d->batch++;
	}
	struct PcBatch* const b = running(pc);
	*b = (struct PcBatch) { .file = file };
	unsigned at = (unsigned) snprintf(b->arguments, PC_LINE - 1, "%s", name) + 1;
	char one[PC_LINE];
	while (*(tail = word(tail, one)) || *one) {
		if (at + strlen(one) + 2 > PC_LINE) {
			break;
		}
		memcpy(b->arguments + at, one, strlen(one) + 1);
		at += (unsigned) strlen(one) + 1;
	}
}

// %1, %NAME% and %% in a batch file's line
static void expand(struct Pc* pc, const char* line, char out[PC_LINE]) {
	unsigned n = 0;
	while (*line && n < PC_LINE - 1) {
		char value[PC_LINE] = "";
		if (*line != '%') {
			out[n++] = *line++;
			continue;
		}
		line++;
		if (*line == '%') {
			out[n++] = *line++;
			continue;
		}
		if (*line >= '0' && *line <= '9') {
			snprintf(value, sizeof(value), "%s", argument(running(pc), (unsigned) (*line++ - '0')));
		} else {
			unsigned const length = (unsigned) strcspn(line, "%");
			if (!line[length]) {
				continue;
			}
			variable(pc, line, length, value);
			line += length + 1;
		}
		for (const char* v = value; *v && n < PC_LINE - 1; v++) {
			out[n++] = *v;
		}
	}
	out[n] = 0;
}

// --- Starting programs

static enum Did tryPath(struct Pc* pc, const char* name, const char* tail, bool called) {
	static const char* const kinds[] = { "", ".COM", ".EXE", ".BAT" };
	char path[PC_PATH], full[PC_LINE + 8];
	const char* const slash = strrchr(name, '\\');
	bool const has = strchr(slash ? slash : name, '.') != NULL;
	for (unsigned n = has ? 0 : 1; n < (has ? 1 : 4); n++) {
		struct PcInfo info;
		snprintf(full, sizeof(full), "%s%s", name, kinds[n]);
		if (pcWhole(pc, full, path)) {
			continue;
		}
		int const file = pcDiskFind(pc, path);
		const char* const dot = strrchr(path, '.');
		if (!dot || !pcDiskInfo(pc, file, &info) || info.attributes & PC_DIRECTORY) {
			continue;
		}
		if (!strcmp(dot, ".BAT")) {
			batchStart(pc, file, name, tail, called);
			return DONE;
		}
		if (strcmp(dot, ".COM") && strcmp(dot, ".EXE")) {
			continue;
		}
		if (output.where != SCREEN) {
			pcShellOutput(pc, output.where == INTO ? output.file : -1, output.at);
			output.where = SCREEN;
		}
		uint16_t const error = pcExecute(pc, path, tail);
		if (error) {
			pcShellOutputBack(pc);
			say(pc, error == 8 ? "Program too big to fit in memory\n" : "Error in program file\n");
			return DONE;
		}
		return STARTED;
	}
	return UNKNOWN;
}

static enum Did start(struct Pc* pc, const char* name, const char* tail, bool called) {
	enum Did did = tryPath(pc, name, tail, called);
	char paths[PC_LINE], full[PC_LINE * 2];
	if (did != UNKNOWN || strpbrk(name, "\\/:")) {
		return did;
	}
	const char* other;
	for (unsigned n = 0; did == UNKNOWN && (other = pcDiskBasic(name, n)) != NULL; n++) {
		did = tryPath(pc, other, tail, called);
	}
	variable(pc, "PATH", 4, paths);
	for (const char* at = paths; *at && did == UNKNOWN; ) {
		unsigned const length = (unsigned) strcspn(at, ";");
		if (length + strlen(name) + 2 < PC_LINE) {
			snprintf(full, sizeof(full), "%.*s%s%s", (int) length, at, length && at[length - 1] != '\\' ? "\\" : "", name);
			did = tryPath(pc, full, tail, called);
		}
		at += length + (at[length] != 0);
	}
	// A program on another of the game's disks: that one goes in the drive, as the player would have put it there
	unsigned const drive = pc->m.dos.drive;
	if (did == UNKNOWN && drive < 2 && pc->m.floppies.disks[drive][0] && !pc->m.floppies.folder[drive]) {
		char kept[PC_PATH], one[PC_PATH] = "";
		memcpy(kept, pc->m.floppies.disks[drive], PC_PATH);
		for (unsigned n = 0; n < 32 && did == UNKNOWN && pcFloppyAfter(pc, one, one); n++) {
			pcFloppyInsert(pc, drive, one);
			did = tryPath(pc, name, tail, called);
		}
		if (did == UNKNOWN) {
			pcFloppyInsert(pc, drive, kept);
		}
	}
	return did;
}

// --- The commands

static void where(struct Pc* pc) {
	char full[PC_PATH + 3];
	const char* const now = pcCurrent(pc, pc->m.dos.drive);
	pcFull(now ? now : "", full);
	say(pc, full);
}

static void listing(struct Pc* pc, const char* rest) {
	char name[PC_LINE], path[PC_PATH], line[64];
	struct PcInfo info;
	word(rest, name);
	if (pcWhole(pc, *name && *name != '/' ? name : ".", path)) {
		say(pc, "Invalid directory\n");
		return;
	}
	const char* pattern = "*.*";
	char* const slash = strrchr(path, '\\');
	if (!pcIsRoot(path) && !(pcDiskInfo(pc, pcDiskFind(pc, path), &info) && info.attributes & PC_DIRECTORY)) {
		static char kept[PC_PATH];
		snprintf(kept, sizeof(kept), "%s", slash ? slash + 1 : path);
		*(slash ? slash : path) = 0;
		pattern = kept;
	}
	size_t const length = strlen(path);
	unsigned files = 0, column = 0;
	bool const wide = strstr(rest, "/w") || strstr(rest, "/W");
	for (int n = pcDiskFirst(path); n < pcDiskEnd(pc, path); n++) {
		if (!pcDiskInfo(pc, n, &info) || strncmp(info.path, path, length) || (length && info.path[length] != '\\')) {
			continue;
		}
		const char* const last = info.path + length + (length != 0);
		if (strchr(last, '\\') || !pcMatches(last, pattern)) {
			continue;
		}
		files++;
		bool const folder = info.attributes & PC_DIRECTORY;
		if (wide) {
			snprintf(line, sizeof(line), folder ? "[%s]" : "%s", last);
			say(pc, line);
			for (size_t i = strlen(line); i < 16; i++) {
				pcType(pc, ' ');
			}
			column = (column + 1) % 4;
			say(pc, column ? "" : "\n");
		} else if (folder) {
			snprintf(line, sizeof(line), "%-14s<DIR>\n", last);
			say(pc, line);
		} else {
			snprintf(line, sizeof(line), "%-14s%10u\n", last, (unsigned) info.size);
			say(pc, line);
		}
	}
	snprintf(line, sizeof(line), "%s%u file(s)\n", column ? "\n" : "", files);
	say(pc, files ? line : "File not found\n");
}

static void show(struct Pc* pc, const char* rest) {
	char name[PC_LINE], path[PC_PATH], some[256];
	word(rest, name);
	int const file = pcWhole(pc, name, path) ? -1 : pcDiskFind(pc, path);
	if (file < 0) {
		say(pc, "File not found\n");
		return;
	}
	uint32_t at = 0;
	for (uint32_t count; at < 1 << 18 && (count = pcDiskRead(pc, file, at, some, sizeof(some))); at += count) {
		for (uint32_t n = 0; n < count && some[n] != 0x1a; n++) {
			if (some[n] == '\t' && output.where == SCREEN) {
				say(pc, "    ");
			} else {
				sayOne(pc, some[n]);
			}
		}
	}
	say(pc, output.where == SCREEN ? "\n" : "");
}

static void erase(struct Pc* pc, const char* rest) {
	char name[PC_LINE], path[PC_PATH];
	struct PcInfo info;
	word(rest, name);
	if (!*name || pcWhole(pc, name, path)) {
		return;
	}
	char* const slash = strrchr(path, '\\');
	char const* const pattern = slash ? slash + 1 : path;
	size_t const length = slash ? (size_t) (slash - path) : 0;
	unsigned count = 0;
	for (int n = pcDiskEnd(pc, path) - 1; n >= pcDiskFirst(path); n--) {
		if (!pcDiskInfo(pc, n, &info) || info.attributes & (PC_DIRECTORY | 1) || strncmp(info.path, path, length) ||
				(slash && info.path[length] != '\\')) {
			continue;
		}
		const char* const last = info.path + length + (slash != NULL);
		if (!strchr(last, '\\') && pcMatches(last, pattern)) {
			count += pcDiskRemove(pc, n);
		}
	}
	say(pc, count ? "" : "File not found\n");
}

// One file's copy, over any that is there: false without the room
static bool copyOne(struct Pc* pc, const char* a, const char* b) {
	char some[1024];
	struct PcInfo info;
	int const old = pcDiskFind(pc, b);
	if (old >= 0) {
		pcDiskRemove(pc, old);
	}
	int const source = pcDiskFind(pc, a);
	if (!pcDiskInfo(pc, source, &info)) {
		return false;
	}
	uint32_t const size = info.size;
	int const made = pcDiskMake(pc, b, 0x20, info.date, info.time);
	uint32_t at = 0;
	while (made >= 0 && at < size) {
		uint32_t const count = pcDiskRead(pc, source, at, some, sizeof(some));
		if (!count || pcDiskWrite(pc, made, at, some, count) < count) {
			break;
		}
		at += count;
	}
	return made >= 0 && at == size;
}

// A copy's name by a pattern: a ? is the letter there, and a * all from there on
static void nameBy(const char* pattern, const char* name, char* to) {
	const char* const dots[2] = { strchr(pattern, '.'), strchr(name, '.') };
	for (unsigned part = 0; part < 2; part++) {
		const char* p = part ? dots[0] ? dots[0] + 1 : "" : pattern, * n = part ? dots[1] ? dots[1] + 1 : "" : name;
		char* const start = to;
		for (; *p && *p != '.' && to - start < (part ? 3 : 8); p++) {
			char const there = *n && *n != '.' ? *n++ : 0;
			if (*p == '*') {
				n -= there != 0;
				while (*n && *n != '.' && to - start < (part ? 3 : 8)) {
					*to++ = *n++;
				}
				break;
			}
			if (*p != '?') {
				*to++ = *p;
			} else if (there) {
				*to++ = there;
			}
		}
		if (part && to == start) {
			to--;                    // (nothing after the dot)
		} else if (!part) {
			*to++ = '.';
		}
	}
	*to = 0;
}

static void copyFile(struct Pc* pc, const char* rest) {
	char names[2][PC_LINE] = { "", "" }, one[PC_LINE], a[PC_PATH], b[PC_PATH], to[PC_PATH + 16], text[40];
	struct PcInfo info;
	for (unsigned n = 0; *(rest = skip(rest));) {
		rest = word(rest, one);
		if (one[0] != '/' && n < 2) {
			snprintf(names[n++], PC_LINE, "%s", one);
		}
	}
	if (!*names[0] || pcWhole(pc, names[0], a) || pcWhole(pc, *names[1] ? names[1] : ".", b)) {
		say(pc, "File not found\n");
		return;
	}
	// A directory is all that's in it, or where the copies go
	bool const whole = pcIsRoot(a) || (pcDiskInfo(pc, pcDiskFind(pc, a), &info) && info.attributes & PC_DIRECTORY);
	bool const into = pcIsRoot(b) || (pcDiskInfo(pc, pcDiskFind(pc, b), &info) && info.attributes & PC_DIRECTORY);
	char* const slash = whole ? NULL : strrchr(a, '\\');
	size_t const length = whole ? strlen(a) : slash ? (size_t) (slash - a) : 0;
	char pattern[PC_PATH] = "*.*", target[PC_PATH] = "*.*";
	if (!whole) {
		snprintf(pattern, sizeof(pattern), "%s", slash ? slash + 1 : a);
	}
	if (!into) {
		char* const last = strrchr(b, '\\');
		snprintf(target, sizeof(target), "%s", last ? last + 1 : b);
		*(last ? last : b) = 0;
	}
	bool const several = strpbrk(pattern, "*?") != NULL;
	unsigned count = 0, found = 0;
	for (int n = pcDiskFirst(a), all = pcDiskEnd(pc, a); n < all && n < pcDiskEnd(pc, a); n++) {
		if (!pcDiskInfo(pc, n, &info) || info.attributes & PC_DIRECTORY || strncmp(info.path, a, length) || (length && info.path[length] != '\\')) {
			continue;
		}
		const char* const last = info.path + length + (length != 0);
		if (strchr(last, '\\') || !pcMatches(last, pattern)) {
			continue;
		}
		char from[PC_PATH], name[16];
		snprintf(from, sizeof(from), "%s", info.path);
		nameBy(target, last, name);
		snprintf(to, sizeof(to), "%s%s%s", b, *b ? "\\" : "", name);
		found++;
		if (several) {
			say(pc, from + length + (length != 0));
			say(pc, "\n");
		}
		if (!strcmp(from, to)) {
			say(pc, "File cannot be copied onto itself\n");
			break;
		}
		if (strlen(to) >= PC_PATH || !copyOne(pc, from, to)) {
			say(pc, "Insufficient disk space\n");
			break;
		}
		count++;
		n = pcDiskFind(pc, from);    // (one that was replaced can have moved it)
	}
	if (!found) {
		say(pc, several ? "File not found - " : "File not found\n");
		if (several) {
			say(pc, pattern);
			say(pc, "\n");
		}
	}
	snprintf(text, sizeof(text), "%9u file(s) copied\n", count);
	say(pc, text);
}

// Every file a pattern fits gets the other's name by it
static void renameFiles(struct Pc* pc, const char* rest) {
	char one[PC_LINE], pattern[PC_LINE], from[PC_PATH], to[PC_PATH + 16], name[16];
	struct PcInfo info;
	rest = word(skip(rest), one);
	word(skip(rest), pattern);
	unsigned count = 0;
	if (*one && *pattern && !strpbrk(pattern, "\\:") && !pcWhole(pc, one, from)) {
		for (char* c = pattern; *c; c++) {
			*c = *c >= 'a' && *c <= 'z' ? (char) (*c - 32) : *c;
		}
		char* const slash = strrchr(from, '\\');
		size_t const length = slash ? (size_t) (slash - from) + 1 : 0;
		// (The new names' numbers can come later: each file has its turn once)
		static uint8_t had[PC_DISK_FILES];
		memset(had, 0, sizeof(had));
		for (int n = pcDiskEnd(pc, from) - 1; n >= pcDiskFirst(from); n--) {
			if (!pcDiskInfo(pc, n, &info) || (n < PC_DISK_FILES && had[n]) || strncmp(info.path, from, length) ||
					strchr(info.path + length, '\\') || !pcMatches(info.path + length, from + length)) {
				continue;
			}
			char old[PC_PATH];
			snprintf(old, sizeof(old), "%s", info.path);
			nameBy(pattern, old + length, name);
			snprintf(to, sizeof(to), "%.*s%s", (int) length, from, name);
			if (strlen(to) < PC_PATH && !pcRename(pc, old, to)) {
				count++;
				int const now = pcDiskFind(pc, to);
				if (now >= 0 && now < PC_DISK_FILES) {
					had[now] = 1;
				}
			}
		}
	}
	say(pc, count ? "" : "Duplicate file name or file not found\n");
}

static enum Did command(struct Pc* pc, const char* line, bool called);
static enum Did plainCommand(struct Pc* pc, const char* text, bool called);

// DOS's CHOICE: waits for one of the keys, and its place among them is the error level
static void choose(struct Pc* pc, const char* rest) {
	struct PcDos* const d = &pc->m.dos;
	char one[PC_LINE], text[PC_LINE] = "";
	bool list = true;
	snprintf(d->line, sizeof(d->line), "YN");
	for (rest = skip(rest); *rest; rest = skip(rest)) {
		if (*rest != '/') {
			snprintf(text, sizeof(text), "%s", rest);
			break;
		}
		rest = word(rest, one);
		if (one[1] == 'n' || one[1] == 'N') {
			list = false;
		} else if ((one[1] == 'c' || one[1] == 'C') && one[2]) {
			snprintf(d->line, sizeof(d->line), "%s", one + 2 + (one[2] == ':'));
		} else if ((one[1] == 't' || one[1] == 'T') && *rest == ',') {
			rest = word(rest, one);  // (it waits without a limit)
		}
	}
	say(pc, text);
	for (unsigned n = 0; list && d->line[n]; n++) {
		char const shown[] = { n ? ',' : '[', d->line[n], 0 };
		say(pc, shown);
	}
	say(pc, list ? "]?" : "");
	d->pausing = 2;
}

// BOOT and one or two images on drive C, or "-l c" for the hard disk: the PC starts from the first. False if they aren't, as there can
// be a program of that name
static bool startBoot(struct Pc* pc, const char* rest) {
	char one[PC_LINE], path[PC_PATH], disks[2][PC_PATH];
	unsigned count = 0;
	bool hard = false;
	for (rest = skip(rest); *rest && count < 2; rest = skip(rest)) {
		rest = word(rest, one);
		if (*one == '-' || *one == '/') {
			rest = word(skip(rest), one);   // (which drive)
			hard |= (*one | 0x20) == 'c';
		} else if (!pcWhole(pc, one, path) && pcIsHardDisk(pc, pcDiskFind(pc, path))) {
			pcHardInsert(pc, path);
			hard = true;
		} else if (!pcWhole(pc, one, path) && pcIsFloppy(pc, pcDiskFind(pc, path))) {
			memcpy(disks[count++], path, PC_PATH);
		} else {
			return false;
		}
	}
	for (unsigned n = 0; n < count; n++) {
		pcFloppyInsert(pc, n, disks[n]);
		pc->m.floppies.changed[n] = 0;
	}
	if (hard ? !pc->m.floppies.hard[0] : !count && !pc->m.floppies.disks[0][0]) {
		return false;
	}
	pc->m.floppies.boots = hard ? 2 : 1;
	push16(pc, X86_IF | 0xf002);
	push16(pc, PC_ROM >> 4);
	push16(pc, PC_SERVICES + PC_BOOT * PC_SERVICE_SIZE);
	return true;
}

// What drive A or B holds, by SUBST or as the zips' starters say it: a folder, or an image; or the hard disk's image, as C or 2. A path from outside the zip is what its end
// is here. False if it isn't about those drives
static bool stand(struct Pc* pc, const char* rest, bool subst) {
	char one[PC_LINE], path[PC_PATH];
	struct PcInfo info;
	rest = word(skip(rest), one);
	bool const away = is(one, "-u");
	if (away) {
		word(skip(rest), one);
	}
	unsigned const drive = (one[0] | 0x20u) - 'a';
	bool const hard = !subst && (drive == 2 || one[0] == '2');
	if ((drive > 1 && !hard) || (one[1] && strcmp(one + 1, ":"))) {
		return false;
	}
	rest = skip(rest);
	bool const quoted = *rest == '"';
	rest += quoted;
	size_t const length = strcspn(rest, quoted ? "\"" : " \t");
	snprintf(one, sizeof(one), "%.*s", (int) length, rest);
	if (away && hard) {
		return true;                 // (drive C itself stays)
	}
	if (away || is(one, "/D")) {
		pcFloppyInsert(pc, drive, NULL);
		pc->m.dos.drive = pc->m.dos.drive == drive ? 2 : pc->m.dos.drive;
		return true;
	}
	for (char* c = one; *c; c++) {
		*c = *c == '/' ? '\\' : *c;
	}
	char from[PC_LINE + 4];
	for (const char* at = one; *at; at += strcspn(at, "\\"), at += *at != 0) {
		snprintf(from, sizeof(from), at == one ? "%s" : "C:\\%s", at);
		size_t const last = strlen(from);
		if (last > 3 && from[last - 1] == '\\') {
			from[last - 1] = 0;
		}
		if (pcWhole(pc, from, path)) {
			continue;
		}
		int const file = pcDiskFind(pc, path);
		if (hard) {
			if (pcIsHardDisk(pc, file)) {
				pcHardInsert(pc, path);
				return true;
			}
			continue;
		}
		if (pcIsFloppy(pc, file)) {
			pcFloppyInsert(pc, drive, path);
			return true;
		}
		if (pcDriveOf(path) == 2 && (!*path || (pcDiskInfo(pc, file, &info) && info.attributes & PC_DIRECTORY))) {
			pcFloppyFolder(pc, drive, path);
			return true;
		}
		if (subst) {
			break;
		}
	}
	say(pc, "Path not found\n");
	return true;
}

static enum Did condition(struct Pc* pc, const char* rest) {
	char one[PC_LINE], path[PC_PATH];
	bool wanted = true, holds;
	const char* after = word(rest, one);
	if (is(one, "NOT")) {
		wanted = false;
		rest = after;
		after = word(rest, one);
	}
	if (is(one, "ERRORLEVEL")) {
		after = word(after, one);
		holds = (pc->m.dos.exit & 0xff) >= atoi(one);
	} else if (is(one, "EXIST")) {
		after = word(after, one);
		holds = false;
		if (!pcWhole(pc, one, path)) {
			char* const slash = strrchr(path, '\\');
			size_t const length = slash ? (size_t) (slash - path) + 1 : 0;
			struct PcInfo info;
			for (int n = pcDiskFirst(path); n < pcDiskEnd(pc, path) && !holds; n++) {
				holds = pcDiskInfo(pc, n, &info) && !(info.attributes & PC_DIRECTORY) && !strncmp(info.path, path, length) &&
					!strchr(info.path + length, '\\') && pcMatches(info.path + length, path + length);
			}
		}
	} else {
		const char* const equals = strstr(rest, "==");
		if (!equals) {
			say(pc, "Syntax error\n");
			return DONE;
		}
		char left[PC_LINE], right[PC_LINE];
		rest = skip(rest);
		snprintf(left, sizeof(left), "%.*s", (int) (equals > rest ? equals - rest : 0), rest);
		left[strcspn(left, " \t")] = 0;
		after = word(equals + 2, right);
		holds = !strcmp(left, right);
	}
	return holds == wanted ? command(pc, after, false) : DONE;
}

static void jump(struct Pc* pc, const char* rest) {
	struct PcBatch* const b = running(pc);
	char label[PC_LINE], line[PC_LINE], one[PC_LINE];
	word(*skip(rest) == ':' ? skip(rest) + 1 : rest, label);
	if (!b) {
		return;
	}
	b->at = 0;
	while (batchLine(pc, b, line)) {
		const char* const at = skip(line);
		if (*at == ':') {
			word(at + 1, one);
			if (!strncasecmp(one, label, 8)) {
				return;
			}
		}
	}
	say(pc, "Label not found\n");
	pc->m.dos.batch--;
}

static enum Did command(struct Pc* pc, const char* line, bool called) {
	char text[PC_LINE];
	line = skip(line);
	snprintf(text, sizeof(text), "%s", line);
	if (*text == ':') {
		return DONE;
	}
	bool const redirected = strpbrk(text, "<>|") != NULL;
	if (redirected && !redirect(pc, text)) {
		output.where = SCREEN;
		say(pc, "File creation error\n");
		return DONE;
	}
	enum Did const did = plainCommand(pc, text, called);
	if (redirected) {
		output.where = SCREEN;
	}
	return did;
}

static enum Did plainCommand(struct Pc* pc, const char* text, bool called) {
	struct PcDos* const d = &pc->m.dos;
	char name[PC_LINE];
	if (!*text) {
		return DONE;
	}
	// A command's name ends where its arguments may start without a space: "CD\\GAMES", "ECHO."
	unsigned length = 0;
	while (text[length] && !strchr(" \t,;=/", text[length])) {
		length++;
	}
	snprintf(name, sizeof(name), "%.*s", (int) length, text);
	const char* rest = text + length;
	if (!strncasecmp(name, "ECHO", 4) && strchr(".:", name[4]) && name[4]) {
		say(pc, text + 5);
		say(pc, "\n");
		return DONE;
	}
	if (!strncasecmp(name, "CD", 2) && (name[2] == '\\' || name[2] == '.')) {
		name[2] = 0;
		rest = text + 2;
	}
	if (is(name, "REM") || is(name, "BREAK") || is(name, "VERIFY") || is(name, "PROMPT") || is(name, "DATE") || is(name, "TIME") ||
			is(name, "CTTY") || is(name, "CONFIG")) {
		return DONE;
	}
	if (name[0] && name[1] == ':' && !name[2]) {
		unsigned const drive = (name[0] | 0x20u) - 'a';
		if (pcCurrent(pc, drive)) {
			d->drive = (uint8_t) drive;
		} else {
			say(pc, "Invalid drive specification\n");
		}
	} else if (is(name, "ECHO")) {
		char one[PC_LINE];
		word(rest, one);
		if (is(one, "ON") || is(one, "OFF")) {
			d->echo = is(one, "ON");
		} else if (!*one) {
			say(pc, d->echo ? "ECHO is on\n" : "ECHO is off\n");
		} else {
			say(pc, rest + 1);
			say(pc, "\n");
		}
	} else if (is(name, "CLS")) {
		pcSetMode(pc, bda8(pc, 0x49));
	} else if (is(name, "VER")) {
		say(pc, "arqDOS, with the services of DOS 5.0\n");
	} else if (is(name, "CD") || is(name, "CHDIR")) {
		char one[PC_LINE];
		word(rest, one);
		if (!*one) {
			where(pc);
			say(pc, "\n");
		} else if (!pcChangeTo(pc, one)) {
			say(pc, "Invalid directory\n");
		}
	} else if (is(name, "MD") || is(name, "MKDIR") || is(name, "RD") || is(name, "RMDIR")) {
		char one[PC_LINE], path[PC_PATH];
		bool const make = is(name, "MD") || is(name, "MKDIR");
		word(rest, one);
		if (!*one || pcWhole(pc, one, path) || pcFolder(pc, path, make)) {
			say(pc, make ? "Unable to create directory\n" : "Invalid path, not directory,\nor directory not empty\n");
		}
	} else if (is(name, "REN") || is(name, "RENAME")) {
		renameFiles(pc, rest);
	} else if (is(name, "SET")) {
		setVariable(pc, *rest ? skip(rest) : "");
	} else if (is(name, "PATH")) {
		char full[PC_LINE + 5];
		snprintf(full, sizeof(full), "PATH=%s", skip(rest));
		setVariable(pc, full[5] ? full : "PATH=C:\\");
	} else if (is(name, "PAUSE")) {
		say(pc, "Press any key to continue . . .");
		d->pausing = 1;
	} else if (is(name, "CHOICE")) {
		choose(pc, rest);
	} else if (is(name, "GOTO")) {
		jump(pc, rest);
	} else if (is(name, "IF")) {
		return condition(pc, rest);
	} else if (is(name, "CALL")) {
		return command(pc, rest, true);
	} else if (is(name, "LH") || is(name, "LOADHIGH")) {
		return command(pc, rest, called);
	} else if (is(name, "SHIFT")) {
		struct PcBatch* const b = running(pc);
		if (b && *b->arguments) {
			unsigned const first = (unsigned) strlen(b->arguments) + 1;
			memmove(b->arguments, b->arguments + first, PC_LINE - first);
			memset(b->arguments + PC_LINE - first, 0, first);
		}
	} else if (is(name, "BOOT") && startBoot(pc, rest)) {
		return STARTED;
	} else if ((is(name, "SUBST") || is(name, "MOUNT") || is(name, "IMGMOUNT")) && stand(pc, rest, is(name, "SUBST"))) {
		return DONE;
	} else if (is(name, "EXIT")) {
		d->batch = 0;
	} else if (is(name, "DIR")) {
		listing(pc, rest);
	} else if (is(name, "TYPE")) {
		show(pc, rest);
	} else if (is(name, "DEL") || is(name, "ERASE")) {
		erase(pc, rest);
	} else if (is(name, "COPY")) {
		copyFile(pc, rest);
	} else if (is(name, "MODE")) {
		char one[PC_LINE];
		word(rest, one);
		static const char* const names[] = { "BW40", "CO40", "BW80", "CO80" };
		for (uint8_t n = 0; n < 4; n++) {
			if (is(one, names[n])) {
				pcSetMode(pc, n);
			}
		}
	} else {
		enum Did const did = start(pc, name, rest, called);
		if (did == UNKNOWN) {
			output.where = SCREEN;
			say(pc, "Bad command or file name\n");
		}
		return did;
	}
	return DONE;
}

int pcShellCommand(struct Pc* pc, const char* line) {
	// (A batch file started from a program would need a command line of its own)
	uint8_t const batch = pc->m.dos.batch;
	enum Did const did = command(pc, line, false);
	pc->m.dos.batch = batch;
	pc->m.dos.pausing = 0;
	return did == STARTED ? 0 : did == DONE ? 1 : 2;
}

// --- The list of a game's programs, as its files don't say which of them is the game. What is chosen is kept among the changes to
// drive C, and is the one marked from then on, or starts by itself if the list isn't wanted first. A setup isn't kept: it's run once

static const char chosenFile[] = "ARQDOS.RUN";
enum { ROWS = 17, WAITS = 3, LISTS = 4 };    // (pausing: until a key before it, and while it's there)

bool pcMenuShown(const struct Pc* pc) { return pc->m.dos.pausing == WAITS || pc->m.dos.pausing == LISTS; }
static void chosenRead(struct Pc* pc, char path[PC_PATH]) {
	int const file = pcDiskFind(pc, chosenFile);
	memset(path, 0, PC_PATH);
	if (file < 0 || pcDiskRead(pc, file, 0, path, PC_PATH - 1) == 0 || pcDiskFind(pc, path) < 0) {
		path[0] = 0;
	}
}
static void chosenKeep(struct Pc* pc, const char* path) {
	int const old = pcDiskFind(pc, chosenFile);
	if (old >= 0) {
		pcDiskRemove(pc, old);
	}
	int const file = pcDiskMake(pc, chosenFile, 0x22, PC_DISK_DATE, 0);
	if (file >= 0) {
		pcDiskWrite(pc, file, 0, path, (uint32_t) strlen(path));
	}
}
// Words at a place on the screen, in a colour
static void menuPut(struct Pc* pc, unsigned row, unsigned column, uint8_t color, const char* text) {
	uint16_t const screen = bda8(pc, 0x49) == 7 ? 0xb000 : 0xb800;
	unsigned const across = bda16(pc, 0x4a);
	for (; *text && column < across; text++, column++) {
		put8(pc, screen, (row * across + column) * 2, (uint8_t) *text);
		put8(pc, screen, (row * across + column) * 2 + 1, color);
	}
}
// The programs as a tree: a folder's own, the likeliest first, and then the folders in it, each with its name above
struct Row { int program; const char* name; uint8_t length, depth; };    // (program: -1 for a folder's name)
enum { ROWS_MOST = 1600 };
static unsigned menuTree(struct Pc* pc, struct Row* rows, unsigned count, const char* folder, unsigned length, unsigned depth) {
	unsigned const programs = pcDiskPrograms(pc), begins = length ? length + 1 : 0;
	for (unsigned n = 0; n < programs && count < ROWS_MOST; n++) {
		const char* const path = pcDiskProgram(pc, n);
		if (!strncmp(path, folder, begins) && !strchr(path + begins, '\\')) {
			rows[count++] = (struct Row) { (int) n, path + begins, (uint8_t) strlen(path + begins), (uint8_t) depth };
		}
	}
	for (unsigned n = 0; n < programs && count < ROWS_MOST; n++) {
		const char* const path = pcDiskProgram(pc, n);
		const char* const slash = strncmp(path, folder, begins) ? NULL : strchr(path + begins, '\\');
		bool before = false;
		for (unsigned other = 0; slash && other < n && !before; other++) {
			before = !strncmp(pcDiskProgram(pc, other), path, (size_t) (slash - path) + 1);
		}
		if (slash && !before) {
			rows[count++] = (struct Row) { -1, path + begins, (uint8_t) (slash - path - begins), (uint8_t) depth };
			count = menuTree(pc, rows, count, path, (unsigned) (slash - path), depth + 1);
		}
	}
	return count;
}
static unsigned menuRows(struct Pc* pc, struct Row rows[ROWS_MOST], unsigned* at) {
	unsigned count = pc->menuFlat ? pcDiskPrograms(pc) : menuTree(pc, rows, 0, "", 0, 0);
	for (unsigned n = 0; pc->menuFlat && n < count; n++) {
		const char* const path = pcDiskProgram(pc, n), *const slash = strrchr(path, '\\'), *const name = slash ? slash + 1 : path;
		rows[n] = (struct Row) { (int) n, name, (uint8_t) strlen(name), 0 };
	}
	while (count > 1 && rows[count - 1].program < 0) {
		count--;                     // (cut off in a folder of its own)
	}
	*at = 0;
	for (unsigned n = 0; n < count; n++) {
		*at = rows[n].program == pc->m.dos.typed ? n : *at;
	}
	return count;
}
// Letters twice as wide, so that it can be read on a small screen; a Hercules has only its own
static void menuShow(struct Pc* pc) {
	struct Row rows[ROWS_MOST];
	unsigned at;
	unsigned const count = menuRows(pc, rows, &at), first = at / ROWS * ROWS;
	bool const plain = bda8(pc, 0x49) == 7;
	uint8_t const words = plain ? 0x07 : 0x1f, title = plain ? 0x0f : 0x1e, folders = plain ? 0x0f : 0x1b, mark = 0x70;
	char line[PC_PATH + 48];
	pcSetMode(pc, plain ? 7 : 1);
	unsigned const across = bda16(pc, 0x4a);
	snprintf(line, sizeof(line), "%*s", (int) across, "");
	for (unsigned row = 0; row < 25; row++) {
		menuPut(pc, row, 0, words, line);
	}
	menuPut(pc, 1, 2, title, pc->m.dos.menu == PC_MENU_FIRST ? "Choose a program to start" : "Which one is the game? It's kept.");
	// (The folder that the page begins in, if its name is on the one before)
	const char* const begins = rows[first].program < 0 ? "" : pcDiskProgram(pc, (unsigned) rows[first].program), *const ends = strrchr(begins, '\\');
	menuPut(pc, 3 + at - first, 0, mark, line);
	menuPut(pc, 3 + at - first, 1, mark, "\x10");
	for (unsigned n = first; n < first + ROWS && n < count; n++) {
		bool const folder = rows[n].program < 0;
		snprintf(line, sizeof(line), "%.*s%s", rows[n].length, rows[n].name, folder ? "\\" : "");
		menuPut(pc, 3 + n - first, 3 + 2 * rows[n].depth, folder ? folders : n == at ? mark : words, line);
		const char* const path = pc->menuFlat ? pcDiskProgram(pc, (unsigned) rows[n].program) : "", *const slash = strrchr(path, '\\');
		if (slash) {
			snprintf(line, sizeof(line), "in %.*s", (int) (slash - path), path);
			menuPut(pc, 3 + n - first, 18, n == at ? mark : folders, line);
		}
	}
	if (ends && !pc->menuFlat) {
		snprintf(line, sizeof(line), "%.*s\\", (int) (ends - begins), begins);
		menuPut(pc, 2, 3, folders, line);
	}
	if (count > ROWS) {
		snprintf(line, sizeof(line), "Page %u of %u: Left, Right", first / ROWS + 1, (count - 1) / ROWS + 1);
		menuPut(pc, 21, 3, folders, line);
	}
	menuPut(pc, 22, 3, title, "Enter or A: start");
	menuPut(pc, 23, 3, title, "Esc or Start: DOS prompt");
	pcSetCursor(pc, 0, 25, 0);         // (below the picture)
}
static bool menuStart(struct Pc* pc) {
	struct PcDos* const d = &pc->m.dos;
	if (d->menu == PC_MENU_NEVER || pcDiskPrograms(pc) < 2) {
		return false;
	}
	char chosen[PC_PATH];
	chosenRead(pc, chosen);
	d->typed = 0;
	for (unsigned n = 0; n < pcDiskPrograms(pc); n++) {
		d->typed = !strcmp(pcDiskProgram(pc, n), chosen[0] ? chosen : pc->program) ? (uint16_t) n : d->typed;
	}
	d->pausing = LISTS;
	menuShow(pc);
	return true;
}
// Creative's FM driver beside a program, or beside a batch file that doesn't name it: the game looks for it in memory and says no more than
// that it isn't there, or plays no music. It is started first, once
enum { STARTED_DRIVER = 2, HAS_DRIVER };
static bool wantsDriver(struct Pc* pc, const char* path, char driver[PC_PATH]) {
	const char* const slash = strrchr(path, '\\');
	const char* const dot = strrchr(path, '.');
	size_t const folder = slash ? (size_t) (slash + 1 - path) : 0;
	if (pc->m.dos.started != 1 || pc->m.sound.card < PC_SOUND_SB2 || pcDriveOf(path) != 2 || !dot || (strcmp(dot, ".EXE") && strcmp(dot, ".BAT")) || folder + 12 > PC_PATH || pcDiskSetsUp(path)) {
		return false;
	}
	if (!strcmp(dot, ".BAT")) {
		char text[2048] = "";
		struct PcInfo info;
		int const file = pcDiskFind(pc, path);
		if (!pcDiskInfo(pc, file, &info)) {
			return false;
		}
		pcDiskRead(pc, file, 0, text, info.size < sizeof(text) - 1 ? info.size : sizeof(text) - 1);
		for (char* c = text; *c; c++) {
			*c = (char) toupper((unsigned char) *c);
		}
		if (strstr(text, "SBFMDRV")) {
			return false;
		}
	}
	memcpy(driver, path, folder);
	strcpy(driver + folder, "SBFMDRV.COM");
	return pcDiskFind(pc, driver) >= 0;
}
static enum Did startPath(struct Pc* pc, const char* path) {
	struct PcDos* const d = &pc->m.dos;
	char driver[PC_PATH];
	bool const first = wantsDriver(pc, path, driver);
	d->started = first ? STARTED_DRIVER : d->started;
	path = first ? driver : path;
	const char* const slash = strrchr(path, '\\');
	memset(d->directory, 0, sizeof(d->directory));
	if (slash) {
		char* const directory = pcOnCd(path) ? d->onCd : pcDriveOf(path) < 2 ? d->onFloppy[pcDriveOf(path)] : d->directory;
		memset(directory, 0, PC_PATH);
		memcpy(directory, path, (size_t) (slash - path));
	}
	d->drive = (uint8_t) pcDriveOf(path);
	char story[PC_STORY + 1] = " ";
	bool const has = pcDiskStory(pc, path, story + 1);
	if (!has && pcDiskFloppyStory(pc, path, story + 1)) {
		char whole[PC_PATH + 3];
		snprintf(whole, sizeof(whole), "C:\\%s", path);
		d->drive = 0;
		return start(pc, whole, story, false);
	}
	return start(pc, slash ? slash + 1 : path, has ? story : "", false);
}
// A key in it; whether a program started
static bool menuKey(struct Pc* pc, uint16_t key) {
	struct PcDos* const d = &pc->m.dos;
	struct Row rows[ROWS_MOST];
	unsigned at;
	unsigned const count = menuRows(pc, rows, &at);
	unsigned next = at;
	bool up = false;
	switch (key >> 8) {
	case 0x48: next = at ? at - 1 : count - 1; up = true; break;
	case 0x50: next = at + 1 < count ? at + 1 : 0; break;
	case 0x4b: case 0x49: next = at >= ROWS ? at - ROWS : 0; break;
	case 0x4d: case 0x51: next = at + ROWS < count ? at + ROWS : count - 1; break;
	case 0x01:
		d->pausing = d->menu = 0;
		d->typed = 0;
		pcSetMode(pc, bda8(pc, 0x49) == 7 ? 7 : 3);
		return false;
	case 0x1c: {
		char path[PC_PATH];
		snprintf(path, sizeof(path), "%s", pcDiskProgram(pc, d->typed));
		if (!pcDiskSetsUp(path)) {
			chosenKeep(pc, path);
		}
		d->pausing = 0;
		d->typed = 0;
		pcSetMode(pc, bda8(pc, 0x49) == 7 ? 7 : 3);
		return startPath(pc, path) == STARTED;
	}
	default: break;
	}
	// (A folder's name isn't stopped at; the last row is a program)
	while (rows[next].program < 0) {
		next = !up ? next + 1 : next ? next - 1 : count - 1;
	}
	if (next != at) {
		d->typed = (uint16_t) rows[next].program;
		menuShow(pc);
	}
	return false;
}

// --- Its turn

// DOS runs AUTOEXEC.BAT when it starts. Of a game's own only what it sets is taken, for what nothing is set yet: the rest is another PC's
static void startsWith(struct Pc* pc) {
	struct PcInfo info;
	int const file = pcDiskFind(pc, "AUTOEXEC.BAT");
	char text[2048] = "";
	if (!pcDiskInfo(pc, file, &info) || info.attributes & PC_DIRECTORY) {
		return;
	}
	pcDiskRead(pc, file, 0, text, info.size < sizeof(text) - 1 ? info.size : sizeof(text) - 1);
	for (char* line = strtok(text, "\r\n\x1a"); line; line = strtok(NULL, "\r\n\x1a")) {
		line += strspn(line, " \t@");
		if (strncasecmp(line, "SET ", 4)) {
			continue;
		}
		line += 4 + strspn(line + 4, " \t");
		const char* const equals = strchr(line, '=');
		char was[PC_LINE];
		// (A folder has to be there)
		bool const path = equals && (equals[1] & ~0x20) == 'C' && equals[2] == ':' && equals[3] == '\\';
		if (!equals || equals == line || strchr(line, '%') || strlen(line) >= PC_LINE || variable(pc, line, (unsigned) (equals - line), was)) {
			continue;
		}
		if (path && equals[4]) {
			char folder[PC_PATH];
			snprintf(folder, sizeof(folder), "%s", equals + 4);
			for (char* c = folder; *c; c++) {
				*c = (char) toupper((unsigned char) *c);
			}
			size_t const length = strlen(folder);
			if (length && folder[length - 1] == '\\') {
				folder[length - 1] = 0;
			}
			if (pcDiskFind(pc, folder) < 0) {
				continue;
			}
		}
		setVariable(pc, line);
	}
}

void pcShellStart(struct Pc* pc) {
	startsWith(pc);
	pc->m.dos.echo = 1;
	pc->m.dos.started = 0;
	pc->m.dos.menu = pc->menu;
	pcShell(pc);
}

void pcShell(struct Pc* pc) {
	struct PcDos* const d = &pc->m.dos;
	pcShellFrame(pc);
	pcShellOutputBack(pc);
	// (Some batch files start themselves for ever: so many lines, and then the next interrupt is waited for)
	for (unsigned n = 0; n < 32; n++) {
		char line[PC_LINE], full[PC_LINE];
		struct PcBatch* const b = running(pc);
		uint16_t key;
		if (!d->started) {
			d->started = 1;
			if (pc->program[0]) {
				char chosen[PC_PATH] = "";
				if (d->menu != PC_MENU_NEVER) {
					chosenRead(pc, chosen);
				}
				if (d->menu == PC_MENU_FIRST && menuStart(pc)) {
					continue;
				}
				if (startPath(pc, chosen[0] ? chosen : pc->program) == STARTED) {
					return;
				}
			} else {
				d->menu = PC_MENU_NEVER;
			}
		} else if (d->started == STARTED_DRIVER && !d->pausing && !b) {
			char chosen[PC_PATH] = "";
			d->started = HAS_DRIVER;
			if (d->menu != PC_MENU_NEVER) {
				chosenRead(pc, chosen);
			}
			if (startPath(pc, chosen[0] ? chosen : pc->program) == STARTED) {
				return;
			}
		} else if (d->pausing) {
			if (!pcKeyWaiting(pc, &key)) {
				break;
			}
			pcKeyTaken(pc);
			if (d->pausing == LISTS) {
				if (menuKey(pc, key)) {
					return;
				}
				continue;
			}
			if (d->pausing == WAITS) {
				menuStart(pc);
				continue;
			}
			if (d->pausing == 2) {
				char const typed[] = { (char) key, 0 };
				size_t const place = *typed ? strcspn(d->line, typed) : strlen(d->line);
				char const other[] = { (char) (key ^ 0x20), 0 };
				size_t const same = ((key | 0x20) & 0xff) >= 'a' && ((key | 0x20) & 0xff) <= 'z' ? strcspn(d->line, other) : strlen(d->line);
				size_t const which = place < same ? place : same;
				if (!d->line[which]) {
					continue;
				}
				d->exit = (uint16_t) (which + 1);
				pcPrint(pc, typed);
			}
			d->pausing = 0;
			pcPrint(pc, "\n");
		} else if (b) {
			if (!batchLine(pc, b, line)) {
				d->batch--;
				continue;
			}
			expand(pc, line, full);
			const char* at = skip(full);
			bool const quiet = *at == '@';
			at += quiet;
			if (d->echo && !quiet && *at && *at != ':') {
				where(pc);
				pcPrint(pc, ">");
				pcPrint(pc, at);
				pcPrint(pc, "\n");
			}
			if (command(pc, at, false) == STARTED) {
				return;
			}
		} else {
			if (!d->prompted) {
				uint8_t const mode = bda8(pc, 0x49);
				if (d->menu != PC_MENU_NEVER && pcDiskPrograms(pc) > 1) {
					// (What it said last may be why it ended)
					if (mode == 7 || mode == 2 || mode == 3) {
						pcPrint(pc, bda16(pc, 0x50) & 0xff ? "\n" : "");
						pcPrint(pc, "Press any key for the list of programs . . .");
						d->pausing = WAITS;
					} else {
						menuStart(pc);
					}
					continue;
				}
				d->prompted = d->echo = 1;
				if (pcHasHerc(pc) ? mode != 7 || pc->m.herc.mode & 2 : mode != 2 && mode != 3) {
					pcSetMode(pc, 3);    // (a program left its own)
				}
				pcPrint(pc, bda16(pc, 0x50) & 0xff ? "\n" : "");
				where(pc);
				pcPrint(pc, ">");
			}
			int const all = pcReadLine(pc, PC_LINE - 2);
			if (all < 0) {
				d->prompted = 0;
				return;
			}
			if (!all) {
				break;
			}
			d->prompted = 0;
			pcPrint(pc, "\n");
			memcpy(line, d->line, PC_LINE);
			if (command(pc, line, false) == STARTED) {
				return;
			}
		}
	}
	pcServiceAgain(pc, PC_SHELL);
}
